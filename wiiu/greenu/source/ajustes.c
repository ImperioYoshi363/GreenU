#include "ajustes.h"

#include "idioma.h"
#include "red.h"

#include <whb/log.h>

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define CARPETA "fs:/vol/external01/wiiu/greenu" // la misma que la de la sesion (xcloud.c)
#define ARCHIVO CARPETA "/ajustes.txt"

static int sIdioma = -1;
static int sRegion = RED_REGION_AUTOMATICA;

void ajustes_cargar(void)
{
   FILE *f = fopen(ARCHIVO, "r");
   if (!f) {
      WHBLogPrint("ajustes: sin ajustes.txt");
      return;
   }
   char l[128];
   while (fgets(l, sizeof(l), f)) {
      char *v = strchr(l, '=');
      if (!v) {
         continue;
      }
      *v++ = 0;
      v[strcspn(v, " \t\r\n")] = 0;
      if (strcmp(l, "idioma") == 0) {
         sIdioma = idioma_de_clave(v);
      } else if (strcmp(l, "region") == 0) {
         int r = red_region_de_clave(v);
         sRegion = r >= 0 ? r : RED_REGION_AUTOMATICA;
      }
   }
   fclose(f);
   WHBLogPrintf("ajustes: idioma %s, region %s", sIdioma >= 0 ? idioma_clave(sIdioma) : "(el de la consola)",
                red_region_clave(sRegion));
}

int ajustes_idioma(void)
{
   return sIdioma;
}

static int guardar(void)
{
   mkdir(CARPETA, 0777); // por si se usa la app antes de haber iniciado sesion
   FILE *f = fopen(ARCHIVO, "w");
   if (!f) {
      WHBLogPrint("ajustes: no se pudo guardar ajustes.txt en la SD");
      return -1;
   }
   if (sIdioma >= 0) {
      fprintf(f, "idioma=%s\n", idioma_clave(sIdioma));
   }
   if (sRegion != RED_REGION_AUTOMATICA) {
      fprintf(f, "region=%s\n", red_region_clave(sRegion));
   }
   if (fclose(f) != 0) {
      WHBLogPrint("ajustes: no se pudo terminar de escribir ajustes.txt");
      return -1;
   }
   return 0;
}

int ajustes_poner_idioma(int i)
{
   sIdioma = i >= 0 && i < NUM_IDIOMAS ? i : IDIOMA_ES;
   return guardar();
}

int ajustes_region(void)
{
   return sRegion;
}

int ajustes_poner_region(int r)
{
   sRegion = r >= 0 && r < RED_REGIONES ? r : RED_REGION_AUTOMATICA;
   return guardar();
}
