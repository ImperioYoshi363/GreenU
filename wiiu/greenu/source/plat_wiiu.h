// Lo propio de la Wii U para el nucleo WebRTC (rtc/plat.h esta en plat_wiiu.c).
#pragma once

// Le da a la pila de red de la consola 3 MB de memoria para bufer de recepcion (somemopt, como moonlight-wiiu),
// para que una rafaga de paquetes de video (un cuadro clave son cientos de paquetes seguidos) no se pierda en el
// socket. Llamar una vez al empezar, antes de abrir sockets. Si falla, la transmision usa el bufer normal.
void plat_wiiu_memoria_red(void);
