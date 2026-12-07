"""xcloud_restest: does Xbox Cloud Gaming send a picture small enough for the Wii U GamePad (854x480)?

A minimal xCloud client for the PC (protocol as in green-nx, GPL-3.0, https://github.com/rmrf404/green-nx): it
signs in, starts a cloud session with a chosen set of "what this device can show" values, receives the video and
logs the size of every decoded picture, the frame rate and the bit rate. Nothing is shown; the game just runs.

  python xcloud_restest.py login                     # device code: open the page it prints and type the code
  python xcloud_restest.py titles [--buscar halo]    # cloud titles you can play, with their titleId
  python xcloud_restest.py test --title ID --preset 720
  python xcloud_restest.py test --title ID --preset 480
  python xcloud_restest.py test --title ID --preset 480min   (plus 480low/480auto; see PRESETS)
  python xcloud_restest.py test --title ID --preset 720 --seconds 60 --h264 xcloud.h264
      (also saves the H.264 video as received, from the first keyframe on, for the Wii U player)

Needs: pip install aiortc (brings PyAV, which decodes the H.264).
The sign-in token is kept in %LOCALAPPDATA%\\wup-greenu\\xcloud_token.json (outside the project).
"""
import argparse, asyncio, ipaddress, json, os, struct, sys, threading, time, urllib.error, urllib.parse, \
    urllib.request, uuid

CLIENT_ID = "1f907974-e22b-4810-a9de-d9647380c97e"
SCOPE = "xboxlive.signin openid profile offline_access"
STORE = os.path.join(os.environ.get("LOCALAPPDATA", os.path.expanduser("~")), "wup-greenu")
TOKEN_FILE = os.path.join(STORE, "xcloud_token.json")
LOCALE = "es-MX"
# the gateway in front of gssv answers 403 to urllib's own User-Agent
UA = ("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
      "Chrome/140.0.0.0 Safari/537.36")

# what the client claims: device-info size/os, capabilities (fps too), SDP max-fs/max-mbps, alias sent on the
# control channel. fps is 60 unless a preset says otherwise.
PRESETS = {
    # green-nx's 720p tier, sent as-is ("proven accepted"): the control run
    "720":     dict(w=1280, h=720, kbps=10000, os="android", maxfs=3600, maxmbps=108000, alias="720"),
    # the pad's size everywhere: device info, capabilities, dimensions, and decoder limits 854x480 (54x30 = 1620 MBs)
    "480":     dict(w=854, h=480, kbps=4000, os="android", maxfs=1620, maxmbps=97200, alias="Auto"),
    # same, but the decoder limit only (device info and capabilities stay 720p): does the SDP alone matter?
    "480sdp":  dict(w=1280, h=720, kbps=10000, os="android", maxfs=1620, maxmbps=97200, alias="720"),
    # same as 480 but with the alias "720" (in case "Auto" is refused)
    "480a720": dict(w=854, h=480, kbps=4000, os="android", maxfs=1620, maxmbps=97200, alias="720"),
    # 480 with a low bit rate: does the server scale down when the bandwidth is small?
    "480low":  dict(w=854, h=480, kbps=1500, os="android", maxfs=1620, maxmbps=97200, alias="Auto"),
    # 640x360: is there anything below 480?
    "360":     dict(w=640, h=360, kbps=1500, os="android", maxfs=920, maxmbps=55200, alias="Auto"),
    # GreenU's "1080p 30 fps" choice: green-nx's 1080p recipe (os windows, 1920x1080, max-fs 8160) but asking for
    # 30 fps (capabilities and max-mbps = 8160 x 30). The console decodes 1080p in 18-20 ms, so 60 fps can't keep up:
    # does xCloud really send 30?
    "1080p30": dict(w=1920, h=1080, kbps=12000, os="windows", maxfs=8160, maxmbps=244800, alias="1080", fps=30),
    # the same at 60 fps, exactly like green-nx (for comparison)
    "1080p60": dict(w=1920, h=1080, kbps=20000, os="windows", maxfs=8160, maxmbps=489600, alias="1080", fps=60),
}


# ---------------------------------------------------------------- HTTP

def http(method, url, body=None, headers=None, form=False, timeout=20):
    """-> (status, parsed JSON or text or None)"""
    h = {"User-Agent": UA, "Accept-Language": "es-MX,es;q=0.9"}
    if "xboxlive.com" in url:
        h.update({"Origin": "https://www.xbox.com", "Referer": "https://www.xbox.com/"})
    h.update(headers or {})
    data = None
    if body is not None:
        if form:
            data = urllib.parse.urlencode(body).encode()
            h.setdefault("Content-Type", "application/x-www-form-urlencoded")
        else:
            data = json.dumps(body, separators=(",", ":")).encode()
            h.setdefault("Content-Type", "application/json")
    req = urllib.request.Request(url, data=data, headers=h, method=method)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            st, raw = r.status, r.read()
    except urllib.error.HTTPError as e:
        st, raw = e.code, e.read()
    if not raw:
        return st, None
    try:
        return st, json.loads(raw)
    except ValueError:
        return st, raw.decode("utf-8", "replace")


def need(st, js, what):
    if st >= 300:
        sys.exit(f"[ERROR] {what}: HTTP {st}: {str(js)[:600]}")
    return js


# ---------------------------------------------------------------- sign-in

def save_rt(rt):
    os.makedirs(STORE, exist_ok=True)
    with open(TOKEN_FILE, "w") as f:
        json.dump({"refresh_token": rt}, f)


def cmd_login(_):
    st, js = http("POST", "https://login.microsoftonline.com/consumers/oauth2/v2.0/devicecode",
                  {"client_id": CLIENT_ID, "scope": SCOPE}, form=True)
    need(st, js, "devicecode")
    url = js.get("verification_uri_complete") or (
        js["verification_uri"] + "?otc=" + urllib.parse.quote(js["user_code"].replace("-", "").replace(" ", "")))
    print(f"\n  Abre {js['verification_uri']} y escribe el código:  {js['user_code']}")
    print(f"  (o directo: {url})\n  Esperando...", flush=True)
    interval, end = int(js.get("interval", 5)), time.time() + int(js.get("expires_in", 900))
    while time.time() < end:
        time.sleep(interval)
        st, t = http("POST", "https://login.microsoftonline.com/consumers/oauth2/v2.0/token",
                     {"grant_type": "urn:ietf:params:oauth:grant-type:device_code", "client_id": CLIENT_ID,
                      "device_code": js["device_code"]}, form=True)
        err = (t or {}).get("error") if isinstance(t, dict) else None
        if err in ("authorization_pending", "slow_down"):
            interval += 5 if err == "slow_down" else 0
            continue
        if err:
            sys.exit(f"[ERROR] inicio de sesión: {err}")
        save_rt(t["refresh_token"])
        print(f"  Listo: sesión guardada en {TOKEN_FILE}")
        return
    sys.exit("[ERROR] el código expiró")


def refresh():
    try:
        rt = json.load(open(TOKEN_FILE))["refresh_token"]
    except (OSError, KeyError, ValueError):
        sys.exit("[ERROR] primero: python xcloud_restest.py login")
    st, t = http("POST", "https://login.microsoftonline.com/consumers/oauth2/v2.0/token",
                 {"client_id": CLIENT_ID, "grant_type": "refresh_token", "refresh_token": rt, "scope": SCOPE},
                 form=True)
    need(st, t, "refresh (si dice invalid_grant: vuelve a hacer login)")
    save_rt(t["refresh_token"])
    return t["access_token"], t["refresh_token"]


def passport(rt):
    st, t = http("POST", "https://login.live.com/oauth20_token.srf",
                 {"client_id": CLIENT_ID,
                  "scope": "service::http://Passport.NET/purpose::PURPOSE_XBOX_CLOUD_CONSOLE_TRANSFER_TOKEN",
                  "grant_type": "refresh_token", "refresh_token": rt}, form=True)
    need(st, t, "passport token")
    if t.get("refresh_token"):
        save_rt(t["refresh_token"])
    return t["access_token"]


def gssv_login():
    access, rt = refresh()
    xh = {"x-xbl-contract-version": "1"}
    st, u = http("POST", "https://user.auth.xboxlive.com/user/authenticate",
                 {"Properties": {"AuthMethod": "RPS", "RpsTicket": "d=" + access, "SiteName": "user.auth.xboxlive.com"},
                  "RelyingParty": "http://auth.xboxlive.com", "TokenType": "JWT"}, xh)
    need(st, u, "XBL")
    st, x = http("POST", "https://xsts.auth.xboxlive.com/xsts/authorize",
                 {"Properties": {"SandboxId": "RETAIL", "UserTokens": [u["Token"]]},
                  "RelyingParty": "http://gssv.xboxlive.com/", "TokenType": "JWT"}, xh)
    need(st, x, "XSTS (si falla con 401: la cuenta no tiene perfil de Xbox)")
    st, g = http("POST", "https://xgpuweb.gssv-play-prod.xboxlive.com/v2/login/user",
                 {"token": x["Token"], "offeringId": "xgpuweb"}, {"x-gssv-client": "XboxComBrowser"})
    need(st, g, "GSSV login")
    regions = g.get("offeringSettings", {}).get("regions", [])
    reg = next((r for r in regions if r.get("isDefault")), None)
    if not reg:
        sys.exit("[ERROR] GSSV: ninguna región por defecto (¿xCloud no disponible en el país?)")
    print(f"[auth] región {reg.get('name')} -> {reg['baseUri']}")
    return g["gsToken"], reg["baseUri"].rstrip("/"), rt


def device_info(p):
    return json.dumps({
        "appInfo": {"env": {"clientAppId": "www.xbox.com", "clientAppType": "browser", "clientAppVersion": "26.1.97",
                            "clientSdkVersion": "10.3.7", "httpEnvironment": "prod", "sdkInstallId": ""}},
        "dev": {"hw": {"make": "Microsoft", "model": "unknown", "sdktype": "web"},
                "os": {"name": p["os"], "ver": "22631.2715", "platform": "desktop"},
                "displayInfo": {"dimensions": {"widthInPixels": p["w"], "heightInPixels": p["h"]},
                                "pixelDensity": {"dpiX": 1, "dpiY": 1}},
                "browser": {"browserName": "chrome", "browserVersion": "140.0.3485.54"}}}, separators=(",", ":"))


def gs_headers(gs, p):
    return {"Accept": "application/json", "X-Gssv-Client": "XboxComBrowser", "X-MS-Device-Info": device_info(p),
            "Authorization": "Bearer " + gs}


# ---------------------------------------------------------------- titles

def cmd_titles(a):
    gs, host, _ = gssv_login()
    st, js = http("GET", host + "/v2/titles", headers=gs_headers(gs, PRESETS["720"]))
    need(st, js, "titles")
    res = js.get("results", [])
    ids = [r.get("details", {}).get("productId", "") for r in res]
    names = {}
    for i in range(0, len(ids), 20):
        chunk = [x for x in ids[i:i + 20] if x]
        if not chunk:
            continue
        st, c = http("GET", "https://displaycatalog.mp.microsoft.com/v7.0/products?bigIds=" + ",".join(chunk) +
                     "&market=MX&languages=es-MX&fieldsTemplate=Details")
        for p in (c or {}).get("Products", []) if st < 300 else []:
            lp = p.get("LocalizedProperties") or [{}]
            names[p.get("ProductId", "").lower()] = lp[0].get("ProductTitle", "")
    rows = []
    for r in res:
        d = r.get("details", {})
        name = names.get(d.get("productId", "").lower(), "?")
        if a.buscar and a.buscar.lower() not in name.lower():
            continue
        rows.append((name, r.get("titleId"), d.get("hasEntitlement"), ",".join(d.get("programs") or [])))
    rows.sort()
    for n, t, e, pr in rows:
        print(f"  {t:<14} {'ok ' if e else 'no '} {pr:<22} {n}")
    print(f"[titles] {len(rows)} de {len(res)} (ok = la cuenta puede jugarlo)")


# ---------------------------------------------------------------- SDP and ICE helpers

def munge_offer(sdp, p):
    out, h264 = [], set()
    for ln in sdp.split("\r\n"):
        if ln.startswith("a=rtpmap:") and "H264/90000" in ln:
            h264.add(ln[9:].split(" ")[0])
    for ln in sdp.split("\r\n"):
        if ln.startswith("a=fmtp:") and ln[7:].split(" ")[0] in h264:
            parts = [x for x in ln.split(" ", 1)[1].split(";") if not x.startswith(("max-fs=", "max-mbps="))]
            ln = ln.split(" ", 1)[0] + " " + ";".join(parts + [f"max-fs={p['maxfs']}", f"max-mbps={p['maxmbps']}"])
        if "useinbandfec=1" in ln and "stereo=1" not in ln:
            ln = ln.replace("useinbandfec=1", "useinbandfec=1;stereo=1")
        out.append(ln)
    return "\r\n".join(out)


def remote_candidates(items):
    """server ICE answer items -> list of 'candidate:...' lines (Teredo IPv6 turned into IPv4, plus port 9002)"""
    out, n = [], 20
    for it in items:
        if isinstance(it, str):
            try:
                it = json.loads(it)
            except ValueError:
                it = {"candidate": it}
        c = (it.get("candidate") if isinstance(it, dict) else "") or ""
        c = c[2:] if c.startswith("a=") else c
        if not c.startswith("candidate:"):
            continue
        f = c.split()
        if len(f) < 8:
            continue
        addr = f[4]
        try:
            ip = ipaddress.ip_address(addr)
        except ValueError:
            continue
        if ip.version == 4:
            out.append(c)
        elif ip.teredo:
            client = ip.teredo[1]
            port = (~int(ip.exploded.split(":")[5], 16)) & 0xFFFF
            for pt in (port, 9002):
                out.append(f"candidate:{n} 1 UDP 1 {client} {pt} typ host")
                n += 1
    return out


def add_candidates_to_answer(sdp, cands):
    out = []
    for ln in sdp.split("\r\n"):
        if ln.startswith("a=candidate:") or ln == "a=end-of-candidates":
            continue
        out.append(ln)
        if ln.startswith("a=mid:"):
            out += ["a=" + c for c in cands] + ["a=end-of-candidates"]
    return "\r\n".join(out)


# ---------------------------------------------------------------- the test

class H264Dump:
    """Writes the H.264 access units aiortc reassembles from RTP (Annex B, 4-byte start codes) to a file, from the
    first keyframe (IDR) on, with SPS/PPS in front of it, so the file plays on its own (ffplay, the Wii U player)."""

    START = b"\x00\x00\x00\x01"

    def __init__(self, path):
        self.path, self.f = path, open(path, "wb")
        self.lock = threading.Lock()   # aiortc decodes in a thread of its own
        self.sps = self.pps = None
        self.started = False
        self.frames = self.idr = self.bytes = self.biggest = 0

    def add(self, au):
        nals = [n for n in au.split(self.START) if n]
        types = [n[0] & 0x1F for n in nals]
        for n, t in zip(nals, types):
            if t == 7:
                self.sps = n
            elif t == 8:
                self.pps = n
        with self.lock:
            if not self.f:
                return
            if not self.started:
                if 5 not in types or not (self.sps and self.pps):
                    return
                self.started = True
                if 7 not in types:
                    au = self.START + self.sps + self.START + self.pps + au
                print(f"[h264] primer cuadro clave: guardando en {self.path}", flush=True)
            self.f.write(au)
            self.frames += 1
            self.idr += 5 in types
            self.bytes += len(au)
            self.biggest = max(self.biggest, len(au))

    def close(self):
        with self.lock:
            f, self.f = self.f, None
        if f:
            f.close()
            print(f"[h264] {self.frames} cuadros ({self.idr} clave), {self.bytes / 1e6:.1f} MB, el mayor "
                  f"{self.biggest / 1024:.0f} KB -> {self.path}")


def hook_h264_dump(dump):
    """Sees every access unit just before aiortc decodes it."""
    from aiortc.codecs import h264 as aiortc_h264
    original = aiortc_h264.H264Decoder.decode

    def decode(self, encoded_frame):
        try:
            dump.add(encoded_frame.data)
        except Exception as e:
            print(f"[h264] error al guardar: {e}", flush=True)
        return original(self, encoded_frame)

    aiortc_h264.H264Decoder.decode = decode


async def cmd_test_async(a):
    from aiortc import RTCPeerConnection, RTCSessionDescription, RTCConfiguration, RTCIceServer
    from aiortc.rtcrtpreceiver import RTCRtpReceiver

    dump = None
    if a.h264:
        dump = H264Dump(a.h264)
        hook_h264_dump(dump)

    p = dict(PRESETS[a.preset])
    p.setdefault("fps", 60)
    for k in ("w", "h", "kbps", "maxfs", "maxmbps", "fps"):
        if getattr(a, k) is not None:
            p[k] = getattr(a, k)
    if a.alias:
        p["alias"] = a.alias
    print(f"[test] preset {a.preset}: {p}")

    gs, host, rt = await asyncio.to_thread(gssv_login)
    H = gs_headers(gs, p)

    def call(method, path, body=None):
        return http(method, host + path, body, H)

    # leftover sessions from a crashed run hold the slot
    st, act = await asyncio.to_thread(call, "GET", "/v5/sessions/cloud/active")
    for s in (act if isinstance(act, list) else (act or {}).get("results", []) if isinstance(act, dict) else []):
        path = isinstance(s, dict) and (s.get("sessionPath") or s.get("path"))
        if path:
            await asyncio.to_thread(call, "DELETE", "/" + path.lstrip("/"))
            print(f"[test] borrada sesión vieja {path}")

    body = {"clientSessionId": "", "titleId": a.title, "systemUpdateGroup": "",
            "settings": {"nanoVersion": "V3;WebrtcTransport.dll", "enableOptionalDataCollection": False,
                         "enableTextToSpeech": False, "highContrast": 0, "locale": LOCALE, "useIceConnection": False,
                         "timezoneOffsetMinutes": -360, "sdkType": "web", "osName": p["os"]},
            "serverId": "", "fallbackRegionNames": []}
    st, js = await asyncio.to_thread(call, "POST", "/v5/sessions/cloud/play", body)
    need(st, js, "cloud/play")
    sp = "/" + js["sessionPath"].lstrip("/")
    print(f"[test] sesión {sp}")

    pc = None
    stats = {"frames": 0, "sizes": {}, "first": None, "last": None, "bytes0": None}
    try:
        connected, t0 = False, time.time()
        while True:
            st, s = await asyncio.to_thread(call, "GET", sp + "/state")
            state = (s or {}).get("state") if isinstance(s, dict) else None
            if state in ("Failed", "Error"):
                sys.exit(f"[ERROR] estado {state}: {json.dumps(s)[:600]}")
            if state == "ReadyToConnect" and not connected:
                tok = await asyncio.to_thread(passport, rt)
                st, r = await asyncio.to_thread(call, "POST", sp + "/connect", {"userToken": tok})
                need(st, r, "connect")
                connected = True
                print("[test] connect enviado")
            if state == "Provisioned":
                break
            if time.time() - t0 > 600:
                sys.exit("[ERROR] 10 min esperando la sesión")
            print(f"[test] estado {state} ({time.time() - t0:.0f} s)", flush=True)
            await asyncio.sleep(1.5 if state == "WaitingForResources" else 0.7)

        pc = RTCPeerConnection(RTCConfiguration([RTCIceServer("stun:stun.l.google.com:19302")]))
        pc.addTransceiver("audio", direction="recvonly")
        vt = pc.addTransceiver("video", direction="recvonly")
        vt.setCodecPreferences([c for c in RTCRtpReceiver.getCapabilities("video").codecs
                                if c.mimeType.lower() in ("video/h264", "video/rtx")])
        ch = {}
        for label, proto in (("control", "controlV1"), ("input", "1.0"), ("message", "messageV1"), ("chat", "chatV1")):
            ch[label] = pc.createDataChannel(label, ordered=True, protocol=proto)

        seq = [0]

        def input_packet(kind, payload):
            seq[0] += 1
            return struct.pack("<HI", kind, seq[0]) + payload

        def on_message(m):
            if isinstance(m, str) and '"HandshakeAck"' in m:
                print("[test] HandshakeAck: mandando configuración")
                ch["control"].send(json.dumps({"message": "authorizationRequest",
                                               "accessKey": "4BDB3609-C1F1-4195-9B37-FEFF45DA8B8E"}))
                ch["control"].send(json.dumps({"message": "gamepadChanged", "gamepadIndex": 0, "wasAdded": True}))
                ch["control"].send(json.dumps({"message": "userRequestedResolutionUpdate",
                                               "resolutionAlias": p["alias"]}))
                W, Hh, BR = p["w"], p["h"], p["kbps"]
                msgs = [("/streaming/systemUi/configuration", {"version": [0, 2, 0], "systemUis": []}),
                        ("/streaming/properties/clientappinstallidchanged",
                         {"clientAppInstallId": "c97d7ee0-73b2-4239-bf1d-9d805a338429"}),
                        ("/streaming/characteristics/orientationchanged", {"orientation": 0}),
                        ("/streaming/characteristics/touchinputenabledchanged", {"touchInputEnabled": False}),
                        ("/streaming/characteristics/clientdevicecapabilities",
                         {"supportsCustomResolution": True, "supportsHevc": False, "supportsHdr": False,
                          "supportsFps": p["fps"], "maxWidth": W, "maxHeight": Hh, "maxBitrateKbps": BR,
                          "video": {"width": W, "height": Hh, "maxWidth": W, "maxHeight": Hh, "maxBitrateKbps": BR}}),
                        ("/streaming/characteristics/dimensionschanged",
                         {"horizontal": W, "vertical": Hh, "preferredWidth": W, "preferredHeight": Hh,
                          "safeAreaLeft": 0, "safeAreaTop": 0, "safeAreaRight": W, "safeAreaBottom": Hh,
                          "supportsCustomResolution": True})]
                for i, (target, content) in enumerate(msgs):
                    ch["message"].send(json.dumps({"type": "Message", "content": json.dumps(content),
                                                   "id": f"5c5f2b40-0000-4000-8000-0000000{1000 + i}",
                                                   "target": target, "cv": ""}))
                ch["input"].send(input_packet(8, struct.pack("<dB", 0.0, 0)))
                ch["control"].send(json.dumps({"message": "videoKeyframeRequested", "ifrRequested": True}))
            elif isinstance(m, str):
                if "serverInitiatedDisconnect" in m:
                    print(f"[test] el servidor cerró: {m[:300]}")
                elif a.verbose:
                    print(f"[msg] {m[:300]}")

        ch["message"].on("message", on_message)
        ch["message"].on("open", lambda: ch["message"].send(json.dumps(
            {"type": "Handshake", "version": "messageV1", "id": str(uuid.uuid4()), "cv": "0"})))
        ch["control"].on("message", lambda m: a.verbose and print(f"[control] {str(m)[:300]}"))

        async def eat(track):
            while True:
                try:
                    f = await track.recv()
                except Exception:
                    return
                if track.kind != "video":
                    continue
                now = time.time()
                key = f"{f.width}x{f.height}"
                if key not in stats["sizes"]:
                    print(f"[video] NUEVO TAMAÑO {key} (formato {f.format.name}) a los "
                          f"{now - (stats['first'] or now):.1f} s", flush=True)
                    if a.png:
                        try:
                            f.to_image().save(os.path.join(a.png, f"xcloud_{a.preset}_{key}.png"))
                        except Exception as e:
                            print(f"[video] no se pudo guardar PNG: {e}")
                stats["sizes"][key] = stats["sizes"].get(key, 0) + 1
                stats["frames"] += 1
                stats["first"] = stats["first"] or now
                stats["last"] = now

        pc.on("track", lambda t: asyncio.ensure_future(eat(t)))
        pc.on("connectionstatechange", lambda: print(f"[webrtc] {pc.connectionState}"))

        await pc.setLocalDescription(await pc.createOffer())   # aiortc gathers every candidate here
        offer = munge_offer(pc.localDescription.sdp, p)
        if a.verbose:
            print("---- offer ----\n" + offer)
        cfg = {"chatConfiguration": {"bytesPerSample": 2, "expectedClipDurationMs": 20,
                                     "format": {"codec": "opus", "container": "webm"}, "numChannels": 1,
                                     "sampleFrequencyHz": 24000},
               "chat": {"minVersion": 1, "maxVersion": 1}, "control": {"minVersion": 1, "maxVersion": 3},
               "input": {"minVersion": 1, "maxVersion": 9}, "message": {"minVersion": 1, "maxVersion": 1},
               "reliableinput": {"minVersion": 9, "maxVersion": 9}, "unreliableinput": {"minVersion": 9, "maxVersion": 9}}
        st, r = await asyncio.to_thread(call, "POST", sp + "/sdp",
                                        {"messageType": "offer", "sdp": offer, "requestId": "1", "configuration": cfg})
        need(st, r, "sdp offer")
        answer = None
        for _ in range(120):
            st, r = await asyncio.to_thread(call, "GET", sp + "/sdp")
            if st == 200 and r:
                ex = json.loads(r["exchangeResponse"]) if isinstance(r.get("exchangeResponse"), str) else r
                if any(v for v in (ex.get("errorDetails") or {}).values()):
                    sys.exit(f"[ERROR] el servidor rechazó la oferta: {json.dumps(ex)[:800]}")
                answer = ex.get("sdp")
                break
            await asyncio.sleep(0.5)
        if not answer:
            sys.exit("[ERROR] sin respuesta SDP")
        if a.verbose:
            print("---- answer ----\n" + answer)
        for ln in answer.split("\r\n"):
            if "H264" in ln or ln.startswith(("a=fmtp:", "m=video", "b=")):
                print(f"[answer] {ln}")

        ufrag = next(l.split(":", 1)[1] for l in offer.split("\r\n") if l.startswith("a=ice-ufrag:"))
        local = []
        for l in offer.split("\r\n"):
            if l.startswith("a=candidate:") and l[2:] not in local:
                local.append(l[2:])
        items = [json.dumps({"candidate": c, "sdpMid": "0", "sdpMLineIndex": 0, "usernameFragment": ufrag})
                 for c in local]
        items.append(json.dumps({"candidate": "a=end-of-candidates", "sdpMid": "0", "sdpMLineIndex": 0,
                                 "usernameFragment": ufrag}))
        st, r = await asyncio.to_thread(call, "POST", sp + "/ice", {"messageType": "iceCandidate", "candidate": items})
        need(st, r, "ice")
        cands = []
        for _ in range(50):
            st, r = await asyncio.to_thread(call, "GET", sp + "/ice")
            if st == 200 and r:
                ex = json.loads(r["exchangeResponse"]) if isinstance(r.get("exchangeResponse"), str) else r
                lst = ex if isinstance(ex, list) else ex.get("candidates", [])
                cands = remote_candidates(lst)
                if cands:
                    break
            await asyncio.sleep(0.3)
        print(f"[ice] {len(local)} locales, {len(cands)} remotos: {cands}")
        if not cands:
            sys.exit("[ERROR] sin candidatos ICE del servidor")
        await pc.setRemoteDescription(RTCSessionDescription(add_candidates_to_answer(answer, cands), "answer"))

        async def keepalive():
            while True:
                await asyncio.sleep(15)
                await asyncio.to_thread(call, "POST", sp + "/keepalive")

        async def neutral_pad():   # a resting controller every 0.5 s, so the session does not idle out
            t = time.time()
            while True:
                await asyncio.sleep(0.5)
                if ch["input"].readyState == "open":
                    pkt = struct.pack("<dBBHhhhhHHI", (time.time() - t) * 1000, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1)
                    ch["input"].send(input_packet(2, pkt) + b"\x00\x00\x00\x01")

        tasks = [asyncio.ensure_future(keepalive()), asyncio.ensure_future(neutral_pad())]
        end = time.time() + a.seconds + 30
        last_print, last_bytes, last_t = time.time(), 0, time.time()
        while time.time() < end:
            await asyncio.sleep(1)
            if stats["first"] and time.time() - stats["first"] > a.seconds:
                break
            if time.time() - last_print >= 5:
                rep = await pc.getStats()
                b = sum(getattr(s, "bytesReceived", 0) for s in rep.values()
                        if s.type == "inbound-rtp" and getattr(s, "kind", "") == "video")
                now = time.time()
                print(f"[video] {stats['frames']} cuadros, tamaños {stats['sizes']}, "
                      f"{(b - last_bytes) * 8 / (now - last_t) / 1000:.0f} kbps", flush=True)
                last_print, last_bytes, last_t = now, b, now
        for t in tasks:
            t.cancel()
    finally:
        if pc:
            await pc.close()
        if dump:
            dump.close()
        await asyncio.to_thread(call, "DELETE", sp)
        print("[test] sesión cerrada")

    dur = (stats["last"] or 0) - (stats["first"] or 0)
    print("\n==== RESULTADO ====")
    print(f"preset {a.preset}: pide {p['w']}x{p['h']} a {p['fps']} fps, os={p['os']} max-fs={p['maxfs']} "
          f"max-mbps={p['maxmbps']} alias={p['alias']} {p['kbps']} kbps")
    print(f"recibido: {stats['sizes'] or 'NADA'}; {stats['frames']} cuadros en {dur:.1f} s "
          f"({stats['frames'] / dur if dur > 0 else 0:.1f} fps)")


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("login")
    t = sub.add_parser("titles")
    t.add_argument("--buscar")
    s = sub.add_parser("test")
    s.add_argument("--title", required=True, help="titleId de 'titles'")
    s.add_argument("--preset", default="480", choices=sorted(PRESETS))
    s.add_argument("--seconds", type=int, default=40, help="segundos de video a medir")
    s.add_argument("--png", help="carpeta para guardar un cuadro de cada tamaño")
    s.add_argument("--verbose", action="store_true")
    s.add_argument("--h264", help="archivo donde guardar el video H.264 tal como llega (para el reproductor Wii U)")
    for k in ("w", "h", "kbps", "maxfs", "maxmbps", "fps"):
        s.add_argument("--" + k, type=int)
    s.add_argument("--alias")
    a = ap.parse_args()
    if a.cmd == "login":
        cmd_login(a)
    elif a.cmd == "titles":
        cmd_titles(a)
    else:
        asyncio.run(cmd_test_async(a))


if __name__ == "__main__":
    main()
