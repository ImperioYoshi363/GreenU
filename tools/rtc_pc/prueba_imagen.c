// Prueba de imagen.c en la PC: una imagen (JPEG o PNG) -> caratula NV12 de 200x300 -> otra vez RGB con las mismas
// cuentas que el shader de gpu.c, para verla.
//   prueba_imagen.exe entrada.jpg salida.ppm
#include "imagen.h"

#include <stdio.h>
#include <stdlib.h>

static unsigned char sat(float v)
{
   v = v * 255.0f + 0.5f;
   return (unsigned char)(v < 0.0f ? 0.0f : v > 255.0f ? 255.0f : v);
}

int main(int argc, char **argv)
{
   if (argc < 3) {
      fprintf(stderr, "uso: %s entrada.jpg salida.ppm\n", argv[0]);
      return 2;
   }
   FILE *f = fopen(argv[1], "rb");
   if (!f) {
      perror(argv[1]);
      return 1;
   }
   fseek(f, 0, SEEK_END);
   long n = ftell(f);
   fseek(f, 0, SEEK_SET);
   unsigned char *d = malloc((size_t)n);
   if (!d || fread(d, 1, (size_t)n, f) != (size_t)n) {
      fprintf(stderr, "no se pudo leer %s\n", argv[1]);
      return 1;
   }
   fclose(f);

   ImagenNV12 im;
   char info[160];
   if (imagen_caratula(d, (size_t)n, &im, info, sizeof(info)) != 0) {
      fprintf(stderr, "fallo: %s\n", info);
      return 1;
   }
   printf("%s: %ld bytes, original %s -> %dx%d\n", argv[1], n, info, im.ancho, im.alto);

   FILE *o = fopen(argv[2], "wb");
   if (!o) {
      perror(argv[2]);
      return 1;
   }
   fprintf(o, "P6\n%d %d\n255\n", im.ancho, im.alto);
   for (int y = 0; y < im.alto; y++) {
      for (int x = 0; x < im.ancho; x++) {
         // el shader: R = Y + 1.13983 V', G = Y - 0.39465 U' - 0.58060 V', B = Y + 2.03211 U'
         float Y = im.y[y * im.ancho + x] / 255.0f;
         const unsigned char *uv = im.uv + (y / 2) * im.ancho + (x / 2) * 2;
         float U = uv[0] / 255.0f - 0.5f, V = uv[1] / 255.0f - 0.5f;
         unsigned char p[3] = {sat(Y + 1.13983f * V), sat(Y - 0.39465f * U - 0.58060f * V), sat(Y + 2.03211f * U)};
         fwrite(p, 1, 3, o);
      }
   }
   fclose(o);
   imagen_liberar(&im);
   free(d);
   return 0;
}
