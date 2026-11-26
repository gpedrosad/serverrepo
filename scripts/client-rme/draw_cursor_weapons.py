#!/usr/bin/env python3
"""Siluetas propias de obsidian falchion (20700) y coral cleaver (20701).

No recolorea un arma vanilla: el dibujo sale de polígonos nuevos.
  python3.11 scripts/client-rme/draw_cursor_weapons.py
"""
from __future__ import annotations

import argparse
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "devtools" / "zagan-test" / "custom-sprites"


def obsidian_falchion() -> Image.Image:
    image = Image.new("RGBA", (32, 32))
    d = ImageDraw.Draw(image)
    ink = "#201a2a"
    # The hooked tip tapers into a broad, single-edged blade.
    d.polygon([(28, 1), (29, 3), (29, 7), (27, 12), (23, 17), (18, 21),
               (14, 24), (8, 20), (9, 17), (15, 14), (20, 10), (24, 6)], fill=ink)
    d.polygon([(28, 2), (28, 7), (26, 12), (22, 16), (17, 20), (14, 23),
               (9, 20), (10, 18), (16, 15), (21, 11), (25, 6)], fill="#524760")
    d.polygon([(28, 3), (26, 8), (23, 12), (18, 17), (13, 21), (10, 20),
               (11, 18), (16, 15), (21, 11), (25, 6)], fill="#302b42")
    d.polygon([(28, 3), (28, 7), (26, 12), (22, 16), (17, 20), (14, 23),
               (13, 21), (18, 17), (23, 13), (26, 8)], fill="#9a92b3")
    d.line([(28, 4), (27, 8), (25, 11), (22, 14), (18, 17)], fill="#c3c2d2")
    d.line([(26, 9), (24, 12), (22, 14)], fill="#e3e1e1")
    d.line([(11, 18), (16, 15), (20, 12), (24, 8)], fill="#7b7192")
    d.line([(13, 19), (16, 17), (19, 15), (21, 13)], fill="#ab738c")
    d.line([(14, 19), (17, 17), (19, 15)], fill="#dda0a4")
    # Leather grip, brass guard and a restrained ruby at the collar.
    d.line([(4, 27), (10, 21)], fill=ink, width=6)
    d.line([(5, 26), (10, 21)], fill="#61353d", width=4)
    d.line([(5, 25), (9, 21)], fill="#a26057")
    for x, y in ((5, 25), (7, 23), (9, 21)):
        d.line([(x, y), (x + 1, y + 2)], fill="#cf9874")
    d.polygon([(2, 28), (3, 25), (6, 25), (7, 28), (5, 30), (2, 30)], fill=ink)
    d.polygon([(3, 28), (4, 26), (6, 27), (5, 29), (3, 29)], fill="#c58c62")
    d.point((4, 27), fill="#ffe0a2")
    d.polygon([(6, 14), (8, 15), (10, 18), (14, 21), (18, 22), (19, 24),
               (16, 26), (13, 24), (9, 22), (6, 18), (5, 16)], fill=ink)
    d.polygon([(6, 16), (7, 15), (9, 18), (13, 21), (16, 22), (18, 24),
               (16, 25), (13, 23), (9, 21), (7, 18)], fill="#ac6b52")
    d.line([(7, 16), (9, 19), (13, 22), (16, 23), (17, 24)], fill="#f0b986")
    d.point((11, 20), fill="#e89ba1")
    return image


def coral_cleaver() -> Image.Image:
    image = Image.new("RGBA", (32, 32))
    d = ImageDraw.Draw(image)
    ink = "#281d24"
    # Tidewood shaft with dull brass ferrules.
    d.line([(12, 9), (27, 28)], fill=ink, width=6)
    d.line([(13, 10), (26, 27)], fill="#71483b", width=4)
    d.line([(12, 11), (25, 27)], fill="#b97650", width=2)
    d.line([(16, 15), (24, 25)], fill="#e2a570")
    for x, y in ((21, 22), (23, 24), (25, 26)):
        d.line([(x - 1, y), (x + 1, y - 2)], fill="#2e5659", width=2)
        d.point((x, y - 1), fill="#82b5a5")
    d.polygon([(24, 27), (27, 25), (30, 29), (27, 31), (25, 30)], fill=ink)
    d.polygon([(25, 27), (27, 26), (29, 29), (27, 30), (26, 29)], fill="#b47d57")
    d.point((27, 27), fill="#f4c094")
    # A single crescent edge surrounds the turquoise socket.
    d.polygon([(7, 3), (10, 2), (11, 5), (14, 7), (18, 7), (21, 9), (22, 12),
               (20, 15), (17, 16), (14, 19), (12, 23), (8, 24), (5, 22),
               (3, 19), (2, 15), (2, 11), (4, 7)], fill=ink)
    d.polygon([(7, 4), (9, 3), (10, 6), (14, 8), (18, 8), (20, 10), (21, 12),
               (19, 14), (16, 15), (13, 18), (11, 22), (8, 23), (6, 21),
               (4, 19), (3, 15), (3, 11), (5, 7)], fill="#a34349")
    d.polygon([(7, 4), (9, 4), (8, 7), (6, 10), (5, 14), (6, 18), (8, 20),
               (10, 21), (11, 21), (10, 22), (8, 22), (6, 21), (4, 18),
               (3, 15), (3, 11), (5, 7)], fill="#f2b99d")
    d.line([(7, 5), (5, 8), (4, 11), (4, 14)], fill="#ffe8cb")
    d.line([(5, 17), (6, 19), (8, 21)], fill="#ffe8cb")
    d.polygon([(8, 7), (11, 7), (14, 9), (16, 9), (14, 12), (11, 14),
               (8, 18), (7, 17), (6, 14), (6, 11)], fill="#db7772")
    d.line([(7, 11), (9, 10), (12, 10)], fill="#f4a89b")
    d.line([(7, 14), (9, 12), (12, 11)], fill="#ed9285")
    d.line([(8, 17), (10, 14), (13, 12)], fill="#f4a89b")
    d.polygon([(14, 9), (17, 8), (19, 9), (21, 12), (19, 14), (16, 15),
               (14, 13)], fill="#253940")
    d.polygon([(15, 10), (17, 9), (19, 10), (20, 12), (18, 13), (16, 13)],
              fill="#4f8a86")
    d.line([(15, 10), (17, 9), (19, 10)], fill="#a3d1be")
    d.point((17, 11), fill="#e5e4bc")
    d.point((18, 12), fill="#32726f")
    return image


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out-dir", type=Path, default=OUT)
    args = ap.parse_args()
    args.out_dir.mkdir(parents=True, exist_ok=True)
    for name, image in (("obsidian_falchion", obsidian_falchion()), ("coral_cleaver", coral_cleaver())):
        path = args.out_dir / f"{name}.png"
        image.save(path)
        print(path)


if __name__ == "__main__":
    main()
