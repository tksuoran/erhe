#!/usr/bin/env python3
"""Builds res/editor/polyhedra/johnson.json from the Netlib polyhedron database (https://netlib.org/polyhedra/).

Usage: build_johnson_solids.py [--source DIR] [--output FILE] [--check]

Files 45 - 136 of the database are the Johnson solids J1 - J92. They are read from DIR when given, else downloaded.
A wrong face list (J22 - J25) is made anew from the vertices, and the vertices are moved to
where every face is regular (some are 5e-4 off). The vertices of J26, J37, J64 and J71 are wrong in the
database and are computed here. Each solid is checked (closed, convex, regular faces, equal edges, the
count of each face that the file states, the number of symmetries) and oriented, Y up:
- its largest face is the bottom, facing -Y;
- of the poses that leave (which largest face, which turn around Y), the one with the most symmetry about the X, Y and
  Z axes is taken: an axis counts when a rotation about it, or the mirror plane across it, maps the solid to itself;
- the vertices are averaged over the symmetries of the solid, so that mirrored vertices have mirrored coordinates.
The origin is the mean of the vertices and their root mean square distance from it is 1.
--check compares the result with the present file and writes nothing.
"""
import argparse
import itertools
import json
import os
import sys
import urllib.request

import numpy as np

ROOT       = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUTPUT     = os.path.join(ROOT, "res", "editor", "polyhedra", "johnson.json")
URL        = "https://netlib.org/polyhedra/"
FIRST_FILE = 45
COUNT      = 92
TOLERANCE  = 1e-9
PLANE      = 5e-3 # a vertex of the source this close to the plane of a face lies on it
DECIMALS   = 12
# Names Netlib misspells. A name is the brush name, which content refers to: keep every name as it is.
NAMES = {
    21: "Elongated Pentagonal Rotunda (J21)",
    32: "Pentagonal Orthocupolarotunda (J32)",
    87: "Augmented sphenocorona (J87)",
}

# The number of symmetries of J1 - J92, from their point groups: it tells solids apart that have the same faces.
ORDERS = [
    8, 10,  6,  8, 10, 10,  6,  8, 10,  8, 10, 12, 20, 12, 16, 20, 16,  6,  8, 10, 10,  6,  8, 10, 10,  8, 12, 16, 16, 20,
    20, 10, 10, 20, 12, 12, 16, 20, 20, 10, 10, 20, 20,  6,  8, 10,  5, 10,  4,  4, 12,  4,  4,  4,  8,  4, 12, 10, 20,  4,
    6,  4,  6,  6,  6,  8, 16, 10, 20,  4,  6, 10, 20,  4,  6, 10, 10,  2,  2, 20,  4,  2,  6,  8, 16,  4,  2,  4,  4,  8,
    8,  6,
]


def gyrobifastigium():
    """A square, a ridge above it and a ridge across that one below it."""
    h = 0.75 ** 0.5
    return [[-0.5, 0, -0.5], [-0.5, 0, 0.5], [0.5, 0, -0.5], [0.5, 0, 0.5], [-0.5, h, 0], [0.5, h, 0], [0, -h, -0.5], [0, -h, 0.5]]


def elongated_square_gyrobicupola():
    """A rhombicuboctahedron with its top square turned by an eighth of a turn."""
    r      = 1.0 + 2.0 ** 0.5
    points = [point for point in itertools.product((-r, -1.0, 1.0, r), repeat=3) if sorted(map(abs, point)) == [1.0, 1.0, r]]
    q      = 2.0 ** 0.5
    turned = [(q, r, 0.0), (-q, r, 0.0), (0.0, r, q), (0.0, r, -q)]
    return [point for point in points if point[1] != r] + turned


def augmented_tridiminished_icosahedron():
    """An icosahedron without three vertices that are no neighbors, and a pyramid on the triangle between the three cuts."""
    g      = (1.0 + 5.0 ** 0.5) / 4.0
    ico    = np.array([np.roll((0.0, y, z), shift) for shift in range(3) for y in (-0.5, 0.5) for z in (-g, g)])
    apart  = np.linalg.norm(ico[:, None, :] - ico[None, :, :], axis=2)
    cut    = next(three for three in itertools.combinations(range(12), 3)
                  if all(1.1 < apart[i, j] < 1.8 for i, j in itertools.combinations(three, 2)))
    left   = [i for i in range(12) if i not in cut]
    beside = [i for i in left if sum(apart[i, j] < 1.1 for j in cut) == 2]
    middle = next(three for three in itertools.combinations(beside, 3)
                  if all(apart[i, j] < 1.1 for i, j in itertools.combinations(three, 2)))
    center = ico[list(middle)].mean(axis=0)
    return np.vstack([ico[left], center + (2.0 / 3.0) ** 0.5 * center / np.linalg.norm(center)])


def triaugmented_truncated_dodecahedron():
    """A truncated dodecahedron with a cupola on three decagons that are no neighbors, its squares beside triangles."""
    p     = (1.0 + 5.0 ** 0.5) / 2.0
    core  = {tuple(np.round(np.roll(np.multiply(point, signs), shift), 9) + 0.0)
             for point in ((0.0, 1.0 / p, 2.0 + p), (1.0 / p, p, 2.0 * p), (p, 2.0, p + 1.0))
             for signs in itertools.product((-1.0, 1.0), repeat=3) for shift in range(3)}
    core  = np.array(sorted(core)) / (2.0 * p - 2.0)
    apart = np.linalg.norm(core[:, None, :] - core[None, :, :], axis=2)
    near  = apart < 1.0 + 1e-6
    # The planes of the decagons are across the 12 directions of an icosahedron.
    ways  = np.array([np.roll((0.0, y, z), shift) for shift in range(3) for y in (-1.0, 1.0) for z in (-p, p)]) / np.hypot(1.0, p)
    if ((core @ ways[0]) > (core @ ways[0]).max() - 1e-6).sum() != 10:
        ways = ways[:, ::-1]
    three = next(three for three in itertools.combinations(ways, 3)
                 if all(abs(a @ b + 5.0 ** -0.5) < 1e-6 for a, b in itertools.combinations(three, 2)))
    # The distance from the middle to a side of the decagon and of the pentagon, and the height of the cupola between them.
    inward = 0.5 / np.tan(np.pi / 10.0) - 0.5 / np.tan(np.pi / 5.0)
    height = (1.0 - inward ** 2) ** 0.5
    caps   = []
    for way in three:
        decagon = np.flatnonzero(core @ way > (core @ way).max() - 1e-6)
        center  = core[decagon].mean(axis=0)
        for i, j in itertools.combinations(decagon, 2):
            # A side of a triangle: its ends have a common neighbor.
            if near[i, j] and (near[i] & near[j]).sum() == 3:
                side = center - (core[i] + core[j]) / 2.0
                step = inward * side / np.linalg.norm(side) + height * way
                caps += [core[i] + step, core[j] + step]
    unique = [cap for i, cap in enumerate(caps) if all(np.linalg.norm(cap - other) > 1e-6 for other in caps[:i])]
    return np.vstack([core, unique])


# Solids whose vertices are wrong in the database (J37 there is the rhombicuboctahedron, J71 has a cupola turned).
MADE_HERE = {
    26: gyrobifastigium,
    37: elongated_square_gyrobicupola,
    64: augmented_tridiminished_icosahedron,
    71: triaugmented_truncated_dodecahedron,
}


def read_source(directory, number):
    if directory is not None:
        with open(os.path.join(directory, str(number)), "r", encoding="ascii") as handle:
            return handle.read()
    with urllib.request.urlopen(URL + str(number), timeout=60) as reply:
        return reply.read().decode("ascii")


def parse(text):
    """The name, vertices and faces of the solid itself; a file also holds the vertices of its flat net."""
    fields = {}
    field  = None
    for line in text.splitlines():
        if line.startswith(":"):
            field = line[1:].strip()
            fields[field] = []
        elif field is not None:
            fields[field].append(line)
    points = [[float(value.split("[")[0]) for value in line.split()] for line in fields["vertices"][1:] if line.strip()]
    faces  = [[int(value) for value in line.split()[1:]] for line in fields["solid"][1:] if line.strip()]
    used   = sorted({index for face in faces for index in face})
    remap  = {index: i for i, index in enumerate(used)}
    # "20 16{3} 3{4} 1{6}": 20 faces, of them 16 triangles, 3 squares and 1 hexagon.
    counts = {int(corners.rstrip("}")): int(count) for count, corners in (part.split("{") for part in fields["sfaces"][0].split()[1:])}
    return fields["name"][0].strip(), np.array([points[index] for index in used]), [[remap[index] for index in face] for face in faces], counts


def normalized(vertices):
    vertices = vertices - vertices.mean(axis=0)
    return vertices / np.sqrt((vertices ** 2).sum(axis=1).mean())


def face_normal(vertices, face):
    corners = vertices[face]
    normal  = np.cross(corners, np.roll(corners, -1, axis=0)).sum(axis=0)
    return normal / np.linalg.norm(normal)


def outward(vertices, faces):
    return [face if face_normal(vertices, face) @ vertices[face].mean(axis=0) > 0.0 else face[::-1] for face in faces]


def closes(faces):
    directed = edges_of(faces)
    return len(set(directed)) == len(directed) and {(b, a) for a, b in directed} == set(directed)


def is_convex(vertices, faces):
    return all(((vertices - vertices[face].mean(axis=0)) @ face_normal(vertices, face)).max() < PLANE for face in faces)


def hull_faces(vertices):
    """The faces of the convex hull, with the vertices of each in order around it."""
    found = {}
    for triple in itertools.combinations(range(len(vertices)), 3):
        a, b, c = vertices[list(triple)]
        normal  = np.cross(b - a, c - a)
        length  = np.linalg.norm(normal)
        if length < 0.1 * np.linalg.norm(b - a) * np.linalg.norm(c - a):
            continue
        height = (vertices - a) @ (normal / length)
        if height.max() > PLANE and height.min() < -PLANE:
            continue
        face = np.flatnonzero(np.abs(height) <= PLANE)
        found[tuple(face)] = normal / length
    faces = []
    for face, normal in found.items():
        if any(set(face) < set(other) for other in found):
            continue
        spokes = vertices[list(face)] - vertices[list(face)].mean(axis=0)
        x      = spokes[0] / np.linalg.norm(spokes[0])
        angle  = np.arctan2(spokes @ np.cross(normal, x), spokes @ x)
        faces.append([int(face[i]) for i in np.argsort(angle)])
    return faces


def refine(vertices, faces):
    """Moves the vertices the least that makes every face a regular polygon with edges of length 1 (Gauss-Newton)."""
    pairs = {}
    for face in faces:
        for i, j in itertools.combinations(range(len(face)), 2):
            pairs[tuple(sorted((face[i], face[j])))] = np.sin(np.pi * (j - i) / len(face)) / np.sin(np.pi / len(face))
    a      = np.array([pair[0] for pair in pairs])
    b      = np.array([pair[1] for pair in pairs])
    length = np.array(list(pairs.values()))
    first  = vertices / np.mean([np.linalg.norm(vertices[i] - vertices[j]) for i, j in edges_of(faces)])
    points = first
    for _ in range(30):
        between  = points[a] - points[b]
        residual = (between ** 2).sum(axis=1) - length ** 2
        if np.abs(residual).max() < 1e-13:
            break
        jacobian = np.zeros((len(pairs), 3 * len(points)))
        for axis in range(3):
            jacobian[np.arange(len(pairs)), 3 * a + axis] += 2.0 * between[:, axis]
            jacobian[np.arange(len(pairs)), 3 * b + axis] -= 2.0 * between[:, axis]
        points = points - np.linalg.lstsq(jacobian, residual, rcond=1e-9)[0].reshape(-1, 3)
    return points, np.linalg.norm(points - first, axis=1).max()


def edges_of(faces):
    return [(face[i], face[(i + 1) % len(face)]) for face in faces for i in range(len(face))]


def check(name, vertices, faces, counts):
    if not closes(faces):
        raise RuntimeError(f"{name}: the faces do not close")
    if {corners: sum(len(face) == corners for face in faces) for corners in {len(face) for face in faces}} != counts:
        raise RuntimeError(f"{name}: the faces are not those the file counts")
    directed = edges_of(faces)
    if len(vertices) - (len(directed) // 2) + len(faces) != 2:
        raise RuntimeError(f"{name}: not a sphere")
    lengths = np.array([np.linalg.norm(vertices[a] - vertices[b]) for a, b in directed])
    if np.ptp(lengths) > TOLERANCE:
        raise RuntimeError(f"{name}: edge lengths differ by {np.ptp(lengths)}")
    for face in faces:
        normal = face_normal(vertices, face)
        height = (vertices - vertices[face].mean(axis=0)) @ normal
        if np.abs(height[face]).max() > TOLERANCE:
            raise RuntimeError(f"{name}: a face is not flat")
        if np.delete(height, face).max() > -TOLERANCE:
            raise RuntimeError(f"{name}: not convex")
        radius = np.linalg.norm(vertices[face] - vertices[face].mean(axis=0), axis=1)
        if np.ptp(radius) > TOLERANCE:
            raise RuntimeError(f"{name}: a face is not regular")


def permutation_of(vertices, matrix):
    """Which vertex each vertex goes to under the matrix, or None when it does not map the solid to itself."""
    distance = np.linalg.norm((vertices @ matrix.T)[:, None, :] - vertices[None, :, :], axis=2)
    target   = distance.argmin(axis=1)
    return target if distance[np.arange(len(vertices)), target].max() < 1e-5 else None


def symmetries(vertices, faces):
    """Every orthogonal matrix that maps the solid to itself: it takes one corner of one face to a like corner."""
    def frame(face, i, step):
        center = vertices[face].mean(axis=0)
        corner = vertices[face[i]]
        after  = vertices[face[(i + step) % len(face)]]
        return np.column_stack([center, corner, after])

    face    = max(faces, key=len)
    source  = np.linalg.inv(frame(face, 0, 1))
    found   = []
    for other in faces:
        if len(other) != len(face):
            continue
        for i, step in itertools.product(range(len(other)), (1, -1)):
            matrix = frame(other, i, step) @ source
            if np.abs(matrix @ matrix.T - np.eye(3)).max() < 1e-5 and permutation_of(vertices, matrix) is not None:
                found.append(matrix)
    return found


def axis_score(group):
    """(axes with a rotation or a mirror plane, mirror planes and rotation axes together, left and right mirrored)"""
    rotation = [False] * 3
    mirror   = [False] * 3
    for matrix in group:
        if np.abs(matrix - np.eye(3)).max() < 1e-5:
            continue
        for axis in range(3):
            unit = np.eye(3)[axis]
            if np.abs(matrix @ unit - unit).max() < 1e-5 and np.linalg.det(matrix) > 0.0:
                rotation[axis] = True
            if np.abs(matrix - (np.eye(3) - 2.0 * np.outer(unit, unit))).max() < 1e-5:
                mirror[axis] = True
    return sum(r or m for r, m in zip(rotation, mirror)), sum(rotation) + sum(mirror), mirror[0]


def yaw(x, z):
    """The rotation about Y that takes the horizontal direction (x, z) to +X."""
    length = np.hypot(x, z)
    c, s   = x / length, z / length
    return np.array([[c, 0.0, s], [0.0, 1.0, 0.0], [-s, 0.0, c]])


def to_bottom(normal):
    """A rotation that takes the normal to -Y."""
    side = np.cross(normal, np.eye(3)[np.abs(normal).argmin()])
    side = side / np.linalg.norm(side)
    return np.array([side, -normal, np.cross(side, -normal)])


def orient(vertices, faces):
    group   = symmetries(vertices, faces)
    corners = max(len(face) for face in faces)
    best    = None
    for face in faces:
        if len(face) != corners:
            continue
        down       = to_bottom(face_normal(vertices, face))
        turned     = vertices @ down.T
        directions = [turned[b] - turned[a] for a, b in edges_of([face])]
        for matrix in group:
            matrix = down @ matrix @ down.T
            # The axis of a rotation and the normal of a mirror plane are the eigenvectors that stand alone.
            sign        = 1.0 if np.linalg.det(matrix) > 0.0 else -1.0
            value, axes = np.linalg.eigh(matrix + matrix.T)
            for i in range(3):
                if np.abs(np.delete(value, i) - value[i]).min() > 1e-5 and abs(value[i] - 2.0 * sign) < 1e-5:
                    directions.append(axes[:, i])
        for direction in directions:
            if np.hypot(direction[0], direction[2]) < 1e-5:
                continue
            for quarter in range(4):
                c, s   = [(1, 0), (0, 1), (-1, 0), (0, -1)][quarter]
                pose   = np.array([[c, 0, s], [0, 1, 0], [-s, 0, c]]) @ yaw(direction[0], direction[2]) @ down
                score  = axis_score([pose @ matrix @ pose.T for matrix in group])
                posed  = vertices @ pose.T
                aligned = any(np.abs(posed[b] - posed[a])[1:].max() < 1e-5 for a, b in edges_of([face]))
                # Of equal poses: a bottom edge along X, then the one whose sorted vertices come last, so that the choice is stable.
                order  = tuple(sorted((tuple(np.round(point, 4) + 0.0) for point in posed), reverse=True))
                key    = (score, aligned, order)
                if best is None or key > best[0]:
                    best = (key, pose, face)
    key, pose, face = best
    posed = vertices @ pose.T
    total = np.zeros_like(posed)
    for matrix in group:
        matrix = pose @ matrix @ pose.T
        total += posed[permutation_of(posed, matrix)] @ matrix
    return total / len(group), face, len(group), key[0]


def build(number, text):
    name, vertices, faces, counts = parse(text)
    if f"(J{number})" not in name:
        raise RuntimeError(f"file {number + FIRST_FILE - 1} is '{name}', not J{number}")
    if number in MADE_HERE:
        vertices = np.array(MADE_HERE[number](), dtype=float)
        faces    = []
    vertices = normalized(vertices)
    faces    = outward(vertices, faces)
    if len(faces) == 0 or not closes(faces) or not is_convex(vertices, faces):
        faces = outward(vertices, hull_faces(vertices))
    vertices, moved = refine(vertices, faces)
    vertices = normalized(vertices)
    check(name, vertices, faces, counts)
    vertices, bottom, order, score = orient(vertices, faces)
    if order != ORDERS[number - 1]:
        raise RuntimeError(f"{name}: {order} symmetries, not {ORDERS[number - 1]}")
    vertices = normalized(vertices)
    check(name, vertices, faces, counts)
    faces = [bottom] + sorted((face for face in faces if face is not bottom), key=len, reverse=True)
    vertices = np.round(vertices, DECIMALS) + 0.0
    entry = {
        "name":     NAMES.get(number, name.title()),
        "category": ["Johnson Solid"],
        "vertex":   vertices.tolist(),
        "edge":     sorted({tuple(sorted(edge)) for edge in edges_of(faces)}),
        "face":     faces,
    }
    hull   = vertices[bottom][:, [0, 2]]
    after  = np.roll(hull, -1, axis=0)
    side   = hull[:, 0] * after[:, 1] - hull[:, 1] * after[:, 0]
    stable = bool((side > TOLERANCE).all() or (side < -TOLERANCE).all())
    return entry, order, score, stable, moved


def write(solids):
    lines = []
    for key, entry in solids.items():
        fields = ",\n".join(f"{json.dumps(field)}:{json.dumps(value, separators=(',', ':'))}" for field, value in entry.items())
        lines.append(f"{json.dumps(key)} : {{\n{fields} }}")
    return "{\n" + ",\n\n".join(lines) + "\n}\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--source", help="directory with the Netlib files 45 - 136")
    parser.add_argument("--output", default=OUTPUT)
    parser.add_argument("--check", action="store_true", help="compare with the present file, write nothing")
    arguments = parser.parse_args()

    solids = {}
    for number in range(1, COUNT + 1):
        entry, order, score, stable, moved = build(number, read_source(arguments.source, number + FIRST_FILE - 1))
        solids[f"J{number}"] = entry
        print(f"{entry['name']}: {len(entry['vertex'])} vertices, {len(entry['face'])} faces, {order} symmetries, "
              f"{score[0]} axes, bottom {len(entry['face'][0])}-gon{'' if stable else ', does not stand on it'}"
              f"{f', vertices moved {moved:.1e}' if moved > 1e-7 else ''}")
    text = write(solids)
    if arguments.check:
        with open(arguments.output, "r", encoding="ascii") as handle:
            if handle.read() != text:
                print("the present file differs")
                return 1
        return 0
    with open(arguments.output, "w", encoding="ascii", newline="\n") as handle:
        handle.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
