// Decodificador H.264 por hardware de la Wii U (h264.rpl de wut), como lo usa moonlight-wiiu.
// La salida es NV12: plano Y (1 byte por pixel, "pitch" bytes por renglon) y despues el plano UV
// (U y V intercalados, la mitad de alto).
#pragma once
#include <stdint.h>

typedef struct
{
   const uint8_t *y;
   const uint8_t *uv;
   int32_t width, height, pitch;
   int32_t cropLeft, cropRight, cropTop, cropBottom;
   int32_t matrix; // matrix_coefficients del VUI (1 = BT.709, 5/6 = BT.601), 2 si no viene
   int32_t status;
} FrameNV12;

// Prepara el decodificador. Devuelve 0 si funciono; en *info deja un texto con lo que paso.
int dec_open(char *info, int infoLen);

// Decodifica una unidad de acceso (un cuadro, Annex B). Devuelve el codigo de H264DECExecute.
// En *ticks deja cuanto tardo (en ticks de OSTime). Si salio un cuadro, dec_frame() lo da.
int32_t dec_decode(const uint8_t *au, uint32_t len, double timestamp, uint64_t *ticks);

// Ultimo cuadro que salio del decodificador (NULL si aun no hay ninguno). La CPU puede leerlo.
const FrameNV12 *dec_frame(void);

// Cuantos cuadros ha entregado el decodificador desde dec_open().
uint32_t dec_output_count(void);

// Vuelve a empezar (para repetir el video o cambiar de archivo).
void dec_restart(void);

void dec_close(void);
