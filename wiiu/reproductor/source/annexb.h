// Separa un video H.264 en formato Annex B (con codigos de inicio 00 00 01 / 00 00 00 01)
// en unidades de acceso: los bytes de un cuadro completo, que es lo que recibe el decodificador.
// C portable: se prueba en la PC con tools/annexb_test.c.
#pragma once
#include <stdint.h>

typedef struct
{
   uint32_t offset; // inicio, incluido el codigo de inicio del primer NAL
   uint32_t size;
   uint8_t idr;     // contiene un cuadro clave (NAL 5)
   uint8_t sps;     // contiene un SPS (NAL 7)
} AccessUnit;

// Devuelve cuantas unidades encontro (0 si no hay ninguna) y una lista con malloc en *out.
int annexb_split(const uint8_t *data, uint32_t len, AccessUnit **out);
