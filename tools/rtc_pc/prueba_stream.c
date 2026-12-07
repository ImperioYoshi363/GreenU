// Prueba de wiiu/greenu/source/stream.c (la transmision tal como corre en la consola: hilo de la conexion, cola
// de cuadros, mando, pedidos de cuadro clave) en la PC, con coreinit imitado (shim/) y contra el par local
// tools/rtc_loopback.py que hace de servidor de xCloud.
//   stream_prueba.exe CARPETA [segundos] [%perdida] [ms de atasco del "decodificador" a los 8 s] [deriva ppm]
//                     [ms de pausa de la red] [cada cuantos ms] (la pausa empieza a los 5 s, ver plat_pc.c)
// El "decodificador" tarda lo que el de la consola (8.3 ms por cuadro) y la "pantalla" va a 60 Hz.
// Escribe CARPETA/oferta.sdp, espera CARPETA/respuesta.sdp, guarda lo que sale de la cola en CARPETA/salida.h264 y
// lo que "suena" (audio.c sobre el AX imitado de audio_pc.c, con el reloj desviado 'deriva' ppm) en
// CARPETA/salida.wav.
#include "rtc/plat.h"
#include "stream.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

extern const char *audio_pc_wav;
extern double audio_pc_deriva;
extern int plat_prueba_pausa_ms, plat_prueba_cada_ms;

#define DECODIFICAR_US 8300 // H264DECExecute de un cuadro 720p de xCloud en la consola
#define PRESUPUESTO_US 100000 // como DECODIFICAR_MAX_MS de main.c
#define VSYNC_US 16667

static void esperar_hasta(uint64_t us)
{
   while (plat_us() < us) {
      SwitchToThread();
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
   int atasco = argc > 4 ? atoi(argv[4]) : 0;
   audio_pc_deriva = argc > 5 ? atof(argv[5]) : 0.0;
   plat_prueba_pausa_ms = argc > 6 ? atoi(argv[6]) : 0;
   plat_prueba_cada_ms = argc > 7 ? atoi(argv[7]) : 3000;
   if (plat_prueba_pausa_ms > 0) {
      plat_log("prueba: la red se detiene %d ms de cada %d desde los 5 s", plat_prueba_pausa_ms, plat_prueba_cada_ms);
   }
   static char wav[512];
   snprintf(wav, sizeof(wav), "%s/salida.wav", dir);
   audio_pc_wav = wav;

   stream_iniciar();
   static char sdp[16384];
   if (stream_crear(sdp, sizeof(sdp)) != 0) {
      plat_log("stream_crear fallo");
      return 1;
   }
   char ruta[512], final[512];
   snprintf(ruta, sizeof(ruta), "%s/oferta.tmp", dir);
   FILE *f = fopen(ruta, "wb");
   fwrite(sdp, 1, strlen(sdp), f);
   fclose(f);
   snprintf(final, sizeof(final), "%s/oferta.sdp", dir);
   remove(final);
   rename(ruta, final);
   char cands[4][160];
   int nc = stream_candidatos(cands, 4);
   for (int i = 0; i < nc; i++) {
      plat_log("candidato local: %s (ufrag %s)", cands[i], stream_ufrag());
   }

   snprintf(ruta, sizeof(ruta), "%s/respuesta.sdp", dir);
   char *resp = NULL;
   for (int i = 0; i < 600 && !resp; i++) {
      resp = leer_archivo(ruta);
      if (!resp) {
         Sleep(100);
      }
   }
   if (!resp || stream_respuesta(resp) != 0) {
      plat_log("sin respuesta SDP utilizable");
      return 1;
   }
   free(resp);
   if (stream_num_remotos() == 0) {
      plat_log("la respuesta no trae candidatos");
      return 1;
   }
   if (stream_arrancar() != 0) {
      plat_log("stream_arrancar fallo");
      return 1;
   }

   snprintf(ruta, sizeof(ruta), "%s/salida.h264", dir);
   FILE *salida = fopen(ruta, "wb");
   uint64_t inicio = plat_ms(), ultimoInforme = inicio, primerCuadro = 0;
   uint32_t cuadros = 0, claves = 0, vibraciones = 0;
   uint64_t ultimoTomado = 0, huecoMax = 0, msCongelado = 0;
   uint32_t congelados = 0;
   int atascado = 0;
   char motivo[160];
   StEstado e = ST_CONECTANDO;
   while (plat_ms() - inicio < (uint64_t)segundos * 1000) {
      e = stream_estado(motivo, sizeof(motivo));
      if (e == ST_TERMINO) {
         plat_log("TERMINO: %s", motivo);
         break;
      }
      uint64_t ahora = plat_ms();
      // el "GamePad": A apretada en los segundos impares
      XpMando m = {0};
      if (((ahora - inicio) / 1000) % 2) {
         m.botones = XP_A;
         m.lx = 12000;
      }
      stream_mando(&m);
      StVibracion v;
      if (stream_tomar_vibracion(&v) && vibraciones++ < 3) {
         plat_log("prueba: vibracion motores %u/%u gatillos %u/%u, %u ms", v.izq, v.der, v.gatilloIzq, v.gatilloDer,
                  (unsigned)v.duracionMs);
      }
      // el "decodificador", como decodificar() de main.c: lo que haya en la cola, hasta PRESUPUESTO_US por vuelta
      StCuadro c;
      uint64_t t0 = plat_us();
      while (plat_us() - t0 < PRESUPUESTO_US && stream_tomar_cuadro(&c)) {
         uint64_t a = plat_ms();
         if (!cuadros) {
            primerCuadro = a;
         }
         if (ultimoTomado) {
            uint64_t h = a - ultimoTomado;
            huecoMax = h > huecoMax ? h : huecoMax;
            if (h > 250) {
               congelados++;
               msCongelado += h;
            }
         }
         ultimoTomado = a;
         cuadros++;
         claves += c.clave != 0;
         fwrite(c.datos, 1, (size_t)c.largo, salida);
         esperar_hasta(plat_us() + DECODIFICAR_US);
         stream_soltar_cuadro();
      }
      if (atasco && !atascado && ahora - inicio >= 8000) {
         atascado = 1;
         plat_log("atasco del decodificador: %d ms sin leer la cola", atasco);
         Sleep((DWORD)atasco);
      }
      if (ahora - ultimoInforme >= 2000) {
         ultimoInforme = ahora;
         PcEstad s;
         uint32_t cola, desbordes;
         stream_estad(&s, &cola, &desbordes);
         plat_log("prueba: %u cuadros de la cola (%u IDR), cola %u, desbordes %u, tirados %u, PLI %u", cuadros, claves,
                  cola, desbordes, s.tirados, s.plis);
      }
      // la "pantalla": dibujar (3.7 ms) y esperar el siguiente vsync
      esperar_hasta(plat_us() + 3700);
      esperar_hasta((plat_us() / VSYNC_US + 1) * VSYNC_US);
   }
   PcEstad s;
   uint32_t cola, desbordes;
   stream_estad(&s, &cola, &desbordes);
   stream_terminar();
   fclose(salida);
   int ok = cuadros > 0 && e != ST_TERMINO;
   plat_log("RESULTADO: %s. %u cuadros de la cola (%u IDR), primero a los %.1f s, desbordes %u, tirados %u, PLI %u, "
            "%u vibraciones tomadas; %u congelados de mas de 250 ms (%u ms en total, el mayor de %u ms)",
            ok ? "BIEN" : "MAL", cuadros, claves, primerCuadro ? (double)(primerCuadro - inicio) / 1000.0 : 0.0,
            desbordes, s.tirados, s.plis, vibraciones, congelados, (unsigned)msCongelado, (unsigned)huecoMax);
   return ok ? 0 : 2;
}
