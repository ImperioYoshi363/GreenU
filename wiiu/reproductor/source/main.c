// GreenU, fase 1b: reproductor de prueba del decodificador H.264 de la Wii U, dibujando con la GPU.
// Lee videos .h264 (Annex B) de SD:/wiiu/greenu/, los decodifica con el hardware de la consola
// y los muestra en TV y GamePad con GX2. Las medidas van al log UDP (tools/udp_log.py en la PC).
//   A: siguiente archivo   B: cambia el modo (tiempo real 60 fps / maxima velocidad)   HOME: salir
#include "annexb.h"
#include "decodificador.h"
#include "video_gx2.h"

#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <vpad/input.h>
#include <whb/log.h>
#include <whb/gfx.h>
#include <whb/log_udp.h>
#include <whb/proc.h>

#include <dirent.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define CARPETA    "fs:/vol/external01/wiiu/greenu"
#define MAX_ARCH   32

static char sArchivos[MAX_ARCH][256];
static int sNumArchivos;

static uint8_t *sDatos;
static uint32_t sLargo;
static AccessUnit *sCuadros;
static int sNumCuadros;
static int sIdr;
static uint32_t sMayor;

static char sMensaje[128];

static void buscar_archivos(void)
{
   sNumArchivos = 0;
   DIR *d = opendir(CARPETA);
   if (!d) {
      return;
   }
   struct dirent *e;
   while ((e = readdir(d)) && sNumArchivos < MAX_ARCH) {
      size_t n = strlen(e->d_name);
      if (n > 5 && strcasecmp(e->d_name + n - 5, ".h264") == 0) {
         snprintf(sArchivos[sNumArchivos++], sizeof(sArchivos[0]), "%s", e->d_name);
      }
   }
   closedir(d);
   // orden alfabetico, para que siempre salgan igual
   for (int i = 1; i < sNumArchivos; i++) {
      for (int j = i; j > 0 && strcmp(sArchivos[j - 1], sArchivos[j]) > 0; j--) {
         char t[256];
         strcpy(t, sArchivos[j]);
         strcpy(sArchivos[j], sArchivos[j - 1]);
         strcpy(sArchivos[j - 1], t);
      }
   }
}

static int cargar(int idx)
{
   free(sDatos);
   free(sCuadros);
   sDatos = NULL;
   sCuadros = NULL;
   sNumCuadros = sIdr = 0;
   sMayor = 0;

   char ruta[320];
   snprintf(ruta, sizeof(ruta), "%s/%s", CARPETA, sArchivos[idx]);
   FILE *f = fopen(ruta, "rb");
   if (!f) {
      snprintf(sMensaje, sizeof(sMensaje), "no se pudo abrir %s", sArchivos[idx]);
      return -1;
   }
   fseek(f, 0, SEEK_END);
   long largo = ftell(f);
   fseek(f, 0, SEEK_SET);
   sDatos = memalign(0x40, largo > 0 ? (size_t)largo : 1);
   if (!sDatos || largo <= 0 || fread(sDatos, 1, (size_t)largo, f) != (size_t)largo) {
      fclose(f);
      snprintf(sMensaje, sizeof(sMensaje), "no se pudo leer %s", sArchivos[idx]);
      return -1;
   }
   fclose(f);
   sLargo = (uint32_t)largo;
   sNumCuadros = annexb_split(sDatos, sLargo, &sCuadros);
   for (int i = 0; i < sNumCuadros; i++) {
      sIdr += sCuadros[i].idr;
      if (sCuadros[i].size > sMayor) {
         sMayor = sCuadros[i].size;
      }
   }
   WHBLogPrintf("archivo %s: %u KB, %d cuadros, %d clave, mayor %u KB", sArchivos[idx], (unsigned)(sLargo / 1024),
                sNumCuadros, sIdr, (unsigned)(sMayor / 1024));
   if (sNumCuadros == 0) {
      snprintf(sMensaje, sizeof(sMensaje), "%s no tiene cuadros H.264", sArchivos[idx]);
      return -1;
   }
   sMensaje[0] = 0;
   return 0;
}

// Sin texto en pantalla con GX2: los mensajes van al log (tools/udp_log.py en la PC) y el color avisa:
// azul = cargando, rojo = error.
static void avisar(float r, float g, float b, const char *msg)
{
   static char ultimo[160];
   if (msg && strcmp(ultimo, msg) != 0) {
      snprintf(ultimo, sizeof(ultimo), "%s", msg);
      WHBLogPrint(msg);
   }
   video_color(r, g, b);
}

int main(int argc, char **argv)
{
   WHBProcInit();
   WHBLogUdpInit();
   WHBGfxInit();

   char infoVideo[128];
   int videoOk = video_init(infoVideo, sizeof(infoVideo)) == 0;
   WHBLogPrintf("GreenU reproductor (GPU): %s", infoVideo);

   char info[128];
   int decOk = dec_open(info, sizeof(info)) == 0;
   WHBLogPrint(info);

   buscar_archivos();
   int actual = 0;
   int listo = 0;
   if (!videoOk) {
      snprintf(sMensaje, sizeof(sMensaje), "%s", infoVideo);
   } else if (!decOk) {
      snprintf(sMensaje, sizeof(sMensaje), "el decodificador no abrio");
   } else if (sNumArchivos == 0) {
      snprintf(sMensaje, sizeof(sMensaje), "copia archivos .h264 a SD:/wiiu/greenu/");
   } else {
      avisar(0.0f, 0.0f, 0.4f, "cargando...");
      listo = cargar(actual) == 0;
   }

   int modo = 0;                 // 0 = tiempo real 60 fps, 1 = maxima velocidad
   int sig = 0;                  // siguiente cuadro a decodificar
   uint32_t vueltas = 0;
   OSTime inicio = OSGetTime();  // cuando debio decodificarse el cuadro 0 de la cuenta actual
   uint32_t base = 0;            // cuadros decodificados antes de 'inicio'
   uint32_t decodificados = 0, mostradas = 0, errores = 0, atrasos = 0;
   int32_t ultimoError = 0;
   uint32_t salidasMostradas = dec_output_count();

   // Estadisticas de la ventana de 1 s
   OSTime vent = OSGetTime();
   uint32_t vDec = 0, vMos = 0;
   uint64_t vDecTicks = 0, vDecMax = 0, vMosTicks = 0, vMosMax = 0;

   while (WHBProcIsRunning()) {
      VPADStatus st;
      VPADReadError verr = VPAD_READ_SUCCESS;
      if (VPADRead(VPAD_CHAN_0, &st, 1, &verr) > 0 && verr == VPAD_READ_SUCCESS) {
         if ((st.trigger & VPAD_BUTTON_A) && sNumArchivos > 0 && decOk && videoOk) {
            actual = (actual + 1) % sNumArchivos;
            avisar(0.0f, 0.0f, 0.4f, "cargando...");
            listo = cargar(actual) == 0;
            dec_restart();
            sig = 0;
            base = 0;
            decodificados = errores = atrasos = 0;
            inicio = OSGetTime();
            salidasMostradas = dec_output_count();
         }
         if (st.trigger & VPAD_BUTTON_B) {
            modo ^= 1;
            WHBLogPrintf("modo: %s", modo ? "maxima velocidad" : "tiempo real 60 fps");
            inicio = OSGetTime();
            base = decodificados;
         }
      }

      if (!listo) {
         avisar(0.4f, 0.0f, 0.0f, sMensaje);
         OSSleepTicks(OSMillisecondsToTicks(100));
         continue;
      }

      // --- decodificar ---
      int porDecodificar;
      if (modo == 0) {
         uint64_t ms = OSTicksToMilliseconds(OSGetTime() - inicio);
         int64_t debidos = (int64_t)(ms * 60 / 1000) + 1 - (int64_t)(decodificados - base);
         if (debidos > 8) { // muy atrasado: no intentar alcanzar, empezar a contar de nuevo
            atrasos++;
            inicio = OSGetTime();
            base = decodificados;
            debidos = 1;
         }
         porDecodificar = debidos > 0 ? (int)debidos : 0;
      } else {
         porDecodificar = 12; // tandas; se muestra un cuadro por tanda
      }

      for (int k = 0; k < porDecodificar; k++) {
         const AccessUnit *au = &sCuadros[sig];
         uint64_t t = 0;
         int32_t r = dec_decode(sDatos + au->offset, au->size, (double)decodificados / 60.0, &t);
         if ((r & ~0xFF) != 0) {
            errores++;
            ultimoError = r;
         }
         decodificados++;
         vDec++;
         vDecTicks += t;
         if (t > vDecMax) {
            vDecMax = t;
         }
         if (++sig >= sNumCuadros) {
            sig = 0;
            vueltas++;
            dec_restart();
         }
      }

      // --- mostrar el ultimo cuadro, si hay uno nuevo ---
      uint32_t salidas = dec_output_count();
      if (salidas != salidasMostradas) {
         salidasMostradas = salidas;
         uint64_t tm = video_dibujar(dec_frame());
         mostradas++;
         vMos++;
         vMosTicks += tm;
         if (tm > vMosMax) {
            vMosMax = tm;
         }
      } else if (modo == 0) {
         OSSleepTicks(OSMillisecondsToTicks(1));
      }

      // --- estadisticas de cada segundo (al log) ---
      if (OSTicksToMilliseconds(OSGetTime() - vent) >= 1000) {
         double seg = (double)OSTicksToMicroseconds(OSGetTime() - vent) / 1e6;
         // Justo despues de reiniciar el decodificador todavia no hay cuadro: usar el ultimo tamano conocido.
         static int ancho, alto;
         const FrameNV12 *f = dec_frame();
         if (f) {
            ancho = (int)f->width;
            alto = (int)f->height;
         }
         WHBLogPrintf("%s %dx%d %s | decodifica %.1f fps, %.2f ms prom, %.2f ms max | muestra %.1f fps, "
                      "%.1f ms prom, %.1f ms max | cuadro %d/%d vuelta %u errores %u (0x%X) atrasos %u",
                      sArchivos[actual], ancho, alto, modo ? "MAX" : "60fps",
                      vDec / seg, vDec ? OSTicksToMicroseconds(vDecTicks) / 1000.0 / vDec : 0.0,
                      OSTicksToMicroseconds(vDecMax) / 1000.0, vMos / seg,
                      vMos ? OSTicksToMicroseconds(vMosTicks) / 1000.0 / vMos : 0.0,
                      OSTicksToMicroseconds(vMosMax) / 1000.0, sig, sNumCuadros, (unsigned)vueltas,
                      (unsigned)errores, (unsigned)ultimoError, (unsigned)atrasos);
         vent = OSGetTime();
         vDec = vMos = 0;
         vDecTicks = vDecMax = vMosTicks = vMosMax = 0;
      }
   }

   WHBLogPrintf("saliendo: %u cuadros decodificados, %u mostrados, %u errores", (unsigned)decodificados,
                (unsigned)mostradas, (unsigned)errores);
   dec_close();
   video_shutdown();
   free(sDatos);
   free(sCuadros);
   WHBGfxShutdown();
   WHBLogUdpDeinit();
   WHBProcShutdown();
   return 0;
}
