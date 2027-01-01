"""res/editor/graphs/demo/region_extrude_holes.json: solids of regions. A plate with a row of holes by extrude_region, the same outline
as a block that tapers, a ring by a lathe and a tube with a bore by a sweep along a bent path. Each is closed, with a tunnel for each
hole."""

from .common import COLUMN, Case, Demo, Demo_author

PLATE = (2.2, 0.9)     # size of the plate, in meters
PITCH = 0.5            # from one hole to the next
THICK, TALL = 0.1, 0.5  # heights of the plate and of the block
RING = 0.55            # from the axis of the ring to the middle of its section
LEG, TURN, HEIGHT = 0.5, 0.7, 0.3   # of the tube: its straight ends, the radius of its bend, its axis over the ground
STEPS = 24             # edges of the bend
# On the ground: the plate in front of the block, the ring and the tube right of them.
PLATE_AT, BLOCK_AT, RING_AT, TUBE_AT = (-1.5, 0.0, 1.0), (-1.5, 0.0, -0.7), (1.1, 0.0, 1.1), (0.8, 0.0, -1.2)
# The canvas: the outline with its holes and the two solids of it, then a row for the ring and one for the tube.
OUTLINE, HOLES, CUT, SOLID, MESH, MOVED, RESULT, VALUES = COLUMN, 2 * COLUMN, 5 * COLUMN, 7 * COLUMN, 8 * COLUMN, 9 * COLUMN, 10 * COLUMN + 60, 11 * COLUMN + 60
PLATE_ROW, BLOCK_ROW, RING_ROW, TUBE_ROW = -160, 440, 1180, 1760
CHAIN = 200            # the row of the region nodes that make the holes


def in_place(demo, y, part, at, name, measures):
    """The part as a mesh at its place on the ground, as the output; its mesh_measure goes into measures."""
    mesh = demo.add("part_to_geometry", (MESH, y))
    demo.link(part, mesh, "part")
    moved = demo.add("transform", (MOVED, y), translation=[float(value) for value in at])
    demo.link(mesh, moved, "in")
    measures[name] = demo.add("mesh_measure", (MOVED, y + 310))
    demo.link(mesh, measures[name], "geometry")
    demo.result((RESULT, y), name, "geometry", moved)


def author_region_extrude_holes(editor):
    demo = Demo_author(editor, "Region solids with holes", first="extrude_region")
    demo.image_zoom = 0.42
    holes_ = demo.value((0, 0),              "holes",  "int",   3,    "Holes in the plate and in the block", (1, 4))
    bore   = demo.value((0, CHAIN),          "hole radius", "float", 0.15, "Radius of the holes", (0.05, 0.2), "m")
    taper  = demo.value((0, BLOCK_ROW + 200), "taper", "float", 0.06, "How far the top of the block is inside of its base; its holes widen by as much", (0.0, 0.25), "m")
    wall   = demo.value((0, RING_ROW),       "wall",   "float", 0.05, "Wall thickness of the tube, and a quarter of the width of the ring", (0.02, 0.1), "m")
    bend   = demo.value((0, TUBE_ROW + 340), "bend",   "float", 80.0, "Angle the tube turns by", (10.0, 150.0), "degrees")
    measures = {}

    # One hole, then two and four of them: the plate keeps as many as it is asked for, by the length of what is cut out of it.
    places = demo.formulas((OUTLINE, 0), {"holes": ("int", holes_)}, [
        f"first = -{PITCH} * (holes - 1) / 2",
        f"reach = {PITCH} * holes",
    ], width=300)
    hole = demo.add("region_circle", (OUTLINE, CHAIN), edge_name="hole")
    demo.link(bore, hole, "radius")
    row = demo.add("region_transform", (HOLES, CHAIN))
    demo.link(hole, row, "region")
    demo.link(places["first"], row, "x")
    for n in range(2):
        moved = demo.add("region_transform", (HOLES + (n + 1) * COLUMN, CHAIN + 440), x=PITCH * 2 ** n)
        demo.link(row, moved, "region")
        both = demo.add("region_boolean", (HOLES + (n + 1) * COLUMN, CHAIN), operation="union")
        demo.link(row, both, "a")
        demo.link(moved, both, "b")
        row = both
    kept = demo.add("region_rectangle", (CUT, PLATE_ROW), size_y=PLATE[1])
    demo.link(places["reach"], kept, "size x")
    cut = demo.add("region_boolean", (CUT, CHAIN), operation="intersection")
    demo.link(kept, cut, "a")
    demo.link(row, cut, "b")
    outline = demo.add("region_rectangle", (CUT + COLUMN, PLATE_ROW), size_x=PLATE[0], size_y=PLATE[1], corner_radius=0.12, edge_name="rim")
    plate = demo.add("region_boolean", (CUT + COLUMN, CHAIN), operation="difference")
    demo.link(outline, plate, "a")
    demo.link(cut, plate, "b")

    # The plate lies: the region is (x, z) about the axis y.
    flat = demo.place(demo.first, (SOLID, PLATE_ROW), axis="y", front=THICK, back=0.0)
    demo.link(plate, flat, "region")
    in_place(demo, PLATE_ROW, flat, PLATE_AT, "plate", measures)
    block = demo.add("extrude_region", (SOLID, BLOCK_ROW), axis="y", front=TALL, back=0.0)
    demo.link(plate, block, "region")
    demo.link(taper, block, "taper")
    in_place(demo, BLOCK_ROW, block, BLOCK_AT, "block", measures)

    # The ring: a rounded square off the axis, x its radius and y its height.
    sizes = demo.formulas((OUTLINE, RING_ROW), {"wall": wall}, [
        "across = 4 * wall",
        "corner = wall",
        "up = 2 * wall",
        "inner = 2 * wall",
    ], width=300)
    section = demo.add("region_rectangle", (HOLES + COLUMN, RING_ROW))
    for source, pin in ((sizes["across"], "size x"), (sizes["across"], "size y"), (sizes["corner"], "corner radius")):
        demo.link(source, section, pin)
    off_axis = demo.add("region_transform", (HOLES + 2 * COLUMN, RING_ROW), x=RING)
    demo.link(section, off_axis, "region")
    demo.link(sizes["up"], off_axis, "y")
    ring = demo.add("lathe", (SOLID, RING_ROW), segments=48)
    demo.link(off_axis, ring, "region")
    in_place(demo, RING_ROW, ring, RING_AT, "ring", measures)

    # The tube: a circle with a bore, swept from a straight end through the bend to the other end. A side of the section is
    # square to the path at each of its points, and up is up.
    outside = demo.add("region_circle", (OUTLINE, TUBE_ROW))
    demo.link(sizes["across"], outside, "radius")
    inside = demo.add("region_circle", (OUTLINE, TUBE_ROW + 340))
    demo.link(sizes["inner"], inside, "radius")
    pipe = demo.add("region_boolean", (HOLES, TUBE_ROW), operation="difference")
    demo.link(outside, pipe, "a")
    demo.link(inside, pipe, "b")
    along = [f"t = bend * pi / 180 * i / {STEPS}", "c = cos(t)", "s = sin(t)"]
    centers = demo.formula_points((HOLES + COLUMN, TUBE_ROW + 340), {"bend": bend}, along + [
        f"if eq(i, 0): -{LEG}; {HEIGHT}; 0",
        f"{TURN} * s; {HEIGHT}; {TURN} * (1 - c)",
        f"if eq(i, n - 1): {TURN} * s + {LEG} * c; {HEIGHT}; {TURN} * (1 - c) + {LEG} * s",
    ], count=STEPS + 1, width=520)
    sides = demo.formula_points((HOLES + COLUMN + 560, TUBE_ROW + 340), {"bend": bend}, along + [
        "if eq(i, 0): s; 0; -c",
        "s; 0; -c",
        "if eq(i, n - 1): s; 0; -c",
    ], count=STEPS + 1, width=380)
    ups = demo.formula_points((HOLES + COLUMN + 980, TUBE_ROW + 340), {}, ["0; 1; 0"], count=1, width=260)
    tube = demo.add("sweep", (SOLID, TUBE_ROW), along="longest_cell")
    for source, pin in ((pipe, "region"), (centers, "centers"), (sides, "sides"), (ups, "ups")):
        demo.link(source, tube, pin)
    in_place(demo, TUBE_ROW, tube, TUBE_AT, "tube", measures)

    # After the meshes, in the order of the pins: the volumes.
    for y, name in ((PLATE_ROW, "plate"), (BLOCK_ROW, "block"), (RING_ROW, "ring"), (TUBE_ROW, "tube")):
        demo.result((VALUES, y + 310), f"{name} volume", "float", (measures[name], "volume"))
    return demo


def holes(count):
    """The fields of the mesh report of a closed solid with that many tunnels."""
    return {"closed": True, "genus": count, "component_count": 1, "boundary_edge_count": 0, "non_manifold_edge_count": 0}


DEMO = Demo(
    author_region_extrude_holes,
    materials={"plate": {"base_color": [0.16, 0.36, 0.75]}, "block": {"base_color": [0.85, 0.42, 0.10]}, "ring": {"base_color": [0.20, 0.55, 0.35]},
               "tube": {"base_color": [0.88, 0.84, 0.74]}},
    eye=[0.6, 4.4, 5.6], target=[0.0, 0.2, 0.1],
    cases=[
        Case("defaults", {},
             {"plate volume": 0.17567, "block volume": 0.74231, "ring volume": 0.12975, "tube volume": 0.18512},
             {"plate": holes(3), "block": holes(3), "ring": holes(1), "tube": holes(1)}),
        Case("one hole", {"holes": 1, "hole radius": 0.2, "bend": 10.0},
             {"plate volume": 0.18425, "block volume": 0.81253, "ring volume": 0.12975, "tube volume": 0.10508},
             {"plate": holes(1), "block": holes(1), "ring": holes(1), "tube": holes(1)}),
        Case("four holes", {"holes": 4, "hole radius": 0.1, "taper": 0.0, "bend": 150.0, "wall": 0.03},
             {"plate volume": 0.18425, "block volume": 0.92125, "ring volume": 0.04671, "tube volume": 0.09537},
             {"plate": holes(4), "block": holes(4), "ring": holes(1), "tube": holes(1)}),
        # The holes are 0.2 m apart and each widens by the taper, so they join at 0.1 m.
        Case("taper too large", {"taper": 0.25},
             {"plate volume": 0.17567, "block volume": 0.0},
             {"plate": holes(3), "ring": holes(1), "tube": holes(1)},
             [("Extrude Region", "The taper of 0.25 m joins, cuts or removes edges of the region, and both ends need the same ones; 0.0994 m works")], empty=["block"]),
    ])
