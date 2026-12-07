// Protocolo de xCloud sobre los canales de datos de WebRTC, como lo habla xbox.com/play (referencia: green-nx,
// greenlight): JSON en "message" y "control", paquetes binarios little-endian en "input".
#pragma once
#include <stdint.h>

// Botones del mando de Xbox en el paquete de entrada.
enum
{
   XP_NEXUS = 2,
   XP_MENU = 4,
   XP_VISTA = 8,
   XP_A = 16,
   XP_B = 32,
   XP_X = 64,
   XP_Y = 128,
   XP_ARRIBA = 256,
   XP_ABAJO = 512,
   XP_IZQUIERDA = 1024,
   XP_DERECHA = 2048,
   XP_LB = 4096,
   XP_RB = 8192,
   XP_LS = 16384,
   XP_RS = 32768,
};

typedef struct
{
   uint16_t botones;
   int16_t lx, ly, rx, ry; // -32767..32767, arriba = positivo
   uint16_t lt, rt;        // 0..65535
} XpMando;

typedef struct
{
   uint32_t seq; // el servidor deja de aplicar la entrada si ve un hueco en esta numeracion
} XpEntrada;

#define XP_MENSAJES_INICIO 6

void xp_handshake(char *out, int max, const uint8_t azar[16]);
int xp_es_handshake_ack(const uint8_t *d, int n);
int xp_es_desconexion(const uint8_t *d, int n, char *motivo, int max);
const char *xp_autorizacion(void);
void xp_gamepad_cambio(char *out, int max, int indice, int agregado);
void xp_resolucion(char *out, int max, const char *alias);
const char *xp_pedir_clave(void);
// Los mensajes de "message" que declaran las capacidades del cliente (resolucion, tasa, fps).
void xp_mensajes_inicio(int ancho, int alto, int kbps, int fps, char out[XP_MENSAJES_INICIO][768]);

int xp_metadatos(XpEntrada *e, uint8_t out[16]);                           // 15 bytes
int xp_mando(XpEntrada *e, const XpMando *m, double ms, uint8_t out[40]); // 38 bytes
