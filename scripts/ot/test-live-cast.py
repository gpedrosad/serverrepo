#!/usr/bin/env python3
"""Prueba de "En vivo" (docs/CLIENTE_WEB.md#en-vivo) en un servidor de PRUEBA con bots (make-test-bots.py) y una
web de prueba apuntando a ese OT, con LIVE_DELAY chico (por ejemplo 5).

  1. Bot Pally entra directo al OT (como un cliente de PC) y queda caminando;
  2. un espectador abre /ws/watch?name=Bot Pally: tiene que llegar la foto (0x0A + mapa) con el retraso;
  3. Bot GM le manda un privado a Bot Pally y Bot Pally dice algo en voz alta: el espectador ve lo dicho en voz
     alta y no el privado (ni stats, skills o inventario: 0xA0, 0xA1, 0x78);
  4. Bot GM no se puede mirar (GMs no salen en vivo): 404;
  5. Bot Pally sale del juego: la transmisión termina (cierre 4000) después del retraso.

  python3 scripts/ot/test-live-cast.py --web 127.0.0.1:8091 --ot 127.0.0.1:7275 --delay 5
No apuntarlo al servidor donde se juega.
"""
from __future__ import annotations

import argparse
import base64
import os
import socket
import struct
import sys
import threading
import time
from urllib.parse import quote

PASSWORD = "asantest"


def packet(body: bytes) -> bytes:
    return struct.pack("<H", len(body)) + body


def s16(text: str) -> bytes:
    raw = text.encode("latin-1")
    return struct.pack("<H", len(raw)) + raw


def game_login(account: int, name: str) -> bytes:
    return packet(b"\x0a" + struct.pack("<HHBI", 2, 760, 0, account) + s16(name) + s16(PASSWORD))


def say(text: str) -> bytes:
    return packet(b"\x96\x01" + s16(text))


def private(to: str, text: str) -> bytes:
    return packet(b"\x96\x04" + s16(to) + s16(text))


class Bot:
    """Conexión directa al OT que contesta los pings y junta todo lo que llega."""

    def __init__(self, ot: str, account: int, name: str):
        host, port = ot.split(":")
        self.sock = socket.create_connection((host, int(port)), timeout=10)
        self.sock.sendall(game_login(account, name))
        self.alive = True
        threading.Thread(target=self._pump, daemon=True).start()

    def _pump(self) -> None:
        self.sock.settimeout(1)
        while self.alive:
            try:
                data = self.sock.recv(65536)
                if not data:
                    break
                if b"\x1e" in data[:4]:
                    self.sock.sendall(packet(b"\x1e"))
            except socket.timeout:
                continue
            except OSError:
                break

    def send(self, data: bytes) -> None:
        self.sock.sendall(data)

    def close(self) -> None:
        self.alive = False
        self.sock.close()


class Watcher:
    def __init__(self, web: str, name: str):
        host, port = web.split(":")
        self.sock = socket.create_connection((host, int(port)), timeout=10)
        key = base64.b64encode(os.urandom(16)).decode()
        self.sock.sendall((f"GET /ws/watch?name={quote(name)} HTTP/1.1\r\nHost: {web}\r\nUpgrade: websocket\r\n"
                           f"Connection: Upgrade\r\nSec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n"
                           f"Origin: http://{web}\r\n\r\n").encode())
        buf = b""
        while b"\r\n\r\n" not in buf:
            chunk = self.sock.recv(4096)
            if not chunk:
                break
            buf += chunk
        head, _, self.rest = buf.partition(b"\r\n\r\n")
        self.status = head.split(b"\r\n")[0].decode(errors="replace")
        self.data = b""
        self.close_code = None

    def read(self, seconds: float) -> bytes:
        data, self.rest = self.rest, b""
        end = time.time() + seconds
        self.sock.settimeout(0.3)
        while time.time() < end:
            try:
                chunk = self.sock.recv(65536)
                if not chunk:
                    break
                data += chunk
            except socket.timeout:
                pass
        out = b""
        while len(data) >= 2:
            op, n, p = data[0] & 0x0F, data[1] & 0x7F, 2
            if n == 126:
                n, p = struct.unpack("!H", data[2:4])[0], 4
            elif n == 127:
                n, p = struct.unpack("!Q", data[2:10])[0], 10
            if len(data) < p + n:
                break
            if op == 2:
                out += data[p:p + n]
            elif op == 8 and n >= 2:
                self.close_code = struct.unpack("!H", data[p:p + 2])[0]
            data = data[p + n:]
        self.data += out
        return out


def check(ok: bool, label: str) -> int:
    print(("  OK    " if ok else "  FALLA ") + label)
    return 0 if ok else 1


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--web", default="127.0.0.1:8091")
    ap.add_argument("--ot", default="127.0.0.1:7275")
    ap.add_argument("--delay", type=int, default=5)
    a = ap.parse_args()
    fails = 0
    wait = a.delay + 3

    print("1. Bot Pally entra directo al OT")
    pally = Bot(a.ot, 111111, "Bot Pally")
    gm = Bot(a.ot, 111112, "Bot GM")
    time.sleep(3)

    print("2. Espectador mira a Bot Pally")
    w = Watcher(a.web, "Bot Pally")
    fails += check(" 101 " in w.status + " ", f"handshake ({w.status})")
    first = w.read(wait + 2)
    fails += check(len(first) > 500 and first[2] == 0x0A, f"llegó la foto con el mapa ({len(first)} bytes)")

    print("3. Privado de Bot GM a Bot Pally y Bot Pally habla en voz alta")
    gm.send(private("Bot Pally", "secreto123"))
    pally.send(say("hola mundo en vivo"))
    got = w.read(wait)
    fails += check(b"hola mundo en vivo" in got, "se ve lo dicho en voz alta")
    fails += check(b"secreto123" not in w.data, "el privado no llega al espectador")

    print("4. Bot GM no se puede mirar")
    w2 = Watcher(a.web, "Bot GM")
    fails += check(" 404 " in w2.status + " ", f"404 ({w2.status})")

    print("5. Bot Pally sale del juego")
    pally.send(packet(b"\x14"))
    w.read(wait + 3)
    fails += check(w.close_code == 4000, f"la transmisión terminó (cierre {w.close_code})")

    pally.close()
    gm.close()
    print("RESULTADO:", "OK" if not fails else f"{fails} falla(s)")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
