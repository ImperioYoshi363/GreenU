// Prueba del nucleo WebRTC de GreenU en la PC contra un par local (tools/rtc_loopback.py, con aiortc) que hace de
// servidor de xCloud: ICE, DTLS-SRTP, SCTP + canales, el protocolo de xCloud y el video H.264 que llega.
//   rtc_prueba.exe CARPETA [segundos] [%perdida]
// Escribe CARPETA/oferta.sdp, espera CARPETA/respuesta.sdp y guarda el video en CARPETA/salida.h264.
#include "bytes.h"
#include "dtls.h"
#include "pc.h"
#include "plat.h"
#include "sctp.h"
#include "srtp.h"
#include "stun.h"
#include "xproto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Pc *sPc;
static FILE *sVideo;
static int sAck, sCanales;
static uint32_t sCuadros, sClaves, sMensajes, sPedidasClave;
static uint64_t sBytesAu, sT0, sPrimerCuadro;
static XpEntrada sEntrada;

static int hex(const char *h, uint8_t *out)
{
   int n = 0;
   for (; h[0] && h[1]; h += 2) {
      unsigned v;
      sscanf(h, "%2x", &v);
      out[n++] = (uint8_t)v;
   }
   return n;
}

static int comparar(const char *que, const uint8_t *a, const char *esperado)
{
   uint8_t e[64];
   int n = hex(esperado, e);
   int ok = memcmp(a, e, (size_t)n) == 0;
   plat_log("prueba %-28s %s", que, ok ? "bien" : "MAL");
   return ok ? 0 : 1;
}

static int pruebas(void)
{
   int malas = 0;
   // RFC 3711 apendice B.3 (derivacion de claves)
   uint8_t clave[16], sal[14], out[20];
   hex("E1F97A0D3E018BE0D64FA32C06DE4139", clave);
   hex("0EC675AD498AFEEBB6960B3AABE6", sal);
   srtp_derivar(clave, sal, 0, out, 16);
   malas += comparar("SRTP clave de cifrado", out, "C61E7A93744F39EE10734AFE3FF7A087");
   srtp_derivar(clave, sal, 2, out, 14);
   malas += comparar("SRTP sal", out, "30CBBC08863D8C85D49DB34A9AE1");
   srtp_derivar(clave, sal, 1, out, 20);
   malas += comparar("SRTP clave de firma", out, "CEBE321F6FF7716B6FD4AB49AF256A156D38BAA4");
   const uint8_t texto[] = "123456789";
   uint8_t c[4];
   wr32(c, stun_crc32(texto, 9));
   malas += comparar("CRC-32 (STUN)", c, "CBF43926");
   wr32(c, sctp_crc32c(texto, 9));
   malas += comparar("CRC-32c (SCTP)", c, "E3069283");
   // un SRTCP propio debe abrirse con la misma clave
   Srtp a, b;
   srtp_iniciar(&a, clave, sal, 1);
   srtp_iniciar(&b, clave, sal, 1);
   uint8_t rtcp[64] = {0x81, 201, 0, 1, 1, 2, 3, 4};
   int n = srtp_cerrar_rtcp(&a, rtcp, 8);
   int m = srtp_abrir_rtcp(&b, rtcp, n);
   plat_log("prueba %-28s %s", "SRTCP ida y vuelta", m == 8 && rtcp[1] == 201 ? "bien" : "MAL");
   malas += !(m == 8 && rtcp[1] == 201);
   srtp_liberar(&a);
   srtp_liberar(&b);
   return malas;
}

static void mandar_texto(const char *canal, const char *t)
{
   if (pc_enviar(sPc, canal, 1, t, (int)strlen(t)) < 0) {
      plat_log("no se pudo mandar por %s", canal);
   }
}

static void en_canales(void *ud)
{
   (void)ud;
   sCanales = 1;
   char h[256];
   uint8_t az[16];
   rtc_azar(az, sizeof(az));
   xp_handshake(h, sizeof(h), az);
   mandar_texto("message", h);
   plat_log("canales abiertos; Handshake mandado");
}

static void en_mensaje(void *ud, const char *canal, int texto, const uint8_t *d, int n)
{
   (void)ud;
   sMensajes++;
   plat_log("<- %s (%s, %d bytes): %.*s", canal, texto ? "texto" : "binario", n, texto ? (n > 160 ? 160 : n) : 0,
            (const char *)d);
   if (strcmp(canal, "message") == 0 && texto && !sAck && xp_es_handshake_ack(d, n)) {
      sAck = 1;
      char t[256];
      mandar_texto("control", xp_autorizacion());
      xp_gamepad_cambio(t, sizeof(t), 0, 1);
      mandar_texto("control", t);
      xp_resolucion(t, sizeof(t), "720");
      mandar_texto("control", t);
      static char inicio[XP_MENSAJES_INICIO][768];
      xp_mensajes_inicio(1280, 720, 10000, 60, inicio);
      for (int i = 0; i < XP_MENSAJES_INICIO; i++) {
         mandar_texto("message", inicio[i]);
      }
      uint8_t b[16];
      int nb = xp_metadatos(&sEntrada, b);
      pc_enviar(sPc, "input", 0, b, nb);
      mandar_texto("control", xp_pedir_clave());
      pc_pedir_clave(sPc);
      plat_log("HandshakeAck: configuracion mandada");
   }
}

static void en_video(void *ud, const uint8_t *au, int n, int clave)
{
   (void)ud;
   if (!sCuadros) {
      sPrimerCuadro = plat_ms();
      plat_log("primer cuadro: %d bytes, %s", n, clave ? "IDR" : "no IDR");
   }
   sCuadros++;
   sClaves += clave != 0;
   sBytesAu += (uint64_t)n;
   if (sVideo) {
      fwrite(au, 1, (size_t)n, sVideo);
   }
}

static void en_clave(void *ud)
{
   (void)ud;
   sPedidasClave++;
   if (sAck) {
      mandar_texto("control", xp_pedir_clave());
   }
}

static char *leer_archivo(const char *ruta)
{
   FILE *f = fopen(ruta, "rb");
   if (!f) {
      return NULL;
   }
   fseek(f, 0, SEEK_END);
   long n = ftell(f);
   fseek(f, 0, SEEK_SET);
   char *t = malloc((size_t)n + 1);
   if (t && fread(t, 1, (size_t)n, f) != (size_t)n) {
      free(t);
      t = NULL;
   }
   if (t) {
      t[n] = 0;
   }
   fclose(f);
   return t;
}

int main(int argc, char **argv)
{
   const char *dir = argc > 1 ? argv[1] : ".";
   int segundos = argc > 2 ? atoi(argv[2]) : 20;
   pc_prueba_perdida = argc > 3 ? atoi(argv[3]) : 0;
   sT0 = plat_ms();
   if (rtc_iniciar() < 0) {
      return 1;
   }
   if (pruebas()) {
      plat_log("fallaron pruebas internas");
      return 1;
   }
   PcCanal canales[] = {{"control", "controlV1", 0}, {"input", "1.0", 2}, {"message", "messageV1", 4},
                        {"chat", "chatV1", 6}};
   PcEventos ev = {.video = en_video, .mensaje = en_mensaje, .canales = en_canales, .clave = en_clave};
   sPc = pc_crear(&ev, canales, 4);
   if (!sPc) {
      return 1;
   }
   static char sdp[16384];
   int n = pc_oferta(sPc, sdp, sizeof(sdp));
   if (n < 0) {
      return 1;
   }
   char ruta[512];
   snprintf(ruta, sizeof(ruta), "%s/oferta.tmp", dir);
   FILE *f = fopen(ruta, "wb");
   fwrite(sdp, 1, (size_t)n, f);
   fclose(f);
   char final[512];
   snprintf(final, sizeof(final), "%s/oferta.sdp", dir);
   remove(final);
   rename(ruta, final);
   char cands[4][160];
   int nc = pc_candidatos(sPc, cands, 4);
   for (int i = 0; i < nc; i++) {
      plat_log("candidato local: %s", cands[i]);
   }
   plat_log("oferta escrita (%d bytes); esperando la respuesta", n);

   snprintf(ruta, sizeof(ruta), "%s/respuesta.sdp", dir);
   char *resp = NULL;
   for (int i = 0; i < 600 && !resp; i++) {
      resp = leer_archivo(ruta);
      if (!resp) {
         plat_udp_esperar(pc_socket(sPc), 100);
      }
   }
   if (!resp) {
      plat_log("no llego la respuesta");
      return 1;
   }
   if (pc_respuesta(sPc, resp) < 0) {
      return 1;
   }
   free(resp);
   snprintf(ruta, sizeof(ruta), "%s/salida.h264", dir);
   sVideo = fopen(ruta, "wb");
   pc_arrancar(sPc);

   uint64_t inicio = plat_ms(), ultimoMando = 0, ultimoInforme = inicio;
   uint64_t bytesAntes = 0;
   while (plat_ms() - inicio < (uint64_t)segundos * 1000) {
      int e = pc_paso(sPc, 5);
      if (e == PC_FALLO || e == PC_CERRADA) {
         break;
      }
      uint64_t ahora = plat_ms();
      if (sAck && ahora - ultimoMando >= 100) {
         ultimoMando = ahora;
         XpMando m = {0};
         if ((ahora / 1000) % 2) {
            m.botones = XP_A;
         }
         uint8_t b[40];
         int nb = xp_mando(&sEntrada, &m, (double)(ahora - inicio), b);
         pc_enviar(sPc, "input", 0, b, nb);
      }
      if (ahora - ultimoInforme >= 2000) {
         PcEstad s;
         pc_estad(sPc, &s);
         plat_log("estado %s: video %u paq, %.0f kbps, %u cuadros (%u IDR), tirados %u, NACK %u (reintentos %u, "
                  "recuperados %u, ida y vuelta %u ms), PLI %u, SR %u, SRTP malos %u",
                  pc_estado_texto(pc_estado(sPc)), (unsigned)s.paqVideo,
                  (s.bytesVideo - bytesAntes) * 8.0 / (double)(ahora - ultimoInforme), (unsigned)sCuadros,
                  (unsigned)sClaves, (unsigned)s.tirados, (unsigned)s.nacks, (unsigned)s.reintentos,
                  (unsigned)s.recuperados, (unsigned)s.rttMs, (unsigned)s.plis, (unsigned)s.sr,
                  (unsigned)s.srtpMalos);
         bytesAntes = s.bytesVideo;
         ultimoInforme = ahora;
      }
   }
   PcEstad s;
   pc_estad(sPc, &s);
   int ok = sCanales && sAck && sCuadros > 0;
   plat_log("RESULTADO: %s. canales %s, HandshakeAck %s, %u mensajes, %u cuadros (%u IDR, %llu bytes), "
            "primer cuadro a los %.1f s, tirados %u, resincronias %u, NACK %u (reintentos %u, recuperados %u), PLI %u "
            "(%u con pedido por el control)",
            ok ? "BIEN" : "MAL", sCanales ? "si" : "no", sAck ? "si" : "no", (unsigned)sMensajes,
            (unsigned)sCuadros, (unsigned)sClaves, (unsigned long long)sBytesAu,
            sPrimerCuadro ? (sPrimerCuadro - sT0) / 1000.0 : 0.0, (unsigned)s.tirados, (unsigned)s.resincronias,
            (unsigned)s.nacks, (unsigned)s.reintentos, (unsigned)s.recuperados, (unsigned)s.plis,
            (unsigned)sPedidasClave);
   if (sVideo) {
      fclose(sVideo);
   }
   pc_destruir(sPc);
   return ok ? 0 : 2;
}
