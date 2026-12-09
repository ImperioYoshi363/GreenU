// GreenU: Xbox Cloud Gaming en la Wii U.
// Inicio de sesion con codigo (microsoft.com/link), lista de juegos de la cuenta con sus caratulas (caratulas.c),
// buscador con teclado en pantalla, opciones (idioma) y la partida: video por WebRTC propio (rtc/, stream.c),
// decodificador H.264 de la consola y GX2, sonido (audio.c) y el GamePad y los controles Pro como mando de Xbox,
// con vibracion.
//
// Pantallas en TV y GamePad; el registro va por UDP (tools/udp_log.py en la PC). En SD:/wiiu/greenu/ se guardan la
// sesion (cuenta.json), los ajustes (ajustes.txt), las caratulas (caratulas/) y los pasos del ultimo cierre de la
// app (salida.txt).
#include "ajustes.h"
#include "caratulas.h"
#include "decodificador.h"
#include "gpu.h"
#include "idioma.h"
#include "plat_wiiu.h"
#include "red.h"
#include "stream.h"
#include "texto.h"
#include "xcloud.h"

#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <coreinit/userconfig.h>
#include <padscore/kpad.h>
#include <padscore/wpad.h>
#include <proc_ui/procui.h>
#include <sndcore2/core.h>
#include <vpad/input.h>
#include <whb/log.h>
#include <whb/log_udp.h>
#include <whb/proc.h>

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define VERSION "1.1"
#define ARCHIVO_SALIDA "fs:/vol/external01/wiiu/greenu/salida.txt"

#define FONDO    0x0F1417
#define PANEL    0x1A2227
#define PANEL2   0x26333B
#define VERDE    0x52B043
#define BLANCO   0xF2F5F7
#define CLARO    0xC8D0D4
#define GRIS     0x95A3AB
#define ROJO     0xFF7A70
#define AMARILLO 0xFFD166

// Cuadricula de caratulas: 7 x 2 de 140x210 (como la caja de un juego), con el nombre abajo.
#define COLUMNAS  7
#define FILAS     2
#define CAR_W     140.0f
#define CAR_H     210.0f
#define PASO_X    164.0f
#define PASO_Y    250.0f
#define REJILLA_X 78.0f // (1280 - (7 x 140 + 6 x 24)) / 2
#define REJILLA_Y 150.0f

// Teclado en pantalla: 10 columnas de teclas de 76x50.
#define TECLA_W   76.0f
#define TECLA_H   50.0f
#define TECLA_AIRE 8.0f
#define TECLADO_X 224.0f // (1280 - (10 x 76 + 9 x 8)) / 2
#define TECLADO_Y 372.0f

#define SALIR_MS 1500 // mantener - y + para dejar de jugar

// Tarjetas de las consolas (hasta XC_MAX_CONSOLAS en una fila, centradas).
#define CON_W     260.0f
#define CON_H     300.0f
#define CON_AIRE  24.0f
#define CON_Y     170.0f

enum
{
   VISTA_JUEGOS,
   VISTA_CONSOLAS
};

enum
{
   OPC_IDIOMA,
   OPC_REGION,
   OPC_ACTUALIZAR,
   OPC_CERRAR,
   NUM_OPCIONES
};
#define OPC_Y    236.0f // primera fila del panel de opciones
#define OPC_PASO 64.0f
#define OPC_ALTO 56.0f

typedef struct
{
   // lista
   int sel;                         // posicion en vis[] (lo que se ve con la busqueda)
   int fila;                        // primera fila visible de la cuadricula
   int vis[XC_MAX_JUEGOS];          // indices de sInfo.juegos que coinciden con la busqueda
   int numVis;
   char busqueda[48];               // lo escrito (UTF-8)
   char normas[XC_MAX_JUEGOS][96];  // nombres para buscar (minusculas, sin acentos ni signos)
   char cortos[XC_MAX_JUEGOS][64];  // nombres recortados al ancho de la caratula ("" = falta calcular)
   // consolas (juego a distancia): L / R cambia entre los juegos en la nube y las Xbox de la cuenta
   int vista;                       // VISTA_JUEGOS o VISTA_CONSOLAS
   int consola;                     // la elegida en sInfo.consolas
   // teclado
   int teclado;
   int tcol, tfila;
   // opciones
   int opciones;
   int opcion;
   int idiomaCambio;
   int regionCambio;
   uint64_t cerrarHasta; // dos veces para cerrar sesion
   // general
   char aviso[160];
   uint64_t avisoHasta;
   uint32_t cuadro;
   int tocando;
   // partida
   uint64_t jugandoDesde;
   uint64_t salirDesde; // desde cuando se mantienen - y + (0 = no)
   int verEstad;        // tocar la pantalla del GamePad: numeros de la conexion encima del video
} Ui;

typedef struct
{
   int ok;              // el decodificador abrio en la prueba al empezar la app
   int reiniciar;       // empezo una partida: abrir el decodificador en cuanto la app este al frente
   const FrameNV12 *cuadro; // ultimo cuadro decodificado (NULL = todavia ninguno)
   double ts;
   uint32_t decodificados, errores;
   int32_t ultimoError;
   uint64_t ticks, ticksMax; // tiempo de decodificacion en la ventana de 1 s
   uint32_t ventanaCuadros;
   uint64_t ventanaDesde;
   float fps, msDecodificar, msMax;
} Video;

static XcInfo sInfo;
static Ui sUi;
static Video sVideo;

// ---------------------------------------------------------------- video

// Decodifica lo que haya llegado y se muestra el ultimo. Normalmente es un cuadro por vuelta (8.3 ms de los 16.7
// del vsync). Si el Wi-Fi se atoro y luego llego todo de golpe, se decodifican seguidos sin mostrarlos, hasta
// DECODIFICAR_MAX_MS por vuelta, para alcanzar al presente (stream.c guarda hasta 400 ms de cuadros).
#define DECODIFICAR_MAX_MS 100

static void decodificar(void)
{
   if (!dec_abierto()) {
      StCuadro c;
      while (stream_tomar_cuadro(&c)) {
         stream_soltar_cuadro();
      }
      return;
   }
   StCuadro c;
   OSTime desde = OSGetTime();
   while (OSGetTime() - desde < (OSTime)OSMillisecondsToTicks(DECODIFICAR_MAX_MS) && stream_tomar_cuadro(&c)) {
      uint64_t t = 0;
      int32_t r = dec_decode(c.datos, (uint32_t)c.largo, sVideo.ts, &t);
      stream_soltar_cuadro();
      sVideo.ts += 1.0 / 60.0;
      sVideo.decodificados++;
      sVideo.ventanaCuadros++;
      sVideo.ticks += t;
      if (t > sVideo.ticksMax) {
         sVideo.ticksMax = t;
      }
      if ((r & ~0xFF) != 0) {
         sVideo.errores++;
         if (sVideo.errores <= 10 || r != sVideo.ultimoError) {
            WHBLogPrintf("video: el decodificador fallo con 0x%X (%u bytes, %s)", (unsigned)r, (unsigned)c.largo,
                         c.clave ? "IDR" : "no IDR");
         }
         sVideo.ultimoError = r;
         stream_pedir_clave();
         break;
      }
   }
   const FrameNV12 *f = dec_frame();
   if (f) {
      if (!sVideo.cuadro) {
         WHBLogPrintf("video: primer cuadro decodificado: %dx%d (pitch %d)", (int)f->width, (int)f->height,
                      (int)f->pitch);
      }
      sVideo.cuadro = f;
   }
   uint64_t ahora = xc_ahora_ms();
   if (ahora - sVideo.ventanaDesde >= 1000) {
      float seg = (float)(ahora - sVideo.ventanaDesde) / 1000.0f;
      sVideo.fps = (float)sVideo.ventanaCuadros / seg;
      sVideo.msDecodificar =
         sVideo.ventanaCuadros ? (float)OSTicksToMicroseconds(sVideo.ticks) / 1000.0f / (float)sVideo.ventanaCuadros
                               : 0.0f;
      sVideo.msMax = (float)OSTicksToMicroseconds(sVideo.ticksMax) / 1000.0f;
      sVideo.ventanaCuadros = 0;
      sVideo.ticks = sVideo.ticksMax = 0;
      sVideo.ventanaDesde = ahora;
   }
}

// El decodificador solo esta abierto durante la partida: se abre al empezar cada una (nada de la anterior) y se
// cierra al terminar. Las dos cosas solo con la app al frente (ver dec_close).
static void avisar(const char *msg, uint32_t ms);

static void video_cerrar(void)
{
   if (dec_abierto()) {
      dec_close();
      WHBLogPrint("video: decodificador cerrado");
   }
   sVideo.cuadro = NULL;
}

static void video_reiniciar(void)
{
   video_cerrar();
   if (sVideo.ok) {
      char info[160];
      if (dec_open(info, sizeof(info)) != 0) {
         WHBLogPrintf("video: %s", info);
         avisar(T("El decodificador de video de la consola no abrió (ver el registro)"), 4000);
      }
   }
   sVideo.cuadro = NULL;
   sVideo.ts = 0.0;
   sVideo.decodificados = sVideo.errores = 0;
   sVideo.ventanaCuadros = 0;
   sVideo.ventanaDesde = xc_ahora_ms();
   sVideo.fps = sVideo.msDecodificar = sVideo.msMax = 0.0f;
}

static void avisar(const char *msg, uint32_t ms)
{
   snprintf(sUi.aviso, sizeof(sUi.aviso), "%s", msg);
   sUi.avisoHasta = xc_ahora_ms() + ms;
}

// ---------------------------------------------------------------- lista y busqueda

// Para buscar: minusculas, sin acentos y sin espacios ni signos ("Spider-Man: Miles" -> "spidermanmiles").
static void normalizar(const char *s, char *o, size_t n)
{
   // U+00C0..U+00FF (lo que en UTF-8 empieza con C3) a la letra sin acento; '*' = no es letra
   static const char LATIN1[] = "aaaaaaaceeeeiiiidnooooo*ouuuuyts"
                                "aaaaaaaceeeeiiiidnooooo*ouuuuyty";
   const unsigned char *p = (const unsigned char *)s;
   size_t k = 0;
   while (*p && k + 1 < n) {
      unsigned c = *p++;
      if (c < 0x80) {
         c = (c >= 'A' && c <= 'Z') ? c + 32 : c;
         if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            o[k++] = (char)c;
         }
      } else if (c == 0xC3 && (*p & 0xC0) == 0x80) {
         char b = LATIN1[(*p++ & 0x3F) - 0x00];
         if (b != '*') {
            o[k++] = b;
         }
      } else if (c == 0xC2 || c == 0xE2) {
         // signos (U+0080..U+00BF) y puntuacion / simbolos como ™ o el guion largo: se saltan
         while ((*p & 0xC0) == 0x80) {
            p++;
         }
      } else {
         // otros alfabetos: tal cual
         o[k++] = (char)c;
         while ((*p & 0xC0) == 0x80 && k + 1 < n) {
            o[k++] = (char)*p++;
         }
      }
   }
   o[k] = 0;
}

static void ajustar_fila(void)
{
   int f = sUi.sel / COLUMNAS;
   if (f < sUi.fila) {
      sUi.fila = f;
   }
   if (f >= sUi.fila + FILAS) {
      sUi.fila = f - FILAS + 1;
   }
   if (sUi.fila < 0) {
      sUi.fila = 0;
   }
}

// Rehace vis[] con la busqueda; el juego que estaba elegido sigue elegido si todavia aparece.
static void filtrar(void)
{
   char antes[48] = "";
   if (sUi.sel >= 0 && sUi.sel < sUi.numVis && sUi.vis[sUi.sel] < sInfo.numJuegos) {
      snprintf(antes, sizeof(antes), "%s", sInfo.juegos[sUi.vis[sUi.sel]].titleId);
   }
   char q[96];
   normalizar(sUi.busqueda, q, sizeof(q));
   sUi.numVis = 0;
   sUi.sel = 0;
   for (int i = 0; i < sInfo.numJuegos; i++) {
      if (!q[0] || strstr(sUi.normas[i], q)) {
         if (antes[0] && strcmp(sInfo.juegos[i].titleId, antes) == 0) {
            sUi.sel = sUi.numVis;
         }
         sUi.vis[sUi.numVis++] = i;
      }
   }
   sUi.fila = 0;
   ajustar_fila();
}

// La lista de juegos cambio (se cargo o se volvio a ella).
static void lista_nueva(void)
{
   for (int i = 0; i < sInfo.numJuegos; i++) {
      normalizar(sInfo.juegos[i].nombre, sUi.normas[i], sizeof(sUi.normas[i]));
      sUi.cortos[i][0] = 0;
   }
   filtrar();
   if (sInfo.numConsolas == 0) {
      sUi.vista = VISTA_JUEGOS;
   } else if (sInfo.numJuegos == 0) {
      sUi.vista = VISTA_CONSOLAS; // sin juegos en la nube: lo unico que se puede jugar son las consolas
   }
   if (sUi.consola >= sInfo.numConsolas) {
      sUi.consola = 0;
   }
}

static void mover(int d)
{
   if (sUi.numVis <= 0) {
      return;
   }
   int n = sUi.sel + d;
   if (d == 1 || d == -1) {
      n = (n + sUi.numVis) % sUi.numVis; // a los lados da la vuelta
   } else if (n < 0) {
      n = sUi.sel; // arriba en la primera fila: se queda
   } else if (n >= sUi.numVis) {
      // abajo en la ultima fila incompleta: al ultimo juego
      n = (sUi.sel / COLUMNAS == (sUi.numVis - 1) / COLUMNAS) ? sUi.sel : sUi.numVis - 1;
   }
   sUi.sel = n;
   ajustar_fila();
}

// Corta s para que quepa en 'ancho' (con "..." al final).
static void recortar(char *o, size_t n, const char *s, float tam, float ancho)
{
   snprintf(o, n, "%s", s);
   if (texto_ancho(tam, o) <= ancho) {
      return;
   }
   size_t l = strlen(o);
   while (l > 0) {
      do {
         l--;
      } while (l > 0 && ((unsigned char)o[l] & 0xC0) == 0x80); // un caracter UTF-8 entero
      if (l + 4 > n) {
         continue;
      }
      while (l > 0 && o[l - 1] == ' ') {
         l--;
      }
      memcpy(o + l, "...", 4);
      if (texto_ancho(tam, o) <= ancho) {
         return;
      }
   }
}

// ---- teclado

enum
{
   TK_LETRA,
   TK_ESPACIO,
   TK_BORRAR,
   TK_LISTO
};

typedef struct
{
   const char *letra; // lo que escribe (TK_LETRA)
   int accion;
   int col, ancho;    // en columnas de tecla
} Tecla;

static const Tecla TECLAS0[] = {{"1", 0, 0, 1}, {"2", 0, 1, 1}, {"3", 0, 2, 1}, {"4", 0, 3, 1}, {"5", 0, 4, 1},
                                {"6", 0, 5, 1}, {"7", 0, 6, 1}, {"8", 0, 7, 1}, {"9", 0, 8, 1}, {"0", 0, 9, 1}};
static const Tecla TECLAS1[] = {{"Q", 0, 0, 1}, {"W", 0, 1, 1}, {"E", 0, 2, 1}, {"R", 0, 3, 1}, {"T", 0, 4, 1},
                                {"Y", 0, 5, 1}, {"U", 0, 6, 1}, {"I", 0, 7, 1}, {"O", 0, 8, 1}, {"P", 0, 9, 1}};
static const Tecla TECLAS2[] = {{"A", 0, 0, 1}, {"S", 0, 1, 1}, {"D", 0, 2, 1}, {"F", 0, 3, 1}, {"G", 0, 4, 1},
                                {"H", 0, 5, 1}, {"J", 0, 6, 1}, {"K", 0, 7, 1}, {"L", 0, 8, 1}, {"Ñ", 0, 9, 1}};
static const Tecla TECLAS3[] = {{"Z", 0, 0, 1}, {"X", 0, 1, 1}, {"C", 0, 2, 1}, {"V", 0, 3, 1},
                                {"B", 0, 4, 1}, {"N", 0, 5, 1}, {"M", 0, 6, 1}, {NULL, TK_BORRAR, 7, 3}};
static const Tecla TECLAS4[] = {{NULL, TK_ESPACIO, 0, 6}, {NULL, TK_LISTO, 6, 4}};
static const struct
{
   const Tecla *t;
   int n;
} FILAS_TECLADO[] = {{TECLAS0, 10}, {TECLAS1, 10}, {TECLAS2, 10}, {TECLAS3, 8}, {TECLAS4, 2}};
#define NUM_FILAS_TECLADO 5

static const Tecla *tecla_en(int fila, int col)
{
   for (int i = 0; i < FILAS_TECLADO[fila].n; i++) {
      const Tecla *t = &FILAS_TECLADO[fila].t[i];
      if (col >= t->col && col < t->col + t->ancho) {
         return t;
      }
   }
   return &FILAS_TECLADO[fila].t[0];
}

static void tecla_rect(int fila, const Tecla *t, float *x, float *y, float *w, float *h)
{
   *x = TECLADO_X + (float)t->col * (TECLA_W + TECLA_AIRE);
   *y = TECLADO_Y + (float)fila * (TECLA_H + TECLA_AIRE);
   *w = (float)t->ancho * TECLA_W + (float)(t->ancho - 1) * TECLA_AIRE;
   *h = TECLA_H;
}

static const char *tecla_texto(const Tecla *t)
{
   switch (t->accion) {
   case TK_ESPACIO:
      return T("Espacio");
   case TK_BORRAR:
      return T("Borrar");
   case TK_LISTO:
      return T("Listo");
   default:
      return t->letra;
   }
}

static void borrar_letra(void)
{
   size_t l = strlen(sUi.busqueda);
   if (!l) {
      return;
   }
   do {
      l--;
   } while (l > 0 && ((unsigned char)sUi.busqueda[l] & 0xC0) == 0x80);
   sUi.busqueda[l] = 0;
   filtrar();
}

static void pulsar_tecla(const Tecla *t)
{
   size_t l = strlen(sUi.busqueda);
   switch (t->accion) {
   case TK_LETRA:
      if (l + strlen(t->letra) < sizeof(sUi.busqueda)) {
         strcat(sUi.busqueda, t->letra);
         filtrar();
      }
      break;
   case TK_ESPACIO:
      if (l && sUi.busqueda[l - 1] != ' ' && l + 1 < sizeof(sUi.busqueda)) {
         strcat(sUi.busqueda, " ");
      }
      break;
   case TK_BORRAR:
      borrar_letra();
      break;
   case TK_LISTO:
      sUi.teclado = 0;
      break;
   }
}

// ---------------------------------------------------------------- dibujo

static void puntos(float cx, float y)
{
   int activo = (int)(sUi.cuadro / 15) % 3;
   for (int i = 0; i < 3; i++) {
      gpu_rect(cx - 40.0f + (float)i * 32.0f, y, 16.0f, 16.0f, VERDE, i == activo ? 1.0f : 0.25f);
   }
}

static void encabezado(void)
{
   gpu_rect(0, 0, GPU_ANCHO, 88, PANEL, 1.0f);
   gpu_rect(0, 88, GPU_ANCHO, 3, VERDE, 1.0f);
   float w = texto(48, 16, 46, VERDE, "GreenU");
   texto(48 + w + 18, 32, 24, GRIS, T("Xbox Cloud Gaming en tu Wii U"));
   if (sInfo.gamertag[0]) {
      texto_derecha(1232, 16, 26, BLANCO, sInfo.gamertag);
   }
   if (sInfo.region[0]) {
      char r[128];
      if (red_region() != RED_REGION_AUTOMATICA) {
         snprintf(r, sizeof(r), T("Región: %s (vía %s)"), sInfo.region, T(red_region_nombre(red_region())));
      } else {
         snprintf(r, sizeof(r), T("Región: %s"), sInfo.region);
      }
      texto_derecha(1232, 52, 18, GRIS, r);
   }
}

static void pie(const char *ayuda)
{
   gpu_rect(0, 664, GPU_ANCHO, 56, PANEL, 1.0f);
   if (ayuda) {
      texto(48, 676, 24, GRIS, ayuda);
   }
   texto_derecha(1232, 676, 24, GRIS, T("HOME: salir"));
}

static void pantalla_trabajando(void)
{
   texto_centrado(640, 290, 34, BLANCO, sInfo.paso);
   puntos(640, 370);
}

static void pantalla_codigo(void)
{
   texto_centrado(640, 120, 36, BLANCO, T("Inicia sesión con tu cuenta de Microsoft"));
   texto_centrado(640, 196, 26, GRIS, T("1. En tu celular o computadora abre esta página:"));
   texto_centrado(640, 236, 52, VERDE, sInfo.pagina);
   texto_centrado(640, 330, 26, GRIS, T("2. Escribe este código:"));

   // el codigo, letra por letra con aire entre ellas
   const float tam = 92.0f, aire = 22.0f;
   float total = 0.0f;
   int n = (int)strlen(sInfo.codigo);
   char letra[2] = {0, 0};
   for (int i = 0; i < n; i++) {
      letra[0] = sInfo.codigo[i];
      total += texto_ancho(tam, letra) + (i ? aire : 0.0f);
   }
   gpu_rect(640 - total * 0.5f - 44, 372, total + 88, 132, PANEL2, 1.0f);
   gpu_rect(640 - total * 0.5f - 44, 500, total + 88, 4, VERDE, 1.0f);
   float x = 640 - total * 0.5f;
   for (int i = 0; i < n; i++) {
      letra[0] = sInfo.codigo[i];
      x += texto(x, 384, tam, BLANCO, letra) + aire;
   }

   char linea[160];
   uint64_t ahora = xc_ahora_ms();
   uint32_t quedan = sInfo.venceMs > ahora ? (uint32_t)((sInfo.venceMs - ahora) / 1000) : 0;
   snprintf(linea, sizeof(linea), T("Esperando a que inicies sesión. El código vence en %u:%02u."), quedan / 60,
            quedan % 60);
   texto_centrado(640, 540, 24, GRIS, linea);
   puntos(640, 598);
}

// Una caratula (o, mientras llega, un cuadro con el nombre).
static void caratula_en(int juego, float x, float y, float w, float h, int elegida, int nombreDentro)
{
   const XcJuego *j = &sInfo.juegos[juego];
   if (elegida) {
      gpu_rect(x - 5, y - 5, w + 10, h + 10, VERDE, 1.0f);
   }
   GpuImagen *im = caratula(j->productId, j->imagen);
   if (im) {
      gpu_imagen_dibujar(im, x, y, w, h);
      if (!elegida) {
         gpu_rect(x, y, w, h, 0x000000, 0.25f); // las demas un poco mas oscuras
      }
   } else {
      gpu_rect(x, y, w, h, PANEL2, 1.0f);
      if (nombreDentro) {
         texto_parrafo(x + 10, y + 12, w - 20, 18, elegida ? BLANCO : CLARO, j->nombre);
      }
   }
}

static void pantalla_catalogo(void)
{
   char t[160];
   if (sInfo.numJuegos == 0) {
      snprintf(t, sizeof(t), T("Tus juegos en la nube (%d)"), 0);
      texto(48, 110, 32, BLANCO, t);
      if (sInfo.nube[0]) {
         // el portal de la nube no dejo entrar, pero la cuenta tiene una Xbox para jugar a distancia
         float alto = texto_parrafo(48, 180, 1184, 28, CLARO,
                                    T("Xbox Cloud Gaming no dejó entrar a esta cuenta, pero puedes jugar a distancia "
                                      "con tu Xbox: presiona L o R."));
         texto_parrafo(48, 180 + alto + 24, 1184, 22, GRIS, sInfo.nube);
         return;
      }
      texto_parrafo(48, 180, 1184, 28, GRIS,
                    T("Esta cuenta no tiene juegos para jugar en la nube. Los gratuitos (como Fortnite) y los de "
                      "Xbox Game Pass Ultimate aparecen aquí."));
      return;
   }
   // arriba: el juego elegido y donde va (o lo que se busco)
   if (sUi.busqueda[0]) {
      snprintf(t, sizeof(t), T("Resultados para «%s» (%d)"), sUi.busqueda, sUi.numVis);
   } else {
      snprintf(t, sizeof(t), T("%d de %d"), sUi.sel + 1, sUi.numVis);
   }
   float wDer = texto_derecha(1232, 108, 22, GRIS, t);
   if (sUi.numVis == 0) {
      snprintf(t, sizeof(t), T("Ningún juego coincide con «%s»"), sUi.busqueda);
      texto_centrado(640, 300, 28, GRIS, t);
      return;
   }
   char nombre[128];
   recortar(nombre, sizeof(nombre), sInfo.juegos[sUi.vis[sUi.sel]].nombre, 30, 1184 - wDer - 32);
   texto(48, 100, 30, BLANCO, nombre);

   for (int f = 0; f < FILAS; f++) {
      for (int c = 0; c < COLUMNAS; c++) {
         int pos = (sUi.fila + f) * COLUMNAS + c;
         if (pos >= sUi.numVis) {
            break;
         }
         int i = sUi.vis[pos];
         float x = REJILLA_X + (float)c * PASO_X, y = REJILLA_Y + (float)f * PASO_Y;
         int elegida = pos == sUi.sel;
         caratula_en(i, x, y, CAR_W, CAR_H, elegida, 1);
         if (!sUi.cortos[i][0]) {
            recortar(sUi.cortos[i], sizeof(sUi.cortos[i]), sInfo.juegos[i].nombre, 17, CAR_W);
         }
         texto(x, y + CAR_H + 7, 17, elegida ? BLANCO : GRIS, sUi.cortos[i]);
      }
   }
   // hay mas arriba / abajo
   int filasTotal = (sUi.numVis + COLUMNAS - 1) / COLUMNAS;
   if (sUi.fila > 0) {
      gpu_rect(620, REJILLA_Y - 12, 40, 4, GRIS, 0.8f);
   }
   if (sUi.fila + FILAS < filasTotal) {
      gpu_rect(620, 650, 40, 4, GRIS, 0.8f);
   }
}

// ---- consolas (juego a distancia)

static float consola_x(int i)
{
   float total = (float)sInfo.numConsolas * CON_W + (float)(sInfo.numConsolas - 1) * CON_AIRE;
   return 640.0f - total * 0.5f + (float)i * (CON_W + CON_AIRE);
}

static const char *consola_nombre(const XcConsola *c)
{
   return c->nombre[0] ? c->nombre : T("Tu Xbox");
}

// "XboxSeriesX" -> "Xbox Series X"
static void consola_tipo(char *o, size_t n, const char *tipo)
{
   static const struct
   {
      const char *clave, *nombre;
   } TIPOS[] = {{"XboxSeriesX", "Xbox Series X"}, {"XboxSeriesS", "Xbox Series S"}, {"XboxOneX", "Xbox One X"},
                {"XboxOneS", "Xbox One S"},       {"XboxOne", "Xbox One"}};
   for (unsigned i = 0; i < sizeof(TIPOS) / sizeof(TIPOS[0]); i++) {
      if (strcmp(tipo, TIPOS[i].clave) == 0) {
         snprintf(o, n, "%s", TIPOS[i].nombre);
         return;
      }
   }
   snprintf(o, n, "%s", tipo[0] ? tipo : "Xbox");
}

static const char *consola_estado(const XcConsola *c, uint32_t *color)
{
   if (strcmp(c->estado, "On") == 0) {
      *color = VERDE;
      return T("Encendida");
   }
   if (strcmp(c->estado, "ConnectedStandby") == 0) {
      *color = AMARILLO;
      return T("En reposo (se enciende sola)");
   }
   *color = ROJO;
   if (strcmp(c->estado, "Off") == 0) {
      return T("Apagada");
   }
   return c->estado[0] ? c->estado : T("Sin estado");
}

static void pantalla_consolas(void)
{
   char t[160];
   snprintf(t, sizeof(t), T("Tus consolas (%d)"), sInfo.numConsolas);
   texto(48, 100, 30, BLANCO, t);
   texto_derecha(1232, 108, 22, GRIS, T("L / R: juegos en la nube"));
   for (int i = 0; i < sInfo.numConsolas; i++) {
      const XcConsola *c = &sInfo.consolas[i];
      float x = consola_x(i), y = CON_Y;
      int elegida = i == sUi.consola;
      if (elegida) {
         gpu_rect(x - 5, y - 5, CON_W + 10, CON_H + 10, VERDE, 1.0f);
      }
      gpu_rect(x, y, CON_W, CON_H, elegida ? PANEL2 : PANEL, 1.0f);
      uint32_t colorEstado;
      const char *estado = consola_estado(c, &colorEstado);
      // el icono: un cuadro con la X, verde si la consola esta encendida
      gpu_rect(x + 24, y + 28, 72, 72, colorEstado == VERDE ? VERDE : PANEL2, 1.0f);
      if (colorEstado != VERDE) {
         gpu_rect(x + 24, y + 28, 72, 72, GRIS, 0.35f);
      }
      texto_centrado(x + 60, y + 38, 44, colorEstado == VERDE ? FONDO : BLANCO, "X");
      char l[96];
      recortar(l, sizeof(l), consola_nombre(c), 28, CON_W - 48);
      texto(x + 24, y + 124, 28, elegida ? BLANCO : CLARO, l);
      char tipo[48];
      consola_tipo(tipo, sizeof(tipo), c->tipo);
      texto(x + 24, y + 166, 20, GRIS, tipo);
      gpu_rect(x + 24, y + 222, 14, 14, colorEstado, 1.0f);
      recortar(l, sizeof(l), estado, 20, CON_W - 72);
      texto(x + 48, y + 214, 20, CLARO, l);
      if (elegida) {
         texto(x + 24, y + 256, 20, VERDE, T("A: jugar a distancia"));
      }
   }
   texto_parrafo(48, CON_Y + CON_H + 40, 1184, 22, GRIS,
                 T("Juega en la Wii U a lo que tengas abierto en tu Xbox. La Xbox tiene que estar encendida o en "
                   "reposo, con las funciones remotas activadas (Configuración > Dispositivos y conexiones > "
                   "Funciones remotas)."));
}

static void pantalla_teclado(void)
{
   // la caja de la busqueda
   gpu_rect(TECLADO_X, 100, 832, 54, PANEL2, 1.0f);
   gpu_rect(TECLADO_X, 150, 832, 4, VERDE, 1.0f);
   char t[96];
   if (sUi.numVis == 1) {
      snprintf(t, sizeof(t), "%s", T("1 juego"));
   } else {
      snprintf(t, sizeof(t), T("%d juegos"), sUi.numVis);
   }
   texto_derecha(TECLADO_X + 816, 114, 22, GRIS, t);
   if (sUi.busqueda[0]) {
      float w = texto(TECLADO_X + 16, 108, 30, BLANCO, sUi.busqueda);
      if ((sUi.cuadro / 30) % 2 == 0) {
         gpu_rect(TECLADO_X + 20 + w, 110, 3, 34, VERDE, 1.0f); // cursor
      }
   } else {
      texto(TECLADO_X + 16, 110, 26, GRIS, T("Escribe parte del nombre"));
   }

   // los primeros que coinciden
   if (sUi.numVis == 0) {
      snprintf(t, sizeof(t), T("Ningún juego coincide con «%s»"), sUi.busqueda);
      texto_centrado(640, 236, 26, GRIS, t);
   } else {
      for (int k = 0; k < 8 && k < sUi.numVis; k++) {
         caratula_en(sUi.vis[k], 214.0f + (float)k * 108.0f, 174, 96, 144, 0, 0);
      }
   }

   // el teclado
   gpu_rect(0, 360, GPU_ANCHO, 304, PANEL, 1.0f);
   for (int f = 0; f < NUM_FILAS_TECLADO; f++) {
      for (int i = 0; i < FILAS_TECLADO[f].n; i++) {
         const Tecla *k = &FILAS_TECLADO[f].t[i];
         float x, y, w, h;
         tecla_rect(f, k, &x, &y, &w, &h);
         int elegida = f == sUi.tfila && k == tecla_en(sUi.tfila, sUi.tcol);
         gpu_rect(x, y, w, h, elegida ? VERDE : PANEL2, 1.0f);
         float tam = k->accion == TK_LETRA ? 28.0f : 22.0f;
         texto_centrado(x + w * 0.5f, y + (h - texto_alto_linea(tam)) * 0.5f, tam, BLANCO, tecla_texto(k));
      }
   }
}

static void pantalla_opciones(void)
{
   gpu_rect(0, 91, GPU_ANCHO, 573, 0x000000, 0.6f);
   gpu_rect(290, 150, 700, 430, PANEL, 1.0f);
   gpu_rect(290, 150, 700, 4, VERDE, 1.0f);
   texto(320, 172, 34, BLANCO, T("Opciones"));
   texto_derecha(966, 184, 22, GRIS, "GreenU " VERSION);
   for (int i = 0; i < NUM_OPCIONES; i++) {
      float y = OPC_Y + (float)i * OPC_PASO;
      int elegida = i == sUi.opcion;
      if (elegida) {
         gpu_rect(310, y, 660, OPC_ALTO, PANEL2, 1.0f);
         gpu_rect(310, y, 6, OPC_ALTO, VERDE, 1.0f);
      }
      uint32_t color = elegida ? BLANCO : CLARO;
      switch (i) {
      case OPC_IDIOMA: {
         texto(336, y + 12, 26, color, T("Idioma"));
         char l[64];
         snprintf(l, sizeof(l), "<   %s   >", idioma_nombre(idioma_actual()));
         texto_derecha(950, y + 12, 26, elegida ? VERDE : GRIS, l);
         break;
      }
      case OPC_REGION: {
         texto(336, y + 12, 26, color, T("Región"));
         char l[80];
         snprintf(l, sizeof(l), "<   %s   >", T(red_region_nombre(red_region())));
         int otra = red_region() != RED_REGION_AUTOMATICA;
         texto_derecha(950, y + 12, 26, otra ? AMARILLO : elegida ? VERDE : GRIS, l);
         break;
      }
      case OPC_ACTUALIZAR:
         texto(336, y + 12, 26, color, T("Actualizar la lista de juegos"));
         break;
      case OPC_CERRAR:
         texto(336, y + 12, 26, xc_ahora_ms() < sUi.cerrarHasta ? ROJO : color, T("Cerrar sesión"));
         break;
      }
   }
   if (sUi.opcion == OPC_REGION) {
      texto_parrafo(316, OPC_Y + NUM_OPCIONES * OPC_PASO + 6, 648, 20, GRIS,
                    T("Para jugar desde un país donde Xbox Cloud Gaming no está disponible: Xbox verá tu conexión "
                      "como si fuera de ese país. Úsala bajo tu propio riesgo."));
   }
}

static void pantalla_error(void)
{
   texto_centrado(640, 160, 38, ROJO, sInfo.error);
   texto_parrafo(140, 240, 1000, 26, GRIS, sInfo.detalle);
   texto_centrado(640, 560, 28, BLANCO, T("Presiona A para intentar de nuevo"));
}

static void pantalla_preparando(void)
{
   texto_centrado(640, 190, 40, BLANCO, sInfo.juego);
   texto_centrado(640, 300, 30, CLARO, sInfo.paso);
   puntos(640, 380);
   texto_centrado(640, 470, 22, GRIS,
                  sInfo.casa ? T("Si tu Xbox estaba en reposo, puede tardar un minuto en despertar.")
                             : T("La primera vez puede tardar uno o dos minutos."));
}

static void pantalla_fin(void)
{
   texto_centrado(640, 130, 30, GRIS, sInfo.juego);
   texto_centrado(640, 190, 38, ROJO, sInfo.error);
   texto_parrafo(140, 270, 1000, 26, GRIS, sInfo.detalle);
   texto_centrado(640, 560, 28, BLANCO, T("Presiona A para volver a la lista"));
}

// Lo que va encima del video: avisos al empezar, la barra de "saliendo" y los numeros (si se piden).
static void encima_del_video(void)
{
   uint64_t ahora = xc_ahora_ms();
   if (!sVideo.cuadro) {
      texto_centrado(640, 330, 30, CLARO, T("Conectando el video..."));
      puntos(640, 390);
   }
   if (sUi.salirDesde) {
      float p = (float)(ahora - sUi.salirDesde) / (float)SALIR_MS;
      gpu_rect(340, 300, 600, 120, 0x000000, 0.8f);
      texto_centrado(640, 318, 28, BLANCO, T("Saliendo del juego..."));
      gpu_rect(380, 376, 520, 14, PANEL2, 1.0f);
      gpu_rect(380, 376, 520 * (p > 1.0f ? 1.0f : p), 14, VERDE, 1.0f);
   } else if (ahora - sUi.jugandoDesde < 6000) {
      gpu_rect(300, 640, 680, 52, 0x000000, 0.7f);
      texto_centrado(640, 651, 24, CLARO, T("Mantén - y + para salir del juego"));
   }
   if (sUi.verEstad) {
      PcEstad s;
      uint32_t cola, desbordes;
      stream_estad(&s, &cola, &desbordes);
      char l[160];
      gpu_rect(16, 16, 560, 120, 0x000000, 0.65f);
      snprintf(l, sizeof(l), "%.0f fps   decodificar %.1f ms (máx %.1f)   errores %u", sVideo.fps,
               sVideo.msDecodificar, sVideo.msMax, (unsigned)sVideo.errores);
      texto(28, 24, 20, BLANCO, l);
      snprintf(l, sizeof(l), "paquetes %u   tirados %u   NACK %u (recuperados %u)", (unsigned)s.paqVideo,
               (unsigned)s.tirados, (unsigned)s.nacks, (unsigned)s.recuperados);
      texto(28, 54, 20, BLANCO, l);
      snprintf(l, sizeof(l), "ida y vuelta %u ms   PLI %u   cola %u   desbordes %u", (unsigned)s.rttMs,
               (unsigned)s.plis, (unsigned)cola, (unsigned)desbordes);
      texto(28, 84, 20, BLANCO, l);
   }
}

static void dibujar(void)
{
   // el video se ve en cuanto llega (el hilo de red pasa a XC_JUGANDO un momento despues)
   int conVideo = sVideo.cuadro && stream_estado(NULL, 0) == ST_JUGANDO;
   if (sInfo.estado == XC_JUGANDO || (sInfo.estado == XC_PREPARANDO && conVideo)) {
      if (sVideo.cuadro) {
         gpu_video(sVideo.cuadro, 0, 0, GPU_ANCHO, GPU_ALTO);
      }
      encima_del_video();
      return;
   }
   encabezado();
   switch (sInfo.estado) {
   case XC_TRABAJANDO:
      pantalla_trabajando();
      pie(NULL);
      break;
   case XC_CODIGO:
      pantalla_codigo();
      pie(NULL);
      break;
   case XC_LISTO:
      if (sUi.teclado) {
         pantalla_teclado();
         pie(T("A: escribir     B: borrar     +: listo"));
      } else {
         int consolas = sUi.vista == VISTA_CONSOLAS && sInfo.numConsolas > 0;
         if (consolas) {
            pantalla_consolas();
         } else {
            pantalla_catalogo();
         }
         if (sUi.opciones) {
            pantalla_opciones();
            pie(T("A: elegir     B: volver"));
         } else if (consolas) {
            pie(T("A: jugar     +: opciones"));
         } else if (sUi.busqueda[0]) {
            pie(T("A: jugar     Y: buscar     B: quitar la búsqueda     +: opciones"));
         } else {
            pie(sInfo.numConsolas > 0 ? T("A: jugar     Y: buscar     L / R: tus consolas     +: opciones")
                                      : T("A: jugar     Y: buscar     +: opciones"));
         }
      }
      break;
   case XC_ERROR:
      pantalla_error();
      if (sUi.opciones) {
         pantalla_opciones();
         pie(T("A: elegir     B: volver"));
      } else {
         pie(T("A: reintentar     X: cerrar sesión     +: opciones"));
      }
      break;
   case XC_PREPARANDO:
      pantalla_preparando();
      pie(T("B: cancelar"));
      break;
   case XC_JUGANDO: // (arriba)
      break;
   case XC_FIN_JUEGO:
      pantalla_fin();
      pie(T("A: volver"));
      break;
   }
   if (xc_ahora_ms() < sUi.avisoHasta) {
      gpu_rect(140, 594, 1000, 54, 0x000000, 0.85f);
      texto_centrado(640, 605, 26, AMARILLO, sUi.aviso);
   }
}

// ---------------------------------------------------------------- botones

static int16_t eje(float v)
{
   if (v > 1.0f) {
      v = 1.0f;
   } else if (v < -1.0f) {
      v = -1.0f;
   }
   return (int16_t)(v * 32767.0f);
}

// El GamePad como mando de Xbox, por posicion: el boton de abajo (B en la Wii U) es la A de Xbox, el de la
// derecha (A) es la B, el de la izquierda (Y) es la X y el de arriba (X) es la Y. ZL/ZR son los gatillos.
static void mando_xbox(const VPADStatus *st, XpMando *m)
{
   static const struct
   {
      uint32_t wiiu;
      uint16_t xbox;
   } tabla[] = {
      {VPAD_BUTTON_B, XP_A},         {VPAD_BUTTON_A, XP_B},          {VPAD_BUTTON_Y, XP_X},
      {VPAD_BUTTON_X, XP_Y},         {VPAD_BUTTON_L, XP_LB},         {VPAD_BUTTON_R, XP_RB},
      {VPAD_BUTTON_UP, XP_ARRIBA},   {VPAD_BUTTON_DOWN, XP_ABAJO},   {VPAD_BUTTON_LEFT, XP_IZQUIERDA},
      {VPAD_BUTTON_RIGHT, XP_DERECHA}, {VPAD_BUTTON_PLUS, XP_MENU}, {VPAD_BUTTON_MINUS, XP_VISTA},
      {VPAD_BUTTON_STICK_L, XP_LS},  {VPAD_BUTTON_STICK_R, XP_RS},
   };
   memset(m, 0, sizeof(*m));
   for (unsigned i = 0; i < sizeof(tabla) / sizeof(tabla[0]); i++) {
      if (st->hold & tabla[i].wiiu) {
         m->botones |= tabla[i].xbox;
      }
   }
   m->lt = (st->hold & VPAD_BUTTON_ZL) ? 65535 : 0;
   m->rt = (st->hold & VPAD_BUTTON_ZR) ? 65535 : 0;
   m->lx = eje(st->leftStick.x);
   m->ly = eje(st->leftStick.y);
   m->rx = eje(st->rightStick.x);
   m->ry = eje(st->rightStick.y);
}

// ---------------------------------------------------------------- controles Pro

// Los controles Pro de Wii U (hasta 4) hacen lo mismo que el GamePad: sus botones se juntan con los del GamePad
// (tienen los mismos nombres y lugares) y cuenta la palanca que mas se mueva. La pantalla tactil es solo del GamePad.
#define MANDOS_PRO 4

static struct
{
   int conectado;
   uint32_t hold;      // botones (WPAD_PRO_*)
   KPADVec2D izq, der; // palancas, de -1 a 1
   int motor;          // el motor esta prendido
} sPro[MANDOS_PRO];

static const struct
{
   uint32_t pro, vpad;
} PRO_A_VPAD[] = {
   {WPAD_PRO_BUTTON_A, VPAD_BUTTON_A},         {WPAD_PRO_BUTTON_B, VPAD_BUTTON_B},
   {WPAD_PRO_BUTTON_X, VPAD_BUTTON_X},         {WPAD_PRO_BUTTON_Y, VPAD_BUTTON_Y},
   {WPAD_PRO_BUTTON_UP, VPAD_BUTTON_UP},       {WPAD_PRO_BUTTON_DOWN, VPAD_BUTTON_DOWN},
   {WPAD_PRO_BUTTON_LEFT, VPAD_BUTTON_LEFT},   {WPAD_PRO_BUTTON_RIGHT, VPAD_BUTTON_RIGHT},
   {WPAD_PRO_TRIGGER_L, VPAD_BUTTON_L},        {WPAD_PRO_TRIGGER_R, VPAD_BUTTON_R},
   {WPAD_PRO_TRIGGER_ZL, VPAD_BUTTON_ZL},      {WPAD_PRO_TRIGGER_ZR, VPAD_BUTTON_ZR},
   {WPAD_PRO_BUTTON_PLUS, VPAD_BUTTON_PLUS},   {WPAD_PRO_BUTTON_MINUS, VPAD_BUTTON_MINUS},
   {WPAD_PRO_BUTTON_STICK_L, VPAD_BUTTON_STICK_L}, {WPAD_PRO_BUTTON_STICK_R, VPAD_BUTTON_STICK_R},
};

static void mandos_pro_leer(void)
{
   for (int c = 0; c < MANDOS_PRO; c++) {
      WPADExtensionType tipo = 0;
      WPADError e = WPADProbe((WPADChan)c, &tipo);
      if (e == WPAD_ERROR_NOT_READY) {
         continue; // ocupado: se queda lo de antes
      }
      if (e != WPAD_ERROR_NONE || tipo != WPAD_EXT_PRO_CONTROLLER) {
         if (sPro[c].conectado) {
            WHBLogPrintf("control Pro %d desconectado", c + 1);
         }
         memset(&sPro[c], 0, sizeof(sPro[c]));
         continue;
      }
      if (!sPro[c].conectado) {
         WHBLogPrintf("control Pro %d conectado", c + 1);
         sPro[c].conectado = 1;
      }
      KPADStatus k;
      KPADError err = KPAD_ERROR_OK;
      if (KPADReadEx((KPADChan)c, &k, 1, &err) > 0 && err == KPAD_ERROR_OK
          && k.extensionType == WPAD_EXT_PRO_CONTROLLER) {
         sPro[c].hold = k.pro.hold;
         sPro[c].izq = k.pro.leftStick;
         sPro[c].der = k.pro.rightStick;
      } // sin muestra nueva: se queda lo de antes
   }
}

static float magnitud(float x, float y)
{
   return x * x + y * y;
}

// Junta los controles Pro con lo que se leyo del GamePad, como si fueran un solo control.
static void juntar_pro(VPADStatus *st)
{
   static uint32_t antes; // botones de los controles Pro en el cuadro anterior (con los nombres del GamePad)
   uint32_t hold = 0;
   for (int c = 0; c < MANDOS_PRO; c++) {
      if (!sPro[c].conectado) {
         continue;
      }
      for (unsigned i = 0; i < sizeof(PRO_A_VPAD) / sizeof(PRO_A_VPAD[0]); i++) {
         if (sPro[c].hold & PRO_A_VPAD[i].pro) {
            hold |= PRO_A_VPAD[i].vpad;
         }
      }
      const KPADVec2D *iz = &sPro[c].izq, *de = &sPro[c].der;
      // la palanca izquierda tambien mueve por los menus, como la del GamePad
      if (iz->y > 0.5f) {
         hold |= VPAD_STICK_L_EMULATION_UP;
      } else if (iz->y < -0.5f) {
         hold |= VPAD_STICK_L_EMULATION_DOWN;
      }
      if (iz->x < -0.5f) {
         hold |= VPAD_STICK_L_EMULATION_LEFT;
      } else if (iz->x > 0.5f) {
         hold |= VPAD_STICK_L_EMULATION_RIGHT;
      }
      if (magnitud(iz->x, iz->y) > magnitud(st->leftStick.x, st->leftStick.y)) {
         st->leftStick.x = iz->x;
         st->leftStick.y = iz->y;
      }
      if (magnitud(de->x, de->y) > magnitud(st->rightStick.x, st->rightStick.y)) {
         st->rightStick.x = de->x;
         st->rightStick.y = de->y;
      }
   }
   st->hold |= hold;
   st->trigger |= hold & ~antes;
   st->release |= antes & ~hold;
   antes = hold;
}

// El motor del control Pro solo prende o apaga: la fuerza se imita prendiendolo de 1 a 4 de cada 4 cuadros.
static void vibrar_pro(int activo, float fuerza)
{
   static uint32_t cuadro;
   cuadro++;
   int encendidos = 1 + (int)(fuerza * 3.0f + 0.5f);
   int prendido = activo && (int)(cuadro % 4) < encendidos;
   for (int c = 0; c < MANDOS_PRO; c++) {
      if (sPro[c].conectado && sPro[c].motor != prendido) {
         WPADControlMotor((WPADChan)c, prendido);
         sPro[c].motor = prendido;
      }
   }
}

static void mandos_pro_parar(void)
{
   for (int c = 0; c < MANDOS_PRO; c++) {
      if (sPro[c].motor) {
         WPADControlMotor((WPADChan)c, FALSE);
         sPro[c].motor = 0;
      }
   }
}

// ---------------------------------------------------------------- botones

static void botones_juego(const VPADStatus *st, uint64_t ahora)
{
   const uint32_t SALIR = VPAD_BUTTON_MINUS | VPAD_BUTTON_PLUS;
   XpMando m;
   mando_xbox(st, &m);
   if ((st->hold & SALIR) == SALIR) {
      m.botones &= (uint16_t)~(XP_MENU | XP_VISTA); // la combinacion para salir no le llega al juego
      if (!sUi.salirDesde) {
         sUi.salirDesde = ahora;
      } else if (ahora - sUi.salirDesde >= SALIR_MS) {
         sUi.salirDesde = 0;
         WHBLogPrint("saliendo del juego (- y +)");
         xc_dejar();
      }
   } else {
      sUi.salirDesde = 0;
   }
   stream_mando(&m);
   // tocar la pantalla del GamePad muestra u oculta los numeros de la conexion
   int toca = st->tpNormal.touched != 0;
   if (toca && !sUi.tocando) {
      sUi.verEstad = !sUi.verEstad;
   }
   sUi.tocando = toca;
}

enum
{
   DIR_ARRIBA = 1,
   DIR_ABAJO = 2,
   DIR_IZQ = 4,
   DIR_DER = 8
};

// Cruz o palanca izquierda, con repeticion si se mantiene (400 ms y luego cada 90 ms).
static int direcciones(const VPADStatus *st, uint64_t ahora)
{
   static const uint32_t MASCARAS[4] = {
      VPAD_BUTTON_UP | VPAD_STICK_L_EMULATION_UP, VPAD_BUTTON_DOWN | VPAD_STICK_L_EMULATION_DOWN,
      VPAD_BUTTON_LEFT | VPAD_STICK_L_EMULATION_LEFT, VPAD_BUTTON_RIGHT | VPAD_STICK_L_EMULATION_RIGHT};
   static uint64_t desde, ultima;
   int d = 0, sostenida = 0;
   for (int i = 0; i < 4; i++) {
      if (st->trigger & MASCARAS[i]) {
         d |= 1 << i;
      }
      if (st->hold & MASCARAS[i]) {
         sostenida |= 1 << i;
      }
   }
   if (d) {
      desde = ultima = ahora;
   } else if (sostenida && ahora - desde > 400 && ahora - ultima > 90) {
      ultima = ahora;
      d = sostenida;
   }
   return d;
}

// Donde se toco la pantalla del GamePad (en coordenadas de 1280x720), solo al empezar a tocar. 1 si se toco.
static int toque(const VPADStatus *st, float *x, float *y)
{
   int toca = st->tpNormal.touched != 0;
   int nuevo = toca && !sUi.tocando;
   sUi.tocando = toca;
   if (!nuevo) {
      return 0;
   }
   VPADTouchData p;
   VPADGetTPCalibratedPointEx(VPAD_CHAN_0, VPAD_TP_1280X720, &p, &st->tpNormal);
   if (p.validity != VPAD_VALID) {
      return 0;
   }
   *x = (float)p.x;
   *y = (float)p.y;
   return 1;
}

static void jugar(int pos)
{
   if (pos < 0 || pos >= sUi.numVis) {
      return;
   }
   if (!sVideo.ok) {
      avisar(T("El decodificador de video de la consola no abrió (ver el registro)"), 4000);
      return;
   }
   int i = sUi.vis[pos];
   WHBLogPrintf("A en %s (titleId %s)", sInfo.juegos[i].nombre, sInfo.juegos[i].titleId);
   xc_jugar(i);
}

static void jugar_consola(int i)
{
   if (i < 0 || i >= sInfo.numConsolas) {
      return;
   }
   if (!sVideo.ok) {
      avisar(T("El decodificador de video de la consola no abrió (ver el registro)"), 4000);
      return;
   }
   WHBLogPrintf("A en la consola %s (%s, %s)", consola_nombre(&sInfo.consolas[i]), sInfo.consolas[i].tipo,
                sInfo.consolas[i].estado);
   xc_jugar_consola(i);
}

static void cambiar_idioma(int d)
{
   int i = (idioma_actual() + d + NUM_IDIOMAS) % NUM_IDIOMAS;
   idioma_poner(i);
   ajustes_poner_idioma(i);
   sUi.idiomaCambio = 1;
   WHBLogPrintf("idioma: %s", idioma_clave(i));
}

static void abrir_opciones(int opcion)
{
   sUi.opciones = 1;
   sUi.opcion = opcion;
   sUi.cerrarHasta = 0;
}

static void cambiar_region(int d)
{
   int r = (red_region() + d + RED_REGIONES) % RED_REGIONES;
   red_poner_region(r);
   ajustes_poner_region(r);
   sUi.regionCambio = 1;
   WHBLogPrintf("region: %s", red_region_clave(r));
}

static void cerrar_opciones(void)
{
   sUi.opciones = 0;
   sUi.cerrarHasta = 0;
   if (sUi.regionCambio) {
      // otra region: hay que volver a entrar al portal (da otra region y otra lista)
      sUi.regionCambio = sUi.idiomaCambio = 0;
      avisar(T("Conectando con la región elegida..."), 4000);
      xc_conectar();
   } else if (sUi.idiomaCambio) {
      sUi.idiomaCambio = 0;
      avisar(T("Los nombres de los juegos se cargan otra vez en el nuevo idioma."), 4000);
      xc_conectar(); // vuelve a leer la lista con los nombres en el idioma nuevo
   }
}

static void elegir_opcion(uint64_t ahora)
{
   switch (sUi.opcion) {
   case OPC_IDIOMA:
      cambiar_idioma(1);
      break;
   case OPC_REGION:
      cambiar_region(1);
      break;
   case OPC_ACTUALIZAR:
      sUi.idiomaCambio = sUi.regionCambio = 0; // ya se va a leer la lista
      cerrar_opciones();
      xc_conectar();
      break;
   case OPC_CERRAR:
      if (ahora < sUi.cerrarHasta) {
         sUi.idiomaCambio = sUi.regionCambio = 0;
         cerrar_opciones();
         sUi.avisoHasta = 0;
         sUi.sel = sUi.fila = 0;
         sUi.busqueda[0] = 0;
         xc_cerrar_sesion();
      } else {
         sUi.cerrarHasta = ahora + 3000;
         avisar(T("Presiona A otra vez para cerrar la sesión"), 3000);
      }
      break;
   }
}

static void botones_opciones(const VPADStatus *st, int d, uint64_t ahora, int tocado, float tx, float ty)
{
   if (d & DIR_ARRIBA) {
      sUi.opcion = (sUi.opcion + NUM_OPCIONES - 1) % NUM_OPCIONES;
   }
   if (d & DIR_ABAJO) {
      sUi.opcion = (sUi.opcion + 1) % NUM_OPCIONES;
   }
   if (sUi.opcion == OPC_IDIOMA && (d & (DIR_IZQ | DIR_DER))) {
      cambiar_idioma((d & DIR_IZQ) ? -1 : 1);
   }
   if (sUi.opcion == OPC_REGION && (d & (DIR_IZQ | DIR_DER))) {
      cambiar_region((d & DIR_IZQ) ? -1 : 1);
   }
   if (tocado) {
      for (int i = 0; i < NUM_OPCIONES; i++) {
         float y = OPC_Y + (float)i * OPC_PASO;
         if (tx >= 310 && tx < 970 && ty >= y && ty < y + OPC_ALTO) {
            sUi.opcion = i;
            elegir_opcion(ahora);
            return;
         }
      }
   }
   if (st->trigger & VPAD_BUTTON_A) {
      elegir_opcion(ahora);
   } else if (st->trigger & (VPAD_BUTTON_B | VPAD_BUTTON_PLUS)) {
      cerrar_opciones();
   }
}

static void botones_teclado(const VPADStatus *st, int d, int tocado, float tx, float ty)
{
   if (d & (DIR_ARRIBA | DIR_ABAJO)) {
      sUi.tfila = (sUi.tfila + ((d & DIR_ARRIBA) ? NUM_FILAS_TECLADO - 1 : 1)) % NUM_FILAS_TECLADO;
   }
   if (d & (DIR_IZQ | DIR_DER)) {
      // de tecla en tecla (las anchas ocupan varias columnas), dando la vuelta
      const Tecla *t = tecla_en(sUi.tfila, sUi.tcol);
      sUi.tcol = (d & DIR_DER) ? t->col + t->ancho : t->col - 1;
      sUi.tcol = (sUi.tcol + 10) % 10;
      sUi.tcol = tecla_en(sUi.tfila, sUi.tcol)->col;
   }
   if (tocado) {
      for (int f = 0; f < NUM_FILAS_TECLADO; f++) {
         for (int i = 0; i < FILAS_TECLADO[f].n; i++) {
            const Tecla *k = &FILAS_TECLADO[f].t[i];
            float x, y, w, h;
            tecla_rect(f, k, &x, &y, &w, &h);
            if (tx >= x && tx < x + w && ty >= y && ty < y + h) {
               sUi.tfila = f;
               sUi.tcol = k->col;
               pulsar_tecla(k);
               return;
            }
         }
      }
   }
   if (st->trigger & VPAD_BUTTON_A) {
      pulsar_tecla(tecla_en(sUi.tfila, sUi.tcol));
   } else if (st->trigger & VPAD_BUTTON_B) {
      if (sUi.busqueda[0]) {
         borrar_letra();
      } else {
         sUi.teclado = 0;
      }
   } else if (st->trigger & VPAD_BUTTON_PLUS) {
      sUi.teclado = 0;
   }
   if (!sUi.teclado) {
      // al cerrar: sin espacio al final y la lista desde el principio de los resultados
      size_t l = strlen(sUi.busqueda);
      while (l && sUi.busqueda[l - 1] == ' ') {
         sUi.busqueda[--l] = 0;
      }
      filtrar();
   }
}

static void botones_consolas(const VPADStatus *st, int d, int tocado, float tx, float ty)
{
   if (st->trigger & (VPAD_BUTTON_L | VPAD_BUTTON_R)) {
      sUi.vista = VISTA_JUEGOS;
      return;
   }
   int n = sInfo.numConsolas;
   if (d & DIR_IZQ) {
      sUi.consola = (sUi.consola + n - 1) % n;
   } else if (d & DIR_DER) {
      sUi.consola = (sUi.consola + 1) % n;
   }
   if (tocado) {
      for (int i = 0; i < n; i++) {
         float x = consola_x(i);
         if (tx >= x && tx < x + CON_W && ty >= CON_Y && ty < CON_Y + CON_H) {
            if (i == sUi.consola) {
               jugar_consola(i); // tocar la que ya estaba elegida la conecta
            } else {
               sUi.consola = i;
            }
            return;
         }
      }
   }
   if (st->trigger & VPAD_BUTTON_A) {
      jugar_consola(sUi.consola);
   } else if (st->trigger & VPAD_BUTTON_PLUS) {
      abrir_opciones(OPC_IDIOMA);
   }
}

static void botones_lista(const VPADStatus *st, int d, uint64_t ahora, int tocado, float tx, float ty)
{
   (void)ahora;
   if ((st->trigger & (VPAD_BUTTON_L | VPAD_BUTTON_R)) && sInfo.numConsolas > 0) {
      sUi.vista = VISTA_CONSOLAS;
      return;
   }
   if (d & DIR_IZQ) {
      mover(-1);
   } else if (d & DIR_DER) {
      mover(1);
   } else if (d & DIR_ARRIBA) {
      mover(-COLUMNAS);
   } else if (d & DIR_ABAJO) {
      mover(COLUMNAS);
   }
   if (tocado) {
      for (int f = 0; f < FILAS; f++) {
         for (int c = 0; c < COLUMNAS; c++) {
            int pos = (sUi.fila + f) * COLUMNAS + c;
            float x = REJILLA_X + (float)c * PASO_X, y = REJILLA_Y + (float)f * PASO_Y;
            if (pos < sUi.numVis && tx >= x && tx < x + CAR_W && ty >= y && ty < y + CAR_H + 30) {
               if (pos == sUi.sel) {
                  jugar(pos); // tocar la que ya estaba elegida la juega
               } else {
                  sUi.sel = pos;
               }
               return;
            }
         }
      }
   }
   if (st->trigger & VPAD_BUTTON_A) {
      jugar(sUi.sel);
   } else if (st->trigger & VPAD_BUTTON_Y) {
      sUi.teclado = 1;
      sUi.tfila = 1;
      sUi.tcol = 0;
   } else if ((st->trigger & VPAD_BUTTON_B) && sUi.busqueda[0]) {
      sUi.busqueda[0] = 0;
      filtrar();
   } else if (st->trigger & VPAD_BUTTON_PLUS) {
      abrir_opciones(OPC_IDIOMA);
   }
}

static void botones(void)
{
   // Lo ultimo que llego del GamePad: si en este cuadro no hay muestra nueva se repite (sin pulsaciones nuevas), y
   // si el GamePad no esta (apagado o lejos) queda en cero y se sigue con los controles Pro.
   static VPADStatus gamepad;
   VPADStatus st;
   VPADReadError err = VPAD_READ_SUCCESS;
   if (VPADRead(VPAD_CHAN_0, &st, 1, &err) > 0 && err == VPAD_READ_SUCCESS) {
      gamepad = st;
   } else {
      if (err != VPAD_READ_NO_SAMPLES) {
         memset(&gamepad, 0, sizeof(gamepad));
      }
      st = gamepad;
      st.trigger = st.release = 0;
   }
   mandos_pro_leer();
   juntar_pro(&st);
   uint64_t ahora = xc_ahora_ms();
   if (sInfo.estado == XC_JUGANDO) {
      botones_juego(&st, ahora);
      return;
   }
   float tx = 0, ty = 0;
   int tocado = toque(&st, &tx, &ty);
   int d = direcciones(&st, ahora);
   switch (sInfo.estado) {
   case XC_PREPARANDO:
      if (st.trigger & VPAD_BUTTON_B) {
         WHBLogPrint("cancelado por el usuario");
         xc_dejar();
      }
      break;
   case XC_FIN_JUEGO:
      if (st.trigger & VPAD_BUTTON_A) {
         xc_volver();
      }
      break;
   case XC_LISTO:
      if (sUi.opciones) {
         botones_opciones(&st, d, ahora, tocado, tx, ty);
      } else if (sUi.teclado) {
         botones_teclado(&st, d, tocado, tx, ty);
      } else if (sUi.vista == VISTA_CONSOLAS && sInfo.numConsolas > 0) {
         botones_consolas(&st, d, tocado, tx, ty);
      } else {
         botones_lista(&st, d, ahora, tocado, tx, ty);
      }
      break;
   case XC_ERROR:
      // + abre las opciones tambien aqui: si Xbox Cloud Gaming no esta en el pais, se llega a la region sin la lista
      if (sUi.opciones) {
         botones_opciones(&st, d, ahora, tocado, tx, ty);
      } else if (st.trigger & VPAD_BUTTON_PLUS) {
         abrir_opciones(OPC_REGION);
      } else if (st.trigger & VPAD_BUTTON_A) {
         xc_conectar();
      } else if (st.trigger & VPAD_BUTTON_X) {
         if (ahora < sUi.cerrarHasta) {
            sUi.cerrarHasta = 0;
            sUi.avisoHasta = 0;
            sUi.sel = sUi.fila = 0;
            xc_cerrar_sesion();
         } else {
            sUi.cerrarHasta = ahora + 3000;
            avisar(T("Presiona X otra vez para cerrar la sesión"), 3000);
         }
      }
      break;
   default:
      break;
   }
}

// ---------------------------------------------------------------- vibracion

// El juego manda ordenes para los cuatro motores del control de Xbox (stream_tomar_vibracion). El GamePad tiene un
// solo motor que solo prende o apaga, con un patron de hasta 120 bits a 120 Hz (VPADControlMotor, 1 s): la fuerza
// se imita con la proporcion de bits prendidos y lo que dura mas de 1 s se vuelve a mandar antes de que se acabe.
static struct
{
   uint64_t hasta, siguiente; // 0 = quieto
   float fuerza;              // 0..1
} sVib;

static void vibracion_parar(void)
{
   if (sVib.hasta) {
      VPADStopMotor(VPAD_CHAN_0);
      sVib.hasta = 0;
   }
}

static void vibrar_gamepad(uint64_t ahora, int jugando)
{
   if (!jugando) {
      vibracion_parar();
      return;
   }
   StVibracion v;
   if (stream_tomar_vibracion(&v)) {
      // los gatillos (que el GamePad no tiene) suman a la mitad, como en green-nx
      float f = (float)(v.izq > v.der ? v.izq : v.der);
      float g = (float)(v.gatilloIzq + v.gatilloDer) * 0.5f;
      f = (f > g ? f : g) / 100.0f;
      if (f > 1.0f) {
         f = 1.0f;
      }
      if (f < 0.02f || v.duracionMs == 0) {
         vibracion_parar();
      } else {
         sVib.fuerza = f;
         sVib.hasta = ahora + v.duracionMs;
         sVib.siguiente = ahora;
      }
   }
   if (!sVib.hasta) {
      return;
   }
   if (ahora >= sVib.hasta) {
      vibracion_parar();
      return;
   }
   if (ahora >= sVib.siguiente) {
      uint64_t resto = sVib.hasta - ahora;
      int bits = (int)(resto * 120 / 1000);
      bits = bits < 1 ? 1 : bits > 120 ? 120 : bits;
      // de 30 % (lo minimo que se siente) a 100 % de bits prendidos, repartidos parejo
      float proporcion = 0.3f + 0.7f * sVib.fuerza, acumulado = 0.0f;
      uint8_t patron[15] = {0};
      for (int i = 0; i < bits; i++) {
         acumulado += proporcion;
         if (acumulado >= 1.0f) {
            acumulado -= 1.0f;
            patron[i / 8] |= (uint8_t)(0x80 >> (i % 8));
         }
      }
      VPADControlMotor(VPAD_CHAN_0, patron, (uint8_t)bits);
      sVib.siguiente = ahora + 500;
   }
}

// Lo que pide el juego vibra en el GamePad y en los controles Pro a la vez.
static void vibrar(uint64_t ahora, int jugando)
{
   vibrar_gamepad(ahora, jugando);
   vibrar_pro(sVib.hasta != 0, sVib.fuerza);
}

// ---------------------------------------------------------------- registro de la salida

// Al abrir la app se escribe la primera linea de SD:/wiiu/greenu/salida.txt y al cerrarla cada paso (al registro
// UDP y a ese archivo, abriendolo y cerrandolo cada vez para que quede escrito aunque la consola se trabe y haya que
// apagarla a la fuerza). Asi se sabe hasta donde llego el ultimo cierre.
static uint64_t sSalidaDesde; // ms en que empezo el cierre (0 = todavia no)

static void __attribute__((format(printf, 1, 2))) salida(const char *fmt, ...)
{
   char linea[200];
   va_list ap;
   va_start(ap, fmt);
   vsnprintf(linea, sizeof(linea), fmt, ap);
   va_end(ap);
   uint64_t ms = OSTicksToMilliseconds(OSGetTime());
   uint64_t desde = sSalidaDesde ? ms - sSalidaDesde : 0;
   WHBLogPrintf("salida (%u ms): %s", (unsigned)desde, linea);
   FILE *f = fopen(ARCHIVO_SALIDA, "a");
   if (f) {
      if (sSalidaDesde) {
         fprintf(f, "%6u ms  %s\n", (unsigned)desde, linea);
      } else {
         fprintf(f, "           %s\n", linea);
      }
      fclose(f);
   }
}

// El menu HOME deja a la app en segundo plano: el ciclo principal se detiene hasta que vuelva (o se cierre), asi
// que aqui se apagan los motores, que si no seguirian vibrando. WHBProcIsRunning todavia deja pasar una vuelta del
// ciclo despues de soltar la pantalla: en esa no se dibuja ni se decodifica (sin la pantalla, esperar a la GPU
// podria no terminar nunca, y la orden de cerrar del menu HOME ya no se atenderia).
static volatile int sFrente = 1;

static uint32_t al_fondo(void *ctx)
{
   (void)ctx;
   sFrente = 0;
   vibracion_parar();
   mandos_pro_parar();
   salida("menu HOME (segundo plano)");
   return 0;
}

static uint32_t al_frente(void *ctx)
{
   (void)ctx;
   sFrente = 1;
   salida("de vuelta del menu HOME");
   return 0;
}

static void salida_abrir(void)
{
   mkdir("fs:/vol/external01/wiiu", 0777);
   mkdir("fs:/vol/external01/wiiu/greenu", 0777);
   FILE *f = fopen(ARCHIVO_SALIDA, "w");
   if (!f) {
      return;
   }
   OSCalendarTime t;
   OSTicksToCalendarTime(OSGetTime(), &t);
   fprintf(f, "GreenU %s abierto el %04d-%02d-%02d a las %02d:%02d:%02d\n", VERSION, (int)t.tm_year,
           (int)t.tm_mon + 1, (int)t.tm_mday, (int)t.tm_hour, (int)t.tm_min, (int)t.tm_sec);
   fclose(f);
}

static void salida_empezar(void)
{
   sSalidaDesde = OSTicksToMilliseconds(OSGetTime());
}

// ---------------------------------------------------------------- inicio

// El idioma de la consola (Configuracion de la consola), para la primera vez que se abre la app.
static int idioma_de_la_consola(void)
{
   int r = IDIOMA_ES;
   UCHandle h = UCOpen();
   if (h < 0) {
      return r;
   }
   uint32_t lengua = 0xFFFFFFFF;
   UCSysConfig c;
   memset(&c, 0, sizeof(c));
   snprintf(c.name, sizeof(c.name), "cafe.language");
   c.dataType = UC_DATATYPE_UNSIGNED_INT;
   c.dataSize = sizeof(lengua);
   c.data = &lengua;
   if (UCReadSysConfig(h, 1, &c) == 0) {
      // 1 ingles, 2 frances, 5 espanol, 9 portugues; los demas (japones, aleman, italiano...) en ingles
      r = lengua == 5 ? IDIOMA_ES : lengua == 2 ? IDIOMA_FR : lengua == 9 ? IDIOMA_PT : IDIOMA_EN;
      WHBLogPrintf("idioma de la consola: %u", (unsigned)lengua);
   }
   UCClose(h);
   return r;
}

int main(int argc, char **argv)
{
   WHBProcInit();
   // Iniciar el sistema de sonido calla el sonido de carga de la Wii U, que si no se repite sin fin (tambien ya
   // dentro del juego). A 48 kHz porque el audio de xCloud (Opus) viene a 48 kHz.
   AXInitParams audio = {.renderer = AX_INIT_RENDERER_48KHZ, .pipeline = AX_INIT_PIPELINE_SINGLE};
   AXInitWithParams(&audio);
   plat_wiiu_memoria_red(); // antes de abrir sockets
   WHBLogUdpInit();
   WHBLogPrint("GreenU " VERSION);
   WHBLogPrint(AXIsInit() ? "audio: AX listo a 48 kHz (sonido de carga callado)" : "audio: AX no se inicio");
   WHBLogPrintf("memoria de la red: %s", plat_wiiu_memoria_red_estado());
   salida_abrir();
   ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, al_fondo, NULL, 100);
   ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, al_frente, NULL, 100);
   // controles Pro (y el resto de los mandos inalambricos, que no se usan)
   KPADInit();
   WPADEnableURCC(TRUE);

   ajustes_cargar();
   red_poner_region(ajustes_region()); // antes de la primera peticion
   idioma_poner(ajustes_idioma() >= 0 ? ajustes_idioma() : idioma_de_la_consola());
   WHBLogPrintf("idioma: %s", idioma_clave(idioma_actual()));

   char info[160];
   int gpuOk = gpu_iniciar(info, sizeof(info)) == 0;
   WHBLogPrint(info);
   if (gpuOk) {
      texto_iniciar(info, sizeof(info)); // si falla, se ve todo menos las letras
      WHBLogPrint(info);
   }
   sVideo.ok = dec_open(info, sizeof(info)) == 0; // prueba: se vuelve a abrir en cada partida
   WHBLogPrint(info);
   if (sVideo.ok) {
      dec_close();
   }
   red_iniciar();
   stream_iniciar();
   if (xc_iniciar() != 0) {
      WHBLogPrint("no se pudo crear el hilo de red");
   }
   if (gpuOk && caratulas_iniciar() != 0) {
      WHBLogPrint("no se pudo crear el hilo de las caratulas");
   }
   xc_conectar();

   int ultimoEstado = -1;
   while (WHBProcIsRunning()) {
      xc_info(&sInfo);
      if ((int)sInfo.estado != ultimoEstado) {
         if (sInfo.estado == XC_PREPARANDO && ultimoEstado != XC_JUGANDO) {
            sVideo.reiniciar = 1; // (abajo, solo con la app al frente)
         }
         if (sInfo.estado == XC_JUGANDO) {
            sUi.jugandoDesde = xc_ahora_ms();
            sUi.salirDesde = 0;
         }
         if (sInfo.estado == XC_LISTO) {
            lista_nueva();
         } else {
            sUi.teclado = sUi.opciones = 0;
         }
         ultimoEstado = (int)sInfo.estado;
      }
      // las caratulas solo se bajan en la lista (durante la partida la conexion es para el video)
      caratulas_pausar(sInfo.estado == XC_PREPARANDO || sInfo.estado == XC_JUGANDO);
      if (!sFrente) {
         OSSleepTicks(OSMillisecondsToTicks(16)); // en el menu HOME: nada de pantalla (ver al_fondo)
         continue;
      }
      if (sVideo.reiniciar) {
         sVideo.reiniciar = 0;
         video_reiniciar();
      } else if (dec_abierto() && sInfo.estado != XC_PREPARANDO && sInfo.estado != XC_JUGANDO) {
         video_cerrar(); // termino la partida
      }
      botones();
      vibrar(xc_ahora_ms(), sInfo.estado == XC_JUGANDO);
      if (sInfo.estado == XC_PREPARANDO || sInfo.estado == XC_JUGANDO) {
         decodificar();
      }

      if (!gpuOk) {
         OSSleepTicks(OSMillisecondsToTicks(16));
         continue;
      }
      gpu_cuadro_empezar();
      texto_cuadro();
      caratulas_cuadro();
      for (int drc = 0; drc < 2; drc++) {
         gpu_pantalla_empezar(drc, FONDO);
         dibujar();
         gpu_pantalla_terminar(drc);
      }
      gpu_cuadro_terminar();
      sUi.cuadro++;
   }

   // Cerrar desde el menu HOME o al apagar: WHBProcIsRunning ya llamo a ProcUIShutdown y la app tiene que terminar
   // sola. Nada aqui puede esperar sin limite (la consola se quedaria en "cargando" para siempre).
   salida_empezar();
   salida("cerrando (estado %d, memoria de la red %s)", (int)sInfo.estado, plat_wiiu_memoria_red_estado());
   vibracion_parar();
   mandos_pro_parar();
   caratulas_avisar_salida(); // que vaya parando mientras se cierra lo de la nube
   int redOk = xc_terminar() == 0;
   salida("%s", redOk ? "hilo de red terminado" : "el hilo de red NO termino");
   int carOk = caratulas_terminar() == 0;
   salida("%s", carOk ? "hilo de caratulas terminado" : "el hilo de caratulas NO termino");
   if (dec_abierto()) {
      if (sFrente) {
         video_cerrar();
         salida("decodificador cerrado");
      } else {
         // se cerro desde el menu HOME en plena partida: en segundo plano el decodificador no responde (asi se
         // trababa la 1.0 al cerrar), asi que no se toca y lo libera el sistema al terminar la app
         salida("decodificador abierto (partida): se deja al sistema");
      }
   } else {
      salida("decodificador ya cerrado");
   }
   if (redOk && carOk) {
      red_terminar(); // con un hilo todavia usandola no se toca
      salida("red cerrada");
   }
   texto_terminar();
   gpu_terminar();
   salida("pantalla cerrada");
   if (redOk) {
      AXQuit(); // el sonido de la partida se cierra en el hilo de red
      salida("sonido cerrado");
   }
   salida("WHBProcShutdown");
   WHBLogUdpDeinit();
   WHBProcShutdown();
   salida("fin de main"); // lo que sigue es de la consola (wut y el sistema)
   return 0;
}
