"""res/editor/graphs/demo/region_offset_fillet.json: a star, grown and shrunk by region_offset with each of its joins, and with its
corners rounded and cut by region_fillet. Each result lies with the star itself: a grown one under it, the others on it."""

from .common import COLUMN, Case, Demo, Demo_author

OUTER = 0.75           # radius of the star's tips, in meters
LOW, HIGH = 0.04, 0.08  # heights of the lower and the upper plate of a pair
STEP_X, STEP_Z = 1.8, 2.0
JOINS = ("miter", "round", "bevel")
MODES = ("fillet", "chamfer")
# The canvas: the star, then a block of rows for the offsets and one for the corners. A row has the node, the plate of the star
# and the plate of the result.
STAR, OFFSETS, CORNERS, JOINED, RESULT, VALUES = 2 * COLUMN, 1100, 2240, 3320, 3660, 4000
ROW = 380


def author_region_offset_fillet(editor):
    demo = Demo_author(editor, "Region offset and fillet", first="region_from_profile")
    demo.image_zoom = 0.5
    points = demo.value((0, 0),    "points", "int",   5,    "Tips of the star", (3, 12))
    inner  = demo.value((0, 170),  "inner",  "float", 0.5,  "Radius of the corners between the tips, as a share of that of the tips", (0.25, 0.9))
    delta  = demo.value((0, 760),  "delta",  "float", 0.1,  "How far the offsets move the edges, out in the far row and in in the near one", (0.01, 0.3), "m")
    limit  = demo.value((0, 930),  "miter limit", "float", 2.0, "A miter join may reach this many times the delta; a sharper corner is cut", (1.0, 8.0))
    radius = demo.value((0, 1520), "radius", "float", 0.12, "Radius of the fillets, and the length the chamfers take of each edge", (0.01, 0.5), "m")

    # The star: a tip toward +y first, then the corners and the tips in turn.
    corners = demo.formulas((COLUMN, 0), {"points": ("int", points)}, ["int corners = 2 * points"], width=260)
    outline = demo.formula_profile((COLUMN, 170), {"points": ("int", points), "inner": inner}, [
        f"r = {OUTER} * select(eq(i % 2, 0), 1, inner)",
        "a = pi * i / points",
        "r * sin(a); r * cos(a)",
    ], count=corners["corners"])
    demo.widths[outline] = 300
    star = demo.place(demo.first, (STAR + 40, 170), edge_name="star")
    demo.link(outline, star, "profile")
    inward = demo.formulas((COLUMN, 760), {"delta": delta}, ["inward = -delta"], width=260)

    plates = demo.plate_group((OFFSETS + COLUMN, 0))
    sources, offsets, cornered, areas = [], [], [], {}

    def pair(x, y, column, row, result, is_result_higher, into, label):
        """The star and a result of it at a place on the ground, the result as the higher plate or the lower one."""
        at = ((column - 2) * STEP_X, 0.0, (row - 0.5) * STEP_Z)
        own = demo.plate((x + COLUMN, y), plates, star, at, LOW if is_result_higher else HIGH)
        made = demo.instance((x + 2 * COLUMN, y), plates)
        demo.set(made, values={"at": list(at), "top": HIGH if is_result_higher else LOW})
        demo.link(result, made, "region")
        sources.append((own, "plate"))
        into.append((made, "plate"))
        areas[label] = (made, "area")
        areas.setdefault("star", (own, "area"))

    for column, join in enumerate(JOINS):
        for row, (way, amount) in enumerate((("out", delta), ("in", inward["inward"]))):
            y = (2 * column + row) * ROW
            moved = demo.add("region_offset", (OFFSETS, y), join=join)
            for source, pin in ((star, "region"), (amount, "delta"), (limit, "miter limit")):
                demo.link(source, moved, pin)
            pair(OFFSETS, y, column, row, moved, row == 1, offsets, f"{join} {way}")
    for column, mode in enumerate(MODES, start=len(JOINS)):
        for row, which in enumerate(("convex", "concave")):
            y = (2 * (column - len(JOINS)) + row) * ROW
            cut = demo.add("region_fillet", (CORNERS, y), mode=mode, corners=which)
            demo.link(star, cut, "region")
            demo.link(radius, cut, "radius")
            pair(CORNERS, y, column, row, cut, True, cornered, f"{mode} {which}")

    # In the order of the pins: the meshes, then the areas.
    for row, (name, parts) in enumerate((("star", sources), ("offsets", offsets), ("corners", cornered))):
        demo.result((RESULT, 2 * row * ROW), name, "geometry", demo.join((JOINED, 2 * row * ROW), *parts))
    for row, name in enumerate(("star", "miter out", "round out", "round in", "fillet convex", "fillet concave")):
        demo.result((VALUES, row * 170), f"{name} area", "float", areas[name])
    return demo


SHARP = ("Region Fillet", "5 corners stay sharp: their edges are too short for the radius")


DEMO = Demo(
    author_region_offset_fillet,
    materials={"star": {"base_color": [0.88, 0.84, 0.74]}, "offsets": {"base_color": [0.16, 0.36, 0.75]}, "corners": {"base_color": [0.85, 0.42, 0.10]}},
    eye=[0.0, 7.7, 3.6], target=[0.0, 0.0, 0.05],
    cases=[
        Case("defaults", {},
             {"star area": 0.82657, "miter out area": 1.36050, "round out area": 1.35323, "round in area": 0.40592, "fillet convex area": 0.76052,
              "fillet concave area": 0.82992},
             {"star": {"closed": True, "component_count": 10}, "offsets": {"closed": True, "component_count": 6}, "corners": {"closed": True, "component_count": 4}}),
        # Four tips of 53 degrees: the miters reach 2.2 times the delta, which the limit of 6 lets them.
        Case("long miters", {"points": 4, "inner": 0.4, "miter limit": 6.0},
             {"star area": 0.63640, "miter out area": 1.18299, "round out area": 1.12877, "round in area": 0.25908, "fillet convex area": 0.55893,
              "fillet concave area": 0.63798},
             {"star": {"closed": True, "component_count": 10}, "offsets": {"closed": True, "component_count": 6}, "corners": {"closed": True, "component_count": 4}}),
        # The edges of the star cannot hold a fillet of 0.5 m at a tip, nor a chamfer at either end: the corners stay as they are.
        Case("radius too large", {"radius": 0.5},
             {"star area": 0.82657, "fillet convex area": 0.82657, "fillet concave area": 0.88019},
             {"corners": {"closed": True, "component_count": 4}}, [SHARP] * 3),
        # Thin arms: what is farther in than the delta has nothing left.
        Case("shrunk away", {"inner": 0.25, "delta": 0.3, "radius": 0.04},
             {"star area": 0.41329, "round in area": 0.0},
             {"star": {"closed": True, "component_count": 10}, "offsets": {"closed": True, "component_count": 3}, "corners": {"closed": True, "component_count": 4}},
             [("Extrude Region", "The region is empty")] * 3),
    ])
