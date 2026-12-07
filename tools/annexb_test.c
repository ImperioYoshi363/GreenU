// Prueba en la PC del separador de cuadros del reproductor Wii U (wiiu/reproductor/source/annexb.c).
// Compilar: gcc -O2 -I../wiiu/reproductor/source annexb_test.c ../wiiu/reproductor/source/annexb.c -o annexb_test
// Uso: annexb_test video.h264 [cuadros_esperados]
#include "annexb.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
   if (argc < 2) {
      fprintf(stderr, "uso: annexb_test video.h264 [cuadros_esperados]\n");
      return 2;
   }
   FILE *f = fopen(argv[1], "rb");
   if (!f) {
      perror(argv[1]);
      return 2;
   }
   fseek(f, 0, SEEK_END);
   long n = ftell(f);
   fseek(f, 0, SEEK_SET);
   uint8_t *d = malloc(n);
   if (fread(d, 1, n, f) != (size_t)n) {
      fprintf(stderr, "no se pudo leer\n");
      return 2;
   }
   fclose(f);

   AccessUnit *au;
   int c = annexb_split(d, (uint32_t)n, &au);
   int idr = 0;
   uint32_t mayor = 0, suma = 0, hueco = 0;
   for (int i = 0; i < c; i++) {
      idr += au[i].idr;
      if (au[i].size > mayor) mayor = au[i].size;
      suma += au[i].size;
      if (i > 0 && au[i].offset != au[i - 1].offset + au[i - 1].size) hueco++;
   }
   printf("%s: %d cuadros, %d clave, mayor %u KB, bytes %u de %ld, huecos %u, primero empieza en %u\n", argv[1], c,
          idr, mayor / 1024, suma, n, hueco, c ? au[0].offset : 0);
   if (argc > 2 && c != atoi(argv[2])) {
      printf("FALLA: se esperaban %s cuadros\n", argv[2]);
      return 1;
   }
   if (c > 0 && (!au[0].idr || !au[0].sps)) {
      printf("FALLA: el primer cuadro no trae SPS + clave\n");
      return 1;
   }
   printf("OK\n");
   return 0;
}
