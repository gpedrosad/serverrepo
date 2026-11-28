#!/usr/bin/env python3
"""Imagen de la portada (web/assets/home/hero-*.jpg): paisaje pixel art al atardecer con los sprites reales de
Retro76 (knight, paladin, sorcerer y druid de espaldas, un dragón volando). Se dibuja a 392x168 y se agranda x5 sin
suavizar, para que quede pixel art. Sin dependencias (solo Python); ffmpeg pasa el PNG a JPEG.

  python3 scripts/web/make-hero-art.py --things <carpeta con Tibia.dat y Tibia.spr> [--seed 7]

Los .dat/.spr son los del cliente (en el VPS: web/updater/files/data/things/760). Doc: docs/features/18-web-astro.md
"""
from __future__ import annotations

import argparse
import math
import random
import struct
import subprocess
import zlib
from pathlib import Path

W, H, SCALE = 392, 168, 5
HORIZON = 100
ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "web/assets/home"

PALETTE = [
    "FFFFFF", "FFD4BF", "FFE9BF", "FFFFBF", "E9FFBF", "D4FFBF", "BFFFBF", "BFFFD4", "BFFFE9", "BFFFFF", "BFE9FF",
    "BFD4FF", "BFBFFF", "D4BFFF", "E9BFFF", "FFBFFF", "FFBFE9", "FFBFD4", "FFBFBF", "DADADA", "BF9F8F", "BFAF8F",
    "BFBF8F", "AFBF8F", "9FBF8F", "8FBF8F", "8FBF9F", "8FBFAF", "8FBFBF", "8FAFBF", "8F9FBF", "8F8FBF", "9F8FBF",
    "AF8FBF", "BF8FBF", "BF8FAF", "BF8F9F", "BF8F8F", "B6B6B6", "BF7F5F", "BFAF8F", "BFBF5F", "9FBF5F", "7FBF5F",
    "5FBF5F", "5FBF7F", "5FBF9F", "5FBFBF", "5F9FBF", "5F7FBF", "5F5FBF", "7F5FBF", "9F5FBF", "BF5FBF", "BF5F9F",
    "BF5F7F", "BF5F5F", "919191", "BF6A3F", "BF943F", "BFBF3F", "94BF3F", "6ABF3F", "3FBF3F", "3FBF6A", "3FBF94",
    "3FBFBF", "3F94BF", "3F6ABF", "3F3FBF", "6A3FBF", "943FBF", "BF3FBF", "BF3F94", "BF3F6A", "BF3F3F", "6D6D6D",
    "FF5500", "FFAA00", "FFFF00", "AAFF00", "54FF00", "00FF00", "00FF54", "00FFAA", "00FFFF", "00A9FF", "0055FF",
    "0000FF", "5500FF", "A900FF", "FE00FF", "FF00AA", "FF0055", "FF0000", "484848", "BF3F00", "BF7F00", "BFBF00",
    "7FBF00", "3FBF00", "00BF00", "00BF3F", "00BF7F", "00BFBF", "007FBF", "003FBF", "0000BF", "3F00BF", "7F00BF",
    "BF00BF", "BF007F", "BF003F", "BF0000", "242424", "7F2A00", "7F5500", "7F7F00", "557F00", "2A7F00", "007F00",
    "007F2A", "007F55", "007F7F", "00547F", "002A7F", "00007F", "2A007F", "54007F", "7F007F", "7F0055", "7F002A",
    "7F0000",
]
PAL = [(int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16)) for h in PALETTE]


def pal(hexcolor: str) -> int:
    r, g, b = int(hexcolor[0:2], 16), int(hexcolor[2:4], 16), int(hexcolor[4:6], 16)
    return min(range(len(PAL)), key=lambda i: (PAL[i][0] - r) ** 2 + (PAL[i][1] - g) ** 2 + (PAL[i][2] - b) ** 2)


# ---------- Tibia.dat / Tibia.spr (formato 7.55-7.72, igual que web/play/js/things.js) ----------

def read_outfits(dat: bytes) -> dict[int, dict]:
    items, outfits = struct.unpack_from("<HH", dat, 4)
    pos = 12
    u16 = lambda: struct.unpack_from("<H", dat, pos)[0]

    def thing():
        nonlocal pos
        disp = (0, 0)
        while True:
            a = dat[pos]; pos += 1
            if a == 0xFF:
                break
            if a in (0, 8, 9, 25, 28, 29, 32, 34):
                pos += 2
            elif a == 21:
                pos += 4
            elif a == 24:
                disp = struct.unpack_from("<HH", dat, pos); pos += 4
            elif a == 33:
                pos += 6; n = struct.unpack_from("<H", dat, pos)[0]; pos += 2 + n + 4
        w, h = dat[pos], dat[pos + 1]; pos += 2
        if w > 1 or h > 1:
            pos += 1
        layers, px, py, pz, anim = dat[pos:pos + 5]; pos += 5
        n = w * h * layers * px * py * pz * anim
        ids = struct.unpack_from(f"<{n}H", dat, pos); pos += 2 * n
        return {"w": w, "h": h, "layers": layers, "px": px, "py": py, "pz": pz, "anim": anim, "ids": ids, "disp": disp}

    for _ in range(items - 99):
        thing()
    return {i: thing() for i in range(1, outfits + 1)}


class Spr:
    def __init__(self, data: bytes):
        self.d = data
        self.count = struct.unpack_from("<H", data, 4)[0]

    def pixels(self, sid: int):
        px = [None] * 1024
        if not sid or sid > self.count:
            return px
        off = struct.unpack_from("<I", self.d, 6 + (sid - 1) * 4)[0]
        if not off:
            return px
        size = struct.unpack_from("<H", self.d, off + 3)[0]
        p, end, i = off + 5, off + 5 + size, 0
        while p < end and i < 1024:
            t, c = struct.unpack_from("<HH", self.d, p); p += 4
            i += t
            for _ in range(c):
                if i >= 1024:
                    break
                px[i] = (self.d[p], self.d[p + 1], self.d[p + 2]); p += 3; i += 1
        return px


def outfit_image(o: dict, spr: Spr, direction: int, frame: int, colors=(0, 0, 0, 0)):
    """Lista de filas (w*32 x h*32) con None = transparente, coloreada con la capa plantilla."""
    W2, H2 = o["w"] * 32, o["h"] * 32
    img = [[None] * W2 for _ in range(H2)]
    cols = [PAL[c] for c in colors]
    for hy in range(o["h"]):
        for wx in range(o["w"]):
            def sid(layer):
                base = (((frame % o["anim"]) * o["pz"] * o["py"]) * o["px"] + direction % o["px"]) * o["layers"] + layer
                return o["ids"][(base * o["h"] + hy) * o["w"] + wx]
            basep = spr.pixels(sid(0))
            tmpl = spr.pixels(sid(1)) if o["layers"] > 1 else [None] * 1024
            ox, oy = (o["w"] - 1 - wx) * 32, (o["h"] - 1 - hy) * 32
            for i, c in enumerate(basep):
                if c is None:
                    continue
                r, g, b = c
                t = tmpl[i]
                if t:
                    tr, tg, tb = t
                    k = cols[0] if tr and tg and not tb else cols[1] if tr and not tg and not tb else \
                        cols[2] if not tr and tg and not tb else cols[3] if not tr and not tg and tb else None
                    if k:
                        r, g, b = r * k[0] // 255, g * k[1] // 255, b * k[2] // 255
                img[oy + i // 32][ox + i % 32] = (r, g, b)
    return img


# ---------- ruido y ayudas ----------

def make_noise(seed: int):
    rnd = random.Random(seed)
    perm = list(range(256)); rnd.shuffle(perm); perm += perm
    grad = [rnd.random() for _ in range(256)]

    def v(x: float, y: float) -> float:
        xi, yi = int(math.floor(x)) & 255, int(math.floor(y)) & 255
        xf, yf = x - math.floor(x), y - math.floor(y)
        u, w = xf * xf * (3 - 2 * xf), yf * yf * (3 - 2 * yf)
        a = grad[perm[perm[xi] + yi]]; b = grad[perm[perm[xi + 1] + yi]]
        c = grad[perm[perm[xi] + yi + 1]]; d = grad[perm[perm[xi + 1] + yi + 1]]
        return (a + (b - a) * u) * (1 - w) + (c + (d - c) * u) * w

    def fbm(x: float, y: float, oct_: int = 4) -> float:
        s, amp, tot = 0.0, 1.0, 0.0
        for _ in range(oct_):
            s += v(x, y) * amp; tot += amp; x *= 2.03; y *= 2.03; amp *= 0.5
        return s / tot
    return fbm


BAYER = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]


def lerp(a, b, t):
    return tuple(a[i] + (b[i] - a[i]) * t for i in range(3))


def ramp(stops, t):
    t = max(0.0, min(1.0, t))
    for (t0, c0), (t1, c1) in zip(stops, stops[1:]):
        if t <= t1:
            return lerp(c0, c1, (t - t0) / (t1 - t0) if t1 > t0 else 0)
    return stops[-1][1]


def dither_band(stops, t, x, y, levels=14):
    """Color de una rampa con bandas y tramado ordenado (look pixel art)."""
    q = t * (levels - 1) + (BAYER[y % 4][x % 4] / 16 - 0.5)
    return ramp(stops, round(max(0, min(levels - 1, q))) / (levels - 1))


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--things", type=Path, required=True)
    ap.add_argument("--seed", type=int, default=7)
    a = ap.parse_args()
    fbm = make_noise(a.seed)
    rnd = random.Random(a.seed)
    img = [[(0, 0, 0)] * W for _ in range(H)]

    def put(x, y, c):
        if 0 <= x < W and 0 <= y < H:
            img[y][x] = tuple(int(max(0, min(255, v))) for v in c)

    def blend(x, y, c, k):
        if 0 <= x < W and 0 <= y < H:
            put(x, y, lerp(img[y][x], c, k))

    sun = (112, 90)
    # cielo
    sky = [(0, (22, 26, 52)), (0.3, (44, 44, 88)), (0.55, (110, 64, 104)), (0.75, (206, 98, 72)),
           (0.9, (244, 156, 82)), (1.0, (252, 206, 128))]
    for y in range(HORIZON + 12):
        for x in range(W):
            t = y / HORIZON
            dx = (x - sun[0]) / W
            t2 = t - max(0, abs(dx) - 0.15) * 0.55 * t      # más frío lejos del sol
            c = dither_band(sky, t2, x, y)
            put(x, y, c)
    # resplandor y sol
    for y in range(HORIZON + 12):
        for x in range(W):
            d = math.hypot(x - sun[0], (y - sun[1]) * 1.6)
            if d < 60:
                blend(x, y, (255, 214, 140), (1 - d / 60) ** 2 * 0.55)
            if d < 9:
                put(x, y, (255, 240, 196) if d < 7 else (255, 222, 150))
    # nubes largas
    for band, (cy, thick, dark) in enumerate([(22, 14, (54, 48, 86)), (40, 10, (82, 62, 100)), (62, 8, (150, 84, 96))]):
        for y in range(cy - thick, cy + thick):
            for x in range(W):
                n = fbm(x / 46 + band * 13, y / 7 + band * 5, 4)
                edge = 1 - abs(y - cy) / thick
                if n * edge > 0.32:
                    lit = max(0, min(1, (y - (cy - thick)) / (2 * thick)))
                    warm = max(0, 1 - abs(x - sun[0]) / 220)
                    c = lerp(dark, (246, 150, 96) if band else (196, 112, 110), lit * (0.35 + 0.65 * warm))
                    if n * edge < 0.36:
                        c = lerp(c, (255, 190, 130), 0.5 * warm)     # borde iluminado
                    put(x, y, c)

    # montañas: lejanas, picos del medio, y loma
    def ridge(x, base, amp, freq, seed_off, peaks=()):
        h = base - fbm(x / freq + seed_off, seed_off, 5) * amp
        for px, ph, pw in peaks:
            h = min(h, base - ph * max(0, 1 - abs(x - px) / pw) ** 1.15 - fbm(x / 9 + seed_off, 3, 3) * 6)
        return h

    far = [ridge(x, 98, 26, 40, 3.1, [(60, 30, 70), (330, 34, 60)]) for x in range(W)]
    mid = [ridge(x, 108, 14, 30, 7.7, [(206, 66, 78), (250, 48, 46), (150, 36, 44)]) for x in range(W)]
    for layer, (prof, rock_lit, rock_dark, snow_line, fog) in enumerate([
            (far, (150, 116, 142), (92, 78, 118), 78, 0.35),
            (mid, (176, 128, 118), (88, 74, 98), 70, 0.0)]):
        for x in range(W):
            top = int(prof[x])
            slope = prof[min(W - 1, x + 4)] - prof[max(0, x - 4)]    # pendiente suavizada: sin rayas
            for y in range(top, 132):
                lit = slope > 0.6 or (abs(slope) <= 0.6 and fbm(x / 14 + layer, y / 10, 2) > 0.52)
                c = rock_lit if lit else rock_dark
                n = fbm(x / 9 + layer, y / 7, 3)
                c = lerp(c, (60, 52, 78), max(0, n - 0.58) * 0.8)
                if y < snow_line + fbm(x / 12, layer, 3) * 10 and y - top < 14:
                    c = (246, 222, 214) if lit else (170, 160, 196)
                c = lerp(c, (196, 140, 150), fog + (y - top) / 90 * 0.25)
                put(x, y, c)
    # mar de nubes
    for y in range(100, 122):
        for x in range(W):
            n = fbm(x / 22, y / 6 + 40, 4)
            k = 1 - abs(y - 110) / 12
            if n * k > 0.25:
                c = lerp((206, 176, 196), (250, 226, 222), max(0, min(1, (118 - y) / 14)))
                warm = max(0, 1 - abs(x - sun[0]) / 200)
                c = lerp(c, (255, 200, 160), 0.35 * warm)
                put(x, y, c)

    # loma del frente
    hill = [118 + math.sin(x / 70) * 3 + fbm(x / 30, 50, 3) * 6 for x in range(W)]
    grass = [(36, 54, 32), (50, 74, 40), (66, 96, 48), (84, 116, 56)]
    for x in range(W):
        top = int(hill[x])
        for y in range(top, H):
            depth = (y - top) / (H - top + 1)
            n = fbm(x / 4, y / 3 + 9, 3) + rnd.random() * 0.08
            i = min(3, max(0, int(n * 4.4 - depth * 1.6)))
            c = grass[i]
            if y - top < 2:
                c = lerp(c, (196, 168, 96), 0.55)           # borde con luz del atardecer
            c = lerp(c, (20, 22, 26), depth * 0.45)
            put(x, y, c)
        # pastos sueltos
        if rnd.random() < 0.35:
            for k in range(rnd.randint(1, 3)):
                put(x, top - k, lerp(grass[3], (190, 170, 90), 0.4))

    # camino
    for y in range(126, H):
        t = (y - 126) / (H - 126)
        cx = 205 - t * 10 + math.sin(y / 6) * 3 * (1 - t)
        half = 3 + t * 22
        for x in range(int(cx - half), int(cx + half) + 1):
            edge = abs(x - cx) / half
            n = fbm(x / 3, y / 2 + 80, 2)
            c = (128, 96, 64) if n > 0.45 else (110, 82, 56)
            if edge > 0.8:
                c = lerp(c, (64, 76, 40), 0.6)
            c = lerp(c, (24, 22, 24), t * 0.35)
            put(x, y, c)

    # piedras
    def rock(cx, cy, rx, ry):
        for y in range(cy - ry - 1, cy + ry + 2):
            for x in range(cx - rx - 1, cx + rx + 2):
                d = ((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2
                if d <= 1:
                    lx, ly = (x - cx) / rx, (y - cy) / ry
                    shade = 0.5 - lx * 0.35 - ly * 0.45
                    c = ramp([(0, (46, 44, 58)), (0.5, (98, 92, 104)), (1, (186, 150, 138))], shade)
                    if d > 0.8:
                        c = lerp(c, (30, 28, 36), 0.6)
                    put(x, y, c)
                elif d <= 1.35 and y > cy:
                    blend(x, y, (16, 18, 20), 0.35)          # sombra
    for cx, cy, rx, ry in [(30, 150, 18, 9), (70, 134, 9, 5), (120, 158, 12, 7), (300, 138, 11, 6), (350, 152, 20, 10),
                           (262, 160, 9, 5), (158, 128, 5, 3), (248, 127, 6, 3), (12, 128, 8, 4), (384, 126, 7, 4)]:
        rock(cx, cy, rx, ry)

    # sprites del juego
    things = a.things
    outfits = read_outfits((things / "Tibia.dat").read_bytes())
    spr = Spr((things / "Tibia.spr").read_bytes())

    def draw_sprite(sprite, x0, y0, tint=None, k=0.0, step=1):
        for yy in range(0, len(sprite), step):
            for xx in range(0, len(sprite[0]), step):
                c = sprite[yy][xx]
                if c is None:
                    continue
                if tint:
                    c = lerp(c, tint, k)
                put(x0 + xx // step, y0 + yy // step, c)

    party = [  # looktype, colores (cabeza, cuerpo, piernas, pies), x
        (131, (pal("6D6D6D"), pal("BF3F3F"), pal("484848"), pal("7F2A00")), 156),   # knight
        (129, (pal("BF943F"), pal("3F6ABF"), pal("7F5500"), pal("7F5500")), 189),   # paladin (hunter)
        (130, (pal("003FBF"), pal("002A7F"), pal("0055FF"), pal("242424")), 222),   # sorcerer (mage)
        (133, (pal("2A7F00"), pal("3FBF3F"), pal("007F2A"), pal("7F5500")), 255),   # druid (summoner)
    ]
    base_y = 128
    for look, colors, x in party:
        o = outfits[look]
        spr_img = outfit_image(o, spr, 0, 0, colors)                      # dirección 0 = de espaldas (norte)
        for sx in range(-7, 8):                                           # sombra
            for sy in range(-1, 2):
                if (sx / 7) ** 2 + sy ** 2 <= 1:
                    blend(x + 16 + sx - 8, base_y + 31 + sy - 8, (14, 16, 18), 0.45)
        draw_sprite(spr_img, x - o["disp"][0], base_y - o["disp"][1])
    # dragón volando a lo lejos, a mitad de tamaño y con algo del color del cielo
    dragon = outfits[34]
    dimg = outfit_image(dragon, spr, 3, 1)
    draw_sprite(dimg, 306, 30, tint=(150, 84, 110), k=0.35, step=2)

    # viñeta suave
    for y in range(H):
        for x in range(W):
            d = math.hypot((x - W / 2) / (W / 2), (y - H * 0.45) / (H * 0.75))
            if d > 0.75:
                blend(x, y, (6, 6, 10), min(0.55, (d - 0.75) * 0.9))

    # salida: PNG grande (x5) -> JPEG con ffmpeg
    OUT.mkdir(parents=True, exist_ok=True)
    big_w, big_h = W * SCALE, H * SCALE
    rows = []
    for y in range(H):
        line = b"".join(bytes(img[y][x]) * SCALE for x in range(W))
        rows.extend([b"\x00" + line] * SCALE)
    png = OUT / "hero-art.png"

    def chunk(t, c):
        return struct.pack(">I", len(c)) + t + c + struct.pack(">I", zlib.crc32(t + c) & 0xFFFFFFFF)
    png.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", big_w, big_h, 8, 2, 0, 0, 0))
                    + chunk(b"IDAT", zlib.compress(b"".join(rows), 6)) + chunk(b"IEND", b""))
    for w in (1960, 980):
        subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-i", str(png), "-vf", f"scale={w}:-1:flags=neighbor",
                        "-q:v", "3", str(OUT / f"hero-{w}.jpg")], check=True)
    png.unlink()
    print("listo:", ", ".join(str(OUT / f"hero-{w}.jpg") for w in (1960, 980)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
