// La transmision de un juego: la conexion WebRTC (rtc/pc.c) en su propio hilo, el protocolo de xCloud en los
// canales de datos (rtc/xproto.c), una cola de cuadros H.264 para el hilo principal y el mando que se manda.
//
// Quien la usa:
//   hilo de red (xcloud.c):  stream_crear -> (POST /sdp) stream_respuesta -> (ICE) stream_candidato... ->
//                            stream_arrancar -> ... stream_estado ... -> stream_terminar
//   hilo principal (main.c): stream_tomar_cuadro / stream_soltar_cuadro, stream_mando, stream_pedir_clave,
//                            stream_tomar_vibracion
// El audio (audio.c) lo toca el mismo hilo de la conexion.
#pragma once
#include "rtc/pc.h"
#include "rtc/xproto.h"

#include <stdint.h>

typedef enum
{
   ST_NADA,       // no hay transmision
   ST_CONECTANDO, // ICE / DTLS / canales / esperando el primer cuadro
   ST_JUGANDO,    // ya llego video
   ST_TERMINO,    // fallo o el servidor la cerro (ver el motivo)
} StEstado;

// Una vez, al empezar la app (antes de que cualquier hilo use lo demas).
void stream_iniciar(void);

// ---- hilo de red
int stream_crear(char *sdp, int max); // abre la conexion y arma la oferta; 0 si funciono
int stream_candidatos(char (*lineas)[160], int max);
const char *stream_ufrag(void);
int stream_respuesta(const char *sdp);
int stream_candidato(const char *linea);
int stream_num_remotos(void);
int stream_arrancar(void); // empieza el hilo de la conexion
void stream_terminar(void); // detiene el hilo y libera todo (se puede llamar aunque no haya empezado)

// ---- cualquier hilo
StEstado stream_estado(char *motivo, int max);
// Estadisticas de la conexion y de la cola de cuadros.
void stream_estad(PcEstad *e, uint32_t *encolados, uint32_t *desbordes);

// ---- hilo principal
typedef struct
{
   const uint8_t *datos; // unidad de acceso H.264 (Annex B)
   int largo;
   int clave; // trae un IDR
} StCuadro;

// Siguiente cuadro de la cola (1 si habia). Sus datos valen hasta stream_soltar_cuadro().
int stream_tomar_cuadro(StCuadro *c);
void stream_soltar_cuadro(void);
// Estado del mando (se manda cuando cambia y cada 50 ms).
void stream_mando(const XpMando *m);
// El decodificador fallo: pedir un cuadro clave (y no entregar nada hasta que llegue).
void stream_pedir_clave(void);

typedef struct
{
   uint8_t izq, der;               // motores grande y chico del control de Xbox, 0..100 %
   uint8_t gatilloIzq, gatilloDer; // motores de los gatillos, 0..100 %
   uint16_t duracionMs;            // con las repeticiones ya sumadas; como mucho 4 s (0 = parar)
} StVibracion;
// La ultima orden de vibracion del juego; 1 si llego una nueva desde la vez anterior.
int stream_tomar_vibracion(StVibracion *v);
