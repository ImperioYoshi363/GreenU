#!/bin/bash
# Compila con el gcc de MSYS2 UCRT64 y la mbedTLS para PC de wiiu/libs/pc (ver wiiu/libs/src-pc):
#   tools/rtc_pc/rtc_prueba.exe    nucleo WebRTC de GreenU (rtc/) + plat_pc.c
#   tools/rtc_pc/stream_prueba.exe stream.c y audio.c de la consola tal cual, con coreinit imitado (shim/) y AX
#                                  imitado (audio_pc.c, graba un WAV); libopus de MSYS2 UCRT64 (estatica)
#   tools/rtc_pc/prueba_imagen.exe imagen.c (caratulas): JPEG/PNG -> NV12 de 200x300 -> PPM para verla
# Correr con el bash de devkitPro o de MSYS2.
set -e
export PATH=/c/msys64/ucrt64/bin:$PATH
R=/c/wiiu-projects/wup-GreenU
G=$R/wiiu/greenu/source
S=$G/rtc
T=$R/tools/rtc_pc
RTC="$S/stun.c $S/dtls.c $S/srtp.c $S/sctp.c $S/jitter.c $S/pc.c $S/xproto.c"
LIBS="-L$R/wiiu/libs/pc/lib -lmbedtls -lmbedx509 -lmbedcrypto -lws2_32 -lbcrypt"
OPC="-O2 -g -Wall -Wextra -Wno-unused-parameter -I$S -I$R/wiiu/libs/pc/include"
gcc $OPC $RTC $T/plat_pc.c $T/prueba.c $LIBS -o $T/rtc_prueba.exe
echo "listo: $T/rtc_prueba.exe"
gcc $OPC -I$T/shim -include $T/shim/shim.h -I$G $RTC $G/stream.c $G/audio.c $G/idioma.c $T/audio_pc.c $T/plat_pc.c \
   $T/prueba_stream.c -Wl,-Bstatic -lopus -Wl,-Bdynamic $LIBS -o $T/stream_prueba.exe
echo "listo: $T/stream_prueba.exe"
gcc -O2 -g -Wall -Wextra -Wno-unused-parameter -I$G $G/imagen.c $T/prueba_imagen.c -o $T/prueba_imagen.exe
echo "listo: $T/prueba_imagen.exe"
