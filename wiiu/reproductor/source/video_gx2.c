#include "video_gx2.h"

#include "shaders/display.h" // display_gsh: shader NV12 -> RGB de moonlight-wiiu (GPL-3.0)

#include <coreinit/time.h>
#include <gx2/draw.h>
#include <gx2/enum.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/sampler.h>
#include <gx2/shaders.h>
#include <gx2/texture.h>
#include <gx2/utils.h>
#include <whb/gfx.h>
#include <whb/log.h>

#include <malloc.h>
#include <stdio.h>
#include <string.h>

// 4 vertices (un rectangulo), cada uno: x, y en pixeles de la pantalla y u, v en la textura.
#define ATTRIB_FLOATS 16
#define ATTRIB_SIZE   (ATTRIB_FLOATS * sizeof(float))
#define ATTRIB_STRIDE (4 * sizeof(float))
#define MAX_TEX       8

typedef struct
{
   const uint8_t *y;
   int32_t w, h, pitch;
   uint32_t bytes; // desde el inicio del plano Y hasta el final del plano UV
   GX2Texture yTex, uvTex;
} Textura;

static Textura sTex[MAX_TEX];
static int sSiguiente;
static WHBGfxShaderGroup sShader;
static GX2Sampler sSampler;
static float *sAttrTV, *sAttrDRC;
static float sSizeTV[2], sSizeDRC[2];
static float sTvW, sTvH, sDrcW, sDrcH;
static float sCoords[4] = {-1.0f, -1.0f, -1.0f, -1.0f};
static int sListo;

static void rectangulo(float *a, float w, float h, float u0, float v0, float u1, float v1)
{
   int i = 0;
   a[i++] = 0.0f; a[i++] = 0.0f; a[i++] = u0; a[i++] = v0;
   a[i++] = w;    a[i++] = 0.0f; a[i++] = u1; a[i++] = v0;
   a[i++] = w;    a[i++] = h;    a[i++] = u1; a[i++] = v1;
   a[i++] = 0.0f; a[i++] = h;    a[i++] = u0; a[i++] = v1;
   GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, a, ATTRIB_SIZE);
}

// Una textura Y (R8) y una UV (R8G8) que apuntan a la memoria donde el decodificador dejo el cuadro.
// Igual que createYUVTextures de moonlight-wiiu, pero sin copiar nada.
static Textura *textura(const FrameNV12 *f)
{
   for (int i = 0; i < MAX_TEX; i++) {
      Textura *t = &sTex[i];
      if (t->y == f->y && t->w == f->width && t->h == f->height && t->pitch == f->pitch) {
         return t;
      }
   }
   Textura *t = &sTex[sSiguiente];
   sSiguiente = (sSiguiente + 1) % MAX_TEX;
   memset(t, 0, sizeof(*t));
   uint32_t h16 = ((uint32_t)f->height + 15) & ~15u;

   GX2Texture *y = &t->yTex;
   y->surface.dim = GX2_SURFACE_DIM_TEXTURE_2D;
   y->surface.use = GX2_SURFACE_USE_TEXTURE;
   y->surface.format = GX2_SURFACE_FORMAT_UNORM_R8;
   y->surface.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
   y->surface.depth = 1;
   y->surface.width = (uint32_t)f->width;
   y->surface.height = h16;
   y->surface.mipLevels = 1;
   y->viewNumSlices = 1;
   y->viewNumMips = 1;
   y->compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_0, GX2_SQ_SEL_0, GX2_SQ_SEL_1);
   GX2CalcSurfaceSizeAndAlignment(&y->surface);
   GX2InitTextureRegs(y);

   GX2Texture *uv = &t->uvTex;
   uv->surface.dim = GX2_SURFACE_DIM_TEXTURE_2D;
   uv->surface.use = GX2_SURFACE_USE_TEXTURE;
   uv->surface.format = GX2_SURFACE_FORMAT_UNORM_R8_G8;
   uv->surface.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
   uv->surface.depth = 1;
   uv->surface.width = (uint32_t)f->width / 2;
   uv->surface.height = h16 / 2;
   uv->surface.mipLevels = 1;
   uv->viewNumSlices = 1;
   uv->viewNumMips = 1;
   uv->compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_0, GX2_SQ_SEL_1);
   GX2CalcSurfaceSizeAndAlignment(&uv->surface);
   GX2InitTextureRegs(uv);

   y->surface.image = (void *)f->y;
   uv->surface.image = (void *)f->uv;
   t->y = f->y;
   t->w = f->width;
   t->h = f->height;
   t->pitch = f->pitch;
   t->bytes = (uint32_t)(f->uv - f->y) + uv->surface.imageSize;

   // Para revisar que GX2 y el decodificador acomodan la memoria igual.
   WHBLogPrintf("textura %dx%d: pitch Y GX2 %u / decodificador %d; UV en +%u (GX2 Y ocupa %u)", (int)f->width,
                (int)f->height, (unsigned)y->surface.pitch, (int)f->pitch, (unsigned)(f->uv - f->y),
                (unsigned)y->surface.imageSize);
   return t;
}

int video_init(char *info, int infoLen)
{
   if (!WHBGfxLoadGFDShaderGroup(&sShader, 0, display_gsh)) {
      snprintf(info, infoLen, "GX2: no se pudo cargar el shader");
      return -1;
   }
   WHBGfxInitShaderAttribute(&sShader, "in_pos", 0, 0, GX2_ATTRIB_FORMAT_FLOAT_32_32);
   WHBGfxInitShaderAttribute(&sShader, "in_texCoord", 0, 8, GX2_ATTRIB_FORMAT_FLOAT_32_32);
   if (!WHBGfxInitFetchShader(&sShader)) {
      snprintf(info, infoLen, "GX2: no se pudo preparar el fetch shader");
      return -1;
   }
   // Filtro lineal: la GPU promedia al reducir 1280x720 a los 854x480 del GamePad.
   GX2InitSampler(&sSampler, GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_XY_FILTER_MODE_LINEAR);

   GX2ColorBuffer *cb = WHBGfxGetTVColourBuffer();
   sTvW = (float)cb->surface.width;
   sTvH = (float)cb->surface.height;
   cb = WHBGfxGetDRCColourBuffer();
   sDrcW = (float)cb->surface.width;
   sDrcH = (float)cb->surface.height;
   sSizeTV[0] = 1.0f / sTvW;
   sSizeTV[1] = 1.0f / sTvH;
   sSizeDRC[0] = 1.0f / sDrcW;
   sSizeDRC[1] = 1.0f / sDrcH;

   sAttrTV = memalign(GX2_VERTEX_BUFFER_ALIGNMENT, ATTRIB_SIZE);
   sAttrDRC = memalign(GX2_VERTEX_BUFFER_ALIGNMENT, ATTRIB_SIZE);
   if (!sAttrTV || !sAttrDRC) {
      snprintf(info, infoLen, "GX2: sin memoria");
      return -1;
   }
   rectangulo(sAttrTV, sTvW, sTvH, 0.0f, 0.0f, 1.0f, 1.0f);
   rectangulo(sAttrDRC, sDrcW, sDrcH, 0.0f, 0.0f, 1.0f, 1.0f);

   // Sin mezcla de transparencias ni prueba de profundidad: solo copiar el video.
   WHBGfxBeginRenderTV();
   GX2SetColorControl(GX2_LOGIC_OP_COPY, 0x00, FALSE, TRUE);
   GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);
   WHBGfxBeginRenderDRC();
   GX2SetColorControl(GX2_LOGIC_OP_COPY, 0x00, FALSE, TRUE);
   GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);

   snprintf(info, infoLen, "GX2 listo: TV %dx%d, GamePad %dx%d", (int)sTvW, (int)sTvH, (int)sDrcW, (int)sDrcH);
   sListo = 1;
   return 0;
}

void video_color(float r, float g, float b)
{
   WHBGfxBeginRender();
   WHBGfxBeginRenderTV();
   WHBGfxClearColor(r, g, b, 1.0f);
   WHBGfxFinishRenderTV();
   WHBGfxBeginRenderDRC();
   WHBGfxClearColor(r, g, b, 1.0f);
   WHBGfxFinishRenderDRC();
   WHBGfxFinishRender();
}

static void dibujar_en(Textura *t, float *attribs, float *size)
{
   WHBGfxClearColor(0.0f, 0.0f, 0.0f, 1.0f);
   GX2SetFetchShader(&sShader.fetchShader);
   GX2SetVertexShader(sShader.vertexShader);
   GX2SetPixelShader(sShader.pixelShader);
   GX2SetPixelTexture(&t->yTex, 0);
   GX2SetPixelTexture(&t->uvTex, 1);
   GX2SetPixelSampler(&sSampler, 0);
   GX2SetPixelSampler(&sSampler, 1);
   GX2SetVertexUniformReg(0, 2, size);
   GX2SetAttribBuffer(0, ATTRIB_SIZE, ATTRIB_STRIDE, attribs);
   GX2DrawEx(GX2_PRIMITIVE_MODE_QUADS, 4, 0, 1);
}

uint64_t video_dibujar(const FrameNV12 *f)
{
   OSTime t0 = OSGetTime();
   if (!sListo || !f || f->width <= 0 || f->height <= 0) {
      return 0;
   }
   Textura *t = textura(f);

   // Recorte que pida el video (por ejemplo 1080p viene como 1088 con 8 renglones de sobra).
   float h16 = (float)(((uint32_t)f->height + 15) & ~15u);
   float u0 = (float)f->cropLeft / (float)f->width;
   float u1 = (float)(f->width - f->cropRight) / (float)f->width;
   float v0 = (float)f->cropTop / h16;
   float v1 = (float)(f->height - f->cropBottom) / h16;
   if (u0 != sCoords[0] || v0 != sCoords[1] || u1 != sCoords[2] || v1 != sCoords[3]) {
      rectangulo(sAttrTV, sTvW, sTvH, u0, v0, u1, v1);
      rectangulo(sAttrDRC, sDrcW, sDrcH, u0, v0, u1, v1);
      sCoords[0] = u0;
      sCoords[1] = v0;
      sCoords[2] = u1;
      sCoords[3] = v1;
   }

   // El decodificador escribio esta memoria: que la GPU no use datos viejos de su cache de texturas.
   GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE, (void *)f->y, t->bytes);

   WHBGfxBeginRender();
   WHBGfxBeginRenderTV();
   dibujar_en(t, sAttrTV, sSizeTV);
   WHBGfxFinishRenderTV();
   WHBGfxBeginRenderDRC();
   dibujar_en(t, sAttrDRC, sSizeDRC);
   WHBGfxFinishRenderDRC();
   WHBGfxFinishRender();
   return (uint64_t)(OSGetTime() - t0);
}

void video_shutdown(void)
{
   if (sListo) {
      WHBGfxFreeShaderGroup(&sShader);
   }
   free(sAttrTV);
   free(sAttrDRC);
   sAttrTV = sAttrDRC = NULL;
   sListo = 0;
}
