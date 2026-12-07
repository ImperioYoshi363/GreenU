#include "pantalla.h"

#include <coreinit/cache.h>
#include <coreinit/screen.h>
#include <coreinit/time.h>
#include <proc_ui/procui.h>

#include <malloc.h>
#include <string.h>

typedef struct
{
   OSScreenID id;
   uint8_t *mem;
   uint32_t size;
   uint32_t *buf[2]; // los dos buffers de la pantalla (uno visible, otro de trabajo)
   uint32_t pitch;   // pixeles por renglon en memoria
   uint32_t w, h;
   int work;         // cual de buf[] es el de trabajo
   int direct;       // 1: se encontro buf[] y pitch
   // mapa de escalado (pantalla -> video), se rehace si cambia el tamano del video
   int32_t mapW, mapH, mapSrcW, mapSrcH;
   uint16_t *xmap, *ymap;
} Screen;

static Screen sScr[2];

#define MARCA_A 0x13579BDFu
#define MARCA_B 0x2468ACE1u

// Tablas de YUV -> RGB (enteros, escala 256) y recorte a 0..255.
static int32_t sY[256], sRV[256], sGU[256], sGV[256], sBU[256];
static int32_t sTablaMatriz = -1;
static uint8_t sClampMem[1024];
#define CLAMP(v) sClampMem[(v) + 384]

static void tablas(int32_t matrix)
{
   if (matrix == sTablaMatriz) {
      return;
   }
   sTablaMatriz = matrix;
   // Rango limitado (16..235). BT.601 si el video lo dice, si no BT.709 (video HD).
   int bt601 = (matrix == 5 || matrix == 6);
   int32_t rv = bt601 ? 409 : 459, gu = bt601 ? 100 : 55, gv = bt601 ? 208 : 136, bu = bt601 ? 516 : 541;
   for (int i = 0; i < 256; i++) {
      sY[i] = (i - 16) * 298 + 128;
      sRV[i] = rv * (i - 128);
      sGU[i] = -gu * (i - 128);
      sGV[i] = -gv * (i - 128);
      sBU[i] = bu * (i - 128);
   }
   for (int i = 0; i < 1024; i++) {
      int v = i - 384;
      sClampMem[i] = v < 0 ? 0 : (v > 255 ? 255 : v);
   }
}

static int buscar(Screen *s, uint32_t valor, uint32_t desde, uint32_t hasta)
{
   const uint32_t *p = (const uint32_t *)s->mem;
   for (uint32_t i = desde; i < hasta; i++) {
      if (p[i] == valor) {
         return (int)i;
      }
   }
   return -1;
}

// Averigua donde estan los dos buffers y el pitch, poniendo pixeles marcados con OSScreenPutPixelEx.
static void sondear(Screen *s)
{
   uint32_t total = s->size / 4;
   s->direct = 0;
   int bases[2];
   for (int k = 0; k < 2; k++) {
      OSScreenClearBufferEx(s->id, 0);
      OSScreenPutPixelEx(s->id, 0, 0, MARCA_A);
      bases[k] = buscar(s, MARCA_A, 0, total);
      if (k == 0 && bases[0] >= 0) {
         OSScreenPutPixelEx(s->id, 0, 1, MARCA_B);
         uint32_t hasta = (uint32_t)bases[0] + 4096;
         int b = buscar(s, MARCA_B, bases[0] + 1, hasta < total ? hasta : total);
         if (b < 0) {
            return;
         }
         s->pitch = (uint32_t)(b - bases[0]);
      }
      OSScreenClearBufferEx(s->id, 0);
      DCFlushRange(s->mem, s->size);
      OSScreenFlipBuffersEx(s->id);
   }
   if (bases[0] < 0 || bases[1] < 0 || bases[0] == bases[1] || s->pitch == 0) {
      return;
   }
   s->buf[0] = (uint32_t *)s->mem + bases[0];
   s->buf[1] = (uint32_t *)s->mem + bases[1];
   uint32_t h = (s->size / 2) / (s->pitch * 4);
   s->w = (s->id == SCREEN_DRC) ? 854 : s->pitch;
   s->h = (s->id == SCREEN_DRC) ? 480 : h;
   if (s->w > s->pitch) {
      s->w = s->pitch;
   }
   s->work = 0; // tras dos cambios, el de trabajo vuelve a ser el primero; pantalla_begin lo confirma
   s->direct = 1;
}

static void poner_buffers(void)
{
   for (int i = 0; i < 2; i++) {
      OSScreenSetBufferEx(sScr[i].id, sScr[i].mem);
      OSScreenEnableEx(sScr[i].id, TRUE);
      sondear(&sScr[i]);
   }
}

static uint32_t al_volver(void *context)
{
   (void)context;
   poner_buffers(); // al regresar del menu HOME
   return 0;
}

int pantalla_init(void)
{
   OSScreenInit();
   for (int i = 0; i < 2; i++) {
      Screen *s = &sScr[i];
      memset(s, 0, sizeof(*s));
      s->id = i == 0 ? SCREEN_TV : SCREEN_DRC;
      s->size = OSScreenGetBufferSizeEx(s->id);
      s->mem = memalign(0x100, s->size);
      if (!s->mem) {
         return -1;
      }
      s->w = i == 0 ? 1280 : 854;
      s->h = i == 0 ? 720 : 480;
   }
   poner_buffers();
   ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, al_volver, NULL, 100);
   tablas(1);
   return 0;
}

int pantalla_directa(void)
{
   return sScr[0].direct && sScr[1].direct;
}

void pantalla_shutdown(void)
{
   for (int i = 0; i < 2; i++) {
      OSScreenEnableEx(sScr[i].id, FALSE);
   }
   OSScreenShutdown();
   for (int i = 0; i < 2; i++) {
      free(sScr[i].mem);
      free(sScr[i].xmap);
      free(sScr[i].ymap);
      sScr[i].mem = NULL;
   }
}

void pantalla_begin(void)
{
   for (int i = 0; i < 2; i++) {
      Screen *s = &sScr[i];
      OSScreenClearBufferEx(s->id, 0x000000FF);
      if (s->direct) {
         // Confirma cual buffer es el de trabajo ahora.
         OSScreenPutPixelEx(s->id, 0, 0, MARCA_A);
         if (s->buf[s->work][0] != MARCA_A) {
            s->work ^= 1;
            if (s->buf[s->work][0] != MARCA_A) {
               s->direct = 0; // algo cambio: seguir con PutPixel
            }
         }
         if (s->direct) {
            s->buf[s->work][0] = 0x000000FF;
         }
      }
   }
}

// Escalado sin filtro (vecino mas cercano), conservando la proporcion del video.
static void preparar_mapa(Screen *s, const FrameNV12 *f, int32_t srcW, int32_t srcH, int32_t *dw, int32_t *dh)
{
   int32_t w = s->w, h = (int32_t)((int64_t)s->w * srcH / srcW);
   if (h > (int32_t)s->h) {
      h = s->h;
      w = (int32_t)((int64_t)s->h * srcW / srcH);
   }
   *dw = w;
   *dh = h;
   if (s->xmap && s->mapW == w && s->mapH == h && s->mapSrcW == srcW && s->mapSrcH == srcH) {
      return;
   }
   free(s->xmap);
   free(s->ymap);
   s->xmap = malloc(sizeof(uint16_t) * w);
   s->ymap = malloc(sizeof(uint16_t) * h);
   for (int32_t x = 0; x < w; x++) {
      s->xmap[x] = (uint16_t)(f->cropLeft + (int32_t)((int64_t)x * srcW / w));
   }
   for (int32_t y = 0; y < h; y++) {
      s->ymap[y] = (uint16_t)(f->cropTop + (int32_t)((int64_t)y * srcH / h));
   }
   s->mapW = w;
   s->mapH = h;
   s->mapSrcW = srcW;
   s->mapSrcH = srcH;
}

static void dibujar(Screen *s, const FrameNV12 *f)
{
   int32_t srcW = f->width - f->cropLeft - f->cropRight;
   int32_t srcH = f->height - f->cropTop - f->cropBottom;
   if (srcW <= 0 || srcH <= 0) {
      return;
   }
   int32_t dw, dh;
   preparar_mapa(s, f, srcW, srcH, &dw, &dh);
   if (!s->xmap || !s->ymap) {
      return;
   }
   int32_t ox = ((int32_t)s->w - dw) / 2, oy = ((int32_t)s->h - dh) / 2;

   for (int32_t y = 0; y < dh; y++) {
      uint32_t sy = s->ymap[y];
      const uint8_t *yrow = f->y + sy * (uint32_t)f->pitch;
      const uint8_t *uvrow = f->uv + (sy >> 1) * (uint32_t)f->pitch;
      if (s->direct) {
         uint32_t *dst = s->buf[s->work] + (uint32_t)(oy + y) * s->pitch + ox;
         for (int32_t x = 0; x < dw; x++) {
            uint32_t sx = s->xmap[x];
            uint32_t c = sx & ~1u;
            int32_t yy = sY[yrow[sx]];
            uint8_t u = uvrow[c], v = uvrow[c + 1];
            uint32_t r = CLAMP((yy + sRV[v]) >> 8);
            uint32_t g = CLAMP((yy + sGU[u] + sGV[v]) >> 8);
            uint32_t b = CLAMP((yy + sBU[u]) >> 8);
            dst[x] = (r << 24) | (g << 16) | (b << 8) | 0xFF;
         }
      } else if ((y & 1) == 0) {
         // Sin acceso directo: un pixel de cada 2x2 con PutPixel (lento, solo para ver algo).
         for (int32_t x = 0; x < dw; x += 2) {
            uint32_t sx = s->xmap[x];
            uint32_t c = sx & ~1u;
            int32_t yy = sY[yrow[sx]];
            uint8_t u = uvrow[c], v = uvrow[c + 1];
            uint32_t col = ((uint32_t)CLAMP((yy + sRV[v]) >> 8) << 24)
                           | ((uint32_t)CLAMP((yy + sGU[u] + sGV[v]) >> 8) << 16)
                           | ((uint32_t)CLAMP((yy + sBU[u]) >> 8) << 8) | 0xFF;
            OSScreenPutPixelEx(s->id, ox + x, oy + y, col);
            OSScreenPutPixelEx(s->id, ox + x + 1, oy + y, col);
            OSScreenPutPixelEx(s->id, ox + x, oy + y + 1, col);
            OSScreenPutPixelEx(s->id, ox + x + 1, oy + y + 1, col);
         }
      }
   }
}

uint64_t pantalla_video(const FrameNV12 *f)
{
   OSTime t0 = OSGetTime();
   if (f) {
      tablas(f->matrix);
      dibujar(&sScr[0], f);
      dibujar(&sScr[1], f);
   }
   return (uint64_t)(OSGetTime() - t0);
}

void pantalla_banda(uint32_t alto)
{
   for (int i = 0; i < 2; i++) {
      Screen *sc = &sScr[i];
      if (!sc->direct) {
         continue;
      }
      for (uint32_t y = 0; y < alto && y < sc->h; y++) {
         uint32_t *dst = sc->buf[sc->work] + y * sc->pitch;
         for (uint32_t x = 0; x < sc->w; x++) {
            dst[x] = 0x000000FF;
         }
      }
   }
}

void pantalla_texto(int row, const char *s)
{
   OSScreenPutFontEx(SCREEN_TV, 0, row, s);
   OSScreenPutFontEx(SCREEN_DRC, 0, row, s);
}

void pantalla_end(void)
{
   for (int i = 0; i < 2; i++) {
      Screen *s = &sScr[i];
      if (s->direct) {
         uint32_t resto = (uint32_t)(s->mem + s->size - (uint8_t *)s->buf[s->work]);
         DCFlushRange(s->buf[s->work], resto < s->size / 2 ? resto : s->size / 2);
      } else {
         DCFlushRange(s->mem, s->size);
      }
      OSScreenFlipBuffersEx(s->id);
      s->work ^= 1;
   }
}
