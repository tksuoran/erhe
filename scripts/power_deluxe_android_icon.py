#!/usr/bin/env python3
"""Makes the launcher icon of power_deluxe for Android from the art of the game: a unit icon on tiles of the terrain.

    python3 scripts/power_deluxe_android_icon.py

Writes the two layers of the adaptive icon to android-power_deluxe/app/src/main/res/. Needs Pillow; the results are committed.
"""
import re
import xml.etree.ElementTree as ElementTree
from pathlib import Path

from PIL import Image

ROOT      = Path(__file__).resolve().parent.parent
RESOURCES = ROOT / "android-power_deluxe" / "app" / "src" / "main" / "res"
TILES     = ROOT / "res" / "power_deluxe" / "power_deluxe.png"
UNIT      = ROOT / "res" / "power_deluxe" / "unit_icons" / "08_h_panzer.svg"
SVG       = "{http://www.w3.org/2000/svg}"
HREF      = "{http://www.w3.org/1999/xlink}href"

# src/power_deluxe/core/tile_shape.hpp
TILE_WIDTH, TILE_HEIGHT, COLUMN_WIDTH = 14, 12, 11

LAYER_DP    = 108 # of an adaptive icon; a circle of 66 dp in its middle is always seen
UNIT_DP     = 62  # width of the unit
PIXEL_SCALE = 12  # of a pixel of the tiles, in a layer of 432 pixels, 4 for each dp

SEA, SHORE, TOWN, PLAIN, FOREST, MOUNTAIN = (5, 0), (7, 0), (1, 2), (6, 3), (1, 5), (4, 3)
# (column, row) from the tile in the middle; an odd column is half a tile higher
MAP = {
    (-1, -1): FOREST, (0, -1): MOUNTAIN, (1, -1): MOUNTAIN,
    (-1,  0): FOREST, (0,  0): PLAIN,    (1,  0): TOWN,
    (-1,  1): SHORE,  (0,  1): PLAIN,    (1,  1): FOREST,
    (-1,  2): SEA,    (0,  2): SEA,      (1,  2): SHORE,
    (-2, -1): FOREST, (-2, 0): PLAIN,    (-2, 1): SEA, (-2, 2): SEA,
    ( 2, -1): PLAIN,  ( 2, 0): FOREST,   ( 2, 1): PLAIN, (2, 2): SEA,
}


def make_background():
    tiles = Image.open(TILES).convert("RGBA")
    size  = (LAYER_DP * 4) // PIXEL_SCALE
    layer = Image.new("RGBA", (size, size), (0, 0, 0, 255))
    for (column, row), (tile_x, tile_y) in MAP.items():
        x    = ((size - TILE_WIDTH) // 2) + (column * COLUMN_WIDTH)
        y    = ((size - TILE_HEIGHT) // 2) + (row * TILE_HEIGHT) - ((column % 2) * (TILE_HEIGHT // 2))
        left = tile_x * TILE_WIDTH
        top  = tile_y * TILE_HEIGHT
        tile = tiles.crop((left, top, left + TILE_WIDTH, top + TILE_HEIGHT))
        layer.paste(tile, (x, y), tile)
    layer = layer.resize((size * PIXEL_SCALE, size * PIXEL_SCALE), Image.NEAREST).convert("RGB")
    path  = RESOURCES / "drawable-nodpi" / "ic_launcher_background.png"
    layer.quantize(64).save(path, optimize=True)


def get_paths(element, inherited, by_id):
    """Yields (path data, attributes) in the order they are drawn."""
    attributes = {**inherited, **{key: value for key, value in element.attrib.items() if key != "id"}}
    if element.tag == SVG + "path":
        yield element.get("d"), attributes
    elif element.tag == SVG + "use":
        yield by_id[element.get(HREF)[1:]].get("d"), attributes
    for child in element:
        yield from get_paths(child, attributes, by_id)


def get_color(attributes, key):
    value = attributes.get(key, "none")
    if value == "currentColor":
        value = attributes["color"]
    if value == "none":
        return None
    return "#" + ("".join(2 * digit for digit in value[1:]) if len(value) == 4 else value[1:])


def make_foreground():
    svg     = ElementTree.parse(UNIT).getroot()
    group   = svg.find(SVG + "g")
    scale   = float(re.fullmatch(r"scale\(([\d.]+)\)", group.get("transform")).group(1))
    by_id   = {element.get("id"): element for element in svg.iter() if element.get("id")}
    width   = TILE_WIDTH  / scale
    height  = TILE_HEIGHT / scale
    size    = width * LAYER_DP / UNIT_DP # of the layer, in the units of the paths
    lines   = [
        '<?xml version="1.0" encoding="utf-8"?>',
        f'<!-- Made by scripts/{Path(__file__).name} from res/power_deluxe/unit_icons/{UNIT.name} -->',
        '<vector xmlns:android="http://schemas.android.com/apk/res/android"',
        f'    android:width="{LAYER_DP}dp" android:height="{LAYER_DP}dp"',
        f'    android:viewportWidth="{size:.3f}" android:viewportHeight="{size:.3f}">',
        f'    <group android:translateX="{(size - width) / 2:.3f}" android:translateY="{(size - height) / 2:.3f}">',
    ]
    for data, attributes in get_paths(group, {}, by_id):
        fields = [f'android:pathData="{data}"']
        fill   = get_color(attributes, "fill")
        stroke = get_color(attributes, "stroke")
        if fill:
            fields.append(f'android:fillColor="{fill}"')
        if stroke:
            fields += [
                f'android:strokeColor="{stroke}"', f'android:strokeWidth="{attributes["stroke-width"]}"',
                'android:strokeLineCap="round"', 'android:strokeLineJoin="round"',
            ]
        lines.append(f'        <path {" ".join(fields)} />')
    lines += ['    </group>', '</vector>', '']
    (RESOURCES / "drawable" / "ic_launcher_foreground.xml").write_text("\n".join(lines), encoding="ascii")


if __name__ == "__main__":
    make_background()
    make_foreground()
