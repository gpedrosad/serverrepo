"""Puente WebSocket -> TCP para el cliente web (/ws/game -> puerto del juego). Doc: docs/CLIENTE_WEB.md

El navegador no puede abrir TCP: cada WebSocket del cliente web es una conexión TCP al OT, y los bytes pasan tal
cual (protocolo 7.6, sin cifrado). Sin dependencias: corre dentro del hilo del pedido HTTP de web/server.py.
Antes de los bytes del navegador va un paquete con la IP real del jugador (proxy_header), así los bans por IP,
`lastip` y el log de entradas del OT ven a cada uno con la suya.

Límites: Origin del mismo sitio, 4 conexiones a la vez y 40 nuevas por minuto por IP, 300 en total, frames de
hasta 64 KB. El log "ws" anota además la IP real con la cuenta y el personaje.
"""
from __future__ import annotations

import base64
import hashlib
import ipaddress
import os
import socket
import struct
import threading
import time
from collections import deque
from urllib.parse import urlparse

from debug_log import get_logger

GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
OT_HOST = os.environ.get("OT_HOST", "127.0.0.1")
OT_PORT = int(os.environ.get("OT_PORT", "7171"))
MAX_PER_IP = 4
MAX_NEW_PER_MIN = 40
MAX_TOTAL = 300
MAX_FRAME = 65536
ALLOWED_HOSTS = {"retro76.cl", "www.retro76.cl", "localhost", "127.0.0.1"}

log = get_logger("ws")
_lock = threading.Lock()
_active: dict[str, int] = {}
_recent: dict[str, deque] = {}
_total = 0


def _origin_ok(headers) -> bool:
    origin = headers.get("Origin", "")
    if not origin:
        return False
    o = urlparse(origin)
    return o.netloc == headers.get("Host", "") or (o.hostname or "") in ALLOWED_HOSTS


def _acquire(ip: str) -> str:
    global _total
    now = time.monotonic()
    with _lock:
        q = _recent.setdefault(ip, deque())
        while q and now - q[0] > 60:
            q.popleft()
        if len(q) >= MAX_NEW_PER_MIN:
            return "rate"
        if _active.get(ip, 0) >= MAX_PER_IP or _total >= MAX_TOTAL:
            return "busy"
        q.append(now)
        _active[ip] = _active.get(ip, 0) + 1
        _total += 1
        if len(_recent) > 5000:
            for k in [k for k, v in _recent.items() if not v]:
                _recent.pop(k, None)
        return ""


def _release(ip: str) -> None:
    global _total
    with _lock:
        n = _active.get(ip, 0) - 1
        if n > 0:
            _active[ip] = n
        else:
            _active.pop(ip, None)
        _total = max(0, _total - 1)


def active_count() -> int:
    with _lock:
        return _total


def _describe_first_packet(data: bytes) -> str:
    """Cuenta y personaje del primer paquete (login 0x01 o entrada al juego 0x0A), para el log."""
    try:
        if len(data) < 3:
            return ""
        op = data[2]
        if op == 0x01 and len(data) >= 23:
            acc = struct.unpack_from("<I", data, 19)[0]
            return f"charlist acc={acc}"
        if op == 0x0A and len(data) >= 14:
            acc = struct.unpack_from("<I", data, 8)[0]
            n = struct.unpack_from("<H", data, 12)[0]
            name = data[14:14 + n].decode("latin-1", "replace")
            return f"game acc={acc} char={name!r}"
    except struct.error:
        pass
    return "?"


def proxy_header(ip: str) -> bytes:
    """Primer paquete al OT con la IP real del jugador (otserv.cpp, readProxyHeader): [u16 largo][u16 0xFFFE]
    ["R76P"][IPv4 en orden de red]. El OT solo le cree si la conexión viene de la propia máquina. Con IPv6 no se
    manda nada y el OT ve la IP del puente."""
    try:
        addr = ipaddress.ip_address(ip.strip())
    except ValueError:
        return b""
    if addr.version == 6 and addr.ipv4_mapped:
        addr = addr.ipv4_mapped
    if addr.version != 4:
        return b""
    return struct.pack("<HH", 10, 0xFFFE) + b"R76P" + addr.packed


def _frame(opcode: int, payload: bytes = b"") -> bytes:
    n = len(payload)
    if n < 126:
        head = struct.pack("!BB", 0x80 | opcode, n)
    elif n < 65536:
        head = struct.pack("!BBH", 0x80 | opcode, 126, n)
    else:
        head = struct.pack("!BBQ", 0x80 | opcode, 127, n)
    return head + payload


def _read_exact(f, n: int) -> bytes:
    data = f.read(n)
    if data is None or len(data) < n:
        raise EOFError
    return data


def _unmask(payload: bytes, mask: bytes) -> bytes:
    if not payload:
        return payload
    m = int.from_bytes((mask * (len(payload) // 4 + 1))[:len(payload)], "big")
    return (int.from_bytes(payload, "big") ^ m).to_bytes(len(payload), "big")


def handle(handler, ip: str) -> None:
    """Atiende GET /ws/game. `handler` es el BaseHTTPRequestHandler de web/server.py."""
    headers = handler.headers
    key = headers.get("Sec-WebSocket-Key", "")
    if headers.get("Upgrade", "").lower() != "websocket" or not key:
        handler.send_error(400, "WebSocket only")
        return
    if not _origin_ok(headers):
        handler.send_error(403)
        return
    why = _acquire(ip)
    if why:
        handler.send_error(429, "Too many connections")
        log.warning("ws rechazado ip=%s motivo=%s", ip, why)
        return
    try:
        try:
            ot = socket.create_connection((OT_HOST, OT_PORT), timeout=5)
            header = proxy_header(ip)
            if header:
                ot.sendall(header)
        except OSError as exc:
            handler.send_error(502, "Game server unavailable")
            log.warning("ws sin OT ip=%s err=%s", ip, exc)
            return
        accept = base64.b64encode(hashlib.sha1((key + GUID).encode()).digest()).decode()
        handler.send_response(101, "Switching Protocols")
        handler.send_header("Upgrade", "websocket")
        handler.send_header("Connection", "Upgrade")
        handler.send_header("Sec-WebSocket-Accept", accept)
        handler.end_headers()
        handler.wfile.flush()
        handler.close_connection = True
        _bridge(handler, ot, ip)
    finally:
        _release(ip)


def _bridge(handler, ot: socket.socket, ip: str) -> None:
    sock = handler.connection
    sock.settimeout(None)
    ot.settimeout(None)
    try:
        ot.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    except OSError:
        pass
    send_lock = threading.Lock()
    done = threading.Event()
    started = time.monotonic()
    stats = {"up": 0, "down": 0, "who": ""}

    def ws_send(data: bytes) -> None:
        with send_lock:
            sock.sendall(data)

    def shutdown() -> None:
        if done.is_set():
            return
        done.set()
        for s in (ot, sock):
            try:
                s.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass

    def ot_to_ws() -> None:
        try:
            while not done.is_set():
                data = ot.recv(65536)
                if not data:
                    break
                stats["down"] += len(data)
                ws_send(_frame(0x2, data))
            try:
                ws_send(_frame(0x8, struct.pack("!H", 1000)))
            except OSError:
                pass
        except OSError:
            pass
        finally:
            shutdown()

    reader = threading.Thread(target=ot_to_ws, name="ws-ot", daemon=True)
    reader.start()
    f = handler.rfile
    first = True
    try:
        while not done.is_set():
            b1, b2 = _read_exact(f, 2)
            opcode, masked, n = b1 & 0x0F, b2 & 0x80, b2 & 0x7F
            if n == 126:
                n = struct.unpack("!H", _read_exact(f, 2))[0]
            elif n == 127:
                n = struct.unpack("!Q", _read_exact(f, 8))[0]
            if not masked or n > MAX_FRAME:
                break
            mask = _read_exact(f, 4)
            payload = _unmask(_read_exact(f, n), mask)
            if opcode in (0x0, 0x1, 0x2):
                if first and payload:
                    stats["who"] = _describe_first_packet(payload)
                    log.info("ws abre ip=%s %s", ip, stats["who"])
                    first = False
                stats["up"] += len(payload)
                ot.sendall(payload)
            elif opcode == 0x8:
                try:
                    ws_send(_frame(0x8, payload[:2]))
                except OSError:
                    pass
                break
            elif opcode == 0x9:
                ws_send(_frame(0xA, payload[:125]))
    except (EOFError, OSError, ValueError):
        pass
    finally:
        shutdown()
        reader.join(timeout=2)
        for s in (ot,):
            try:
                s.close()
            except OSError:
                pass
        if stats["who"].startswith("game"):
            log.info("ws cierra ip=%s %s duró=%ds subió=%d bajó=%d", ip, stats["who"],
                     int(time.monotonic() - started), stats["up"], stats["down"])
