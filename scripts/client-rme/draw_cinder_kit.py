#!/usr/bin/env python3
"""Sprites originales del kit de ceniza: visor, escudo cometa y flail.

Arte original con paletas de acero bruñido, latón y brasa.
32x32, sin suavizado. Los PNG los instala add_custom_items.py.

  python3.11 scripts/client-rme/draw_cinder_kit.py
"""
from __future__ import annotations

import sys
from pathlib import Path

from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from lib.project_root import project_root

ROOT = project_root()
OUT = ROOT / "devtools/zagan-test/custom-sprites"
PREVIEW = ROOT / "docs/items-and-map/img/cinder-kit.png"

INK = "#201b25"
STEEL = ("#353741", "#4c5360", "#6c7988", "#97a7b0", "#cbd7d5", "#f2f4df")
BRONZE = ("#46272a", "#773f35", "#af6542", "#db995e", "#f3c183", "#ffe6ad")
EMBER = ("#752d32", "#b44336", "#ed773f", "#ff9e56", "#ffda86", "#fff5c4")


def blank() -> Image.Image:
    return Image.new("RGBA", (32, 32))


def visor() -> Image.Image:
    """Brushed steel visor seen at an angle, with a recessed amber slit."""
    image = blank()
    d = ImageDraw.Draw(image)
    d.polygon([(5, 16), (6, 11), (9, 7), (14, 4), (21, 4), (25, 6), (28, 11),
               (29, 16), (28, 22), (26, 26), (22, 29), (15, 28), (10, 26),
               (7, 22), (6, 20)], fill=INK)
    d.polygon([(6, 16), (7, 11), (10, 8), (15, 5), (21, 5), (25, 7), (27, 11),
               (28, 15), (27, 21), (25, 26), (22, 28), (15, 27), (10, 25),
               (8, 22), (7, 19)], fill=STEEL[0])
    d.polygon([(7, 15), (8, 11), (11, 8), (15, 6), (21, 5), (25, 8), (26, 12),
               (22, 16), (15, 16), (9, 17)], fill=STEEL[2])
    d.polygon([(8, 13), (10, 10), (15, 7), (21, 6), (23, 8), (19, 9),
               (15, 10), (12, 13), (10, 15), (7, 15)], fill=STEEL[3])
    d.line([(9, 11), (14, 8), (18, 7), (20, 7)], fill=STEEL[4])
    d.line([(13, 8), (16, 7), (18, 7)], fill=STEEL[5])
    d.polygon([(23, 8), (26, 10), (27, 13), (27, 17), (24, 20), (23, 15),
               (21, 13)], fill=STEEL[1])
    d.line([(23, 9), (25, 11), (26, 15)], fill=STEEL[3])
    d.polygon([(7, 16), (11, 13), (17, 12), (23, 13), (24, 16), (23, 19),
               (17, 21), (12, 21), (8, 20)], fill=INK)
    d.line([(8, 16), (11, 14), (17, 13), (22, 14)], fill=BRONZE[3])
    d.line([(10, 17), (13, 16), (17, 16), (20, 15), (22, 16)], fill=EMBER[2])
    d.line([(12, 16), (16, 16), (19, 15)], fill=EMBER[4])
    d.point((16, 16), fill=EMBER[5])
    d.polygon([(8, 20), (12, 21), (17, 21), (20, 19), (23, 18), (22, 24),
               (18, 26), (13, 25), (10, 24)], fill=STEEL[1])
    d.polygon([(10, 21), (15, 22), (18, 21), (18, 24), (15, 25), (12, 24)],
              fill=STEEL[2])
    d.line([(12, 22), (15, 23), (17, 22)], fill=STEEL[4])
    d.line([(13, 24), (16, 24)], fill=STEEL[0])
    d.polygon([(23, 19), (26, 16), (28, 16), (27, 21), (25, 25), (22, 27),
               (21, 25)], fill=STEEL[2])
    d.line([(25, 18), (24, 22), (22, 24)], fill=STEEL[4])
    d.point([(26, 19), (23, 25)], fill=BRONZE[4])
    return image


def kite() -> Image.Image:
    """Convex kite shield with brass bevels and an enamel ember crest."""
    image = blank()
    d = ImageDraw.Draw(image)
    d.polygon([(5, 7), (11, 5), (17, 2), (22, 5), (28, 7), (28, 15), (26, 21),
               (22, 26), (17, 30), (12, 27), (8, 23), (5, 17), (4, 12)], fill=INK)
    d.polygon([(6, 8), (12, 6), (17, 3), (22, 6), (27, 8), (27, 15), (25, 21),
               (21, 26), (17, 29), (12, 26), (9, 22), (6, 17), (5, 12)], fill=BRONZE[2])
    d.polygon([(17, 3), (22, 6), (27, 8), (27, 15), (25, 21), (21, 26),
               (17, 29), (18, 25), (22, 19), (24, 12)], fill=BRONZE[0])
    d.line([(6, 8), (12, 6), (17, 3), (22, 6), (26, 8)], fill=BRONZE[4])
    d.line([(6, 9), (5, 12), (6, 16), (8, 20)], fill=BRONZE[4])
    d.line([(11, 6), (14, 5), (17, 4)], fill=BRONZE[5])
    d.polygon([(8, 10), (13, 8), (17, 6), (21, 8), (24, 9), (24, 15),
               (22, 20), (19, 24), (17, 26), (13, 24), (10, 20), (8, 15)],
              fill="#31252e")
    d.polygon([(8, 10), (13, 8), (17, 6), (19, 9), (18, 15), (15, 20),
               (13, 23), (10, 20), (8, 15)], fill="#583c42")
    d.polygon([(9, 11), (15, 9), (17, 7), (18, 9), (15, 10), (12, 11),
               (10, 14), (9, 15)], fill="#77535a")
    d.line([(9, 10), (13, 9), (17, 7)], fill=BRONZE[1])
    d.polygon([(17, 9), (18, 12), (21, 13), (22, 16), (20, 20), (17, 23),
               (14, 20), (12, 18), (12, 15), (14, 13), (14, 16), (16, 14)],
              fill=BRONZE[0])
    d.polygon([(17, 10), (18, 14), (20, 13), (21, 16), (19, 20), (17, 21),
               (14, 20), (13, 17), (14, 15), (15, 17), (17, 14)], fill=EMBER[1])
    d.polygon([(17, 14), (17, 17), (19, 15), (19, 18), (17, 20),
               (15, 19), (15, 17)], fill=EMBER[3])
    d.line([(16, 19), (17, 18), (18, 17)], fill=EMBER[4])
    d.point([(7, 9), (17, 5), (25, 9), (17, 27)], fill=BRONZE[5])
    d.line([(24, 20), (22, 23), (19, 26)], fill=BRONZE[3])
    return image


def flail() -> Image.Image:
    """A furnace-red mace head on interlocking steel chain links."""
    image = blank()
    d = ImageDraw.Draw(image)
    d.line([(5, 27), (12, 20)], fill=INK, width=6)
    d.line([(5, 27), (12, 20)], fill=BRONZE[0], width=4)
    d.line([(5, 26), (11, 20)], fill=BRONZE[2], width=2)
    d.line([(6, 28), (12, 22)], fill="#704135")
    for x, y in ((6, 25), (8, 23), (10, 21)):
        d.line([(x, y), (x + 2, y + 2)], fill=BRONZE[1])
        d.point((x, y), fill=BRONZE[4])
    d.polygon([(2, 28), (4, 25), (7, 28), (6, 30), (3, 30)], fill=INK)
    d.polygon([(3, 28), (4, 26), (6, 28), (5, 29), (3, 29)], fill=BRONZE[2])
    d.line([(3, 28), (4, 27)], fill=BRONZE[4])
    d.line([(11, 20), (13, 22)], fill=BRONZE[4])
    for x, y in ((13, 19), (15, 17), (17, 15), (19, 13)):
        d.polygon([(x - 2, y), (x, y - 2), (x + 2, y - 1), (x + 2, y + 1),
                   (x, y + 3), (x - 2, y + 2)], fill=INK)
        d.line([(x - 1, y + 1), (x, y - 1), (x + 1, y), (x, y + 2)], fill=STEEL[3])
        d.point((x, y - 1), fill=STEEL[4])
    d.polygon([(15, 5), (19, 5), (21, 2), (23, 1), (25, 5), (28, 4), (30, 5),
               (28, 9), (31, 11), (31, 13), (27, 14), (28, 17), (25, 18),
               (23, 16), (20, 19), (18, 18), (18, 15), (15, 14), (14, 11),
               (16, 9), (14, 7)], fill=INK)
    d.polygon([(16, 6), (20, 6), (22, 3), (23, 2), (24, 6), (28, 5), (29, 5),
               (27, 9), (30, 12), (26, 13), (27, 16), (25, 17), (23, 15),
               (20, 18), (19, 17), (19, 14), (16, 13), (15, 11), (17, 9)],
              fill=BRONZE[2])
    d.polygon([(18, 8), (22, 5), (25, 6), (27, 9), (27, 12), (24, 15),
               (21, 15), (18, 12)], fill=BRONZE[0])
    d.polygon([(19, 9), (22, 7), (25, 8), (26, 10), (24, 13), (21, 14),
               (19, 12)], fill=EMBER[0])
    d.polygon([(20, 10), (22, 8), (24, 9), (25, 11), (23, 12), (21, 12)],
              fill=EMBER[2])
    d.line([(21, 10), (22, 9), (23, 10)], fill=EMBER[5])
    d.line([(16, 6), (19, 7), (22, 5), (23, 3)], fill=BRONZE[4])
    d.line([(24, 7), (27, 6), (28, 6)], fill=BRONZE[5])
    d.line([(24, 14), (26, 12), (29, 12)], fill=BRONZE[3])
    d.point([(16, 11), (20, 15), (24, 12)], fill=BRONZE[4])
    return image


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    PREVIEW.parent.mkdir(parents=True, exist_ok=True)
    images = {"ashglass_visor.png": visor(), "cinder_kite.png": kite(), "cinder_flail.png": flail()}
    for name, image in images.items():
        if image.size != (32, 32):
            raise SystemExit(name)
        image.save(OUT / name)
    sheet = Image.new("RGBA", (32 * 3 * 4 + 16, 32 * 4), (40, 44, 48, 255))
    for i, image in enumerate(images.values()):
        sheet.alpha_composite(image.resize((128, 128), Image.NEAREST), (8 + i * 128, 0))
    sheet.save(PREVIEW)
    print(f"png en {OUT}")
    print(f"preview {PREVIEW}")


if __name__ == "__main__":
    main()
