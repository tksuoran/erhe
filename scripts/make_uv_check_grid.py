#!/usr/bin/env python3
"""Write res/editor/images/uv_check_grid.png, the texture of level_shape_render.py --uv-check.

One image is one texture repeat (one tile, doc/plans/level_kit_texcoords.md T2). Image row 0 is
the top of the image and sits at v = 0 (T3): the red corner marks it. The u arrow points along
increasing u, the v arrow along increasing v. Every one of the 8 x 8 cells carries its label, the
column letter A - H counting along u and the row digit 0 - 7 along v (C3: the third cell along u,
the fourth along v); the F and the labels read upright and unmirrored when the map is unmirrored
seen from outside.
"""

import os

from PIL import Image, ImageDraw, ImageFont

SIZE = 1024
CELLS = 8
OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "res", "editor", "images", "uv_check_grid.png")


def arrow(draw, start, end, color, width):
    draw.line([start, end], fill=color, width=width)
    dx, dy = end[0] - start[0], end[1] - start[1]
    length = (dx * dx + dy * dy) ** 0.5
    ux, uy = dx / length, dy / length
    head = 5 * width
    tip = end
    left = (end[0] - (head * ux) - (0.5 * head * uy), end[1] - (head * uy) + (0.5 * head * ux))
    right = (end[0] - (head * ux) + (0.5 * head * uy), end[1] - (head * uy) - (0.5 * head * ux))
    draw.polygon([tip, left, right], fill=color)


def main():
    image = Image.new("RGB", (SIZE, SIZE), (235, 235, 235))
    draw = ImageDraw.Draw(image)
    cell = SIZE // CELLS
    for i in range(CELLS):
        for j in range(CELLS):
            if ((i + j) % 2) == 0:
                draw.rectangle([i * cell, j * cell, ((i + 1) * cell) - 1, ((j + 1) * cell) - 1], fill=(205, 215, 235))
    for i in range(CELLS + 1):
        draw.line([(i * cell, 0), (i * cell, SIZE)], fill=(90, 90, 90), width=2)
        draw.line([(0, i * cell), (SIZE, i * cell)], fill=(90, 90, 90), width=2)
    small = ImageFont.load_default(size=28)
    label = ImageFont.load_default(size=34)
    big = ImageFont.load_default(size=420)
    mid = ImageFont.load_default(size=64)
    draw.text((SIZE // 2 - 150, SIZE // 2 - 260), "F", fill=(30, 30, 30), font=big)   # asymmetric: shows mirroring and rotation
    arrow(draw, (150, 960), (870, 960), (0, 140, 0), 10)     # +u
    draw.text((880, 920), "u", fill=(0, 140, 0), font=mid)
    arrow(draw, (60, 150), (60, 870), (0, 0, 220), 10)       # +v
    draw.text((14, 880), "v", fill=(0, 0, 220), font=mid)
    draw.polygon([(0, 0), (150, 0), (0, 150)], fill=(230, 20, 20))   # image row 0, column 0: v = 0, u = 0
    draw.text((8, 4), "0,0", fill=(255, 255, 255), font=small)
    # Each cell's label at its top right corner: column letter along u, row digit along v.
    for i in range(CELLS):
        for j in range(CELLS):
            text = f"{chr(ord('A') + i)}{j}"
            left, top, right, bottom = draw.textbbox((0, 0), text, font=label)
            x = ((i + 1) * cell) - (right - left) - 10 - left
            y = (j * cell) + 8 - top
            draw.text((x, y), text, fill=(120, 30, 120), font=label)
    draw.rectangle([0, 0, SIZE - 1, SIZE - 1], outline=(0, 0, 0), width=6)
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    image.save(OUT)
    print(OUT)


if __name__ == "__main__":
    main()
