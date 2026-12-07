// Dibujo por CPU en TV y GamePad con OSScreen (sin GX2): convierte el NV12 del decodificador a RGB
// y lo escala al tamano de cada pantalla. Sirve para ver que el video sale bien y medir;
// la version final lo hara la GPU con un shader.
#pragma once
#include "decodificador.h"

#include <stdint.h>

int pantalla_init(void);
void pantalla_shutdown(void);

// Empieza un cuadro: limpia las dos pantallas.
void pantalla_begin(void);

// Dibuja el cuadro en las dos pantallas. Devuelve cuantos ticks tardo.
uint64_t pantalla_video(const FrameNV12 *f);

// Franja negra arriba de las dos pantallas (alto en pixeles), para que se lea el texto.
void pantalla_banda(uint32_t alto);

// Texto en el renglon row de las dos pantallas (fuente de OSScreen).
void pantalla_texto(int row, const char *s);

// Manda el cuadro a las pantallas.
void pantalla_end(void);

// 1 si encontro el formato de la memoria de OSScreen y escribe directo; 0 si usa PutPixel (lento).
int pantalla_directa(void);
