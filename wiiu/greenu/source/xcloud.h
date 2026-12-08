// Cuenta de Xbox Cloud Gaming: inicio de sesion con codigo (microsoft.com/link), tokens de Xbox Live,
// entrada al portal de juego en la nube (gssv) y lista de juegos que la cuenta puede jugar.
// Mismo protocolo que green-nx (GPL-3.0) y que tools/xcloud_restest.py. Todo corre en un hilo propio;
// la pantalla lee una copia del estado con xc_info().
#pragma once
#include <stdint.h>

typedef enum
{
   XC_TRABAJANDO,  // conectando: ver 'paso'
   XC_CODIGO,      // esperando que el usuario escriba el codigo en la pagina
   XC_LISTO,       // sesion iniciada y catalogo cargado
   XC_ERROR,
   XC_PREPARANDO,  // pidiendo la consola en la nube y conectando el video de 'juego': ver 'paso'
   XC_JUGANDO,     // llega el video (stream.h)
   XC_FIN_JUEGO,   // la partida termino o no se pudo empezar: 'error' y 'detalle' (vacios si la cerro el usuario)
} XcEstado;

#define XC_MAX_JUEGOS 200

typedef struct
{
   char titleId[48];
   char productId[24];
   char nombre[96];
   char imagen[200]; // caratula en el catalogo de Microsoft ("//store-images.s-microsoft.com/..."; "" si no hay)
} XcJuego;

typedef struct
{
   uint32_t version;     // cambia cada vez que cambia algo
   XcEstado estado;
   char paso[96];        // que esta haciendo (XC_TRABAJANDO)
   char codigo[24];      // XC_CODIGO: el codigo a escribir
   char pagina[96];      // XC_CODIGO: donde escribirlo ("microsoft.com/link")
   uint64_t venceMs;     // XC_CODIGO: cuando vence (mismo reloj que xc_ahora_ms)
   char error[128];      // XC_ERROR: que fallo
   char detalle[320];    // XC_ERROR: detalle tecnico
   char juego[96];       // XC_PREPARANDO / XC_JUGANDO / XC_FIN_JUEGO: el nombre del juego
   char gamertag[48];
   char region[48];
   int numJuegos;
   XcJuego juegos[XC_MAX_JUEGOS];
} XcInfo;

// Crea el hilo de red. Llamar despues de red_iniciar().
int xc_iniciar(void);
// Inicia sesion (con la sesion guardada en la SD o pidiendo codigo) y carga el catalogo. Tambien sirve para
// volver a leer la lista (por ejemplo, con los nombres en otro idioma).
void xc_conectar(void);
// Borra la sesion guardada y vuelve a pedir codigo.
void xc_cerrar_sesion(void);
// Copia el estado actual a *info si cambio desde la ultima vez (compara info->version).
void xc_info(XcInfo *info);
// Empieza a jugar el juego 'indice' de la lista (XC_LISTO -> XC_PREPARANDO -> XC_JUGANDO).
void xc_jugar(int indice);
// Deja de jugar (o cancela mientras se prepara): cierra la sesion en la nube y vuelve a XC_LISTO.
void xc_dejar(void);
// En XC_FIN_JUEGO: volver a la lista.
void xc_volver(void);
// Detiene el hilo (para salir de la app): espera hasta 3 s a que se cierre la partida en la nube y hasta 5 s al
// hilo. -1 si el hilo no termino.
int xc_terminar(void);

uint64_t xc_ahora_ms(void);
