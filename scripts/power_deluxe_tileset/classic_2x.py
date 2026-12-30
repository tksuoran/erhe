"""Generate Classic 2x. Use --baseline for nearest sampling with the corrected hex mask."""
import argparse
from collections import Counter, defaultdict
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
            corners = [(x, y), (1 - x, y), (x, 1 - y), (1 - x, 1 - y)]
            if phase % 5 < 2:
                corners[1], corners[2] = corners[2], corners[1]
            for dx, dy in corners:
                px, py = 2 * i + dx, 2 * j + dy
                if dst[px, py] == color:
                    if keep <= 0:
                        dst[px, py] = grass
                    keep -= 1


def refine_marks(tile, result):
    src, dst = tile.load(), result.load()
    links_by_pixel = {}
    for j in range(12):
        for i in range(14):
            if src[i, j][3]:
                links_by_pixel[i, j] = [
                    (u, v) for u in (-1, 0, 1) for v in (-1, 0, 1)
                    if (u or v) and 0 <= i + u < 14 and 0 <= j + v < 12 and src[i + u, j + v] == src[i, j]
                ]

    forbidden = defaultdict(set)
    dots = {}
    for (i, j), links in links_by_pixel.items():
        color = src[i, j]
        sides = sum(u == 0 or v == 0 for u, v in links)
        if sides >= 2:
            continue
        # Include the extra edge texel copied from this mark by the hex mask.
        pixels = []
        for y in (2 * j, 2 * j + 1):
            for x in range(max(inset(y), 2 * i - 1), min(28 - inset(y), 2 * i + 3)):
                if dst[x, y] == color and (x // 2 == i or not src[x // 2, j][3]):
                    pixels.append((x, y))
        keep = 1 if not links else 2 if not sides else 3
        if links and len(pixels) <= keep:
            continue

        def support(pixel):
            x, y = pixel
            u, v = 2 * (x - 2 * i) - 1, 2 * (y - 2 * j) - 1
            return (x // 2 == i, max((u * a + v * b for a, b in links), default=0),
                    x % 2 == j % 2, y % 2 == i % 2)

        pixels.sort(key=support, reverse=True)
        for pixel in pixels[keep:]:
            forbidden[pixel].add(color)
        if not links:
            # Protect the single dot from fills in adjacent quads too.
            x, y = pixels[0]
            dots[x, y] = color
            for a in range(x - 1, x + 2):
                for b in range(y - 1, y + 2):
                    if (a, b) != (x, y) and 0 <= b < 24 and inset(b) <= a < 28 - inset(b):
                        forbidden[a, b].add(color)

    for (x, y), excluded in forbidden.items():
        if dst[x, y] not in excluded:
            continue
        votes = Counter()
        for a in range(x // 2 - 1, x // 2 + 2):
            for b in range(y // 2 - 1, y // 2 + 2):
                if (a, b) in links_by_pixel and src[a, b] not in excluded:
                    distance = abs(4 * a + 1 - 2 * x) + abs(4 * b + 1 - 2 * y)
                    votes[src[a, b]] += (4 if links_by_pixel[a, b] else 1) / distance
        # Keep a stroke tip intact when tapering would import a distant color.
        if not votes:
            continue
        dst[x, y] = votes.most_common(1)[0][0]

    for (x, y), color in dots.items():
        assert dst[x, y] == color
        assert all(
            dst[a, b] != color
            for a in range(max(0, x - 1), min(28, x + 2))
            for b in range(max(0, y - 1), min(24, y + 2)) if (a, b) != (x, y)
        )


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
        refine_marks(tile, result)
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
    if index < BASE_COUNT:
        refine_marks(tile, result)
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
