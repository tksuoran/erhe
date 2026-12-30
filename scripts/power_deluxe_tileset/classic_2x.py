"""Generate Classic 2x. Use --baseline for nearest sampling with the corrected hex mask."""
import argparse
import json
from pathlib import Path

from PIL import Image

SETS = Path(__file__).resolve().parents[2] / "res/power_deluxe/tilesets"
BASE_COUNT = 56
WATER_START = BASE_COUNT + 5 * 64


def inset(y):
    # At pixel centers the left edge is x = abs(y - 12) / 2.
    return (abs(2 * y - 23) + 2) // 4


def refine_base(src, dst, i, j):
    center = src[i, j]
    for u, v in ((-1, -1), (1, -1), (-1, 1), (1, 1)):
        side = src[i + u, j]
        if side == center or side != src[i, j + v]:
            continue
        if side in (src[i - u, j], src[i, j - v]):
            continue
        # Follow a diagonal stroke or a filled bend. Leave checkerboard junctions alone.
        if side not in (src[i + u, j + v], src[i - u, j + v], src[i + u, j - v]):
            continue
        dst[2 * i + (u > 0), 2 * j + (v > 0)] = side


def refine_plain(tile, result, index):
    src, dst = tile.load(), result.load()
    grass = max(tile.getcolors())[1]
    for j in range(12):
        for i in range(14):
            color = src[i, j]
            if not color[3] or color == grass:
                continue
            # Keep connected patches, taper their tips and break up the grid of flecks.
            adjacent = [(u, v) for u, v in ((0, -1), (1, 0), (0, 1), (-1, 0))
                        if 0 <= i + u < 14 and 0 <= j + v < 12 and src[i + u, j + v] == color]
            if len(adjacent) >= 2:
                continue
            # Vary the position and direction without changing them between runs.
            phase = (i * 13 + j * 7 + i * j * 3 + index) % 17
            x, y = phase % 2, (phase // 2) % 2
            if adjacent:
                u, v = adjacent[0]
                if u:
                    x = int(u > 0)
                else:
                    y = int(v > 0)
                keep = 3
            else:
                keep = 1 if phase % 3 == 0 else 2
                if index == 37 and phase % 3 == 2:
                    keep = 3
                if 0 < i < 13 and 0 < j < 11 and all(
                    src[i + u, j + v] == grass for u in (-1, 0, 1) for v in (-1, 0, 1) if u or v
                ):
                    keep = 1
            corners = [(x, y), (1 - x, y), (x, 1 - y), (1 - x, 1 - y)]
            if phase % 5 < 2:
                corners[1], corners[2] = corners[2], corners[1]
            for dx, dy in corners:
                px, py = 2 * i + dx, 2 * j + dy
                if dst[px, py] == color:
                    if keep <= 0:
                        dst[px, py] = grass
                    keep -= 1


def enlarge(tile, index, baseline):
    result = Image.new("RGBA", (28, 24))
    src = tile.load()
    dst = result.load()
    for y in range(24):
        for x in range(inset(y), 28 - inset(y)):
            i, j = x // 2, y // 2
            if not src[i, j][3]:
                # Newly covered edge texel. Extend the nearest opaque run.
                i += 1 if x < 14 else -1
            color = src[i, j]
            assert color[3] == 255
            dst[x, y] = color
    if baseline:
        return result

    if index in (36, 37):
        refine_plain(tile, result, index)
        return result

    for j in range(1, 11):
        for i in range(1, 13):
            neighbors = {src[i + u, j + v] for u in (-1, 0, 1) for v in (-1, 0, 1) if u or v}
            # Keep the seam at nearest sampling wherever the neighborhood crosses it.
            if any(c[3] == 0 for c in neighbors):
                continue
            center = src[i, j]
            if len(neighbors) == 1 and center not in neighbors:
                background = neighbors.pop()
                for dy in range(2):
                    for dx in range(2):
                        if (dx, dy) != (j % 2, i % 2):
                            dst[2 * i + dx, 2 * j + dy] = background
            # Keep the square walls and windows of cities and the fortress.
            elif index < BASE_COUNT and index not in range(15, 20):
                refine_base(src, dst, i, j)
            elif index >= WATER_START:
                # Round a corner only when the two sides and their diagonal agree.
                for u, v in ((-1, -1), (1, -1), (-1, 1), (1, 1)):
                    side = src[i + u, j]
                    if (side != center and side == src[i, j + v] == src[i + u, j + v]
                            and src[i - u, j] == src[i, j - v] == center):
                        dst[2 * i + (u > 0), 2 * j + (v > 0)] = side
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", action="store_true")
    args = parser.parse_args()
    source = SETS / "classic/terrain_1.png"
    sheet = Image.open(source).convert("RGBA")
    assert sheet.size == (112, 756)
    output = Image.new("RGBA", (224, 1512))
    for index in range(504):
        x, y = index % 8 * 14, index // 8 * 12
        tile = sheet.crop((x, y, x + 14, y + 12))
        colors = {color for _, color in tile.getcolors()}
        if index >= WATER_START:
            assert len(colors) <= 3
        result = enlarge(tile, index, args.baseline)
        assert all(color in colors for _, color in result.getcolors())
        assert result.getchannel("A").histogram()[255] == 528
        output.paste(result, (2 * x, 2 * y))

    target = SETS / "classic_2x"
    target.mkdir(exist_ok=True)
    for name, data in [
        ("terrain_1.png", source.read_bytes()),
        ("tileset.json", (json.dumps({"name": "Classic 2x", "scales": [1, 2]}) + "\n").encode("ascii")),
    ]:
        path = target / name
        if not path.exists() or path.read_bytes() != data:
            path.write_bytes(data)
    temporary = target / "terrain_2.tmp"
    output.save(temporary, format="PNG", optimize=True)
    temporary.replace(target / "terrain_2.png")


if __name__ == "__main__":
    main()
