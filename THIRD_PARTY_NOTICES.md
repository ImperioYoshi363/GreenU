# Third-party notices

GreenU is GPL-3.0-or-later ([LICENSE](LICENSE)). It is built with the software below; their licence texts are in
[licenses/](licenses/) (stb_image's is at the end of its own file, the GPL is [LICENSE](LICENSE)).

## Inside the app (greenu.wuhb)

| Software | Where | Licence |
| --- | --- | --- |
| NV12-to-RGB shader from [moonlight-wiiu](https://github.com/GaryOderNichts/moonlight-wiiu) (GaryOderNichts), unchanged | `wiiu/greenu/source/shaders/display.h`; its source in `wiiu/reproductor/shaders_fuente/` | GPL-3.0 ([LICENSE](LICENSE)) |
| [stb_image](https://github.com/nothings/stb) 2.34 (Sean Barrett) | `wiiu/greenu/source/stb_image.h` | MIT or public domain (end of the file) |
| [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) 2.28.8, changed: DTLS-SRTP on, no `timing.c`, a Wii U entropy source ([patches](wiiu/libs/parches/)) | `wiiu/libs/wiiu`, `wiiu/libs/pc` | Apache-2.0 ([licenses/mbedtls-Apache-2.0.txt](licenses/mbedtls-Apache-2.0.txt)) |
| [curl](https://curl.se) 8.7.1 | `wiiu/libs/wiiu` | curl licence ([licenses/curl.txt](licenses/curl.txt)) |
| [FreeType](https://freetype.org) 2.14.1, used under the FreeType License | devkitPro portlibs | FTL ([licenses/freetype-FTL.txt](licenses/freetype-FTL.txt)) |
| [Opus](https://opus-codec.org) 1.6.1 | devkitPro portlibs | BSD-3-Clause ([licenses/opus-BSD.txt](licenses/opus-BSD.txt)) |
| [zlib](https://zlib.net) 1.3.1 | devkitPro portlibs | zlib ([licenses/zlib.txt](licenses/zlib.txt)) |
| [Brotli](https://github.com/google/brotli) 1.2.0 | devkitPro portlibs | MIT ([licenses/brotli-MIT.txt](licenses/brotli-MIT.txt)) |
| [libpng](http://www.libpng.org) 1.6.55 | devkitPro portlibs | libpng-2.0 ([licenses/libpng.txt](licenses/libpng.txt)) |
| [bzip2](https://sourceware.org/bzip2/) 1.0.8 | devkitPro portlibs | bzip2 licence ([licenses/bzip2.txt](licenses/bzip2.txt)) |
| [wut](https://github.com/devkitPro/wut) 1.9.2 (the Wii U SDK: coreinit, GX2, VPAD, AX, WHB...) | devkitPro | zlib |
| devkitPPC runtime (newlib, libgcc) | devkitPro | newlib's licences; libgcc under the GCC Runtime Library Exception |

Portions of this software are copyright © 2025 The FreeType Project (https://freetype.org). All rights reserved.

## Used as a reference, not shipped

- [green-nx](https://github.com/rmrf404/green-nx) (rmrf404, GPL-3.0), an Xbox Cloud Gaming client for the Nintendo
  Switch: GreenU follows its xCloud protocol (sign-in, sessions, data channels and their messages) and uses the
  same Microsoft client ID. GreenU's code is written anew in C; `tools/xcloud_restest.py` follows green-nx's
  protocol in Python.
- [moonlight-wiiu](https://github.com/GaryOderNichts/moonlight-wiiu) (GPL-3.0): how it sets up the Wii U's H.264
  decoder and GX2.

## Tools for the PC (not shipped)

`tools/rtc_loopback.py` and `tools/xcloud_restest.py` use [aiortc](https://github.com/aiortc/aiortc) and
[PyAV](https://github.com/PyAV-Org/PyAV); `tools/arte/hacer_arte.py` uses [Pillow](https://python-pillow.org) and
the Aileron font that comes with it ([dotcolon.net](https://dotcolon.net/fonts/aileron)). Install them separately.

## Trademarks

Xbox, Xbox Cloud Gaming and Game Pass are trademarks of Microsoft. Wii U and Wii U GamePad are trademarks of
Nintendo. GreenU is not affiliated with, endorsed by or supported by Microsoft or Nintendo.
