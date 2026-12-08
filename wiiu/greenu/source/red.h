// Peticiones HTTPS con curl + mbedTLS, verificando los certificados de Microsoft (certificados.h).
// Cada hilo usa su propio canal: RED_PRINCIPAL el hilo de red de xcloud.c, RED_IMAGENES el de las caratulas.
#pragma once
#include <stddef.h>

typedef struct
{
   long estado;      // codigo HTTP; 0 si no hubo respuesta (ver 'error')
   char *cuerpo;     // respuesta terminada en 0 (NULL si vino vacia)
   size_t largo;
   char error[160];  // por que fallo la conexion (si estado == 0)
   int relojMal;     // 1: la fecha de la consola esta atrasada; 2: adelantada (los certificados no cuadran)
} RedRespuesta;

enum
{
   RED_PRINCIPAL,
   RED_IMAGENES,
   RED_CANALES
};

// Fecha y hora de la consola, en el idioma de la app ("6 de diciembre de 2026, 16:12").
void red_fecha_consola(char *d, int n);

// Una vez, desde el hilo principal.
int red_iniciar(void);
void red_terminar(void);

// Hace fallar enseguida las peticiones en curso y las siguientes (para salir de la app).
void red_cancelar(void);

// Region para quien vive donde Xbox Cloud Gaming no esta: el portal decide por la IP si deja entrar y a que region
// manda, y con la cabecera X-Forwarded-For se le presenta una IP del pais elegido (las de better-xcloud, igual que
// green-nx). Solo va a xboxlive.com (Xbox Live y el portal de juego), no al inicio de sesion de Microsoft.
enum
{
   RED_REGION_AUTOMATICA, // la de la conexion (sin cabecera)
   RED_REGION_EEUU,
   RED_REGION_BRASIL,
   RED_REGION_JAPON,
   RED_REGION_COREA,
   RED_REGION_POLONIA,
   RED_REGIONES
};
// Vale desde la siguiente peticion (se puede llamar desde cualquier hilo).
void red_poner_region(int region);
int red_region(void);
// Nombre en espanol (pasarlo por T()) y clave para ajustes.txt ("eeuu"); de_clave devuelve -1 si no la conoce.
const char *red_region_nombre(int region);
const char *red_region_clave(int region);
int red_region_de_clave(const char *clave);

// metodo: "GET", "POST" o "DELETE". cuerpo puede ser NULL. tipo: el Content-Type del cuerpo.
// cabeceras: lista de "Nombre: valor" terminada en NULL (o NULL).
// Devuelve 0 si llego una respuesta HTTP (de cualquier codigo) y -1 si no.
int red_pedir(const char *metodo, const char *url, const char *cuerpo, const char *tipo,
              const char *const *cabeceras, RedRespuesta *r);
// Igual, por el canal 'canal' (RED_...), para pedir desde otro hilo.
int red_pedir_en(int canal, const char *metodo, const char *url, const char *cuerpo, const char *tipo,
                 const char *const *cabeceras, RedRespuesta *r);
void red_liberar(RedRespuesta *r);

// Arma "k1=v1&k2=v2" (application/x-www-form-urlencoded) de una lista "k1", "v1", ..., NULL. Liberar con free().
char *red_formulario(const char *const *pares);
