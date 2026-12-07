// Dibujo del video con la GPU (GX2): el shader de moonlight-wiiu convierte NV12 a RGB y la GPU escala
// el cuadro a la TV (1280x720) y al GamePad (854x480). Usa WHBGfx (llamar WHBGfxInit antes).
#pragma once
#include "decodificador.h"

#include <stdint.h>

// Carga el shader y prepara todo. Devuelve 0 si funciono; en *info deja un texto.
int video_init(char *info, int infoLen);

// Pinta las dos pantallas de un color (para avisar estados sin texto: azul = cargando, rojo = error).
void video_color(float r, float g, float b);

// Dibuja el cuadro en TV y GamePad y lo muestra. Devuelve los ticks que tardo (incluye esperar el vsync).
uint64_t video_dibujar(const FrameNV12 *f);

void video_shutdown(void);
