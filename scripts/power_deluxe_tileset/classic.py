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
TERRAIN_ROWS = 63  # 7 of base terrains, 8 for each of the 7 groups
TILESET = {"name": "Classic", "scales": [1]}


def repo_root():
    return os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))


def make_outputs(root):
    sheet = Image.open(os.path.join(root, "res", "power_deluxe", "power_deluxe.png")).convert("RGBA")
    terrain = sheet.crop((0, 0, sheet.width, TERRAIN_ROWS * TILE_HEIGHT))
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
