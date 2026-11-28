#!/usr/bin/env python3
"""Prueba de la IP real del cliente web (docs/CLIENTE_WEB.md#ip-real) en un servidor de PRUEBA con bots
(make-test-bots.py) y una web de prueba con el puente (/ws/game) apuntando a ese OT.

  1. Bot Pally entra por el puente como si viniera de 200.1.2.3 (X-Real-IP, la web lo cree porque la conexión
     es local, como pasa detrás de Caddy) -> entra;
  2. Bot GM (directo al OT) le da /b (ban por IP): el ban por IP queda en 200.1.2.3, no en la IP del puente;
  3. Bot Pally otra vez desde 200.1.2.3 -> "Your IP is banished!";
  4. Bot Druid (misma cuenta) desde 200.9.9.9 -> entra: los demás jugadores web no quedan baneados.

  python3 scripts/ot/test-web-real-ip.py --web 127.0.0.1:8091 --ot 127.0.0.1:7275

Correrlo en la misma máquina que la web de prueba (la web solo cree X-Real-IP si la conexión es local).
No apuntarlo al servidor donde se juega: banea por IP.
"""
from __future__ import annotations

import argparse
import base64
import os
import socket
import struct
import sys
import time

PASSWORD = "asantest"


def packet(body: bytes) -> bytes:
    return struct.pack("<H", len(body)) + body


def s16(text: str) -> bytes:
    raw = text.encode("latin-1")
    return struct.pack("<H", len(raw)) + raw


def game_login(account: int, name: str) -> bytes:
    return packet(b"\x0a" + struct.pack("<HHBI", 2, 760, 0, account) + s16(name) + s16(PASSWORD))


class WS:
    """WebSocket mínimo contra /ws/game (frames enmascarados del lado cliente)."""

    def __init__(self, hostport: str, real_ip: str):
        host, port = hostport.split(":")
        self.sock = socket.create_connection((host, int(port)), timeout=10)
        key = base64.b64encode(os.urandom(16)).decode()
        self.sock.sendall((f"GET /ws/game HTTP/1.1\r\nHost: {hostport}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                           f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\nOrigin: http://{hostport}\r\n"
                           f"X-Real-IP: {real_ip}\r\n\r\n").encode())
        buf = b""
        while b"\r\n\r\n" not in buf:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise ConnectionError("sin respuesta al handshake")
            buf += chunk
        head, _, self.rest = buf.partition(b"\r\n\r\n")
        if b" 101 " not in head.split(b"\r\n")[0]:
            raise ConnectionError(head.split(b"\r\n")[0].decode())

    def send(self, data: bytes) -> None:
        mask = os.urandom(4)
        n = len(data)
        head = bytes([0x82, 0x80 | n]) if n < 126 else bytes([0x82, 0xFE]) + struct.pack("!H", n)
        self.sock.sendall(head + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(data)))

    def read(self, seconds: float) -> bytes:
        """Payload de todos los frames que lleguen en `seconds` (o hasta que cierre)."""
        data, out = self.rest, b""
        self.rest = b""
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
        while len(data) >= 2:
            op, n = data[0] & 0x0F, data[1] & 0x7F
            p = 2
            if n == 126:
                n, p = struct.unpack("!H", data[2:4])[0], 4
            elif n == 127:
                n, p = struct.unpack("!Q", data[2:10])[0], 10
            if len(data) < p + n:
                break
            if op == 2:
                out += data[p:p + n]
            data = data[p + n:]
        return out

    def close(self) -> None:
        try:
            self.sock.close()
        except OSError:
            pass


def entered(stream: bytes) -> bool:
    # Adentro = llegó el mapa (cientos de bytes). Rechazos: 0x14 (mensaje) o 0x16 (cola), cortos. A veces el
    # server manda las skills (0xA1) antes del 0x0A en el mismo paquete, así que no se mira solo el primer byte.
    ok = len(stream) > 200 and stream[2] not in (0x14, 0x16)
    if not ok:
        print("    recibido:", stream[:24].hex(), stream[:120])
    return ok


def check(ok: bool, label: str) -> int:
    print(("  OK   " if ok else "  FALLA ") + label)
    return 0 if ok else 1


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--web", default="127.0.0.1:8091")
    ap.add_argument("--ot", default="127.0.0.1:7275")
    a = ap.parse_args()
    fails = 0

    print("1. Bot Pally entra por el puente desde 200.1.2.3")
    mage = WS(a.web, "200.1.2.3")
    mage.send(game_login(111111, "Bot Pally"))
    fails += check(entered(mage.read(3)), "entró")

    print("2. Bot GM le da /b (ban por IP)")
    host, port = a.ot.split(":")
    gm = socket.create_connection((host, int(port)), timeout=10)
    gm.sendall(game_login(111112, "Bot GM"))
    time.sleep(2)
    gm.sendall(packet(b"\x96\x01" + s16("/b Bot Pally")))
    time.sleep(2)
    mage.close()
    gm.close()

    print("3. Bot Pally otra vez desde 200.1.2.3")
    again = WS(a.web, "200.1.2.3")
    again.send(game_login(111111, "Bot Pally"))
    reply = again.read(4)
    again.close()
    fails += check(b"Your IP is banished!" in reply, "rechazado por IP")

    print("4. Bot Druid (misma cuenta) desde 200.9.9.9")
    druid = WS(a.web, "200.9.9.9")
    druid.send(game_login(111111, "Bot Druid"))
    fails += check(entered(druid.read(4)), "entró: el ban no alcanzó al resto de los jugadores web")
    druid.close()

    print("RESULTADO:", "OK" if not fails else f"{fails} falla(s)")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
