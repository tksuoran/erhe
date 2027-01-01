"""res/editor/graphs/demo/modifiers.json: the six modifiers, each on a mesh that shows what it is for. In the far row stand the
meshes they take, in the near row what they give: a block becomes a tub (shell, its top opened by a selection), half a gate a
whole one (mirror), a post a crook (bend, in the upper half of the post alone), a square bar a twisted one (twist), a pillar an
obelisk (taper) and a ball one of few faces (decimate). Every result is closed."""

from .common import COLUMN, Case, Demo, Demo_author

PITCH = 1.25               # from one mesh to the next along x, in meters
FAR, NEAR = -1.2, 0.7      # z of the row of sources and of the row of results
NAMES = ("shell", "mirror", "bend", "twist", "taper", "decimate")
TUB = (0.9, 0.45, 0.6)     # the block of the shell
GATE = (0.5, 1.1, 0.3)     # half the gate: its half width, height and depth
SPRING = 0.55              # height at which the arch of the gate starts
POST = (0.16, 1.6, 0.3)    # the post of the bend
BAR = (0.2, 1.4)           # the bar of the twist: circumradius of its square, height
PILLAR = (0.4, 1.4)        # the pillar of the taper: side, height
BALL = 0.45                # radius of the ball
# The canvas: a row for each modifier: its input, the source up to its mesh, the modifier, the result and the source at their places, the
# measure, the outputs.
MESH, MODIFIER, PLACED, MEASURE, RESULT = 5 * COLUMN, 6 * COLUMN, 7 * COLUMN, 8 * COLUMN, 9 * COLUMN + 60
ROW = 760


def author_modifiers(editor):
    demo = Demo_author(editor, "Modifiers", first="extrude_region")
    demo.image_zoom = 0.27
    thickness = demo.value((0, 0),       "thickness", "float", 0.05,  "Wall of the tub that the shell makes of the block", (0.02, 0.12), "m")
    opening   = demo.value((0, ROW),     "opening",   "float", 0.3,   "Half the width of the gate's opening: the half changes, and the mirror follows", (0.15, 0.4), "m")
    bend      = demo.value((0, 2 * ROW), "bend",      "float", 90.0,  "Angle by which the upper half of the post turns", (0.0, 180.0), "degrees")
    twist     = demo.value((0, 3 * ROW), "twist",     "float", 180.0, "Angle by which the top of the bar turns", (-360.0, 360.0), "degrees")
    taper     = demo.value((0, 4 * ROW), "taper",     "float", 0.4,   "Size of the top of the pillar, as a share of its foot", (0.1, 1.5), "ratio")
    ratio     = demo.value((0, 5 * ROW), "ratio",     "float", 0.15,  "Share of the triangles of the ball that decimate keeps", (0.1, 1.0), "ratio")

    def solid(row, region, node=None, **parameters):
        """A region as a mesh: the solid of extrude_region and its part_to_geometry."""
        position = (MESH - COLUMN, row * ROW)
        part = demo.place(node, position, **parameters) if node else demo.add("extrude_region", position, **parameters)
        demo.link(region, part, "region")
        mesh = demo.add("part_to_geometry", (MESH, row * ROW))
        demo.link(part, mesh, "part")
        return mesh

    def moved(position, source, **parameters):
        node = demo.add("transform", position, **parameters)
        demo.link(source, node, "in")
        return node

    def standing(row, type_name, height, **parameters):
        """A mesh primitive with its base on the ground."""
        return moved((MESH, row * ROW), demo.add(type_name, (MESH - COLUMN, row * ROW), **parameters), translation=[0.0, height / 2, 0.0])

    # Shell: a block with round corners, whose upper end has the tag top. The selection opens it, and the rest gets a wall.
    outline = demo.add("region_rectangle", (MESH - 2 * COLUMN, 0), size_x=TUB[0], size_y=TUB[2], corner_radius=0.15)
    block = solid(0, outline, demo.first, axis="y", back=0.0, front=TUB[1])
    top = demo.add("select_tag", (MESH, 340), tag="top")
    tub = demo.add("shell", (MODIFIER, 0))
    for source, pin in ((block, "geometry"), (top, "selection"), (thickness, "thickness")):
        demo.link(source, tub, pin)

    # Mirror: the half of a gate on +x, a wall less a slot that stands on the plane x = 0 and reaches into the ground. The face of
    # the half in the plane goes, and the points there are shared: the whole is closed.
    wall = demo.add("region_rectangle", (COLUMN, ROW), size_x=GATE[0], size_y=GATE[1])
    wall_at = demo.add("region_transform", (2 * COLUMN, ROW), x=GATE[0] / 2, y=GATE[1] / 2)
    demo.link(wall, wall_at, "region")
    door = demo.formulas((COLUMN, ROW + 400), {"opening": opening}, ["width = 2 * opening", f"length = 2 * ({SPRING} + opening)"], width=300)
    slot = demo.add("region_slot", (2 * COLUMN, ROW + 400))
    for pin in ("width", "length"):
        demo.link(door[pin], slot, pin)
    slot_at = demo.add("region_transform", (3 * COLUMN, ROW + 400), rotation=90.0)
    demo.link(slot, slot_at, "region")
    half_outline = demo.add("region_boolean", (3 * COLUMN, ROW), operation="difference")
    demo.link(wall_at, half_outline, "a")
    demo.link(slot_at, half_outline, "b")
    half = solid(1, half_outline, axis="z", back=-GATE[2] / 2, front=GATE[2] / 2)
    gate = demo.add("mirror", (MODIFIER, ROW))
    demo.link(half, gate, "geometry")

    # Bend: the range is the upper half of the post, so the lower half stands and the end goes on straight.
    post = standing(2, "mesh_box", POST[1], size=list(POST), subdivisions=[0, 0, 0])
    crook = demo.add("bend", (MODIFIER, 2 * ROW), limits_from_bounds=False, low=POST[1] / 2, high=POST[1], cuts=12)
    demo.link(post, crook, "geometry")
    demo.link(bend, crook, "angle")

    # Twist: the cuts give the flat sides the points that turn.
    square = demo.add("region_polygon", (MESH - 2 * COLUMN, 3 * ROW), sides=4, circumradius=BAR[0])
    bar = solid(3, square, axis="y", back=0.0, front=BAR[1])
    twisted = demo.add("twist", (MODIFIER, 3 * ROW), cuts=24)
    demo.link(bar, twisted, "geometry")
    demo.link(twist, twisted, "angle")

    # Taper: the sides stay flat, so it needs no cuts.
    pillar = standing(4, "mesh_box", PILLAR[1], size=[PILLAR[0], PILLAR[1], PILLAR[0]], subdivisions=[0, 0, 0])
    obelisk = demo.add("taper", (MODIFIER, 4 * ROW), cuts=0)
    demo.link(pillar, obelisk, "geometry")
    for pin in ("scale_a", "scale_b"):
        demo.link(taper, obelisk, pin)

    ball = standing(5, "mesh_sphere", 2 * BALL, radius=BALL)
    few = demo.add("decimate", (MODIFIER, 5 * ROW))
    demo.link(ball, few, "geometry")
    demo.link(ratio, few, "ratio")

    # Each result in the near row, its source behind it in the far row; the sources are one mesh.
    sources = demo.add("join", (MEASURE, 6 * ROW))
    measures = {}
    for row, (name, source, result) in enumerate(zip(NAMES, (block, half, post, bar, pillar, ball), (tub, gate, crook, twisted, obelisk, few))):
        x = PITCH * (row - (len(NAMES) - 1) / 2)
        demo.result((RESULT, row * ROW), name, "geometry", moved((PLACED, row * ROW), result, translation=[x, 0.0, NEAR]))
        demo.link(moved((PLACED, row * ROW + 380), source, translation=[x, 0.0, FAR]), sources, "in")
        measures[name] = demo.add("mesh_measure", (MEASURE, row * ROW + 170))
        demo.link(result, measures[name], "geometry")
    demo.result((RESULT, 6 * ROW), "sources", "geometry", sources)
    # After the meshes, in the order of the pins: the volumes.
    for row, name in enumerate(NAMES):
        demo.result((RESULT, row * ROW + 220), f"{name} volume", "float", (measures[name], "volume"))
    return demo


CLOSED = {"closed": True, "genus": 0, "component_count": 1, "boundary_edge_count": 0}


def reports(**other):
    """The fields of the mesh reports: every result is one closed mesh, the gate with its opening to the ground too, and the sources
    are six of them."""
    return {**{name: {**CLOSED, **other.get(name, {})} for name in NAMES}, "sources": {"closed": True, "component_count": 6}}


def volumes(*values):
    """The volumes in the order of NAMES. That of the decimated ball is left out where decimate changes it: the result of the
    simplifier is not the same bits on every platform."""
    return {f"{name} volume": value for name, value in zip(NAMES, values) if value is not None}


DEMO = Demo(
    author_modifiers,
    materials={"sources": {"base_color": [0.80, 0.80, 0.78]}, "shell": {"base_color": [0.16, 0.36, 0.75]}, "mirror": {"base_color": [0.85, 0.42, 0.10]},
               "bend": {"base_color": [0.20, 0.55, 0.35]}, "twist": {"base_color": [0.55, 0.30, 0.70]}, "taper": {"base_color": [0.88, 0.72, 0.12]},
               "decimate": {"base_color": [0.78, 0.14, 0.14]}},
    eye=[0.0, 3.0, 7.9], target=[0.0, 0.55, -0.2],
    cases=[
        Case("defaults", {}, volumes(0.07768, 0.18866, 0.07671, 0.11601, 0.11648, None), reports()),
        # The ends of the ranges. A ratio of 1 gives the ball as it is, and a twist of a whole turn loses volume between its cuts.
        Case("most", {"thickness": 0.12, "opening": 0.4, "bend": 180.0, "twist": -360.0, "taper": 1.5, "ratio": 1.0},
             volumes(0.15600, 0.12272, 0.07643, 0.10229, 0.35467, 0.37561), reports()),
        # Angles of 0 give the post and the bar as they are, without the cuts.
        Case("least", {"thickness": 0.02, "opening": 0.15, "bend": 0.0, "twist": 0.0, "taper": 0.1, "ratio": 0.1},
             volumes(0.03344, 0.26997, 0.07680, 0.11200, 0.08288, None), reports()),
        Case("between", {"bend": 45.0, "twist": 90.0, "taper": 0.7, "ratio": 0.4}, volumes(0.07768, 0.18866, 0.07678, 0.11408, 0.16352, None), reports()),
    ])
