# GreenU 1.1

Xbox Cloud Gaming en la Wii U: app homebrew para Aroma (.wuhb) que juega en la nube de Xbox con el GamePad (o un control Pro de Wii U), en la
TV y en la pantalla del GamePad a la vez. Video 720p a 60 fps, sonido, vibración, lista de juegos con carátulas,
buscador y cuatro idiomas (español, inglés, portugués y francés).

*English: [README.md](README.md)*

El instalable de esta versión está en `versiones/greenu-1.1.wuhb` (probado en la consola el 2026-12-08) y en
[Releases](../../releases).

Se necesita una Wii U con Aroma y una cuenta de Microsoft: GreenU juega lo que la cuenta ya puede jugar en la nube
(los juegos gratuitos como Fortnite, sin suscripción; los demás, con un plan de Game Pass que incluya la nube).

## Instalar y usar

1. Copiar `greenu.wuhb` a `SD:/wiiu/apps/` y abrirlo desde el menú de la Wii U.
2. La primera vez pide iniciar sesión: abrir la página que muestra (microsoft.com/link) en el celular o la
   computadora y escribir el código.
3. Recomendado: salida de TV de la consola a 720p (Configuración de la consola > TV), porque el juego llega en 720p.

Controles en la lista (GamePad o control Pro, con los mismos botones):

| Botón | Qué hace |
| --- | --- |
| Cruz / palanca, o tocar | elegir juego (tocar otra vez la carátula elegida la juega) |
| A | jugar |
| Y | buscar (teclado en pantalla) |
| B | quitar la búsqueda |
| L / R | cambiar entre los juegos en la nube y tus consolas (si la cuenta tiene alguna Xbox) |
| + | Opciones: idioma, región, actualizar la lista, cerrar sesión |

**Juego a distancia con tu propia Xbox:** si la cuenta tiene una Xbox con las funciones remotas activadas
(Configuración > Dispositivos y conexiones > Funciones remotas), con L / R se pasa a **Tus consolas**; con A se
conecta y se juega a lo que tenga abierto. La Xbox tiene que estar encendida o en reposo (si está en reposo, la
despierta: puede tardar un minuto). No depende del país: si Xbox Cloud Gaming no deja entrar a la cuenta pero tiene
una Xbox, GreenU abre directamente en tus consolas. Mismo protocolo que el juego a distancia de green-nx. *Todavía
sin probar en una consola.*

Jugando, el GamePad (y cualquier control Pro, hasta 4, con vibración) es un control de Xbox por posición (el botón de abajo es la A de Xbox, el de la derecha la B,
etc.; ZL/ZR son los gatillos). Mantener **- y +** para salir del juego; tocar la pantalla del GamePad muestra los
números de la conexión.

¿Vives en un país donde Xbox Cloud Gaming no está disponible? En **Opciones > Región** Xbox ve tu conexión como
si fuera de Estados Unidos, Brasil, Japón, Corea del Sur o Polonia (lo mismo que hacen green-nx y Better xCloud).
Elige el más cercano: el juego corre en un servidor de esa región y uno lejano agrega retraso. Bajo tu propio
riesgo.

En la SD (`SD:/wiiu/greenu/`) quedan la sesión (`cuenta.json`, **privado**: quien lo tenga puede usar la
cuenta; Opciones > Cerrar sesión lo borra), los ajustes
(`ajustes.txt`: idioma y región), el caché de carátulas (`caratulas/`) y
`salida.txt`, los pasos de la última vez que se cerró la app (si la consola se traba al cerrar, ahí se ve dónde). El registro se ve en la PC con `python tools/udp_log.py`.

## Compilar

Con devkitPro (wut, wiiu-dev, ppc-libopus, ppc-freetype, ppc-zlib, ppc-brotli):

    C:\devkitPro\msys2\usr\bin\bash.exe -lc "make -C /c/wiiu-projects/wup-GreenU/wiiu/greenu"

GreenU usa su propia mbedTLS 2.28.8 (con DTLS-SRTP) y curl 8.7.1 compiladas contra ella; ya compiladas están en
`wiiu/libs/wiiu` (y `wiiu/libs/pc` para las pruebas en la PC). Para rehacerlas: descomprimir mbedtls-2.28.8 en
`wiiu/libs/src/` (y en `wiiu/libs/src-pc/` para la PC), aplicar `wiiu/libs/parches/mbedtls-2.28.8-wiiu.patch` (o
`-pc.patch`) con `git apply -p1` desde esa carpeta y correr `wiiu/libs/build_wiiu.sh`.

El icono y las pantallas de arranque (`wiiu/greenu/meta/`) se dibujan con `python -I tools/arte/hacer_arte.py`.

## Partes

- `wiiu/greenu/source/`: la app. `xcloud.c` (cuenta, lista y sesiones de xCloud), `rtc/` (WebRTC propio: STUN,
  DTLS-SRTP, SCTP, jitter), `stream.c` (video y control), `audio.c` (Opus), `gpu.c` / `texto.c` (GX2 y la fuente del
  sistema), `caratulas.c` / `imagen.c` (carátulas), `idioma.c` (traducciones), `main.c` (pantallas y botones).
- `wiiu/hola`, `wiiu/reproductor`: pruebas de las primeras fases (red y decodificador de video).
- `tools/rtc_pc/`: el núcleo WebRTC, `stream.c`, `audio.c` e `imagen.c` compilados en la PC (`build.sh`), para
  probarlos contra `tools/rtc_loopback.py` (un servidor WebRTC local que imita a xCloud) sin tocar xCloud.
- `tools/xcloud_restest.py`: pruebas contra xCloud desde la PC (necesita la cuenta).

Los comentarios del código están en español.

## Gracias

A [green-nx](https://github.com/rmrf404/green-nx), el cliente de Xbox Cloud Gaming para la Switch, cuyo protocolo
de xCloud sigue GreenU, y a [moonlight-wiiu](https://github.com/GaryOderNichts/moonlight-wiiu), cuyo shader de
video usa GreenU.

## Licencia

GPL-3.0 o posterior ([LICENSE](LICENSE)). El shader de video viene de moonlight-wiiu (GPL-3.0), así que quien
comparta GreenU, modificado o no, tiene que compartir también su código con la misma licencia. Lo demás que va
dentro (stb_image, Mbed TLS, curl, FreeType, Opus, zlib, Brotli, libpng, bzip2, wut) tiene licencias libres
compatibles; la lista y los textos están en [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) y en
[licenses/](licenses/).

GreenU es un proyecto no oficial y sin fines de lucro, sin garantía. No está afiliado con Microsoft ni con
Nintendo, ni lo respaldan. Xbox, Xbox Cloud Gaming y Game Pass son marcas de Microsoft; Wii U es marca de Nintendo.
