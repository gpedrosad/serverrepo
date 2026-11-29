"""En vivo: mirar desde el navegador la pantalla de alguien que está jugando. Doc: docs/CLIENTE_WEB.md#en-vivo

El OT (source/cast.cpp) manda por una conexión [u16 0xFFFD]["R76C"][nombre] una copia de lo que se ve en la
pantalla del jugador: mapa, criaturas, efectos y lo que se dice en voz alta. Sin inventario, stats, skills,
mensajes ni chat privado. Cada paquete que empieza con 0xFF 'S' es una foto completa (la pide 'S').

Acá hay una sola conexión al OT por jugador transmitido (Channel), aunque lo miren muchos. Todo se reparte con
DELAY segundos de retraso, para que nadie lo use para encontrarlo en PvP. El que entra a mirar arranca desde la
última foto ya liberada (se pide una cada SNAPSHOT_EVERY segundos) y sigue con lo que vino después.

El más alto de los que están online (sin GMs ni personajes del staff, que tampoco salen en el ranking) queda
"destacado": su canal se mantiene abierto aunque nadie lo mire, así el primero que entra ya tiene imagen.
"""
from __future__ import annotations

import base64
import hashlib
import os
import socket
import struct
import threading
import time
from collections import deque
from urllib.parse import parse_qs, urlparse

from debug_log import get_logger
import ws_bridge

OT_HOST = os.environ.get("OT_HOST", "127.0.0.1")
OT_PORT = int(os.environ.get("OT_PORT", "7171"))
DELAY = int(os.environ.get("LIVE_DELAY", "30"))          # segundos de retraso
SNAPSHOT_EVERY = 15                                       # segundos entre fotos completas
IDLE_CLOSE = 60                                           # canal sin nadie mirando (no destacado) se cierra
REFUSED_FOR = 120                                         # el OT dijo que no (GM): no se reintenta por un rato
MAX_VIEWERS_PER_IP = 3
MAX_VIEWERS = 300
MAX_QUEUE = 4000                                          # paquetes sin mandar a un espectador lento: se corta
CAST_PROTID = 0xFFFD

log = get_logger("vivo")


class Viewer:
    def __init__(self) -> None:
        self.cv = threading.Condition()
        self.q: deque = deque()
        self.synced = False
        self.closed = False
        self.end_reason = ""

    def push(self, payload: bytes | None) -> None:
        with self.cv:
            if self.closed:
                return
            if payload is None:
                self.closed, self.end_reason = True, "ended"
            elif len(self.q) >= MAX_QUEUE:
                self.closed, self.end_reason = True, "slow"
            else:
                self.q.append(payload)
            self.cv.notify()


class Channel:
    def __init__(self, name: str, on_refused) -> None:
        self.name = name
        self.lock = threading.Lock()
        self.viewers: set[Viewer] = set()
        self.base: list[bytes] = []          # liberado desde la última foto (la foto primero)
        self.pending: deque = deque()        # (llegó, datos, es_foto), esperando el retraso
        self.alive = True                    # False: el hub lo cierra
        self.ended = False
        self.ready = False                   # ya hay una foto liberada: se puede mirar
        self.idle_since = time.monotonic()
        self.on_refused = on_refused
        self.answered = threading.Event()    # el OT ya dijo si se puede mirar
        threading.Thread(target=self._run, name=f"vivo-{name}", daemon=True).start()

    # ---------- espectadores ----------
    def add(self, v: Viewer) -> None:
        with self.lock:
            self.viewers.add(v)
            if self.base:
                for p in self.base:
                    v.push(p)
                v.synced = True

    def remove(self, v: Viewer) -> None:
        with self.lock:
            self.viewers.discard(v)
            if not self.viewers:
                self.idle_since = time.monotonic()

    def viewer_count(self) -> int:
        with self.lock:
            return len(self.viewers)

    def _release(self, payload: bytes, snap: bool) -> None:
        with self.lock:
            if snap:
                self.base = [payload]
                self.ready = True
            elif self.base:
                self.base.append(payload)
            for v in list(self.viewers):
                if v.synced:
                    if not snap:
                        v.push(payload)
                elif self.base:
                    for p in self.base:
                        v.push(p)
                    v.synced = True

    # ---------- conexión al OT ----------
    def _run(self) -> None:
        sock = None
        try:
            sock = socket.create_connection((OT_HOST, OT_PORT), timeout=5)
            name = self.name.encode("latin-1", "replace")
            body = struct.pack("<H", CAST_PROTID) + b"R76C" + struct.pack("<H", len(name)) + name
            sock.sendall(struct.pack("<H", len(body)) + body)
            buf = b""
            while len(buf) < 4:
                chunk = sock.recv(64)
                if not chunk:
                    break
                buf += chunk
            if buf[2:4] != b"\xffO":
                log.info("vivo rechazado name=%s", self.name)
                self.on_refused(self.name)
                self.ended = True
                return
            self.answered.set()
            buf = buf[4:]
            log.info("vivo empieza name=%s", self.name)
            sock.settimeout(0.5)
            last_snap = time.monotonic()
            upstream_open = True
            while self.alive:
                now = time.monotonic()
                if upstream_open:
                    try:
                        chunk = sock.recv(65536)
                        if not chunk:
                            upstream_open = False
                        buf += chunk
                    except socket.timeout:
                        pass
                    while len(buf) >= 2:
                        n = buf[0] | (buf[1] << 8)
                        if len(buf) < 2 + n:
                            break
                        payload, buf = buf[2:2 + n], buf[2 + n:]
                        snap = payload[:2] == b"\xffS"
                        if snap:
                            payload = payload[2:]
                        if payload:
                            self.pending.append((now, payload, snap))
                    if upstream_open and now - last_snap >= SNAPSHOT_EVERY:
                        sock.sendall(b"S")
                        last_snap = now
                else:
                    time.sleep(0.5)
                while self.pending and now - self.pending[0][0] >= DELAY:
                    _, payload, snap = self.pending.popleft()
                    self._release(payload, snap)
                if not upstream_open and not self.pending:
                    break           # salió del juego: se termina de mostrar lo que faltaba y se corta
        except OSError as exc:
            log.warning("vivo error name=%s err=%s", self.name, exc)
        finally:
            if sock:
                try:
                    sock.close()
                except OSError:
                    pass
            self.ended = True
            self.answered.set()
            with self.lock:
                viewers = list(self.viewers)
            for v in viewers:
                v.push(None)
            log.info("vivo termina name=%s", self.name)


class Hub:
    def __init__(self, online_players) -> None:
        self.online_players = online_players        # () -> [{name, level, vocation, ...}] más alto primero
        self.lock = threading.Lock()
        self.channels: dict[str, Channel] = {}
        self.refused: dict[str, float] = {}
        self.featured: str | None = None
        self.by_ip: dict[str, int] = {}
        self.total = 0
        threading.Thread(target=self._maintain, name="vivo-hub", daemon=True).start()

    def _refused(self, name: str) -> None:
        with self.lock:
            self.refused[name.lower()] = time.monotonic() + REFUSED_FOR

    def _candidates(self) -> list[dict]:
        now = time.monotonic()
        try:
            players = self.online_players()
        except Exception as exc:  # noqa: BLE001 - la página no se cae por un online.xml a medio escribir
            log.warning("vivo online err=%s", exc)
            return []
        with self.lock:
            return [p for p in players if self.refused.get(p["name"].lower(), 0) < now]

    def channel(self, name: str) -> Channel | None:
        key = name.lower()
        with self.lock:
            ch = self.channels.get(key)
            if ch and not ch.ended:
                return ch
            if self.refused.get(key, 0) >= time.monotonic():
                return None
            ch = Channel(name, self._refused)
            self.channels[key] = ch
            return ch

    def _maintain(self) -> None:
        while True:
            try:
                cands = self._candidates()
                featured = cands[0]["name"] if cands else None
                self.featured = featured
                if featured:
                    self.channel(featured)
                now = time.monotonic()
                with self.lock:
                    for key, ch in list(self.channels.items()):
                        idle = not ch.viewer_count() and now - ch.idle_since > IDLE_CLOSE
                        if ch.ended:
                            self.channels.pop(key, None)
                        elif idle and key != (featured or "").lower():
                            ch.alive = False
                            self.channels.pop(key, None)
            except Exception as exc:  # noqa: BLE001
                log.warning("vivo hub err=%s", exc)
            time.sleep(10)

    def payload(self) -> dict:
        cands = self._candidates()
        with self.lock:
            chans = dict(self.channels)
        out = []
        for p in cands[:12]:
            ch = chans.get(p["name"].lower())
            out.append({
                "name": p["name"], "level": p["level"], "vocation": p.get("vocation", ""),
                "viewers": ch.viewer_count() if ch else 0,
                "ready": bool(ch and ch.ready and not ch.ended),
            })
        return {"delay": DELAY, "featured": self.featured, "players": out}

    # ---------- espectador ----------
    def _acquire(self, ip: str) -> bool:
        with self.lock:
            if self.by_ip.get(ip, 0) >= MAX_VIEWERS_PER_IP or self.total >= MAX_VIEWERS:
                return False
            self.by_ip[ip] = self.by_ip.get(ip, 0) + 1
            self.total += 1
            return True

    def _release_ip(self, ip: str) -> None:
        with self.lock:
            n = self.by_ip.get(ip, 0) - 1
            if n > 0:
                self.by_ip[ip] = n
            else:
                self.by_ip.pop(ip, None)
            self.total = max(0, self.total - 1)

    def handle(self, handler, ip: str) -> None:
        """GET /ws/watch?name=Nombre (sin nombre: el destacado). Solo baja datos: lo que manda el navegador se
        descarta (nunca llega al OT)."""
        headers = handler.headers
        key = headers.get("Sec-WebSocket-Key", "")
        if headers.get("Upgrade", "").lower() != "websocket" or not key:
            handler.send_error(400, "WebSocket only")
            return
        if not ws_bridge._origin_ok(headers):
            handler.send_error(403)
            return
        name = (parse_qs(urlparse(handler.path).query).get("name") or [""])[0].strip()[:30]
        if not name:
            name = self.featured or ""
        online = {p["name"].lower(): p["name"] for p in self._candidates()}
        if name.lower() not in online:
            handler.send_error(404, "Not live")
            return
        ch = self.channel(online[name.lower()])
        if ch:
            ch.answered.wait(3)              # si el OT no lo deja mirar (GM), se contesta 404 al toque
        if not ch or ch.ended:
            handler.send_error(404, "Not live")
            return
        if not self._acquire(ip):
            handler.send_error(429, "Too many connections")
            return
        try:
            accept = base64.b64encode(hashlib.sha1((key + ws_bridge.GUID).encode()).digest()).decode()
            handler.send_response(101, "Switching Protocols")
            handler.send_header("Upgrade", "websocket")
            handler.send_header("Connection", "Upgrade")
            handler.send_header("Sec-WebSocket-Accept", accept)
            handler.end_headers()
            handler.wfile.flush()
            handler.close_connection = True
            self._serve(handler, ch, ip)
        finally:
            self._release_ip(ip)

    def _serve(self, handler, ch: Channel, ip: str) -> None:
        sock = handler.connection
        sock.settimeout(None)
        v = Viewer()
        started = time.monotonic()

        def reader() -> None:        # pings, cierre; los datos se tiran
            f = handler.rfile
            try:
                while not v.closed:
                    b1, b2 = ws_bridge._read_exact(f, 2)
                    op, n = b1 & 0x0F, b2 & 0x7F
                    if n == 126:
                        n = struct.unpack("!H", ws_bridge._read_exact(f, 2))[0]
                    elif n == 127:
                        n = struct.unpack("!Q", ws_bridge._read_exact(f, 8))[0]
                    if n > ws_bridge.MAX_FRAME:
                        break
                    ws_bridge._read_exact(f, 4 + n)
                    if op == 0x8:
                        break
            except (EOFError, OSError, ValueError):
                pass
            with v.cv:
                v.closed = True
                v.cv.notify()

        threading.Thread(target=reader, name="vivo-viewer", daemon=True).start()
        ch.add(v)
        log.info("vivo mira ip=%s name=%s mirando=%d", ip, ch.name, ch.viewer_count())
        try:
            while True:
                with v.cv:
                    while not v.q and not v.closed:
                        v.cv.wait(timeout=20)
                        if not v.q and not v.closed:
                            break           # 20 s sin nada: ping para que el proxy no corte
                    items = list(v.q)
                    v.q.clear()
                    closed = v.closed
                if items:
                    sock.sendall(b"".join(ws_bridge._frame(0x2, struct.pack("<H", len(p)) + p) for p in items))
                elif not closed:
                    sock.sendall(ws_bridge._frame(0x9))
                if closed:
                    code = 4000 if v.end_reason == "ended" else 1000
                    try:
                        sock.sendall(ws_bridge._frame(0x8, struct.pack("!H", code)))
                    except OSError:
                        pass
                    break
        except OSError:
            pass
        finally:
            ch.remove(v)
            log.info("vivo deja ip=%s name=%s duró=%ds", ip, ch.name, int(time.monotonic() - started))


_hub: Hub | None = None


def start(online_players) -> Hub:
    global _hub
    if _hub is None:
        _hub = Hub(online_players)
    return _hub
