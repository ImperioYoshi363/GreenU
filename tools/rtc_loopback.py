"""Par WebRTC local (aiortc) que hace de servidor de xCloud para probar el nucleo WebRTC de GreenU en la PC,
sin tocar xCloud: contesta la oferta de tools/rtc_pc/rtc_prueba.exe como lo haria el servidor (DTLS servidor,
canales de datos, HandshakeAck) y le manda un video H.264 ya codificado (por ejemplo la captura de xCloud), audio
Opus (un tono de 440 Hz a la izquierda y 660 Hz a la derecha) y cada 2 s un reporte de vibracion por el canal input.

  python -I rtc_loopback.py CARPETA VIDEO.h264 [segundos] [cuadros por segundo, 60 si no se dice]

Espera CARPETA/oferta.sdp, escribe CARPETA/respuesta.sdp y al final cuenta los cuadros decodificables de
CARPETA/salida.h264 (lo que armo rtc_prueba.exe) y, si stream_prueba.exe grabo CARPETA/salida.wav, revisa el audio:
frecuencia de cada canal, silencios y saltos (cortes) en la onda.
"""
import asyncio
import inspect
import array
import json
import math
import os
import struct
import sys
import time
import wave

import re
from fractions import Fraction

import av
from aiortc import RTCConfiguration, RTCPeerConnection, RTCSessionDescription, rtcrtpsender
from aiortc.mediastreams import MediaStreamTrack

# aiortc guarda solo 128 paquetes para reenviar por NACK: un cuadro de 1080p (y mas un IDR, 200+ paquetes que salen
# de golpe) ya es mas que eso, y los primeros paquetes se olvidan antes de que llegue su NACK. libwebrtc (el
# servidor de xCloud) guarda miles; con esto la prueba se le parece.
rtcrtpsender.RTP_HISTORY_SIZE = 4096

stats ={"texto": 0, "binario": 0, "mandos": 0, "seq_huecos": 0, "rtcp": {}, "ultimo_seq": None, "vibraciones": 0}


def leer_aus(ruta):
    """Parte un .h264 Annex B en unidades de acceso (un corte por cuadro, como manda xCloud)."""
    with open(ruta, "rb") as f:
        data = f.read()
    pos = [m.start() for m in re.finditer(b"\x00\x00\x01", data)]
    aus, cur = [], b""
    for k, s in enumerate(pos):
        fin = pos[k + 1] if k + 1 < len(pos) else len(data)
        nal = data[s + 3:fin].rstrip(b"\x00")
        if not nal:
            continue
        cur += b"\x00\x00\x00\x01" + nal
        if nal[0] & 0x1F in (1, 5):
            aus.append(cur)
            cur = b""
    return aus


def es_idr(au):
    return any(au[m.end()] & 0x1F == 5 for m in re.finditer(b"\x00\x00\x01", au) if m.end() < len(au))


pista_global = None


class PistaH264(MediaStreamTrack):
    """Manda las unidades de acceso tal cual (sin recodificar), a 60 por segundo, con marca de tiempo de 90 kHz."""
    kind = "video"

    def __init__(self, ruta, fps=60):
        super().__init__()
        self.aus = leer_aus(ruta)
        self.idr = [k for k, au in enumerate(self.aus) if es_idr(au)]
        self.fps = fps
        self.i = 0          # cuadros mandados (da el tiempo)
        self.k = 0          # posicion en el archivo
        self.t0 = None
        self.saltos = 0
        self.ultimo_salto = 0.0
        print(f"[py] video: {len(self.aus)} cuadros ({len(self.idr)} IDR) en {ruta}", flush=True)

    def pli(self):
        """Como un codificador real ante un PLI: el siguiente cuadro sale IDR (aqui, se salta al siguiente IDR del
        archivo). Ignora los PLI que llegan poco despues de un salto, mientras el IDR va en camino."""
        ahora = time.time()
        if not self.idr or ahora - self.ultimo_salto < 0.3:
            return
        self.ultimo_salto = ahora
        pos = self.k % len(self.aus)
        sig = next((x for x in self.idr if x > pos), self.idr[0] + len(self.aus))
        self.k += sig - pos
        self.saltos += 1

    async def recv(self):
        if self.t0 is None:
            self.t0 = time.time()
        espera = self.t0 + self.i / self.fps - time.time()
        if espera > 0:
            await asyncio.sleep(espera)
        p = av.Packet(self.aus[self.k % len(self.aus)])
        p.pts = self.i * (90000 // self.fps)
        p.time_base = Fraction(1, 90000)
        self.i += 1
        self.k += 1
        return p


class PistaTono(MediaStreamTrack):
    """Audio de prueba: 440 Hz a la izquierda y 660 Hz a la derecha, cuadros de 20 ms a 48 kHz (aiortc lo pasa a
    Opus). Un segundo exacto tiene ciclos enteros de los dos tonos, asi que la tabla se repite sin costuras."""
    kind = "audio"
    AMPLITUD = 12000

    def __init__(self):
        super().__init__()
        tabla = bytearray(48000 * 4)
        for k in range(48000):
            struct.pack_into("<hh", tabla, k * 4, round(self.AMPLITUD * math.sin(2 * math.pi * 440 * k / 48000)),
                             round(self.AMPLITUD * math.sin(2 * math.pi * 660 * k / 48000)))
        self.tabla = bytes(tabla)
        self.i = 0
        self.t0 = None

    async def recv(self):
        if self.t0 is None:
            self.t0 = time.time()
        espera = self.t0 + self.i * 0.02 - time.time()
        if espera > 0:
            await asyncio.sleep(espera)
        base = self.i * 960
        k = (base % 48000) * 4
        fr = av.AudioFrame(format="s16", layout="stereo", samples=960)
        fr.planes[0].update(self.tabla[k:k + 960 * 4])
        fr.sample_rate = 48000
        fr.pts = base
        fr.time_base = Fraction(1, 48000)
        self.i += 1
        return fr


async def mandar_vibraciones(ch):
    """Como el servidor: reportes tipo 128 (motores 40 % y 80 %, 300 ms) por el canal input."""
    await asyncio.sleep(2)
    while ch.readyState == "open":
        ch.send(bytes([128, 0, 0, 0, 40, 80, 0, 0]) + struct.pack("<HHB", 300, 0, 0))
        stats["vibraciones"] += 1
        await asyncio.sleep(2)


def revisar_wav(ruta):
    """Lo que 'sono' en stream_prueba.exe: frecuencia de cada canal, silencios (ambos canales en 0 por 2 ms o mas,
    despues de que empezo el audio) y saltos (de una muestra a la siguiente mas de lo que puede cambiar un seno de
    660 Hz con esta amplitud, con margen por la compresion de Opus)."""
    with wave.open(ruta, "rb") as w:
        n = w.getnframes()
        datos = array.array("h", w.readframes(n))
    if sys.byteorder != "little":
        datos.byteswap()
    izq, der = datos[0::2], datos[1::2]
    ini = next((k for k in range(n) if izq[k] or der[k]), None)
    if ini is None:
        print(f"[py] salida.wav: {n / 48000:.1f} s, TODO EN SILENCIO", flush=True)
        return
    fin = max(k for k in range(n - 1, ini - 1, -1) if izq[k] or der[k]) + 1
    silencios = silencio_ms = 0
    k = ini
    while k < fin:
        if izq[k] == 0 and der[k] == 0:
            j = k
            while j < fin and izq[j] == 0 and der[j] == 0:
                j += 1
            if j - k >= 96:
                silencios += 1
                silencio_ms += (j - k) / 48
            k = j
        else:
            k += 1
    limite = 2.5 * PistaTono.AMPLITUD * 2 * math.pi * 660 / 48000
    res = []
    for nombre, c, f in (("izquierda", izq, 440), ("derecha", der, 660)):
        cruces = sum(1 for k in range(ini + 1, fin) if c[k - 1] < 0 <= c[k])
        saltos = sum(1 for k in range(ini + 1, fin) if abs(c[k] - c[k - 1]) > limite)
        pico = max(abs(x) for x in c[ini:fin])
        res.append(f"{nombre} {cruces / ((fin - ini) / 48000):.1f} Hz (se mando {f}), pico {pico}, {saltos} saltos")
    print(f"[py] salida.wav: {n / 48000:.1f} s grabados, audio desde {ini / 48000:.2f} s hasta {fin / 48000:.2f} s; "
          f"{'; '.join(res)}; {silencios} silencios ({silencio_ms:.0f} ms)", flush=True)


def contar_rtcp():
    """Cuenta el RTCP que el sender de video recibe de GreenU (RR, PLI, NACK, REMB)."""
    orig = rtcrtpsender.RTCRtpSender._handle_rtcp_packet

    def nombre(p):
        n = type(p).__name__.replace("Rtcp", "").replace("Packet", "")
        fmt = getattr(p, "fmt", None)
        return f"{n}/fmt{fmt}" if fmt is not None else n

    def contar(packet):
        k = nombre(packet)
        stats["rtcp"][k] = stats["rtcp"].get(k, 0) + 1
        if k == "Psfb/fmt1" and pista_global is not None:
            pista_global.pli()

    if inspect.iscoroutinefunction(orig):
        async def hook(self, packet):
            contar(packet)
            return await orig(self, packet)
    else:
        def hook(self, packet):
            contar(packet)
            return orig(self, packet)
    rtcrtpsender.RTCRtpSender._handle_rtcp_packet = hook


async def main():
    carpeta, video = sys.argv[1], sys.argv[2]
    dur = float(sys.argv[3]) if len(sys.argv) > 3 else 25.0
    fps = int(sys.argv[4]) if len(sys.argv) > 4 else 60
    contar_rtcp()
    of = os.path.join(carpeta, "oferta.sdp")
    t0 = time.time()
    while not os.path.exists(of):
        if time.time() - t0 > 120:
            sys.exit("[py] no llego la oferta")
        await asyncio.sleep(0.1)
    await asyncio.sleep(0.2)
    with open(of, newline="") as f:
        offer = f.read()
    print(f"[py] oferta de {len(offer)} bytes", flush=True)

    pc = RTCPeerConnection(RTCConfiguration(iceServers=[]))

    @pc.on("connectionstatechange")
    def _():
        print(f"[py] conexion: {pc.connectionState}", flush=True)

    @pc.on("datachannel")
    def on_dc(ch):
        print(f"[py] canal '{ch.label}' protocolo '{ch.protocol}' id {ch.id} ordenado {ch.ordered}", flush=True)
        if ch.label == "input":
            asyncio.ensure_future(mandar_vibraciones(ch))

        @ch.on("message")
        def on_msg(m):
            if isinstance(m, str):
                stats["texto"] += 1
                print(f"[py] {ch.label} <- {m[:200]}", flush=True)
                if ch.label == "message" and '"Handshake"' in m:
                    ch.send(json.dumps({"type": "HandshakeAck", "version": "messageV1", "id": "prueba", "cv": "0"}))
                    print("[py] HandshakeAck mandado", flush=True)
                return
            stats["binario"] += 1
            if len(m) >= 6:
                kind, seq = struct.unpack_from("<HI", m)
                last = stats["ultimo_seq"]
                if last is not None and seq != last + 1:
                    stats["seq_huecos"] += 1
                stats["ultimo_seq"] = seq
                if kind == 8:
                    print(f"[py] input <- metadatos seq {seq} ({len(m)} bytes)", flush=True)
                elif kind == 2 and len(m) >= 38:
                    stats["mandos"] += 1
                    ms, n, idx, botones, lx, ly, rx, ry, lt, rt, uid = struct.unpack_from("<dBBHhhhhHHI", m, 6)
                    if stats["mandos"] <= 3 or stats["mandos"] % 50 == 0:
                        print(f"[py] input <- mando seq {seq} t {ms:.0f} ms botones {botones} ejes {lx},{ly},{rx},{ry}"
                              f" gatillos {lt},{rt} fin {m[34:38].hex()}", flush=True)

    global pista_global
    await pc.setRemoteDescription(RTCSessionDescription(offer, "offer"))
    pista = pista_global = PistaH264(video, fps)
    pc.addTrack(pista)
    tono = PistaTono()
    pc.addTrack(tono)
    answer = await pc.createAnswer()
    await pc.setLocalDescription(answer)
    tmp = os.path.join(carpeta, "respuesta.tmp")
    with open(tmp, "w", newline="") as f:
        f.write(pc.localDescription.sdp)
    os.replace(tmp, os.path.join(carpeta, "respuesta.sdp"))
    for ln in pc.localDescription.sdp.split("\r\n"):
        if ln.startswith(("m=", "a=setup", "a=ice-lite", "a=rtpmap", "a=candidate", "a=ssrc")) and "cname" not in ln:
            print(f"[py] respuesta: {ln}", flush=True)

    await asyncio.sleep(dur)
    print(f"[py] RESUMEN: {stats['texto']} mensajes de texto, {stats['binario']} binarios ({stats['mandos']} mandos, "
          f"{stats['seq_huecos']} huecos de secuencia), RTCP recibido {stats['rtcp']}, {stats['vibraciones']} vibraciones "
          f"mandadas", flush=True)
    await pc.close()

    print(f"[py] cuadros mandados: {pista.i} ({pista.saltos} saltos a un IDR por PLI), audio {tono.i} cuadros de "
          f"20 ms", flush=True)
    await asyncio.sleep(1.5)  # que rtc_prueba.exe termine de escribir
    salida = os.path.join(carpeta, "salida.h264")
    if os.path.exists(salida) and os.path.getsize(salida) > 0:
        n = malos = 0
        tam = None
        c = av.open(salida, format="h264")
        try:
            for pkt in c.demux(video=0):
                try:
                    for fr in pkt.decode():
                        n += 1
                        tam = (fr.width, fr.height)
                except av.error.FFmpegError:
                    malos += 1
        finally:
            c.close()
        print(f"[py] salida.h264: {os.path.getsize(salida)} bytes, {n} cuadros decodificados {tam}, "
              f"{malos} paquetes con error", flush=True)
    wav = os.path.join(carpeta, "salida.wav")
    if os.path.exists(wav) and os.path.getsize(wav) > 44:
        revisar_wav(wav)


asyncio.run(main())
