// GreenU, fase 0: hola mundo para la consola Wii U (Aroma, wut).
// Comprueba en el hardware real: consola en TV y GamePad, lectura del GamePad,
// red (IP asignada + log por UDP a la PC) y cuanta memoria pide el decodificador
// H.264 de la consola para el video de xCloud (1280x720 Baseline nivel 4.2).
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <h264/decode.h>
#include <nn/ac/ac_c.h>
#include <vpad/input.h>
#include <whb/log.h>
#include <whb/log_console.h>
#include <whb/log_udp.h>
#include <whb/proc.h>

#include <stdint.h>
#include <stdio.h>

static void probar_h264(const char *nombre, int32_t perfil, int32_t nivel, int32_t w, int32_t h)
{
   uint32_t memoria = 0;
   H264Error e = H264DECMemoryRequirement(perfil, nivel, w, h, &memoria);
   WHBLogPrintf("H264 %s %dx%d: err=%d, memoria=%u KB", nombre, (int)w, (int)h, (int)e,
                (unsigned)(memoria / 1024));
}

static void mostrar_ip(void)
{
   uint32_t ip = 0;
   ACInitialize();
   ACConnect();
   ACGetAssignedAddress(&ip);
   WHBLogPrintf("IP de la consola: %u.%u.%u.%u", (unsigned)(ip >> 24) & 0xFF,
                (unsigned)(ip >> 16) & 0xFF, (unsigned)(ip >> 8) & 0xFF, (unsigned)ip & 0xFF);
}

int main(int argc, char **argv)
{
   WHBProcInit();
   WHBLogConsoleInit();
   WHBLogUdpInit();

   WHBLogPrint("GreenU - hola mundo (fase 0)");
   WHBLogPrint("--------------------------------------------");
   mostrar_ip();
   // 66 = Baseline, 77 = Main, 100 = High; nivel 42 = 4.2 (lo que manda xCloud).
   probar_h264("Baseline 4.2", 66, 42, 1280, 720);
   probar_h264("High 4.2", 100, 42, 1280, 720);
   probar_h264("High 4.2", 100, 42, 1920, 1088);
   WHBLogPrint("--------------------------------------------");
   WHBLogPrint("Presiona botones del GamePad (HOME para salir).");
   WHBLogConsoleDraw();

   uint32_t cuadros = 0;
   OSTime inicio = OSGetTime();
   while (WHBProcIsRunning()) {
      VPADStatus st;
      VPADReadError err = VPAD_READ_SUCCESS;
      if (VPADRead(VPAD_CHAN_0, &st, 1, &err) > 0 && err == VPAD_READ_SUCCESS) {
         if (st.trigger) {
            WHBLogPrintf("botones 0x%08X  stick L %+.2f %+.2f  R %+.2f %+.2f", (unsigned)st.trigger,
                         st.leftStick.x, st.leftStick.y, st.rightStick.x, st.rightStick.y);
         }
      }
      WHBLogConsoleDraw();
      cuadros++;
      OSSleepTicks(OSMillisecondsToTicks(16));
   }

   uint64_t ms = OSTicksToMilliseconds(OSGetTime() - inicio);
   WHBLogPrintf("Saliendo: %u cuadros en %u ms", (unsigned)cuadros, (unsigned)ms);
   WHBLogUdpDeinit();
   WHBLogConsoleFree();
   WHBProcShutdown();
   return 0;
}
