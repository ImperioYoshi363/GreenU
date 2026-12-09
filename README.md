# GreenU

Xbox Cloud Gaming on the Wii U. GreenU is a homebrew app for [Aroma](https://aroma.foryour.cafe) that plays
your Xbox cloud games on the TV and the Wii U GamePad at the same time, with the GamePad or a Wii U Pro Controller as an Xbox controller.

*Español: [LEEME.md](LEEME.md)*

- 720p at 60 fps, decoded by the console's own H.264 decoder
- Sound and rumble
- Wii U Pro Controllers (up to 4) work like the GamePad, rumble included
- Your games as a grid of box covers, a search with an on-screen keyboard, touch screen support
- English, Español, Português and Français (it starts in the console's language)
- Sign in with a code on your phone or computer: no password typed on the console

## What you need

- A Wii U with Aroma
- A Microsoft account. GreenU plays what your account can already play in the cloud: free-to-play games such as
  Fortnite need no subscription; the rest needs a Game Pass plan that includes cloud gaming.

## Install

1. Download `greenu.wuhb` from [Releases](../../releases) and copy it to `SD:/wiiu/apps/` on the SD card.
2. Open GreenU from the Wii U Menu.
3. The first time, open the page it shows (microsoft.com/link) on your phone or computer and type the code.
4. Recommended: set the console's TV output to 720p (System Settings > TV), since the game arrives in 720p.

## Controls

In the game list (GamePad or Pro Controller, same buttons):

| Button | Does |
| --- | --- |
| D-pad / stick, or touch | choose a game (touch the chosen cover again to play it) |
| A | play |
| Y | search |
| B | clear the search |
| L / R | switch between cloud games and your consoles (if the account has an Xbox) |
| + | Options: language, region, refresh the list, sign out |

**Remote play from your own Xbox:** if the account has an Xbox with remote features turned on (Settings > Devices &
connections > Remote features), L / R switches to **Your consoles**; A connects and plays whatever is open on it. The
Xbox has to be on or asleep (an asleep one is woken up, which can take a minute). It does not depend on the country:
if Xbox Cloud Gaming does not let the account in but it has an Xbox, GreenU opens straight on your consoles. Same
protocol as green-nx's remote play. *Not tested on a console yet.*

While playing, the GamePad (and any Pro Controller) is an Xbox controller by position: the bottom button (Wii U B) is Xbox A, the right one
(A) is B, the left one (Y) is X and the top one (X) is Y; L/R are LB/RB, ZL/ZR the triggers, + is Menu and − is
View. **Hold − and + to leave the game.** Touch the GamePad screen to show the connection's numbers.

## Good to know

- 720p is the most the console can do at 60 fps: its decoder takes ~18 ms per 1080p frame.
- The Wii U only has 2.4 GHz Wi-Fi. If the picture stutters, a less busy network (or a USB network adapter
  the Wii U supports) helps.
- Microsoft may make you wait for a free cloud console, and free-to-play games may show an ad first.
- Living in a country without Xbox Cloud Gaming? **Options > Region** makes Xbox see your connection as coming
  from the United States, Brazil, Japan, South Korea or Poland (the same trick green-nx and Better xCloud use).
  Pick the closest one: the game runs on a server in that region, so a far one adds lag. Use it at your own risk.
- GreenU keeps its files in `SD:/wiiu/greenu/`: `cuenta.json` is your signed-in session (**keep it private**: it
  lets whoever has it use your account; Options > Sign out deletes it), `ajustes.txt` the language and region,
  `caratulas/` the covers, and `salida.txt` the steps of the last time the app closed (if the console ever
  hangs when closing GreenU, that file shows where).

## Build

With [devkitPro](https://devkitpro.org) (wut, wiiu-dev, ppc-libopus, ppc-freetype, ppc-zlib, ppc-brotli):

    make -C wiiu/greenu

GreenU uses its own Mbed TLS 2.28.8 (with DTLS-SRTP) and curl 8.7.1 built against it; they are already built in
`wiiu/libs/wiiu` (and `wiiu/libs/pc` for the PC tests). To build them again, unpack mbedtls-2.28.8 into
`wiiu/libs/src/` (and `wiiu/libs/src-pc/`), apply `wiiu/libs/parches/mbedtls-2.28.8-wiiu.patch` (or `-pc.patch`)
with `git apply -p1` from there, and run `wiiu/libs/build_wiiu.sh`.

## How it works

- `wiiu/greenu/source/xcloud.c`: Microsoft sign-in, the game list and xCloud sessions (curl + Mbed TLS).
- `wiiu/greenu/source/rtc/`: a small WebRTC of its own: STUN/ICE, DTLS-SRTP, SCTP data channels, a jitter
  buffer with NACK.
- `stream.c` (video and controller), `audio.c` (Opus through AX), `gpu.c` / `texto.c` (GX2 and the system font),
  `caratulas.c` / `imagen.c` (covers), `idioma.c` (translations), `main.c` (screens and buttons).
- `tools/rtc_pc/` builds the WebRTC core, `stream.c`, `audio.c` and `imagen.c` for the PC, to test them against
  `tools/rtc_loopback.py`, a local WebRTC server that behaves like xCloud.
- `wiiu/hola` and `wiiu/reproductor` are the first test apps (network, and the H.264 decoder).

The comments in the code are in Spanish.

## Thanks

[green-nx](https://github.com/rmrf404/green-nx), the Xbox Cloud Gaming client for the Switch, whose xCloud
protocol GreenU follows, and [moonlight-wiiu](https://github.com/GaryOderNichts/moonlight-wiiu), whose video
shader GreenU uses. More in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Licence

GPL-3.0-or-later ([LICENSE](LICENSE)). The other software inside: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

GreenU is an unofficial, non-commercial hobby project, provided as is. It is not affiliated with, endorsed by or
supported by Microsoft or Nintendo. Xbox, Xbox Cloud Gaming and Game Pass are trademarks of Microsoft; Wii U is a
trademark of Nintendo.
