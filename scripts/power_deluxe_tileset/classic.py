#!/usr/bin/env python3
"""Writes the terrain set `classic` of power_deluxe from the sheet res/power_deluxe/power_deluxe.png.

doc/power_deluxe.md "Drawing the map". `--check` writes nothing and exits 1 when the files differ.
"""
import argparse
import io
import json
import os
import sys

from PIL import Image

TILE_WIDTH = 14
TILE_HEIGHT = 12
SHEET_ROWS = 63
BRIDGE_START = SHEET_ROWS * 8
TILESET = {"name": "Classic", "scales": [1]}


def repo_root():
    return os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))


def origin(index):
    return index % 8 * TILE_WIDTH, index // 8 * TILE_HEIGHT


def make_bridge(sheet, mask):
    def tile(index):
        x, y = origin(index)
        return sheet.crop((x, y, x + TILE_WIDTH, y + TILE_HEIGHT))

    if mask in (9, 18, 36):
        return tile(11 + (9, 18, 36).index(mask))

    palette = {c[0]: c for _, c in tile(11).getcolors() if c[3]}
    road = tile(56 + mask)
    pixels = road.load()
    inside = {(x, y) for x in range(14) for y in range(12) if pixels[x, y][3]}
    deck = {p for p in inside if pixels[p][0] in (0, 192)}
    rails = {(x + dx, y + dy) for x, y in deck for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))} - deck
    shadow = {(x + 1, y + 1) for x, y in deck | rails}
    for p in inside - deck:
        pixels[p] = palette[64 if p in rails else 22 if p in shadow else 50]
    return road


def make_outputs(root):
    sheet = Image.open(os.path.join(root, "res", "power_deluxe", "power_deluxe.png")).convert("RGBA")
    terrain = Image.new("RGBA", (sheet.width, (SHEET_ROWS + 8) * TILE_HEIGHT))
    terrain.paste(sheet.crop((0, 0, sheet.width, SHEET_ROWS * TILE_HEIGHT)))
    for mask in range(64):
        terrain.paste(make_bridge(sheet, mask), origin(BRIDGE_START + mask))
    terrain.paste(make_bridge(sheet, 21), origin(14))
    png = io.BytesIO()
    terrain.save(png, format="PNG", optimize=True)
    text = json.dumps(TILESET) + "\n"
    return {"terrain_1.png": png.getvalue(), "tileset.json": text.encode("ascii")}


def pixels_of(data):
    return Image.open(io.BytesIO(data)).convert("RGBA").tobytes()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--check", action="store_true", help="exit 1 when the committed files differ")
    args = parser.parse_args()

    root = repo_root()
    directory = os.path.join(root, "res", "power_deluxe", "tilesets", "classic")
    outputs = make_outputs(root)
    is_equal = True
    for name, data in outputs.items():
        path = os.path.join(directory, name)
        if args.check:
            if not os.path.isfile(path):
                print("missing: " + path)
                is_equal = False
                continue
            with open(path, "rb") as f:
                have = f.read()
            # PNG bytes may differ between Pillow versions: compare pixels
            same = (pixels_of(have) == pixels_of(data)) if name.endswith(".png") else (have == data)
            if not same:
                print("differs: " + path)
                is_equal = False
        else:
            os.makedirs(directory, exist_ok=True)
            with open(path, "wb") as f:
                f.write(data)
            print("wrote " + path)
    return 0 if is_equal else 1


if __name__ == "__main__":
    sys.exit(main())
