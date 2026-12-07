// Conexion WebRTC de recepcion para xCloud (lo que hace RTCPeerConnection en el navegador, solo lo necesario):
// oferta SDP (audio Opus y video H.264 de solo recepcion + canales de datos), ICE como agente que controla,
// DTLS-SRTP como cliente, SCTP + DCEP para los canales, y RTCP de receptor (RR, REMB, PLI, NACK).
// No es seguro entre hilos: quien lo use debe llamar todo desde un hilo o con un candado.
#pragma once
#include <stdint.h>

typedef struct Pc Pc;

typedef enum
{
   PC_NUEVA,
   PC_ICE,
   PC_DTLS,
   PC_SCTP,
   PC_LISTA,
   PC_FALLO,
   PC_CERRADA,
} PcEstado;

typedef struct
{
   void (*video)(void *ud, const uint8_t *au, int n, int clave); // unidad de acceso H.264 completa (Annex B)
   void (*audio)(void *ud, const uint8_t *rtp, int n);           // paquete RTP Opus ya descifrado
   void (*mensaje)(void *ud, const char *canal, int texto, const uint8_t *d, int n);
   void (*canales)(void *ud); // los canales de datos quedaron abiertos
   void (*clave)(void *ud);   // se perdio video y se mando un PLI: conviene pedir un IDR tambien por el control
   void *ud;
} PcEventos;

typedef struct
{
   const char *etiqueta, *protocolo;
   uint16_t sid;
} PcCanal;

typedef struct
{
   uint32_t paqVideo, paqAudio, paqOtros, srtpMalos, srtcpMalos, sr, nacks, plis, stunPeticiones;
   uint32_t reintentos, recuperados, rttMs; // reenvios: NACK repetidos, paquetes que si llegaron, ida y vuelta
   uint32_t relleno;                        // paquetes de video de solo relleno
   uint64_t bytesVideo;
   uint32_t cuadros, tirados, resincronias, sinLugar, ultimoTam;
} PcEstad;

extern int pc_prueba_perdida; // % de paquetes RTP que se tiran a proposito (solo para probar los NACK)

Pc *pc_crear(const PcEventos *ev, const PcCanal *canales, int nCanales);
int pc_oferta(Pc *pc, char *sdp, int max);                  // abre el socket, reune candidatos y arma la oferta
int pc_candidatos(Pc *pc, char (*lineas)[160], int max);    // candidatos locales ("candidate:...")
const char *pc_ufrag(const Pc *pc);
int pc_respuesta(Pc *pc, const char *sdp);
int pc_candidato(Pc *pc, const char *linea); // candidato remoto (IPv4, o Teredo: se convierte a IPv4)
int pc_num_remotos(const Pc *pc);
void pc_arrancar(Pc *pc);
int pc_paso(Pc *pc, int esperaMs); // recibe, procesa y atiende los tiempos; devuelve el estado
int pc_socket(const Pc *pc);
int pc_enviar(Pc *pc, const char *canal, int texto, const void *d, int n);
void pc_pedir_clave(Pc *pc);
void pc_poner_tasa(Pc *pc, uint32_t bps);
void pc_estad(const Pc *pc, PcEstad *e);
PcEstado pc_estado(const Pc *pc);
const char *pc_motivo(const Pc *pc); // por que fallo o se cerro ("" si no)
const char *pc_estado_texto(PcEstado e);
void pc_destruir(Pc *pc);
