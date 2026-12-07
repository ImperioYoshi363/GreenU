#include "stream.h"

#include "audio.h"
#include "idioma.h"
#include "rtc/dtls.h"
#include "rtc/plat.h"

#include <coreinit/mutex.h>
#include <coreinit/thread.h>

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PILA (256 * 1024)
// Cuadros esperando al decodificador. Cuando el Wi-Fi se atora, el video se junta y luego llega todo de golpe:
// con lugar para 24 (400 ms) el decodificador los alcanza (main.c decodifica varios por vuelta) sin tener que
// pedir un cuadro clave.
#define COLA 24
#define AU_MAX (2 * 1024 * 1024)
#define CADA_MANDO_MS 50
#define CADA_CLAVE_MS 500          // entre pedidos de cuadro clave mientras la imagen esta detenida esperandolo
#define CONGELADO_MS 250           // sin cuadros nuevos mas que esto: se anota en el registro
#define ESPERA_CONEXION_MS 30000       // de arrancar al primer cuadro

// Lo que el cliente dice que puede mostrar (igual que el preset 720 de tools/xcloud_restest.py).
#define ANCHO 1280
#define ALTO 720
#define KBPS 10000
#define FPS 60

typedef struct
{
   uint8_t *datos;
   int largo, cap, clave;
} Ranura;

static Pc *sPc;
static OSThread *sHilo;
static uint8_t *sPila;
static volatile int sSalir;
static volatile StEstado sEstado;
static char sMotivo[160];

// solo el hilo de la conexion
static int sAck, sCanales;
static XpEntrada sEntrada;
static uint64_t sInicio, sUltimoMando, sUltimaClave, sUltimoInforme;
static uint32_t sMensajes, sCuadrosRecibidos, sVibraciones;
// congelamientos: cuanto llego (y se perdio) entre un cuadro encolado y el siguiente
static uint64_t sUltimoEncolado;
static uint32_t sTiradosCola, sCongelados, sMsCongelado;
static uint32_t sAlEncolar[4]; // recibidos, tirados por la cola, tirados y resincronias de la red
static XpMando sEnviado;

// compartido con el hilo principal (sCola)
static OSMutex sCola;
static Ranura sRanuras[COLA];
static int sIni, sCuantos, sTomada;
static int sEsperarClave;  // la cola se desbordo o el decodificador fallo: tirar hasta el siguiente IDR
static int sPedirClave;    // el hilo principal pide un IDR
static uint32_t sDesbordes;
static XpMando sMando;
static uint32_t sMandoVersion, sMandoEnviado;
static StVibracion sVib;
static int sVibNueva;

static void terminar_con(const char *motivo)
{
   if (sEstado != ST_TERMINO) {
      snprintf(sMotivo, sizeof(sMotivo), "%s", motivo);
      sEstado = ST_TERMINO;
      plat_log("stream: termino: %s", motivo);
   }
}

static void mandar_texto(const char *canal, const char *t)
{
   if (pc_enviar(sPc, canal, 1, t, (int)strlen(t)) < 0) {
      plat_log("stream: no se pudo mandar por %s", canal);
   }
}

static void pedir_clave_servidor(void)
{
   sUltimaClave = plat_ms();
   pc_pedir_clave(sPc);
   if (sAck) {
      mandar_texto("control", xp_pedir_clave());
   }
}

// ---------------------------------------------------------------- eventos de la conexion (su hilo)

static void en_canales(void *ud)
{
   (void)ud;
   sCanales = 1;
   char h[256];
   uint8_t az[16];
   rtc_azar(az, sizeof(az));
   xp_handshake(h, sizeof(h), az);
   mandar_texto("message", h);
   plat_log("stream: canales abiertos, Handshake mandado");
}

// Reporte de vibracion del canal "input" (tipo 128), como lo lee green-nx (src/switch/stream/engine.cpp):
//   [0] 128  [2] tipo (0 = cuatro motores)  [3] numero de mando  [4] motor izquierdo %  [5] derecho %
//   [6] gatillo izquierdo %  [7] derecho %  [8:2] duracion ms  [10:2] pausa ms  [12] repeticiones (little endian)
static void en_vibracion(const uint8_t *d)
{
   StVibracion v;
   v.izq = d[4];
   v.der = d[5];
   v.gatilloIzq = d[6];
   v.gatilloDer = d[7];
   uint32_t dur = (uint32_t)(d[8] | (d[9] << 8));
   uint32_t pausa = (uint32_t)(d[10] | (d[11] << 8));
   uint32_t total = dur + (uint32_t)d[12] * (dur + pausa); // las repeticiones como un solo tramo
   v.duracionMs = (uint16_t)(total > 4000 ? 4000 : total); // que un dato raro no deje el motor prendido
   OSLockMutex(&sCola);
   sVib = v;
   sVibNueva = 1;
   OSUnlockMutex(&sCola);
   if (sVibraciones++ == 0) {
      plat_log("stream: primera orden de vibracion (motores %u%% y %u%%, gatillos %u%% y %u%%, %u ms)", v.izq, v.der,
               v.gatilloIzq, v.gatilloDer, (unsigned)v.duracionMs);
   }
}

static void en_mensaje(void *ud, const char *canal, int texto, const uint8_t *d, int n)
{
   (void)ud;
   if (!texto && n >= 13 && d[0] == 128 && strcmp(canal, "input") == 0) {
      en_vibracion(d);
      return;
   }
   sMensajes++;
   if (sMensajes <= 40 || sMensajes % 100 == 0) {
      plat_log("stream: <- %s (%d bytes) %.*s", canal, n, texto ? (n > 200 ? 200 : n) : 0, (const char *)d);
   }
   if (!texto) {
      return;
   }
   char motivo[64];
   if (xp_es_desconexion(d, n, motivo, sizeof(motivo))) {
      char m[128];
      snprintf(m, sizeof(m), T("Xbox cerró la sesión (%s)"), motivo[0] ? motivo : T("sin motivo"));
      terminar_con(m);
      return;
   }
   if (strcmp(canal, "message") == 0 && !sAck && xp_es_handshake_ack(d, n)) {
      sAck = 1;
      char t[256];
      mandar_texto("control", xp_autorizacion());
      xp_gamepad_cambio(t, sizeof(t), 0, 1);
      mandar_texto("control", t);
      xp_resolucion(t, sizeof(t), "720");
      mandar_texto("control", t);
      static char inicio[XP_MENSAJES_INICIO][768];
      xp_mensajes_inicio(ANCHO, ALTO, KBPS, FPS, inicio);
      for (int i = 0; i < XP_MENSAJES_INICIO; i++) {
         mandar_texto("message", inicio[i]);
      }
      uint8_t b[16];
      int nb = xp_metadatos(&sEntrada, b);
      pc_enviar(sPc, "input", 0, b, nb);
      pedir_clave_servidor();
      plat_log("stream: HandshakeAck; configuracion mandada (%dx%d, %d kbps, %d fps)", ANCHO, ALTO, KBPS, FPS);
   }
}

static void en_audio(void *ud, const uint8_t *rtp, int n)
{
   (void)ud;
   audio_rtp(rtp, n);
}

static void en_clave(void *ud)
{
   (void)ud;
   if (sAck) {
      mandar_texto("control", xp_pedir_clave());
   }
}

// Despues de un hueco largo sin cuadros nuevos, anota en el registro cuanto duro y por que: si del servidor no
// llego nada, la red se detuvo (el Wi-Fi); si llegaron y se tiraron, fue la espera de un cuadro clave.
static void anotar_congelado(void)
{
   uint64_t ahora = plat_ms();
   PcEstad s;
   pc_estad(sPc, &s);
   // el cuadro de ahora no cuenta como llegado durante el hueco
   uint32_t ahoraCuentas[4] = {sCuadrosRecibidos - 1, sTiradosCola, s.tirados, s.resincronias};
   if (sUltimoEncolado && ahora - sUltimoEncolado > CONGELADO_MS) {
      uint32_t ms = (uint32_t)(ahora - sUltimoEncolado);
      sCongelados++;
      sMsCongelado += ms;
      plat_log("video: %u ms sin imagen nueva | del servidor llegaron %u cuadros (%u tirados esperando un cuadro "
               "clave); en la red se perdieron %u y se tiraron %u mas esperando un cuadro clave",
               (unsigned)ms, (unsigned)(ahoraCuentas[0] - sAlEncolar[0]), (unsigned)(ahoraCuentas[1] - sAlEncolar[1]),
               (unsigned)(ahoraCuentas[2] - sAlEncolar[2]), (unsigned)(ahoraCuentas[3] - sAlEncolar[3]));
   }
   sUltimoEncolado = ahora;
   memcpy(sAlEncolar, ahoraCuentas, sizeof(sAlEncolar));
   sAlEncolar[0] = sCuadrosRecibidos;
}

static void en_video(void *ud, const uint8_t *au, int n, int clave)
{
   (void)ud;
   sCuadrosRecibidos++;
   if (sCuadrosRecibidos == 1) {
      plat_log("stream: primer cuadro a los %.1f s: %d bytes, %s", (double)(plat_ms() - sInicio) / 1000.0, n,
               clave ? "IDR" : "no IDR");
   }
   if (n > AU_MAX) {
      return;
   }
   int lleno = 0, encolado = 0;
   OSLockMutex(&sCola);
   if (sEsperarClave && clave) {
      sEsperarClave = 0;
   }
   if (sEsperarClave) {
      sTiradosCola++;
   } else {
      if (sCuantos == COLA) {
         // ni alcanzandolos: este cuadro no cabe y sin el los que siguen saldrian mal. Lo que espera en la cola ya
         // es viejo (se tira, menos el que se esta decodificando) y se pide un IDR; hilo() lo vuelve a pedir
         // mientras no llegue.
         sDesbordes++;
         sTiradosCola += (uint32_t)(sCuantos - sTomada) + 1;
         sCuantos = sTomada;
         sEsperarClave = 1;
         lleno = 1;
      } else {
         Ranura *r = &sRanuras[(sIni + sCuantos) % COLA];
         if (r->cap < n) {
            uint8_t *nuevo = memalign(0x40, (size_t)n + 65536);
            if (nuevo) {
               free(r->datos);
               r->datos = nuevo;
               r->cap = n + 65536;
            }
         }
         if (r->cap >= n) {
            memcpy(r->datos, au, (size_t)n);
            r->largo = n;
            r->clave = clave;
            sCuantos++;
            encolado = 1;
         }
      }
   }
   OSUnlockMutex(&sCola);
   if (lleno) {
      plat_log("stream: la cola de cuadros se lleno (%d); se tira y se pide un cuadro clave", COLA);
   }
   if (encolado) {
      anotar_congelado();
   }
   if (sEstado == ST_CONECTANDO) {
      sEstado = ST_JUGANDO;
   }
}

// ---------------------------------------------------------------- el hilo de la conexion

static void mandar_mando(uint64_t ahora)
{
   XpMando m;
   uint32_t v;
   OSLockMutex(&sCola);
   m = sMando;
   v = sMandoVersion;
   OSUnlockMutex(&sCola);
   if (v == sMandoEnviado && ahora - sUltimoMando < CADA_MANDO_MS) {
      return;
   }
   sMandoEnviado = v;
   sUltimoMando = ahora;
   uint8_t b[40];
   int nb = xp_mando(&sEntrada, &m, (double)(ahora - sInicio), b);
   pc_enviar(sPc, "input", 0, b, nb);
   if (m.botones != sEnviado.botones) {
      plat_log("stream: mando: botones 0x%04x", (unsigned)m.botones);
   }
   sEnviado = m;
}

// lo que habia en el informe anterior; hilo() lo pone en cero en cada partida (los contadores de Pc empiezan de 0)
static uint64_t sBytesAntes, sTAntes;
static uint32_t sCuadrosAntes;

static void informe(uint64_t ahora)
{
   PcEstad s;
   pc_estad(sPc, &s);
   double seg = ahora > sTAntes ? (double)(ahora - sTAntes) / 1000.0 : 1.0;
   plat_log("stream: %s | %.0f kbps, %.1f fps | paq %u, tirados %u, resinc %u, NACK %u (reint %u, recup %u, "
            "rtt %u ms), PLI %u, relleno %u, SRTP malos %u, desbordes %u, cola %d, congelados %u (%u ms)",
            pc_estado_texto(pc_estado(sPc)), (double)(s.bytesVideo - sBytesAntes) * 8.0 / 1000.0 / seg,
            (double)(s.cuadros - sCuadrosAntes) / seg, (unsigned)s.paqVideo, (unsigned)s.tirados,
            (unsigned)s.resincronias, (unsigned)s.nacks, (unsigned)s.reintentos, (unsigned)s.recuperados,
            (unsigned)s.rttMs, (unsigned)s.plis, (unsigned)s.relleno, (unsigned)s.srtpMalos, (unsigned)sDesbordes,
            sCuantos, (unsigned)sCongelados, (unsigned)sMsCongelado);
   AudioEstad a;
   audio_estad(&a);
   plat_log("audio: %s | paq %u, perdidos %u (inventados %u, FEC %u), tarde %u, errores %u, sin audio %u, "
            "recortado %u ms, ajuste de reloj %d, colchon %u ms, opus %u us por cuadro | vibraciones %u",
            a.activo ? "tocando" : "callado", (unsigned)a.paquetes, (unsigned)a.perdidos, (unsigned)a.ocultados,
            (unsigned)a.fec, (unsigned)a.tarde, (unsigned)a.errores, (unsigned)a.vacios, (unsigned)a.recortesMs,
            (int)a.ajuste, (unsigned)a.profundidadMs, (unsigned)a.decodificarUs, (unsigned)sVibraciones);
   sBytesAntes = s.bytesVideo;
   sCuadrosAntes = s.cuadros;
   sTAntes = ahora;
}

static int hilo(int argc, void *argv)
{
   (void)argc;
   (void)argv;
   sInicio = sUltimoInforme = sTAntes = plat_ms();
   sBytesAntes = 0;
   sCuadrosAntes = 0;
   audio_iniciar(); // en este hilo: audio_rtp llega desde pc_paso
   while (!sSalir) {
      int e = pc_paso(sPc, 2);
      audio_paso();
      uint64_t ahora = plat_ms();
      if (e == PC_FALLO || e == PC_CERRADA) {
         char m[160];
         snprintf(m, sizeof(m), T("Se perdió la conexión: %s"), pc_motivo(sPc)[0] ? pc_motivo(sPc) : pc_estado_texto(e));
         terminar_con(m);
      }
      if (sEstado == ST_TERMINO) {
         // se queda vivo (sin hacer nada) hasta que el hilo de red llame stream_terminar
         audio_terminar();
         OSSleepTicks(OSMillisecondsToTicks(20));
         continue;
      }
      if (sEstado == ST_CONECTANDO && ahora - sInicio > ESPERA_CONEXION_MS) {
         char m[160];
         snprintf(m, sizeof(m), T("El video no llegó en %d s (la conexión quedó en %s%s)"), ESPERA_CONEXION_MS / 1000,
                  pc_estado_texto(e), sAck ? T(", con respuesta del juego") : "");
         terminar_con(m);
         continue;
      }
      if (sAck && e == PC_LISTA) {
         mandar_mando(ahora);
         OSLockMutex(&sCola);
         int delDecodificador = sPedirClave;
         int esperando = sEsperarClave;
         OSUnlockMutex(&sCola);
         // Mientras se espera un IDR (la cola se lleno o el decodificador fallo) la imagen esta detenida: se pide y,
         // si no llega, se vuelve a pedir. xCloud casi nunca manda cuadros clave por su cuenta.
         if (esperando && sCuadrosRecibidos && ahora - sUltimaClave >= CADA_CLAVE_MS) {
            OSLockMutex(&sCola);
            sPedirClave = 0;
            OSUnlockMutex(&sCola);
            plat_log("stream: %s", delDecodificador ? "el decodificador pidio un cuadro clave"
                                                    : "pidiendo un cuadro clave (la imagen esta detenida)");
            pedir_clave_servidor();
         }
      }
      if (ahora - sUltimoInforme >= 5000) {
         sUltimoInforme = ahora;
         informe(ahora);
      }
   }
   audio_terminar();
   return 0;
}

// ---------------------------------------------------------------- API (hilo de red)

void stream_iniciar(void)
{
   OSInitMutex(&sCola);
}

int stream_crear(char *sdp, int max)
{
   stream_terminar();
   sSalir = 0;
   sAck = sCanales = 0;
   sMensajes = sCuadrosRecibidos = sVibraciones = 0;
   sUltimoEncolado = 0;
   sTiradosCola = sCongelados = sMsCongelado = 0;
   memset(sAlEncolar, 0, sizeof(sAlEncolar));
   memset(&sEntrada, 0, sizeof(sEntrada));
   memset(&sEnviado, 0, sizeof(sEnviado));
   sUltimoMando = sUltimaClave = 0;
   sMotivo[0] = 0;
   OSLockMutex(&sCola);
   sIni = sCuantos = sTomada = 0;
   sEsperarClave = 1; // hasta el primer IDR
   sPedirClave = 0;
   sDesbordes = 0;
   memset(&sMando, 0, sizeof(sMando));
   sMandoVersion = 1;
   sMandoEnviado = 0;
   sVibNueva = 0;
   OSUnlockMutex(&sCola);

   PcCanal canales[] = {{"control", "controlV1", 0}, {"input", "1.0", 2}, {"message", "messageV1", 4},
                        {"chat", "chatV1", 6}};
   PcEventos ev = {
      .video = en_video, .audio = en_audio, .mensaje = en_mensaje, .canales = en_canales, .clave = en_clave};
   sPc = pc_crear(&ev, canales, 4);
   if (!sPc) {
      return -1;
   }
   if (pc_oferta(sPc, sdp, max) < 0) {
      pc_destruir(sPc);
      sPc = NULL;
      return -1;
   }
   sEstado = ST_CONECTANDO;
   return 0;
}

int stream_candidatos(char (*lineas)[160], int max)
{
   return sPc ? pc_candidatos(sPc, lineas, max) : 0;
}

const char *stream_ufrag(void)
{
   return sPc ? pc_ufrag(sPc) : "";
}

int stream_respuesta(const char *sdp)
{
   return sPc ? pc_respuesta(sPc, sdp) : -1;
}

int stream_candidato(const char *linea)
{
   return sPc ? pc_candidato(sPc, linea) : -1;
}

int stream_num_remotos(void)
{
   return sPc ? pc_num_remotos(sPc) : 0;
}

int stream_arrancar(void)
{
   if (!sPc || sHilo) {
      return -1;
   }
   sHilo = memalign(16, sizeof(OSThread));
   sPila = memalign(16, PILA);
   if (!sHilo || !sPila) {
      free(sHilo);
      free(sPila);
      sHilo = NULL;
      sPila = NULL;
      return -1;
   }
   memset(sHilo, 0, sizeof(OSThread));
   pc_arrancar(sPc);
   // nucleo 0: el 1 dibuja y decodifica, el 2 hace las peticiones HTTPS
   if (!OSCreateThread(sHilo, hilo, 0, NULL, sPila + PILA, PILA, 10, OS_THREAD_ATTRIB_AFFINITY_CPU0)) {
      free(sHilo);
      free(sPila);
      sHilo = NULL;
      sPila = NULL;
      return -1;
   }
   OSSetThreadName(sHilo, "GreenU stream");
   OSResumeThread(sHilo);
   return 0;
}

void stream_terminar(void)
{
   if (sHilo) {
      sSalir = 1;
      int r = 0;
      OSJoinThread(sHilo, &r);
      free(sHilo);
      free(sPila);
      sHilo = NULL;
      sPila = NULL;
   }
   if (sPc) {
      // stream_estad (hilo principal) lee sPc con el candado: que ya no la vea antes de liberarla
      OSLockMutex(&sCola);
      Pc *pc = sPc;
      sPc = NULL;
      OSUnlockMutex(&sCola);
      PcEstad s;
      pc_estad(pc, &s);
      plat_log("stream: fin: %u cuadros, %u tirados, %u NACK, %u PLI, %u desbordes de la cola, %u congelados de mas "
               "de %d ms (%u ms en total)",
               (unsigned)s.cuadros, (unsigned)s.tirados, (unsigned)s.nacks, (unsigned)s.plis, (unsigned)sDesbordes,
               (unsigned)sCongelados, CONGELADO_MS, (unsigned)sMsCongelado);
      pc_destruir(pc);
   }
   sEstado = ST_NADA;
}

// ---------------------------------------------------------------- API (otros hilos)

StEstado stream_estado(char *motivo, int max)
{
   StEstado e = sEstado;
   if (motivo && max > 0) {
      snprintf(motivo, (size_t)max, "%s", e == ST_TERMINO ? sMotivo : "");
   }
   return e;
}

void stream_estad(PcEstad *e, uint32_t *encolados, uint32_t *desbordes)
{
   OSLockMutex(&sCola);
   if (sPc) {
      pc_estad(sPc, e); // numeros que pueden ir a medio cambiar: solo se muestran
   } else {
      memset(e, 0, sizeof(*e));
   }
   OSUnlockMutex(&sCola);
   *encolados = (uint32_t)sCuantos;
   *desbordes = sDesbordes;
}

int stream_tomar_cuadro(StCuadro *c)
{
   int hay = 0;
   OSLockMutex(&sCola);
   if (!sTomada && sCuantos > 0) {
      Ranura *r = &sRanuras[sIni];
      c->datos = r->datos;
      c->largo = r->largo;
      c->clave = r->clave;
      sTomada = 1;
      hay = 1;
   }
   OSUnlockMutex(&sCola);
   return hay;
}

void stream_soltar_cuadro(void)
{
   OSLockMutex(&sCola);
   if (sTomada) {
      sTomada = 0;
      sIni = (sIni + 1) % COLA;
      sCuantos--;
   }
   OSUnlockMutex(&sCola);
}

void stream_mando(const XpMando *m)
{
   OSLockMutex(&sCola);
   if (memcmp(&sMando, m, sizeof(*m)) != 0) {
      sMando = *m;
      sMandoVersion++;
   }
   OSUnlockMutex(&sCola);
}

void stream_pedir_clave(void)
{
   OSLockMutex(&sCola);
   // lo que hay en la cola depende del cuadro que fallo: se tira (menos el que se esta leyendo, que esta en sIni)
   // y se espera un IDR
   sCuantos = sTomada;
   sEsperarClave = 1;
   sPedirClave = 1;
   OSUnlockMutex(&sCola);
}

int stream_tomar_vibracion(StVibracion *v)
{
   OSLockMutex(&sCola);
   int hay = sVibNueva;
   if (hay) {
      *v = sVib;
      sVibNueva = 0;
   }
   OSUnlockMutex(&sCola);
   return hay;
}
