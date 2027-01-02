"""Generate Classic 2x. Use --baseline for nearest sampling with the corrected hex mask."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path

from PIL import Image

SETS = Path(__file__).resolve().parents[2] / "res/power_deluxe/tilesets"
BASE_COUNT = 56
PEAK_TILES = range(BASE_COUNT + 64, BASE_COUNT + 2 * 64)
FOREST_START = BASE_COUNT + 2 * 64
MOUNTAIN_START = BASE_COUNT + 3 * 64
WATER_START = BASE_COUNT + 5 * 64
BRIDGE_START = BASE_COUNT + 7 * 64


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


def redistribute(tile, result, dots, index):
    src, dst = tile.load(), result.load()
    target = {c: 4 * n for n, c in tile.getcolors() if c[3]}
    counts = Counter({c: n for n, c in result.getcolors() if c[3]})
    points = [(x, y) for y in range(24) for x in range(inset(y), 28 - inset(y))]
    protected = set(dots)
    blocked = defaultdict(set)
    for (x, y), color in dots.items():
        for a in range(x - 1, x + 2):
            for b in range(y - 1, y + 2):
                blocked[a, b].add(color)

    # Anchor one original sample per quad, preferring the interior of a patch.
    offsets = [(u, v) for u in (-1, 0, 1) for v in (-1, 0, 1) if u or v]
    rings = {(x, y): [(x + u, y + v) for u, v in offsets
                      if 0 <= y + v < 24 and inset(y + v) <= x + u < 28 - inset(y + v)] for x, y in points}
    anchors = {}
    for p in points:
        q = p[0] // 2, p[1] // 2
        if dst[p] == src[q]:
            score = sum(dst[n] == dst[p] for n in rings[p])
            anchors[q] = max(anchors.get(q, (-1, p)), (score, p))
    assert len(anchors) == 132
    protected.update(p for _, p in anchors.values())

    # Measure each pigment's tendency to form patches in the original.
    contacts = Counter()
    total = Counter()
    for i, j in anchors:
        c = src[i, j]
        for u, v in offsets:
            if (i + u, j + v) in anchors:
                contacts[c, src[i + u, j + v]] += 1
                total[c] += 1
    affinity = {c: contacts[c, c] / total[c] for c in target}
    candidates = [p for p in points if p not in protected]
    local = {}
    for x, y in candidates:
        weights = Counter()
        for i in range(max(0, x // 2 - 2), min(14, x // 2 + 3)):
            for j in range(max(0, y // 2 - 2), min(12, y // 2 + 3)):
                if src[i, j][3]:
                    weights[src[i, j]] += 1 / (8 + (4 * i + 1 - 2 * x)**2 + (4 * j + 1 - 2 * y)**2)
        local[x, y] = weights
    # Penalize clumps of fine marks over a wider radius than the immediate ring.
    kernel = [(u, v, 1 / (u*u + v*v)) for v in range(-4, 5) for u in range(-4, 5) if 0 < u*u + v*v <= 16]
    spread = {(x, y): [((x + u, y + v), w) for u, v, w in kernel if (x + u, y + v) in rings]
              for x, y in candidates}
    remaining = set(candidates)
    for color in sorted(target, key=lambda c: (target[c], c)):
        def score(p):
            ring = rings[p]
            same = sum(dst[n] == color for n in ring) / len(ring)
            old = sum(dst[n] == dst[p] for n in ring) / len(ring)
            crowding = sum(weight for q, weight in spread[p] if dst[q] == color)
            contact = contacts[color, dst[p]] / total[color]
            return (3 * contact + 5 * local[p][color] - 1.5 * abs(same - affinity[color])
                    - max(0, 0.45 - affinity[color]) * crowding
                    + 0.4 * (old - affinity[dst[p]]))

        for _ in range(target[color] - counts[color]):
            choices = [p for p in candidates if p in remaining and dst[p] != color and color not in blocked[p]]
            p = max((q for q in choices if counts[dst[q]] > target[dst[q]]), key=score)
            # If surplus pixels are outside the feature, move its boundary first.
            if local[p][color] < 0.06:
                q = max(choices, key=score)
                if counts[dst[q]] <= target[dst[q]] and local[q][color] > local[p][color]:
                    donors = [r for r in remaining if counts[dst[r]] > target[dst[r]] and dst[q] not in blocked[r]]
                    if donors:
                        r = max(donors, key=lambda r: (local[r][dst[q]], r))
                        if local[r][dst[q]] > local[p][color]:
                            counts[dst[r]] -= 1
                            counts[dst[q]] += 1
                            dst[r] = dst[q]
                            remaining.remove(r)
                            p = q
            remaining.remove(p)
            counts[dst[p]] -= 1
            dst[p] = color
            counts[color] += 1
    assert counts == target

    # Apply frequency matching to ground textures, preserving structural silhouettes.
    if index not in (7, 23, 24, 25, 26, 27, 30, 31, 32, 33, 34, 35, 36, 37, 41, 43, 44, 50, 52, 53, 54):
        return
    match_texture(src, dst, anchors, rings, spread, blocked, local)


def match_texture(src, dst, anchors, rings, spread, blocked, local):
    # Trade nearby samples to recover the source rate of horizontal and vertical changes.
    axes = ((0, 1), (0, -1), (1, 0), (-1, 0))

    def edges(p, domain):
        x, y = p
        return [(x + u, y + v) for u, v in axes if (x + u, y + v) in domain]

    source_pairs = [(p, q) for p in anchors for q in edges(p, anchors)]
    rate = sum(src[p] != src[q] for p, q in source_pairs) / len(source_pairs)
    adjacent = {p: edges(p, rings) for p in rings}
    deficit = round(sum(rate - (dst[p] != dst[q]) for p in rings for q in adjacent[p]) / 2)
    # Visit scattered positions so early gains do not all land at the top.
    for p in sorted(spread, key=lambda p: (p[0] * 73 + p[1] * 137 + p[0] * p[1] * 31) % 101):
        if deficit <= 0:
            break
        best = None
        gain = 0
        for q, _ in spread[p]:
            if q not in spread or dst[p] == dst[q] or dst[p] in blocked[q] or dst[q] in blocked[p]:
                continue
            if not local[p][dst[q]] or not local[q][dst[p]]:
                continue
            delta = sum((dst[n] == dst[a]) - (dst[n] == dst[b])
                        for a, b in ((p, q), (q, p)) for n in adjacent[a] if n != b)
            if delta <= gain:
                continue
            # Avoid checkerboards that gain axial contrast by losing diagonal contrast.
            diagonal = sum((dst[n] == dst[a]) - (dst[n] == dst[b])
                           for a, b in ((p, q), (q, p)) for n in rings[a] if n != b and n not in adjacent[a])
            if diagonal >= 0:
                gain, best = delta, q
        if best and gain >= 2:
            dst[p], dst[best] = dst[best], dst[p]
            deficit -= gain


def refine_marks(tile, result, index):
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

    redistribute(tile, result, dots, index)
    for (x, y), color in dots.items():
        assert dst[x, y] == color
        assert all(
            dst[a, b] != color
            for a in range(max(0, x - 1), min(28, x + 2))
            for b in range(max(0, y - 1), min(24, y + 2)) if (a, b) != (x, y)
        )


def refine_forest(tile, result):
    src, dst = tile.load(), result.load()
    canopy = (48, 96, 23, 255)
    light = (112, 144, 68, 255)
    shadow = (10, 79, 142, 255)
    trunk = (175, 129, 69, 255)
    offsets = [(u, v) for u in (-1, 0, 1) for v in (-1, 0, 1) if u or v]

    # The outermost samples belong to the join with the next hex.
    interior = {(x, y) for y in range(1, 23) for x in range(inset(y) + 1, 27 - inset(y))}
    highlights = set()
    for j in range(12):
        for i in range(14):
            if src[i, j] not in (light, shadow):
                continue
            neighbors = [src[i + u, j + v] for u, v in offsets if 0 <= i + u < 14 and 0 <= j + v < 12
                         and src[i + u, j + v][3]]
            if neighbors.count(canopy) * 2 >= len(neighbors):
                highlights.add((i, j))

    # Stretch stocky trunks vertically into the crown and the ground directly below it.
    for j in range(1, 11):
        for i in range(1, 13):
            if src[i, j] != trunk:
                continue
            x, y = 2 * i, 2 * j
            a, b = x + (i + j) % 2, x + (i + j + 1) % 2
            for row, tip, background in ((y, y - 1, canopy), (y + 1, y + 2, light)):
                if ((b, row) in interior and (a, tip) in interior and dst[b, row] == trunk
                        and dst[a, tip] == background and (i, tip // 2) not in highlights):
                    dst[b, row], dst[a, tip] = background, trunk

    # Collapse each crown fleck, then scatter its remaining pigment over dark foliage.
    marks = {}
    for i, j in sorted(highlights):
        color = src[i, j]
        quad = [(x, y) for x in (2 * i, 2 * i + 1) for y in (2 * j, 2 * j + 1) if dst[x, y] == color]
        quad.sort(key=lambda p: (p in interior, p[1] if color == light else -p[1], (p[0] + j) % 2))
        for p in quad[1:]:
            if p in interior:
                dst[p] = canopy
        marks[quad[0]] = color

    candidates = []
    for x, y in sorted(interior):
        i, j = x // 2, y // 2
        if src[i, j] != canopy or dst[x, y] != canopy:
            continue
        if any((x + u, y + v) in marks for u, v in offsets):
            continue
        if sum(dst[x + u, y + v] == canopy for u, v in offsets) >= 5:
            candidates.append((x, y))
    # Repel nearby flecks, with extra separation between marks of the same color.
    target = {c: 4 * n for n, c in tile.getcolors()}
    counts = {c: n for n, c in result.getcolors()}
    for color in (shadow, light):
        missing = target.get(color, 0) - counts.get(color, 0)
        if missing <= 0:
            continue
        energy = dict.fromkeys(candidates, 0.0)

        def repel(point, strength):
            a, b = point
            for x, y in energy:
                distance_squared = (x - a)**2 + (y - b)**2
                if distance_squared <= 25:
                    energy[x, y] += strength / distance_squared

        for point, pigment in marks.items():
            repel(point, 2 if color == pigment else 1)
        for _ in range(missing):
            point = min(energy, key=energy.get)
            dst[point] = color
            marks[point] = color
            candidates.remove(point)
            del energy[point]
            repel(point, 2)


def contour_sample(center, neighbors):
    # Classic uses muted gray and ochre steps where grass meets sunlit rock.
    grass_steps = {144: {192, 239, 240}, 175: {144, 192, 239}, 192: {239, 240}}
    if center[0] in (48, 112):
        return None
    best_score = (0, 0)
    edge = None
    for u, v in ((1, 0), (0, 1), (1, 1), (1, -1)):
        lo, hi = neighbors[-u, -v], neighbors[u, v]
        if not lo[3] or not hi[3] or center in (lo, hi) or lo == hi:
            continue
        # A patch on each side distinguishes an edge from a scattering of tints.
        support = [sum(c == endpoint and (a * u + b * v) * sign > 0
                       for (a, b), c in neighbors.items()) for endpoint, sign in ((lo, -1), (hi, 1))]
        if min(support) < 2:
            continue
        # Project onto the segment between the two colors to estimate edge coverage.
        delta = [b - a for a, b in zip(lo, hi)]
        length = sum(d * d for d in delta)
        fraction = sum((c - a) * d for c, a, d in zip(center, lo, delta)) / length
        error = sum((c - a - fraction * d)**2 for c, a, d in zip(center, lo, delta))
        grass = 112 in (lo[0], hi[0]) and max(lo[0], hi[0]) in grass_steps.get(center[0], ())
        if not grass and (not 0.15 <= fraction <= 0.85 or error > min(0.16 * length, 2400)):
            continue
        score = sum(support), length
        if score > best_score:
            best_score = score
            edge = u, v, lo, hi, fraction
    return edge


def dither_slopes(tile, result, contours, index):
    src, dst = tile.load(), result.load()
    # Gray ramps that border each tint on Classic's slopes, from sun to shadow.
    ramps = {
        239: (240, 192, 144), 129: (240, 192, 144), 175: (192, 144, 96),
        50: (144, 96), 22: (144, 96, 64), 10: (96, 64), 33: (64, 96),
    }
    interior = {(x, y) for y in range(1, 23) for x in range(inset(y) + 1, 27 - inset(y))}
    samples = defaultdict(list)
    for y in range(12):
        for x in range(14):
            if (x, y) not in contours:
                samples[src[x, y]].append((x, y))
    anchors = {(2 * i + u, 2 * j + v) for i, j in contours for u in (0, 1) for v in (0, 1)}
    for color, sources in samples.items():
        for i, j in sources:
            quad = [(x, y) for x in (2 * i, 2 * i + 1) for y in (2 * j, 2 * j + 1) if dst[x, y] == color]
            if quad:
                anchors.add(min(quad, key=lambda p: (p in interior, (p[0] + j) % 2, (p[1] + i) % 2)))
    for color, sources in samples.items():
        if color[0] not in ramps:
            continue
        ramp = ramps[color[0]]
        points = {(x, y) for y in range(24) for x in range(inset(y), 28 - inset(y))
                  if dst[x, y] == color and (x // 2, y // 2) not in contours}
        fixed = (points - interior) | anchors
        # Keep connected gold and pale blue strokes on the crest.
        if color[0] in (239, 129):
            strokes = {(i, j) for i, j in sources
                       if any(abs(a - i) + abs(b - j) == 1 for a, b in sources)}
            fixed.update((x, y) for x, y in points if (x // 2, y // 2) in strokes)
        lifted = set()
        # Retain solid color bands. Lift only tint samples interleaved with rock.
        for x, y in sorted(points - fixed):
            neighbors = Counter(src[i, j] for i in range(max(0, x // 2 - 1), min(14, x // 2 + 2))
                                for j in range(max(0, y // 2 - 1), min(12, y // 2 + 2)) if src[i, j][0] in ramp)
            if neighbors and src[x // 2, y // 2] == color:
                dst[x, y] = neighbors.most_common(1)[0][0]
                points.remove((x, y))
                lifted.add((x, y))
        # Match local pigment density with a soft footprint, repelling adjacent samples.
        scores = {}
        # Warm glints also appear inside unbroken snowfields.
        snow_glint = index in PEAK_TILES and color[0] == 239
        radius_squared = 5 if color[0] in (239, 129) else 10
        for x, y in interior - anchors:
            if dst[x, y][0] not in ramp:
                continue
            i, j = x // 2, y // 2
            if src[i, j][0] not in ramp and (x, y) not in lifted:
                continue
            if abs(luma(color) - luma(src[i, j])) > 36:
                continue
            distances = [(x - 2 * a - 0.5)**2 + (y - 2 * b - 0.5)**2 for a, b in sources]
            if not snow_glint and dst[x, y][0] == 240 and sum(
                dst[p][0] == 240 for p in ((x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1))
            ) >= 3:
                continue
            if min(distances) <= radius_squared:
                scores[x, y] = sum(4 * max(0, 1 - d / radius_squared)**2 for d in distances)

        def repel(point):
            a, b = point
            for x, y in scores:
                d = (x - a)**2 + (y - b)**2
                scores[x, y] -= max(0, 1 - d / radius_squared)**2 + 1.5 / d

        for point in sorted(points):
            repel(point)
        for _ in range(4 * len(sources) - len(points)):
            if not scores:
                break
            point = max(scores, key=lambda p: (scores[p], p))
            del scores[point]
            dst[point] = color
            repel(point)


def dither_shadow(tile, result, contours):
    src, dst = tile.load(), result.load()
    green = (48, 96, 23, 255)
    shadow = {(i, j) for j in range(12) for i in range(14) if src[i, j] == green}
    interior = {(x, y) for y in range(1, 23) for x in range(inset(y) + 1, 27 - inset(y))}
    cells = {}
    for i, j in sorted(shadow):
        sides = [(i + u, j + v) for u, v in ((0, 1), (0, -1), (1, 0), (-1, 0))]
        # A diagonal pair separated by two non-green cells is a dither, not solid shadow.
        gaps = set()
        for u in (-1, 1):
            for v in (-1, 1):
                if (i + u, j + v) in shadow and (i + u, j) not in shadow and (i, j + v) not in shadow:
                    gaps.update(((i + u, j), (i, j + v)))
        if gaps or not shadow.intersection(sides):
            cells[i, j] = gaps or set(sides)

    # Move half the green samples into the opposite phase of the adjacent quads.
    for limit in (3, 2):
        for (i, j), gaps in cells.items():
            quad = [(x, y) for x in (2 * i, 2 * i + 1) for y in (2 * j, 2 * j + 1) if dst[x, y] == green]
            if len(quad) <= limit:
                continue
            donors = [p for p in quad if p in interior]
            if not donors:
                continue
            x, y = max(donors, key=lambda p: (p[0] + p[1]) % 2)
            choices = []
            for u in range(max(1, x - 5), min(27, x + 6)):
                for v in range(max(1, y - 5), min(23, y + 6)):
                    a, b = u // 2, v // 2
                    if (u, v) not in interior or (a, b) in shadow or (a, b) in contours or dst[u, v] == green:
                        continue
                    d = (x - u)**2 + (y - v)**2
                    if d > 25 or (limit == 2 and (a, b) not in gaps):
                        continue
                    pigment = dst[u, v]
                    if pigment[0] not in (96, 64, 144, 112, 33, 10, 22, 50, 175, 192):
                        continue
                    other = [dst[2 * a + dx, 2 * b + dy] for dx in (0, 1) for dy in (0, 1)]
                    if other.count(pigment) < 2 or other.count(green) >= 2:
                        continue
                    choices.append(((a, b) not in gaps, (u + v) % 2, d, u, v))
            if choices:
                _, _, _, u, v = min(choices)
                dst[x, y], dst[u, v] = dst[u, v], green


def luma(color):
    r, g, b, _ = color
    return (54 * r + 183 * g + 19 * b) / 256


def ridge_samples(src):
    # A crest continues along its tangent while both slopes fall away across it.
    levels = {(i, j): luma(src[i, j]) for i in range(14) for j in range(12)
              if src[i, j][3] and src[i, j][0] not in (48, 112)}
    ridges = set()
    for (i, j), level in levels.items():
        for u, v in ((1, 0), (0, 1), (1, 1), (1, -1)):
            across = [levels.get((i + s * u, j + s * v), level) for s in (-1, 1)]
            along = [(i - s * v, j + s * u) for s in (-1, 1)]
            if level - max(across) < 16 or level - min(across) < 36:
                continue
            for p in along:
                if p in levels and abs(levels[p] - level) <= 35:
                    ridges.update(((i, j), p))
    return ridges


def refine_crest(dst, i, j, center, neighbors):
    level = luma(center)
    tones = [c for c in neighbors.values() if c[3] and c[0] not in (48, 112) and c != center
             and abs(level - luma(c)) <= 36]
    if not tones:
        return
    # Carry the crest through changes of hue. Preserve the strongest corner as a sample.
    corners = []
    for a, b in ((-1, -1), (-1, 1), (1, -1), (1, 1)):
        x, y = 2 * i + (a > 0), 2 * j + (b > 0)
        if not inset(y) < x < 27 - inset(y):
            continue
        facing = [neighbors[a, 0], neighbors[0, b], neighbors[a, b]]
        corners.append((sum(luma(c) for c in facing), x, y, facing))

    isolated = center not in neighbors.values()
    for _, x, y, facing in sorted(corners)[:-1]:
        if not isolated and max(map(luma, facing)) >= level - 16:
            continue
        dst[x, y] = min(tones, key=lambda c: (c not in facing, abs(luma(c) - level)))


def dither_mountain_pairs(src, dst, edges, index):
    # Both diagonals must agree to distinguish a checkerboard from a bend in a ridge.
    shades = (64, 96, 144, 192, 240)
    if index in PEAK_TILES:
        shades += (129, 239)
    borders = set()
    for i in range(13):
        for j in range(11):
            a, b = src[i, j], src[i + 1, j]
            if a == b or a[0] not in shades or b[0] not in shades:
                continue
            if (src[i, j + 1], src[i + 1, j + 1]) == (b, a):
                for k in (0, 1):
                    borders.add(((i, j + k), (i + 1, j + k)))
                    borders.add(((i + k, j), (i + k, j + 1)))

    def available(cell):
        i, j = cell
        count = sum(dst[2 * i + a, 2 * j + b] == src[cell] for a in (0, 1) for b in (0, 1))
        return count == 4 if cell in edges else count >= 3

    # Swap one sample across each shared edge, keeping the lighter gray on odd pixels.
    for left, right in sorted(borders):
        if not available(left) or not available(right):
            continue
        i, j = left
        u, v = right[0] - i, right[1] - j
        shift = int(luma(src[left]) > luma(src[right]))
        # Along horizontal peak seams only the inner row can change.
        if index in PEAK_TILES and u and j in (0, 11):
            shift = int(j == 0)
        x, y = 2 * i + u + shift * v, 2 * j + v + shift * u
        p, q = (x, y), (x + u, y + v)
        if not all(0 < b < 23 and inset(b) < a < 27 - inset(b) for a, b in (p, q)):
            continue
        if dst[p] == src[left] and dst[q] == src[right]:
            dst[p], dst[q] = dst[q], dst[p]


def soften_snowline(tile, result, protected):
    # Use the tile's intermediate gray along stepped snow-to-rock boundaries.
    mid = next((c for _, c in tile.getcolors() if c[0] == 192), None)
    if mid is None:
        return
    src, dst = tile.load(), result.load()
    for i in range(1, 13):
        for j in range(1, 11):
            if (i, j) in protected or src[i, j][0] not in (144, 240):
                continue
            center = src[i, j][0]
            other = 144 if center == 240 else 240
            for u, v in ((-1, -1), (-1, 1), (1, -1), (1, 1)):
                if src[i + u, j + v][0] != other:
                    continue
                sides = {src[i + u, j][0], src[i, j + v][0]}
                if sides not in ({center}, {other}):
                    continue
                if src[i - u, j][0] != center or src[i, j - v][0] != center:
                    continue
                x, y = 2 * i + (u > 0), 2 * j + (v > 0)
                if dst[x, y][0] in (144, 240) and inset(y) < x < 27 - inset(y):
                    dst[x, y] = mid


def refine_mountain(tile, result, index):
    src, dst = tile.load(), result.load()
    # Classic's red channel distinguishes all mountain pigments.
    lit = {240, 239, 192, 129}
    shade = {96, 64, 33, 10, 22, 50}
    ground = {48, 112}
    offsets = [(u, v) for u in (-1, 0, 1) for v in (-1, 0, 1) if u or v]
    details = []
    contours = ridge_samples(src)
    edges = set()
    for j in range(1, 11):
        for i in range(1, 13):
            neighbors = {(u, v): src[i + u, j + v] for u, v in offsets}
            center = src[i, j]
            edge = contour_sample(center, neighbors) if center[3] else None
            if edge:
                contours.add((i, j))
                edges.add((i, j))
                # Keep the transition shade on the diagonal or the more covered half.
                u, v, lo, hi, fraction = edge
                for a in (-1, 1):
                    for b in (-1, 1):
                        x, y = 2 * i + (a > 0), 2 * j + (b > 0)
                        if not inset(y) < x < 27 - inset(y):
                            continue
                        side = a * u + b * v
                        if side < 0 and (side == -2 or fraction < 0.4):
                            dst[x, y] = lo
                        if side > 0 and (side == 2 or fraction > 0.6):
                            dst[x, y] = hi
                continue
            if (i, j) in contours:
                refine_crest(dst, i, j, center, neighbors)
                continue
            if not all(c[3] for c in neighbors.values()):
                continue
            links = [p for p, c in neighbors.items() if c == center]
            if len(links) >= 2 or (links and center[0] in ground):
                refine_base(src, dst, i, j)
                continue

            # Tuck highlights toward the NW and cool accents toward the SE.
            direction = -1 if center[0] in lit else 1
            u, v = links[0] if links else (direction, direction)
            corners = [(a, b) for a in (-1, 1) for b in (-1, 1)]
            corners.sort(key=lambda p: p[0] * u + p[1] * v, reverse=True)
            for a, b in corners[1 + len(links):]:
                votes = Counter()
                for (dx, dy), color in neighbors.items():
                    if color != center:
                        votes[color] += (3 + a * dx + b * dy) * (1 if color[0] in ground else 2)
                x, y = 2 * i + (a > 0), 2 * j + (b > 0)
                dst[x, y] = votes.most_common(1)[0][0]
                details.append((x, y, center, dst[x, y]))

    # Keep displaced flecks on nearby rock of the same tone, off the grass and cast shadow.
    for x, y, color, background in details:
        if color[0] in ground or background[0] in ground or 240 in (color[0], background[0]):
            continue
        if (color[0] in lit and background[0] in shade) or (color[0] in shade and background[0] in lit):
            continue
        if abs(luma(color) - luma(background)) > 36:
            continue
        candidates = []
        for a in range(max(1, x - 5), min(27, x + 6)):
            for b in range(max(1, y - 5), min(23, y + 6)):
                if (a // 2, b // 2) in contours or dst[a, b] != background or src[a // 2, b // 2] != background:
                    continue
                ring = [dst[a + u, b + v] for u, v in offsets]
                if color in ring or ring.count(background) < 5 or any(not c[3] for c in ring):
                    continue
                if sum(c[0] in ground for c in ring) > 2:
                    continue
                distance = (a - x)**2 + (b - y)**2
                if distance > 5:
                    continue
                candidates.append((distance, a, b))
        if candidates:
            _, a, b = min(candidates)
            dst[a, b] = color
    dither_slopes(tile, result, contours, index)
    if index not in PEAK_TILES:
        dither_shadow(tile, result, contours)
    dither_mountain_pairs(src, dst, edges, index)
    if index in PEAK_TILES:
        soften_snowline(tile, result, edges)


def road_arm(direction):
    # The six mask bits run clockwise from north. Opposite arms share a dash phase.
    pavement, verge, markings = set(), set(), set()
    axis = direction % 3
    for y in range(24):
        for x in range(inset(y), 28 - inset(y)):
            if axis == 0:
                along = 11.5 - y
                distance = abs(x - 13.5)
                width = 2
                marked = x == 14 and 1 <= y % 8 <= 3
            else:
                # The diagonal repeats every (22, -12). Mirror it for the other heading.
                u = x if axis == 1 else 27 - x
                along = 11 * (u - 13.5) - 6 * (y - 11.5)
                if axis == 2:
                    along = -along
                normal = 6 * (u - 13.5) + 11 * (y - 11.5)
                distance = abs(normal)
                width = 28
                marked = (3 * (u - 4)) % 22 < 12 and -5.5 <= normal < 5.5
            if (along > 0) != (direction < 3):
                continue
            if distance < width:
                pavement.add((x, y))
                if marked:
                    markings.add((x, y))
            elif distance < (3 if axis == 0 else 39):
                verge.add((x, y))
    return pavement, verge, markings


ROAD_ARMS = tuple(road_arm(direction) for direction in range(6))


def curve_road(directions, pavement, verge, markings):
    # A quadratic arc through the two arm tangents leaves the outer ends unchanged.
    vectors = ((0, -12), (11, -6), (11, 6), (0, 12), (-11, 6), (-11, -6))
    (ax, ay), (bx, by) = (vectors[d] for d in directions)
    path = []
    for step in range(129):
        t = step / 128
        x = 13.5 + 0.75 * ((1 - t)**2 * ax + t**2 * bx)
        y = 11.5 + 0.75 * ((1 - t)**2 * ay + t**2 * by)
        path.append((x, y))
    for y in range(24):
        for x in range(inset(y), 28 - inset(y)):
            if any((x - 13.5) * u + (y - 11.5) * v >= 0.75 * (u * u + v * v) for u, v in ((ax, ay), (bx, by))):
                continue
            p = (x, y)
            pavement.discard(p)
            verge.discard(p)
            distance2 = min((x - a)**2 + (y - b)**2 for a, b in path)
            if distance2 < 2.15**2:
                pavement.add(p)
            elif distance2 < 3.15**2:
                verge.add(p)
    # Three dashes follow the tangent at the apex and the two approaches.
    for step, u, v in ((0, ax, ay), (64, bx - ax, by - ay), (128, bx, by)):
        x, y = path[step]
        scale = max(abs(u), abs(v))
        for offset in (-1, 0, 1):
            markings.add((int(x + offset * u / scale + 0.5), int(y + offset * v / scale + 0.5)))


def road_shape(mask):
    pavement, verge, markings = set(), set(), set()
    for direction, (deck, edge, stripes) in enumerate(ROAD_ARMS):
        if mask & (1 << direction):
            pavement.update(deck)
            verge.update(edge)
            markings.update(stripes)

    if not mask:
        # The isolated road is a capped vertical stub with a grass verge.
        pavement = {(x, y) for x in range(12, 16) for y in range(6, 18)}
        verge = {(x, y) for x in range(11, 17) for y in range(5, 19)}
        markings = {(14, y) for y in range(9, 12)}
    elif mask.bit_count() == 2 and mask not in (9, 18, 36):
        markings.clear()
        curve_road([d for d in range(6) if mask & (1 << d)], pavement, verge, markings)
    elif mask not in (9, 18, 36):
        # Prefer the through road for the center marking.
        axis = next((d for d in range(3) if (mask & (9 << d)) == (9 << d)), None)
        if axis is None:
            axis = next(d % 3 for d in range(6) if mask & (1 << d))
        for x in range(11, 17):
            for y in range(9, 15):
                r2 = (x - 13.5)**2 + (y - 11.5)**2
                if r2 <= 5:
                    pavement.add((x, y))
                elif r2 <= 10:
                    verge.add((x, y))
                markings.discard((x, y))
                sample_y = y - 1 if axis == 0 and not (mask & 1) else y
                if any((x, sample_y) in ROAD_ARMS[d][2] for d in (axis, axis + 3)):
                    markings.add((x, y))

    return pavement, verge, markings


def draw_road(tile, result, mask, *, bridge=False):
    palette = {c[0]: c for _, c in tile.getcolors() if c[3]}
    dst = result.load()
    pavement, verge, markings = road_shape(mask)
    if bridge:
        shadow = {(x + 2, y + 2) for x, y in pavement | verge}
        for y in range(24):
            for x in range(inset(y), 28 - inset(y)):
                dst[x, y] = palette[22 if (x, y) in shadow else 50]
    for p in verge:
        dst[p] = palette[64 if mask or bridge else 48]
    for p in pavement:
        dst[p] = palette[192 if p in markings else 0]


def draw_bridge(tile, result, index):
    palette = {c[0]: c for _, c in tile.getcolors() if c[3]}
    dst = result.load()
    axis = index - 11
    for y in range(24):
        for x in range(inset(y), 28 - inset(y)):
            if axis == 0:
                shadow = 17 <= x < 19 or ((y < 2 or y >= 22) and 6 <= x < 22)
            else:
                u = x if axis == 1 else 27 - x
                shadow = 39 <= 6 * (u - 13.5) + 11 * (y - 11.5) < 69
            dst[x, y] = palette[22 if shadow else 50]
    for direction in (axis, axis + 3):
        deck, edge, stripes = ROAD_ARMS[direction]
        for x, y in edge:
            dst[x, y] = palette[96 if axis == 0 and (y < 2 or y >= 22) else 64]
        for p in deck:
            dst[p] = palette[192 if p in stripes else 0]


def draw_fortress(tile, result):
    palette = {c[0]: c for _, c in tile.getcolors() if c[3]}
    black, shade, stone, light, ochre = (palette[r] for r in (0, 96, 144, 192, 175))
    grass, dark = palette[112], palette[48]
    dst = result.load()

    # Each inset follows the six sides of the hex. The wall top sits NW of its foot.
    def depth(x, y):
        return min(y, 24 - y, (28 - abs(2 * x - 28) - abs(y - 12)) / 5**0.5)

    for y in range(24):
        for x in range(inset(y), 28 - inset(y)):
            u, v = x + 0.5, y + 0.5
            top = depth(u + 0.5, v + 0.5)
            foot = depth(u - 0.5, v - 1.5)
            horizontal = top == min(v + 0.5, 23.5 - v)
            lit = v < 12 if horizontal else u < 14
            along = x if horizontal else y
            raised = along % 4 < 2
            if top < 0.65 and not lit:
                color = black
            elif top < 2.7:
                if raised:
                    color = light if lit and top < 1.7 else stone
                else:
                    color = (stone if top < 1.7 else ochre) if lit else shade
            elif foot < 2.7:
                color = ochre if raised else shade
            elif top < 3.8:
                color = dark if lit else shade
            else:
                radius_squared = (u - 14)**2 + (v - 12)**2
                color = grass
                if radius_squared < 38 and (x + y) % 2:
                    color = dark if (x + 2 * y) % 5 < 2 else shade
            dst[x, y] = color


def draw_city(tile, result):
    src, dst = tile.load(), result.load()
    palette = {c[0]: c for _, c in tile.getcolors() if c[3]}
    street, shadow, wall, roof = (palette[r] for r in (0, 64, 96, 144))

    # The same gray marks roofs within the street grid and dithered ground outside.
    buildings = set()
    for j in range(12):
        blocks = [i for i in range(14) if src[i, j] in (street, shadow, wall)]
        for i in range(14):
            if src[i, j] == wall or (src[i, j] == roof and blocks and blocks[0] < i < blocks[-1]):
                buildings.add((i, j))

    if 112 in palette:
        ground = {}
        for y in range(24):
            for x in range(inset(y), 28 - inset(y)):
                color = dst[x, y]
                if color not in (street, shadow) and (x // 2, y // 2) not in buildings:
                    ground[x, y] = color
                    dst[x, y] = roof if (x + y) % 2 == 0 else palette[112]

        # Spread the colored flecks within the outskirts, away from roofs and streets.
        placed = set()
        for (x, y), color in ground.items():
            if color in (roof, palette[112]):
                continue
            def score(p):
                distance = (x - p[0])**2 + (y - p[1])**2
                crowding = sum((p[0] - a)**2 + (p[1] - b)**2 < 5 for a, b in placed)
                return distance + 16 * crowding, p

            point = min(ground.keys() - placed, key=score)
            dst[point] = color
            placed.add(point)

    # A one-pixel southeast offset leaves a clear lane between neighboring blocks.
    for i, j in buildings:
        x, y = 2 * i, 2 * j
        for a in (x + 1, x + 2):
            for b in (y + 1, y + 2):
                if a < 28 and b < 24 and dst[a, b] == street:
                    dst[a, b] = shadow
        if (i - 1, j) not in buildings and (i, j - 1) not in buildings:
            dst[x, y] = roof


def nearest_hex(tile):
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
    return result


def enlarge(tile, index, baseline):
    if baseline:
        return nearest_hex(tile)

    if BASE_COUNT <= index < BASE_COUNT + 64:
        # Replace the original pavement before refining the surrounding terrain.
        terrain = tile.copy()
        grass = next(c for _, c in tile.getcolors() if c[0] == 112)
        for y in range(12):
            for x in range(14):
                color = tile.getpixel((x, y))
                if color[3] and color[0] in (0, 64, 192):
                    terrain.putpixel((x, y), grass)
        result = nearest_hex(terrain)
        refine_marks(terrain, result, index)
        draw_road(tile, result, index - BASE_COUNT)
        return result

    result = nearest_hex(tile)
    src, dst = tile.load(), result.load()

    if index == 14 or index >= BRIDGE_START:
        mask = 21 if index == 14 else index - BRIDGE_START
        if mask in (9, 18, 36):
            draw_bridge(tile, result, 11 + (9, 18, 36).index(mask))
        else:
            draw_road(tile, result, mask, bridge=True)
        return result

    if index == 19:
        draw_fortress(tile, result)
        return result

    if 15 <= index <= 18:
        draw_city(tile, result)
        return result

    if index in (11, 12, 13):
        draw_bridge(tile, result, index)
        return result

    if index in PEAK_TILES or (MOUNTAIN_START <= index < MOUNTAIN_START + 64):
        refine_mountain(tile, result, index)
        return result

    if index in (36, 37):
        refine_plain(tile, result, index)
        refine_marks(tile, result, index)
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
            elif index < BASE_COUNT:
                refine_base(src, dst, i, j)
            elif index >= WATER_START:
                # Round a corner only when the two sides and their diagonal agree.
                for u, v in ((-1, -1), (1, -1), (-1, 1), (1, 1)):
                    side = src[i + u, j]
                    if (side != center and side == src[i, j + v] == src[i + u, j + v]
                            and src[i - u, j] == src[i, j - v] == center):
                        dst[2 * i + (u > 0), 2 * j + (v > 0)] = side
    if index < BASE_COUNT:
        refine_marks(tile, result, index)
    elif FOREST_START <= index < FOREST_START + 64:
        refine_forest(tile, result)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", action="store_true")
    args = parser.parse_args()
    source = SETS / "classic/terrain_1.png"
    sheet = Image.open(source).convert("RGBA")
    assert sheet.size == (112, (BRIDGE_START + 64) // 8 * 12)
    output = Image.new("RGBA", (sheet.width * 2, sheet.height * 2))
    for index in range(BRIDGE_START + 64):
        x, y = index % 8 * 14, index // 8 * 12
        tile = sheet.crop((x, y, x + 14, y + 12))
        colors = {color for _, color in tile.getcolors()}
        if WATER_START <= index < BRIDGE_START:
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
