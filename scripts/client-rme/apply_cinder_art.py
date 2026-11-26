#!/usr/bin/env python3
"""Replace the artwork for the five pieces from the Cinder and weapon batch."""
from __future__ import annotations

import argparse
import shutil
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

import add_custom_items as items
from add_black_dragon_look import decode_sprite, read_spr
from add_paladin_stars import _sprite_refs
from add_recolor_look import replace_sprites, sprite_record

THINGS = items.ROOT / "devtools/rme/rme-client-760"
SERVER_IDS = (20681, 20682, 20683, 20700, 20701)


def preview(path: Path, art: list[tuple[str, Image.Image, Image.Image]]) -> None:
    sheet = Image.new("RGB", (744, 372), "#1c1d23")
    draw = ImageDraw.Draw(sheet)
    title = ImageFont.load_default(size=18)
    label = ImageFont.load_default(size=13)
    draw.text((16, 13), "Retro76  /  Sprites de equipo", fill="#eee8e0", font=title)
    draw.text((16, 124), "Antes", fill="#c0b9b3", font=label)
    draw.text((16, 248), "Nuevo", fill="#eee8e0", font=label)
    draw.text((16, 340), "32 px", fill="#c0b9b3", font=label)
    for i, (name, old, new) in enumerate(art):
        x = 69 + i * 132
        draw.text((x + 1, 48), name, fill="#eee8e0", font=label)
        for y, icon in ((69, old), (195, new)):
            draw.rectangle((x, y, x + 116, y + 116), fill="#39363c", outline="#59535b")
            zoom = icon.resize((112, 112), Image.Resampling.NEAREST)
            sheet.paste(zoom, (x + 3, y + 3), zoom)
        draw.rectangle((x + 38, 324, x + 77, 363), fill="#39363c", outline="#59535b")
        sheet.paste(new, (x + 42, 328), new)
    sheet.save(path)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--things", type=Path, default=THINGS)
    parser.add_argument("--preview", type=Path)
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()

    dat = (args.things / "Tibia.dat").read_bytes()
    spr_path = args.things / "Tibia.spr"
    spr = spr_path.read_bytes()
    _, offsets = read_spr(spr)
    entries, _ = items.B.DatReader(dat).read_item_entries()
    by_client = {entry.client_id: entry for entry in entries}
    definitions = {item["server_id"]: item for item in items.NEW_ITEMS}
    owners = _sprite_refs(dat)
    replacements = {}
    art = []
    for server_id in SERVER_IDS:
        item = definitions[server_id]
        client_id = item["client_id"]
        sprite_ids = by_client[client_id].sprite_ids
        if len(sprite_ids) != 1 or not sprite_ids[0] or owners[sprite_ids[0]] != {f"item:{client_id}"}:
            raise SystemExit(f"{server_id}: se necesita un sprite instalado y exclusivo")
        sprite_id = sprite_ids[0]
        path = items.SPRITES / item["png"]
        new = Image.open(path).convert("RGBA")
        record, = items.sprite_records(path)
        if sprite_record(spr, offsets, sprite_id) != record:
            replacements[sprite_id] = record
        if args.preview:
            old = Image.new("RGBA", (32, 32))
            old.putdata(decode_sprite(spr, offsets, sprite_id))
            art.append((item["name"].title(), old, new))
        print(f"{server_id}: client {client_id}, sprite {sprite_id}")

    if args.preview:
        preview(args.preview, art)
    if args.apply and replacements:
        patched = replace_sprites(spr, offsets, replacements)
        backup = spr_path.with_name("Tibia.spr.bak-cinder-art")
        if not backup.exists():
            shutil.copy2(spr_path, backup)
        spr_path.write_bytes(patched)
    print(f"{len(replacements)} registros {'reemplazados' if args.apply else 'distintos'}")


if __name__ == "__main__":
    main()
