"""Build the 56 base and 7 x 64 connected terrain SVGs in power_deluxe.png order."""

import json
import math
import re
from collections import Counter, defaultdict
from functools import lru_cache
from pathlib import Path
from random import Random

from PIL import Image

RES = Path(__file__).resolve().parents[1] / "res" / "power_deluxe"
OUTPUT = RES / "terrain"
# Art coordinates are ten times the source cell. Construct joins in regular hex space.
HEIGHT = 70 * math.sqrt(3)
SCALE_Y = HEIGHT / 120
APOTHEM = HEIGHT / 2
NORMALS = (-1j, complex(math.sqrt(3) / 2, -.5), complex(math.sqrt(3) / 2, .5),
           1j, complex(-math.sqrt(3) / 2, .5), complex(-math.sqrt(3) / 2, -.5))
HEX = "M35 0H105L140 60 105 120H35L0 60Z"
GROUPS = ("road", "peak", "forest", "mountain", "coast", "medium_water", "deep_water")

# Original atlas swatches, plus intermediate tones for continuous shading.
DEEP, MID, LIGHT = "0a4f8e", "165f9e", "326fae"
GRASS, LEAF, EARTH = "709044", "306017", "af8145"
STONE, LIT, SHADE = "909081", "c0c0b1", "606060"
DARK, BLACK, SNOW = "404050", "000000", "f0f0f0"
SUN, ICE, RED = "efd185", "81afee", "ef6447"
MEADOW, MOSS, PINE = "91aa56", "557831", "234d27"


def number(value):
    return f"{round(value, 5) + 0:.5f}".rstrip("0").rstrip(".")


def point(z):
    return f"{number(70 + z.real)} {number(60 + z.imag / SCALE_Y)}"


def path(color, d):
    return f'<path fill="#{color}" d="{d}"/>'


def polygon(color, *vertices):
    return path(color, "M" + " ".join(map(point, vertices)) + "Z")


def motif(x, y, scale, *items):
    return f'<g transform="translate({x} {y}) scale({scale})">' + "".join(items) + "</g>"


def save(index, name, title, parts):
    lines = [
        f'<svg xmlns="http://www.w3.org/2000/svg" width="140" height="{HEIGHT:.12f}" viewBox="0 0 140 {HEIGHT:.12f}">',
        f'  <title>{title}</title>',
        f'  <g transform="scale(1 {SCALE_Y:.15f})">',
        *("    " + item for item in parts),
        '  </g>',
        '</svg>',
    ]
    (OUTPUT / f"{index:03}_{name}.svg").write_text("\n".join(lines) + "\n", encoding="ascii")


def directions(mask):
    return [i for i in range(6) if mask & (1 << i)]


def road_edge(i, width, cover):
    # Recess hidden paint so only the visible color contributes antialiasing at a seam.
    n = NORMALS[i]
    points = [n * (APOTHEM - width * 1j), n * (APOTHEM + width * 1j)]
    if cover:
        points[1:1] = [n * (APOTHEM - cover * 1j), n * (APOTHEM - 8 - (cover - 3) * 1j),
                       n * (APOTHEM - 8 + (cover - 3) * 1j), n * (APOTHEM + cover * 1j)]
    return points


def road_ground(mask):
    vertices = []
    for i, n in enumerate(NORMALS):
        if mask & (1 << i):
            vertices.extend(road_edge(i, 35, 18))
        else:
            vertices.append(n * (APOTHEM + 35j))
    return "M" + " ".join(map(point, vertices)) + "Z"


def grass(x, y, scale=1):
    return motif(x, y, scale,
                 path(MOSS, "M0 4Q-4 -1 -9 -2Q-4 -3 -1 0L1 -7 3 0Q5 -3 9 -3L4 4Z"),
                 path(MEADOW, "M0 4 -3 -4Q2 -2 2 4Z"))


def rock(x, y, scale=1):
    return motif(x, y, scale,
                 path(SHADE, "M-12 4 -6 -5 3 -8 10 -3 13 5 1 7Z"),
                 path(STONE, "M-12 4 -6 -5 3 -8 4 2 -2 5Z"),
                 path(LIT, "M-6 -5 3 -8 10 -3 3 -5 -8 0Z"))


def clearance(z):
    return APOTHEM - max((z * n.conjugate()).real for n in NORMALS)


def roadside(index, outline, bridge):
    # Rebuild the atlas flecks below the pavement, including the gaps between spokes.
    parts = [path(LIGHT if bridge else GRASS, outline)]
    colors = (MID,) if bridge else (LEAF, STONE, EARTH)
    rng = Random(index)
    marks = defaultdict(list)
    source = pixels(index)
    for z, color in source:
        if color not in colors:
            continue
        z = z * .94 + complex(rng.uniform(-2.6, 2.6), rng.uniform(-2.6, 2.6))
        radius = min(clearance(z) - 1, rng.uniform(6, 11))
        if radius < 1:
            continue
        offset = complex(1, rng.uniform(-.6, .6))
        offset /= abs(offset)
        shape = []
        for i in range(8):
            angle = i * math.pi / 4
            v = complex(math.cos(angle), .72 * math.sin(angle))
            shape.append(z + v * offset * radius * rng.uniform(.36, 1))
        marks[color].append(smooth_loop(shape, set()))
        if radius > 6 and rng.random() < .42:
            x, y = round(z.real+70), round(z.imag/SCALE_Y+60)
            if color == LEAF:
                parts.append(grass(x, y, .49))
            elif color == STONE:
                parts.append(rock(x, y, .36))
    # Chips of gravel and torn turf soften the shoulder without changing the lane.
    for z, color in source:
        if color != DARK or bridge or clearance(z) < 8:
            continue
        angle = rng.uniform(0, math.tau)
        for k in range(3):
            n = complex(math.cos(angle+k*2.1), math.sin(angle+k*2.1))
            p = z + 4.5*n
            marks[rng.choice((MOSS, SHADE, STONE))].append(
                smooth_loop([p + n*v for v in (-2, -2j, 2.4, 1j)], set()))
    parts[1:1] = [path(color, "".join(items)) for color, items in marks.items()]
    return parts


def strip(color, i, width):
    side = NORMALS[i] * (1j * width)
    return polygon(color, -side, *road_edge(i, width, 11 if color == DARK else 0), side)


def bend(i, span):
    # The edge tangents intersect at the common center of the two circular borders.
    j = (i + span) % 6
    radius = APOTHEM * math.tan(span * math.pi / 6)
    turn = math.pi * (3 - span) / 3
    center = NORMALS[i] * (APOTHEM + 1j * radius)

    def arc(r, sweep, end):
        return f"A{number(r)} {number(r / SCALE_Y)} 0 0 {sweep} {point(end)}"

    parts = []
    for color, w, cover in ((DARK, 18, 11), (BLACK, 11, 0)):
        a = road_edge(i, w, cover)
        b = road_edge(j, w, cover)
        parts.append(path(color, "M" + " ".join(map(point, a)) + arc(radius - w, 0, b[0])
                          + "L" + " ".join(map(point, b[1:])) + arc(radius + w, 1, a[0]) + "Z"))
    count = round(turn * radius / 26)
    for k in range(count):
        angle = -turn * (k + .5) / count
        n = -1j * NORMALS[i] * complex(math.cos(angle), math.sin(angle))
        a = center + n * radius
        parts.append(polygon(LIT, *(a + n * dz for dz in (-2-5j, 2-5j, 2+5j, -2+5j))))
    return parts


def road(mask, bridge=False):
    outline = road_ground(mask)
    index = 11 + directions(mask)[0] if bridge else 56 + mask
    parts = roadside(index, outline, bridge)
    sides = directions(mask)
    if len(sides) == 2:
        i, j = sides
        if j - i != 3:
            return parts + (bend(i, j - i) if j - i < 3 else bend(j, 6 + i - j))
    if not sides:
        return parts + [path(DARK, "M70 27Q87 27 87 44V76A17 17 0 0 1 53 76V44Q53 27 70 27Z"),
                        path(BLACK, "M70 34Q80 34 80 44V76A10 10 0 0 1 60 76V44Q60 34 70 34Z"),
                        path(LIT, "M68 54H72V66H68Z")]
    for color, width in ((DARK, 18), (BLACK, 11)):
        for i in sides:
            parts.append(strip(color, i, width))
        parts.append(f'<circle cx="70" cy="60" r="{width}" fill="#{color}"/>')
    for i in sides:
        n = NORMALS[i]
        for offset in (17, 43):
            a = offset * n
            parts.append(polygon(LIT, a - 2j*n, a + 2j*n, a + (11+2j)*n, a + (11-2j)*n))
    return parts


def crown(x, y, scale, leaf=LEAF, highlight=MOSS):
    return motif(x, y, scale,
        path(PINE, "M-14 3Q-19 -6 -10 -10Q-4 -19 6 -13Q17 -13 16 -3Q23 6 13 10Q10 19 -1 15Q-11 20 -14 11Q-20 8 -14 3Z"),
        path(leaf, "M-15 2Q-19 -7 -10 -11Q-7 -19 5 -14Q12 -15 14 -7Q21 -2 14 5Q15 12 4 11Q-1 16 -7 10Q-16 12 -15 2Z"),
        path(highlight, "M-15 2Q-19 -7 -10 -11Q-7 -19 5 -14Q10 -15 13 -10Q6 -12 4 -8Q-4 -11 -6 -4Q-12 -4 -15 2Z"),
        path(highlight, "M-3 3Q0 -3 7 0Q2 0 -3 3Z"))


# Samples per side of the triangular contour mesh.
STEPS = 13


@lru_cache(None)
def atlas():
    with Image.open(RES / "power_deluxe.png") as image:
        return image.convert("RGBA")


def pixels(index):
    image = atlas()
    tx, ty = index % 8 * 14, index // 8 * 12
    pixels = []
    for y in range(12):
        for x in range(14):
            r, g, b, a = image.getpixel((tx + x, ty + y))
            if a:
                color = f"{r:02x}{g:02x}{b:02x}"
                pixels.append((complex(10*x - 65, (10*y - 55)*SCALE_Y), color))
    return pixels


def color_weights(pixels, p, variance=71):
    scores = Counter()
    for z, color in pixels:
        d = abs(p - z)
        if d < 18:
            scores[color] += math.exp(-d*d / variance)
    # Retain small glints and blue shadow breaks while averaging the rock dithering.
    for color in (ICE, SUN, SNOW, DEEP, MID, LIGHT):
        if color in scores:
            scores[color] *= 1.18
    return scores


def edge_key(peak, mask, i, k):
    bits = tuple((mask >> (j % 6)) & 1 for j in (i-1, i, i+1))
    # A peak's outer edge adjoins a mountain with all three local links.
    if not bits[1]:
        if not peak:
            return None
        bits = (1, 1, 1)
        peak = False
        i, k = (i+3) % 6, STEPS-k
    if not peak and bits == (1, 1, 1):
        # A peak at the top of a slope uses the mountain face looking back at it.
        return peak, i, bits, k
    if i >= 3:
        return peak, i-3, bits[::-1], STEPS-k
    return peak, i, bits, k


def edge_sample(i, k, steps=STEPS):
    return NORMALS[i] * (APOTHEM + 35j*(2*k/steps - 1))


def ridge_edges(tiles):
    """Pool both sides of each pass, keeping left and right flanks distinct."""
    edges = defaultdict(Counter)
    for (peak, mask), pixels in tiles.items():
        for i in range(6):
            for k in range(1, STEPS):
                key = edge_key(peak, mask, i, k)
                if key:
                    p = edge_sample(i, k) - 4.5*NORMALS[i]
                    edges[key].update(color_weights(pixels, p))
    result = {key: counts.most_common(1)[0][0] for key, counts in edges.items()}
    # Use pale rock where two fully linked slopes disagree.
    for key, color in result.items():
        peak, i, bits, k = key
        if not peak and bits == (1, 1, 1) and i < 3:
            opposite = (peak, i+3, bits, STEPS-k)
            if result[opposite] != color:
                result[opposite] = result[key] = LIT
    return result


def contour_mesh(sample, steps=STEPS):
    # The six sectors share radial samples. Only perimeter labels depend on neighbors.
    labels = {}
    points = {}
    faces = []
    rim = []

    def node(i, r, k):
        a = edge_sample(i, 0, steps)
        b = edge_sample(i, steps, steps)
        z = (a*(r-k) + b*k) / steps
        key = ((i + 1) % 6, r, 0) if k == r else (i, r, k)
        if r == 0:
            key = (0, 0, 0)
        if key in labels:
            return key
        labels[key] = sample(z, i, k, r)
        points[key] = z
        return key

    for i in range(6):
        prev = [node(i, 0, 0)]
        for r in range(1, steps+1):
            row = [node(i, r, k) for k in range(r+1)]
            for k in range(r):
                faces.append((prev[k], row[k], row[k+1]))
                if k:
                    faces.append((prev[k-1], row[k], prev[k]))
            prev = row
        rim.extend(row[:-1])
    return points, labels, faces, rim


def trace_tile(points, weights_by_node, faces, rim):
    colors = {key: counts.most_common(1)[0][0] for key, counts in weights_by_node.items()}
    lines = defaultdict(dict)
    hard = set()
    order = Counter(colors.values()).most_common()
    order.sort(key=lambda pair: pair[0] in (ICE, SUN))
    rank = {color: index for index, (color, _) in enumerate(order)}
    border = set(rim)

    @lru_cache(None)
    def crossing(a, b, color=None):
        if a > b:
            return crossing(b, a, color)
        ca, cb = colors[a], colors[b]
        sa, sb = weights_by_node[a], weights_by_node[b]
        u = sa[ca] - sa[cb] + .1
        v = sb[cb] - sb[ca] + .1
        z = (points[a]*v + points[b]*u) / (u + v)
        # Underlap the next paint inside the tile without moving a shared edge.
        if color is not None and not (a in border and b in border):
            other = b if color == ca else a
            if rank[color] < rank[colors[other]]:
                z += .78 * (points[other] - z)
        return z

    # Each mixed triangle contributes a boundary segment or a three-color junction.
    for face in faces:
        cuts = [(a, b) for a,b in zip(face, face[1:]+face[:1]) if colors[a] != colors[b]]
        if not cuts:
            continue
        if len(cuts) == 3:
            mid = sum(crossing(a, b) for a, b in cuts) / 3
        for (a, b), (c, d) in zip(cuts, cuts[1:] + cuts[:1]):
            p, q = crossing(a, b, colors[b]), crossing(c, d, colors[b])
            boundary = lines[colors[b]]
            if len(cuts) == 3:
                junction = mid
                later = [points[node] for node in face if rank[colors[node]] > rank[colors[b]]]
                if later:
                    junction += .78 * (sum(later) / len(later) - mid)
                hard.add(junction)
                boundary[q] = junction
                boundary[junction] = p
            else:
                boundary[q] = p

    for a, b in zip(rim, rim[1:] + rim[:1]):
        p, q = points[a], points[b]
        hard.update((p, q))
        if colors[a] == colors[b]:
            lines[colors[a]][p] = q
        else:
            mid = crossing(a, b)
            hard.add(mid)
            lines[colors[a]][p] = mid
            lines[colors[b]][mid] = q

    # Back the interior junctions without doubling coverage on the perimeter.
    undercoat = polygon(order[0][0], *(edge_sample(i, 0) * .975 for i in range(6)))
    parts = [undercoat]
    for color, _ in order:
        segments = lines[color]
        loops = []
        while segments:
            start = next(iter(segments))
            loop = [start]
            z = segments.pop(start)
            while z != start:
                loop.append(z)
                z = segments.pop(z)
            loops.append(smooth_loop(loop, hard))
        parts.append(path(color, "".join(loops)))
    return parts


def smooth_loop(loop, hard):
    # Omit collinear vertices along the six straight sides.
    loop = [z for i, z in enumerate(loop)
            if z not in hard or abs(((z-loop[i-1]).conjugate() * (loop[(i+1)%len(loop)]-z)).imag) > .001]

    def coord(z):
        return f"{round(70+z.real, 2):g} {round(60+z.imag/SCALE_Y, 2):g}"

    out = ["M" + point((loop[0] + loop[-1]) / 2)]
    for i, z in enumerate(loop):
        end = (z + loop[(i+1) % len(loop)]) / 2
        if z in hard:
            out.append("L" + point(z) + " " + point(end))
        else:
            out.append("Q" + coord(z) + " " + coord(end))
    return "".join(out) + "Z"


def ridge_mesh(source, peak, mask, edges):
    def sample(z, i, k, r):
        if r != STEPS or mask is None:
            return color_weights(source, z)
        if k in (0, STEPS):
            j = (i if k else i-1) % 6
            linked = mask & (1 << j) and mask & (1 << ((j+1) % 6))
            if peak and linked:
                color = SNOW
            elif linked or peak:
                color = LIT
            else:
                color = GRASS
        else:
            color = edges.get(edge_key(peak, mask, i, k), GRASS)
        return Counter({color: .05 if color == LIT else .72})

    return contour_mesh(sample)


@lru_cache(None)
def mountains():
    tiles = {(peak, mask): pixels(start+mask)
             for peak, start in ((True, 120), (False, 248)) for mask in range(64)}
    edges = ridge_edges(tiles)
    parts = {key: trace_tile(*ridge_mesh(source, *key, edges)) for key, source in tiles.items()}
    for i in (28, 45, 47, 48, 49):
        parts[i] = trace_tile(*ridge_mesh(pixels(i), None, None, edges))
    return parts


def range_tile(mask, peak):
    return mountains()[peak, mask]


# Widths of the clockwise half of each crossing. The other half comes from
# the opposite side, so both tiles agree even for an off-center channel.
BANKS = {
    LEAF:  (26, 26, 22, 30, 25, 28),
    LIGHT: (17, 25, 21, 21, 21, 16),
    MID:   (22, 25, 17, 22, 21, 26),
    DEEP:  (16, 16, 21, 16, 20, 16),
}


def bank_color(mask, i, offset, outer, inner):
    if not mask & (1 << i):
        return outer
    flank = 1 if offset > 0 else -1
    if mask & (1 << ((i+flank) % 6)):
        return inner
    width = BANKS[inner][i if flank > 0 else (i+3) % 6]
    return inner if abs(offset) < width else outer


def terrain(index, outer, inner=None, mask=0, palette=None):
    if mask == 63 and inner != LEAF:
        return [path(inner, HEX)]
    palette = palette or {}
    source = [(z, palette.get(c, c)) for z, c in pixels(index)]
    rng = Random(index)
    steps = 23 if inner or outer == LIGHT else 15
    waves = []
    # Each shear shifts points along the wavefront, so narrow inlets do not fold over.
    for period, amplitude in ((12, 1.65), (16, 1.8), (28, 2.5), (43, 3), (83, 4), (133, 5), (8, 1.65), (11, 1.4)):
        angle = rng.uniform(0, math.tau)
        axis = complex(math.cos(angle), math.sin(angle))
        waves.append((axis, math.tau / period, rng.uniform(0, math.tau), amplitude))

    def sample(z, i, k, r):
        # Continue each join briefly inside its tile before following the source.
        if r == steps or (inner and r == steps-1):
            offset = 35 * (2*k/r - 1)
            return Counter({bank_color(mask, i, offset, outer, inner): 1})
        # Warp the atlas lookup, keeping the triangular mesh and all joins fixed.
        p = z
        fade = min(1, clearance(z)/16)
        for axis, frequency, phase, amplitude in waves:
            t = (p * axis.conjugate()).real
            p += 1j * axis * (fade * amplitude * math.sin(t * frequency + phase))
        scores = color_weights(source, p, 60 if inner in (MID, DEEP) else 44)
        if not inner:
            # Taper isolated patches before they can outline a whole hexagon.
            scores[outer] += max(0, 1 - clearance(p)/14) * 1.6
        return scores

    return trace_tile(*contour_mesh(sample, steps))


def forest(mask):
    index = 184 + mask
    parts = terrain(index, GRASS, LEAF, mask, {DEEP: PINE, DARK: PINE, SHADE: MOSS})
    rng = Random(index)
    sites = [z for z, c in pixels(index) if c == LEAF]
    rng.shuffle(sites)
    trees = []
    for z in sites:
        z += complex(rng.uniform(-4, 4), rng.uniform(-4, 4))
        scale = rng.uniform(.44, .9)
        if clearance(z) < 20*scale + 1 or any(abs(z-w) < 14*(scale+s) for w, s in trees):
            continue
        trees.append((z, scale))
    for z, scale in sorted(trees, key=lambda t: t[0].imag):
        parts.append(crown(round(z.real+70), round(z.imag/SCALE_Y+60), round(scale, 2)))
    return parts


def connected(group, mask):
    if group == 0:
        return road(mask)
    if group == 1:
        return range_tile(mask, True)
    if group == 2:
        return forest(mask)
    if group == 3:
        return range_tile(mask, False)
    if group == 4:
        return terrain(312+mask, GRASS, LIGHT, mask)
    if group == 5:
        return terrain(376+mask, LIGHT, MID, mask)
    if group == 6:
        return terrain(440+mask, MID, DEEP, mask)
    raise ValueError(group)


def city(index):
    scale = (1.14, 1, .85, .72)[index - 15]
    parts = roadside(index, road_ground(63), False)
    for i in range(6):
        for color, w in ((DARK, 18), (BLACK, 11)):
            parts.append(strip(color, i, w))
    parts.extend((path(STONE, "M40 9H100L129 60 100 111H40L11 60Z"),
                  path(DARK, "M41 14H99L124 60 99 106H41L16 60Z")))
    blocks = [path(BLACK, "M-34 -40H34L47 -13V13L34 40H-34L-47 13V-13Z")]
    for col in range(4):
        for row in range(4):
            x, y = 20 * col - 30, 20 * row - 30
            shade = (STONE, LIT, SHADE)[(col + 2 * row + index) % 3]
            blocks.append(motif(x, y, 1, path(DARK, "M-6 -6H7V7H-6Z"),
                                path(shade, "M-7 -7H5V4H-7Z")))
    parts.append(motif(70, 60, scale, *blocks))
    return parts


def fort():
    parts = roadside(19, HEX, False)
    parts.extend((
        path(DARK, "M42 20H98L122 61 98 102H42L18 61Z"),
        path(STONE, "M42 17H98L122 58 98 99H42L18 58Z"),
        path(SHADE, "M46 26H94L112 58 94 90H46L28 58Z"),
        path(GRASS, "M47 32H93L108 59 92 87H48L32 59Z"),
        path(DARK, "M60 88H80V103H60Z")))
    for x, y in ((43, 21), (97, 21), (118, 58), (97, 96), (43, 96), (22, 58)):
        parts.append(motif(x, y, 1, path(SHADE, "M-8 -7H8V9H-8Z"),
                           path(LIT, "M-8 -8H8V4H-8Z"), path(STONE, "M-4 -5H4V1H-4Z")))
    return parts


def wetland(index):
    parts = terrain(index, LIGHT)
    if index == 7:
        parts.extend((rock(55, 55, .7), rock(74, 64, .48), rock(84, 55, .26)))
    elif index == 10:
        for x, y in ((57, 37), (74, 46), (62, 67), (81, 80)):
            parts.append(motif(x, y, 1, path(DARK, "M-10 2 6 -6 9 -1 -7 7Z")))
    else:
        for x, y in ((45, 28), (74, 22), (102, 59), (56, 57), (81, 90), (50, 93)):
            parts.append(motif(x, y, 1,
                         path(MOSS, "M-15 2Q-8 -5 16 1Q8 7 -15 2Z"),
                         path(LEAF, "M-3 1 -11 -12 -3 -5 -1 -18 2 -4 10 -12 3 1Z"),
                         path(SUN, "M-9 -10 -12 -16 -9 -17 -7 -12Z")))
    return parts


def field(index):
    parts = terrain(index, GRASS, palette={LIGHT: EARTH})
    for x, y0, y1 in ((25, 45, 74), (38, 28, 89), (51, 16, 86), (64, 23, 98),
                      (77, 14, 102), (90, 12, 89), (103, 27, 85), (116, 46, 75)):
        parts.append(path(GRASS, f"M{x-3} {y0}h6V{y1}h-6Z"))
    if index == 38:
        parts.extend((path(SHADE, "M26 70 42 57 37 36 58 43 70 22 80 38 105 27 99 53 116 69 93 76 81 94 58 81 35 91 45 70Z"),
                      path(DARK, "M47 63 55 45 77 41 96 53 87 73 66 78Z"),
                      path(BLACK, "M58 62 68 48 86 55 78 68Z")))
    else:
        parts.append(path(LIGHT, "M17 56H123V63H17Z"))
    return parts


def plains(index):
    floor = {25: LIT, 26: LIT, 50: EARTH}.get(index, GRASS)
    palette = {LEAF: MOSS}
    if 30 <= index <= 37:
        palette[STONE] = "929869"
    parts = terrain(index, floor, palette=palette)
    if index in (23, 24, 51, 52, 53, 54):
        spots = ((47, 42), (73, 81), (88, 70), (105, 78), (83, 29), (54, 68))
        count = {23: 3, 24: 4, 51: 2, 52: 5, 53: 6, 54: 1}[index]
        parts.extend(rock(x, y, (.9, .8, 1.1, .5, .76, .43)[i]) for i, (x, y) in enumerate(spots[:count]))
    elif index == 50:
        parts.append(path("dbb468", "M26 58Q50 30 88 34Q48 42 26 58Z M50 87Q71 67 114 66Q85 71 50 87Z"))
    elif index in (25, 26, 27):
        parts.extend((rock(64, 60, .85), rock(81, 68, .47)))
    else:
        parts.extend((grass(37, 61), grass(94, 90, .85), grass(82, 40, .65)))
    return parts


# Base palette swatches marked at the upper left in the source atlas.
MARKERS = {2: 6, 4: 5, 6: 4, 21: 0, 29: 1, 42: 2, 46: 3}


def base(index):
    solids = {0: BLACK, 1: DEEP, 3: MID, 5: LIGHT, 14: SHADE, 44: LEAF, 55: SHADE}
    if index in solids:
        return [path(solids[index], HEX)]
    if index in MARKERS:
        return connected(MARKERS[index], 0) + [path(RED, "M0 60 35 0H105L101 7H39L5 65Z")]
    if index in (7, 8, 9, 10):
        return wetland(index)
    if 11 <= index <= 13:
        return road(9 << (index - 11), bridge=True)
    if 15 <= index <= 18:
        return city(index)
    if index == 19:
        return fort()
    if index == 20:
        return road(63)
    if index == 22:
        return terrain(index, GRASS) + [
            path(DARK, "M54 55 74 48 90 63 68 72 49 67Z"),
            path(BLACK, "M57 60 66 54 74 57 77 63 64 66Z"), rock(82, 54, .7)
        ]
    if index in (28, 45, 47, 48, 49):
        return mountains()[index]
    if index == 41:
        return forest(63)
    if index in (38, 39):
        return field(index)
    if index == 43:
        return [path(LEAF, HEX)] + [crown(x, y, 1, PINE, LEAF) for x, y in ((44, 37), (93, 52), (61, 81))]
    return plains(index)


def main():
    types = json.loads((RES / "terrain_types_v5.json").read_text())["terrain_types"]
    OUTPUT.mkdir(exist_ok=True)
    for index in range(56):
        title = types[index]["name"] or "Unused"
        name = {11: "bridge_n_s", 12: "bridge_ne_sw", 13: "bridge_se_nw"}.get(index, title.lower())
        name = re.sub("[^a-z0-9]+", "_", name.replace("%", "damaged")).strip("_")
        save(index, name, title, base(index))
    for group, name in enumerate(GROUPS):
        for mask in range(64):
            index = 56 + 64 * group + mask
            title = f"{name.replace('_', ' ').title()} {mask:06b}"
            save(index, f"{name}_{mask:06b}", title, connected(group, mask))


if __name__ == "__main__":
    main()
