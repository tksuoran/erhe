"""Kit architecture."""

from .common import (ALL_SIDES, CLEAR_HEIGHT, CLEAR_WIDTH, FACE_HANDLES, SIDES, TURN, Shape_author, add, box_connectors, box_part, constant, cosine, mul, pick, sine,
                     wall_properties, wall_supplies)


# The rings of the pillar's parts from the bottom up, as shares: of the radius, and of the height of the base or the capital.
PIER_BASE = [(1.00, 0.0), (1.00, 0.58),               # plinth
             (0.90, 0.66), (0.90, 0.92),              # base course
             (0.80, 1.0)]                             # shaft
PIER_CAPITAL = [(0.80, 0.0),
                (0.87, 0.05), (0.87, 0.17),           # necking band
                (0.80, 0.22), (0.80, 0.46),
                (0.94, 0.58),                         # flare
                (1.00, 0.64), (1.00, 1.0)]            # abacus
COLUMN_BASE = [(1.00, 0.0), (1.00, 0.38),             # plinth
               (0.88, 0.44),
               (0.95, 0.56), (0.95, 0.70),            # torus
               (0.87, 0.84),
               (0.80, 1.0)]                           # shaft, tapering
COLUMN_CAPITAL = [(0.70, 0.0),
                  (0.78, 0.10),                       # astragal
                  (0.70, 0.20), (0.70, 0.38),         # necking
                  (0.86, 0.54), (0.95, 0.66),         # echinus
                  (1.00, 0.70), (1.00, 1.0)]          # abacus


def author_wall(editor):
    shape = Shape_author(editor, "Wall")
    shape.image_zoom = 0.6
    lengths = [
        shape.length((0, -130), "length", "Size along X", 4.0, (0.1, 64.0), (1.0, 6.0, 0.5)),
        shape.length((0, 260), "height", "Size along Y", 1.0, (0.1, 32.0), (0.75, 1.25, 0.05), scale="wall_heights"),
        shape.length((0, 760), "thickness", "Size along Z", 0.25, (0.02, 4.0), (0.15, 0.4, 0.05), scale="meters")
    ]
    shape.reaches = box_part(shape, *lengths)
    shape.shape_output(
        (1280, -130), (960, -130), shape.part,
        id="architecture.wall", kit="architecture", display_name="Wall",
        description="Straight wall along X with its faces toward +Z and -Z; origin at the center of its base.",
        tags=["obstacle", "wall", "tiles", "size:4x1"], material_slots=["wall"], collision="box",
        mirror_planes=["x", "z"], seam_sides=ALL_SIDES
    )
    run = {"types": ["generic", "wall"]}
    connectors = box_connectors(shape, [
        ("start", "-x", run), ("end", "+x", run), ("base", "-y", {"types": ["wall-floor"]}), ("top", "+y", {"types": ["generic", "rail"], "rail_end": "host"}),
        ("front", "+z", {}), ("back", "-z", {})
    ])
    wall_supplies(shape, connectors, *lengths)
    wall_properties(shape, *lengths)
    for side, span in FACE_HANDLES:
        shape.handle(lengths["xyz".index(side[1])], side, span)
    return shape


def author_pillar(editor):
    shape = Shape_author(editor, "Pillar", part="lathe")
    shape.image_zoom = 0.6
    profile = shape.input((0, 0), name="profile", type="int", default=0, labels=["square", "round"], derive={}, description="Cross section")
    width = shape.length((0, 420), "width", "Width or diameter", 0.5, (0.05, 16.0), (0.3, 1.0, 0.05))
    height = shape.length((0, 840), "height", "Size along Y", 1.0, (0.1, 64.0), (0.5, 1.5, 0.05), scale="wall_heights")
    segments = shape.input((0, 1160), name="segments", type="int", default=12, min=3, max=64, unit="count", description="Sides of a round pillar")
    shape.seed((-300, 0))

    # Base and capital follow the width; a low pillar gives each a share of its height, a thin tall one a least height.
    radius = shape.times((320, 420), width, 0.5)
    base = shape.expression((320, 600), "min(max(0.34 * a, 0.02 * b), 0.2 * b)", width, height)
    capital = shape.expression((320, 840), "min(max(0.4 * a, 0.02 * b), 0.22 * b)", width, height)
    neck = shape.expression((640, 840), "a - b", height, capital)

    def rings(x, y, base_rows, capital_rows):
        """The base, and the capital from the neck up."""
        lower = shape.add("profile", (x, y), rows=[list(row) for row in base_rows])
        upper = shape.add("profile", (x + 320, y), rows=[list(row) for row in capital_rows])
        for source, sink, pin in ((radius, lower, "scale x"), (base, lower, "scale y"), (lower, upper, "before"),
                                  (radius, upper, "scale x"), (capital, upper, "scale y"), (neck, upper, "offset y")):
            shape.link(source, sink, pin)
        return upper

    pier, column = shape.part, shape.add("lathe", (1600, 860))
    shape.link(rings(960, 160, PIER_BASE, PIER_CAPITAL), pier, "profile")
    shape.link(rings(960, 860, COLUMN_BASE, COLUMN_CAPITAL), column, "profile")
    shape.link(shape.add("profile", (1280, -200), rows=[[1.0, -1.0], [-1.0, -1.0], [-1.0, 1.0], [1.0, 1.0]]), pier, "plan")
    shape.link(segments, column, "segments")
    chosen = shape.add("switch_part", (1920, 420))
    for source, pin in ((profile, "index"), (pier, "option 0"), (column, "option 1")):
        shape.link(source, chosen, pin)

    output = shape.shape_output(
        (2560, 0), (2240, 1204), chosen,
        id="architecture.pillar", kit="architecture", display_name="Pillar",
        description="Upright pillar with a base and a capital, a square pier or a round column, with its origin at the center of its base.",
        tags=["obstacle", "pillar", "size:0.5x1"], material_slots=["trim"], hard_edge_angle=45.0, default_shading="smooth",
        mirror_planes=["z"]
    )
    # The plinth and the abacus of the pier fill its bounds: its hull is its box (3), and it has a seam at the bottom and the top.
    is_square = shape.add("compare", (1600, -200), operation=4, b=0.0)  # equal
    shape.link(profile, is_square, "A")
    collision = shape.add("switch_int", (1920, 100))
    shape.link(is_square, collision, "index")
    shape.link(shape.add("integer", (1600, 60), value=0), collision, "option 0")
    shape.link(shape.add("integer", (1600, 140), value=3), collision, "option 1")
    shape.link(collision, output, "collision")
    for side in ("-y", "+y"):
        shape.link(is_square, output, f"seam {side}")

    shape.placed[pier] = (1600, 260)
    shape.connector((2240, 720), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((2240, 930), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", height))
    shape.detail_count(segments, least=6)
    # The width on X only: a round pillar's Z extent is the width at segment counts divisible by four alone.
    on_base = (0.5, (0.12, width), 0.5)
    shape.handle(width, "+x", at=on_base)
    shape.handle(width, "-x", at=on_base)
    shape.handle(height, "+y", "from_base")
    return shape


def author_opening_wall(editor):
    shape = Shape_author(editor, "Wall with placed opening")
    shape.image_zoom = 0.45
    length = shape.length((0, 0), "length", "Size along X", 4.0, (1.0, 64.0), (2.5, 6.0, 0.5))
    height = shape.length((0, 260), "height", "Size along Y", 1.0, (0.5, 32.0), (0.85, 1.25, 0.05), scale="wall_heights")
    thickness = shape.length((0, 520), "thickness", "Size along Z", 0.25, (0.02, 4.0), (0.15, 0.4, 0.05), scale="meters")
    opening_width = shape.length((0, 780), "opening_width", "Width of the opening", 1.0, (0.2, 32.0), (0.6, 2.0, 0.1), scale="meters")
    opening_height = shape.length((0, 1040), "opening_height", "Height of the opening", 1.2, (0.2, 16.0), (0.8, 1.4, 0.05), scale="meters")
    opening_x = shape.length((0, 1300), "opening_x", "The middle of the opening from the middle of the wall", 0.8, (-32.0, 32.0), (-1.0, 1.0, 0.1), scale="meters")
    sill_height = shape.length((0, 1560), "sill_height", "The opening's lower edge above the base; 0 is a doorway", 0.9, (0.0, 16.0), (0.6, 1.1, 0.05), scale="meters")
    shape.seed((-300, 0))

    # The wall keeps 0.1 m beside the opening and above it, and no sill lower than 0.05 m.
    width = shape.expression((320, 780), "min(b, a - 0.2)", length, opening_width)
    middle = shape.expression((640, 1040), "clamp(c, 0.1 + b / 2 - a / 2, a / 2 - b / 2 - 0.1)", length, width, opening_x)
    sill = shape.expression((320, 1560), "min(b, a - 0.3) * ge(b, 0.05)", height, sill_height)
    top = shape.expression((640, 1300), "min(b + c, a - 0.1)", height, sill, opening_height)

    # The cutter reaches past the faces, and past the base below a doorway.
    left, right = shape.times((320, -260), length, -0.5), shape.times((320, -130), length, 0.5)
    back, front = shape.times((320, 390), thickness, -0.5), shape.times((320, 520), thickness, 0.5)
    for source, pin in ((left, "low x"), (back, "low z"), (right, "high x"), (height, "high y"), (front, "high z")):
        shape.link(source, shape.part, pin)
    cutter = shape.add("box", (1280, 700))
    for source, pin in ((shape.expression((960, 780), "a - b / 2", middle, width), "low x"), (shape.expression((960, 1300), "a - eq(a, 0)", sill), "low y"),
                        (shape.times((640, 390), thickness, -1.0), "low z"), (shape.expression((960, 910), "a + b / 2", middle, width), "high x"),
                        (top, "high y"), (thickness, "high z")):
        shape.link(source, cutter, pin)
    wall_mesh, cutter_mesh = shape.add("part_to_geometry", (1600, 0)), shape.add("part_to_geometry", (1600, 700))
    shape.link(shape.part, wall_mesh, "part")
    shape.link(cutter, cutter_mesh, "part")
    cut = shape.add("mesh_boolean", (1920, 0), operation=2)  # difference
    shape.link(wall_mesh, cut, "A")
    shape.link(cutter_mesh, cut, "B")
    mapped = shape.add("kit_map", (2240, 0))
    shape.link(cut, mapped, "in")
    part = shape.add("geometry_part", (2560, 0), edges="hard")
    shape.link(mapped, part, "geometry")
    shape.placed[shape.part] = (1280, 0)

    output = shape.shape_output(
        (3200, 0), (2880, 0), part,
        id="architecture.opening_wall", kit="architecture", display_name="Wall with placed opening",
        description="Wall along X with an opening of any size at any place, a window or a doorway without a frame; ends and top meet plain walls.",
        tags=["obstacle", "wall", "window", "tiles", "size:4x1"], material_slots=["wall"], collision="triangle_mesh",
        origin_rule="base_contains_origin",
        mirror_planes=["z"], seam_sides=["-x", "+x", "+y"]
    )
    has_sill = shape.add("compare", (2560, 420), operation=2, b=0.0)
    shape.link(sill, has_sill, "A")
    shape.link(has_sill, output, "seam -y")

    run = {"types": ["generic", "wall"]}
    x, y = 2240, 1100
    connectors = {
        "start": shape.connector((x, y), "start", SIDES["-x"], at=("x", left), **run),
        "end":   shape.connector((x, y + 210), "end", SIDES["+x"], at=("x", right), **run),
        "base":  shape.connector((x, y + 420), "base", SIDES["-y"], up=(0.0, 0.0, 1.0), types=["wall-floor"]),
        "top":   shape.connector((x, y + 630), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", height), types=["generic", "rail"], rail_end="host")
    }
    # At the foot of the opening, so that a window or a door joined there follows it.
    for name, side, reach, below in (("opening_front", "+z", front, 840), ("opening_back", "-z", back, 1050)):
        opening = shape.connector((x, y + below), name, SIDES[side], at=("z", reach))
        shape.link(middle, opening, "x")
        shape.link(sill, opening, "y")
    wall_supplies(shape, connectors, length, height, thickness)
    wall_properties(shape, length, height, thickness)
    for parameter, side, span in ((length, "+x", "centered"), (length, "-x", "centered"), (height, "+y", "from_base"), (thickness, "+z", "centered"), (thickness, "-z", "centered")):
        shape.handle(parameter, side, span, at=(0.5, 0.95 if parameter == thickness else 0.5, 0.5))
    return shape


def author_door_wall(editor):
    shape = Shape_author(editor, "Wall with door opening", part="weld")
    shape.image_zoom = 0.4
    length = shape.length((0, 0), "length", "Size along X", 4.0, (2.0, 64.0), (2.5, 6.0, 0.5))
    height = shape.length((0, 420), "height", "Size along Y", 1.0, (2.5, 32.0), (0.85, 1.25, 0.05), scale="wall_heights")
    thickness = shape.length((0, 840), "thickness", "Size along Z", 0.25, (0.02, 4.0), (0.15, 0.4, 0.05), scale="meters")
    opening_width = shape.length((0, 1260), "opening_width", "Clear width of the door", 1.2, (0.3, 1.8), (0.9, 1.6, 0.1), scale="meters")
    opening_height = shape.length((0, 1680), "opening_height", "Clear height of the door", 2.2, (0.5, 2.4), (2.0, 2.4, 0.05), scale="meters")
    shape.seed((-300, 0))

    # The frame keeps its sizes where the jambs and the header have room; its widths shrink with a narrow jamb, its heights with
    # a low header.
    sizes = shape.formulas((340, 0), {"length": length, "height": height, "thickness": thickness, "opening_width": opening_width, "opening_height": opening_height}, [
        "wide = min(1, 0.5 * (length - opening_width) / 0.42)",
        "high = min(1, (height - opening_height) / 0.45)",
        "splay_x = 0.07 * wide",                                 # the chamfer from the frame down to the opening's edge
        "splay_y = 0.07 * high",
        "band = 0.1 * wide",                                     # the frame's flat band
        "bevel_x = 0.035 * wide",                                # half the width of the groove around the frame
        "bevel_y = 0.035 * high",
        "lintel = 0.2 * high",                                   # between the groove's centers
        "groove = min(min(bevel_x, bevel_y), 0.16 * thickness)", # its depth, and that of the opening's edge
        "reveal = min(0.9 * min(splay_x, splay_y), 0.28 * thickness)",
        "half_length = 0.5 * length",
        "front = 0.5 * thickness"
    ])

    # A grid of 16 by 9 points on the front, each with its mirror image on the back after it. The column h counts from the
    # opening's edge out: 1 the frame, 2 its band's end, 3 the groove, 4, 5 the groove around the ear, 6, 7 the wall's end.
    points = shape.formula_points((900, 0), {**{name: sizes[name] for name in ("splay_x", "splay_y", "band", "bevel_x", "bevel_y", "lintel", "groove", "reveal", "half_length", "front")},
                                             "height": height, "opening_width": opening_width, "opening_height": opening_height}, [
        "int column = i % 16",
        "int row = floor(i / 16)",
        "int h = select(lt(column, 8), 7 - column, column - 8)",
        "out = select(eq(h, 7), half_length, opening_width / 2 + splay_x * min(h, 1) + band * clamp(h - 1, 0, 1) + bevel_x * max(h - 2, 0))",
        "x = select(lt(column, 8), -out, out)",
        "groove_low = opening_height + splay_y + bevel_y",       # under the ear
        "groove_high = groove_low + lintel",                     # over the lintel
        "y_low = select(eq(row, 0), 0, select(eq(row, 1), opening_height, groove_low + bevel_y * (row - 3)))",
        "y_high = select(eq(row, 8), height, groove_high + bevel_y * (row - 6))",
        "y = select(lt(row, 5), y_low, y_high)",
        "bool beside = and(eq(h, 3), le(row, 3))",
        "bool under_ear = and(eq(h, 4), eq(row, 3))",
        "bool around_ear = and(eq(h, 5), and(ge(row, 3), le(row, 6)))",
        "bool over = and(le(h, 4), eq(row, 6))",
        "bool edge = and(eq(h, 0), le(row, 1))",
        "z = front - select(edge, reveal, select(beside + under_ear + around_ear + over, groove, 0))",
        "x; y; z",
        "x; y; -z"
    ], count=144, width=620)

    # The cells between the points, 15 to a row; where the groove or the chamfer turns a corner a cell is two triangles.
    facing = shape.add("frame", (900, 1100), form=1, direction=[0.0, 0.0, 1.0])
    skin = shape.faces((1700, 0), points, {}, [
        "int column = i % 15",
        "int row = floor(i / 15)",
        "int c = abs(column - 7)",                               # from the opening's column
        "int a = 2 * (16 * row + column)",
        "int b = a + 2",
        "int c0 = a + 34",
        "int d = a + 32",
        "bool trim = and(lt(row, 6), le(c, select(lt(row, 3), 3, 5)))",
        "bool low = or(eq(row, 2), eq(row, 3))",                 # the corners under the ear
        "bool corner = or(and(low, or(eq(c, 8 - row), eq(c, 6 - row))), and(eq(c, row), or(eq(row, 1), and(ge(row, 5), le(row, 6)))))",
        "bool rising = eq(low, lt(column, 7))",                  # split from a to c0, else from b to d
        "int kind = select(eq(i, 7), 0, select(corner, 2 + rising, 1))",  # 0 is the opening
        "if eq(kind, 1): slot trim: a; b; c0; d",
        "if eq(kind, 1): slot trim: a + 1; d + 1; c0 + 1; b + 1",
        "if eq(kind, 3): slot trim: a; b; c0",
        "if eq(kind, 3): slot trim: a; c0; d",
        "if eq(kind, 3): slot trim: a + 1; c0 + 1; b + 1",
        "if eq(kind, 3): slot trim: a + 1; d + 1; c0 + 1",
        "if eq(kind, 2): slot trim: a; b; d",
        "if eq(kind, 2): slot trim: b; c0; d",
        "if eq(kind, 2): slot trim: a + 1; d + 1; b + 1",
        "if eq(kind, 2): slot trim: b + 1; d + 1; c0 + 1"
    ], count=120, width=520, map="projected", links={"texture frame": facing})
    # The walls through the slab on the same points: its ends with the opening's jambs, then the floor, the lintel and the top.
    ends = shape.faces((1700, 1450), points, {}, [
        "int a = 32 * i",
        "a; a + 32; a + 33; a + 1",
        "if eq(i, 0): slot 1: 46; 14; 15; 47",
        "if eq(i, 0): slot 1: 16; 48; 49; 17",
        "a + 62; a + 30; a + 31; a + 63"
    ], count=8, map="planar", edges="around_faces")
    levels = shape.faces((1700, 2450), points, {}, [
        "int a = 2 * j",
        "int top = 256 + 2 * j",
        "if ne(j, 7): slot le(abs(j - 7), 3): a + 2; a; a + 1; a + 3",
        "if eq(j, 7): slot 1: 48; 46; 47; 49",
        "top; top + 2; top + 3; top + 1"
    ], around=15, map="planar", edges="around_faces")
    welded = shape.weld((2300, 0), skin, ends, levels, node=shape.part)

    shape.shape_output(
        (3500, 0), (3100, 0), welded,
        id="architecture.door_wall", kit="architecture", display_name="Wall with door opening",
        description="Wall along X with a door opening from the floor at its center in a frame with a lintel; ends and top meet plain walls.",
        tags=["obstacle", "wall", "opening", "tiles", "size:4x1"], material_slots=["wall", "trim"], collision="triangle_mesh",
        mirror_planes=["x", "z"], seam_sides=["-x", "+x", "+y"]
    )
    reach = shape.formulas((2300, 700), {"half_length": sizes["half_length"], "front": sizes["front"]}, ["left = -half_length", "right = half_length", "ahead = front", "behind = -front"], width=300)
    run = {"types": ["generic", "wall"]}
    x, y = 2700, 0
    connectors = {
        "start": shape.connector((x, y), "start", SIDES["-x"], at=("x", reach["left"]), **run),
        "end":   shape.connector((x, y + 210), "end", SIDES["+x"], at=("x", reach["right"]), **run),
        "base":  shape.connector((x, y + 420), "base", SIDES["-y"], up=(0.0, 0.0, 1.0), types=["wall-floor"]),
        "top":   shape.connector((x, y + 630), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", height), types=["generic", "rail"], rail_end="host")
    }
    shape.connector((x, y + 840), "opening_front", SIDES["+z"], at=("z", reach["ahead"]))
    shape.connector((x, y + 1050), "opening_back", SIDES["-z"], at=("z", reach["behind"]))
    wall_supplies(shape, connectors, length, height, thickness)
    wall_properties(shape, length, height, thickness)
    agent = shape.add("agent", (2300, 1500))
    for n, (what, than, size, need) in enumerate((("width", "narrower", opening_width, CLEAR_WIDTH), ("height", "lower", opening_height, CLEAR_HEIGHT))):
        shape.check((x, y + 1300 + 300 * n), "walkability", "less", f"opening {what} {{a}} m is {than} than the agent's {{b}} m", size, (agent, need))
    for side in ("+x", "-x"):
        shape.handle(length, side)
    shape.handle(height, "+y", "from_base")
    for side in ("+z", "-z"):
        shape.handle(thickness, side, at=(0.12, 0.5, 0.5))        # beside the opening
    for side in ("+x", "-x"):
        shape.handle(opening_width, side, "inside", kind="line", at=(0.5, 0.25, 1.0))
    shape.from_base_handle(opening_height, "+y", at=(0.5, 0.5, 1.0))
    return shape


def author_timber_bay(editor):
    shape = Shape_author(editor, "Timber bay")
    shape.image_zoom = 0.3
    length = shape.length((0, 0), "length", "Size along X", 2.0, (0.5, 16.0), (1.5, 4.0, 0.5))
    height = shape.length((0, 420), "height", "Size along Y", 1.0, (1.0, 8.0), (0.85, 1.25, 0.05), scale="wall_heights")
    post = shape.length((0, 840), "post_width", "Width and depth of a whole post", 0.15, (0.06, 0.4), (0.12, 0.24, 0.03), scale="meters")
    infill = shape.choice((0, 1260), "infill", "Open, shoji screens, plaster, or a plastered half wall", ("open", "shoji", "plaster", "half"), default=1)
    rails = shape.seeded_int((0, 1680), "rails", "Rails across a plaster field; a shoji screen has two more lattice bars for each", 1, (0, 3), (0, 2))
    panels = shape.seeded_int((0, 2100), "panels", "Shoji screens; a plaster field has a stud between two", 2, (1, 4), (1, 3))
    shape.seed((-300, 0))
    two = shape.add("integer", (900, -340), value=2)

    # The bay's sizes; every member shrinks with a short or low bay.
    sizes = shape.formulas((340, 0), {"length": length, "height": height, "post": post, "infill": ("int", infill)}, [
        "half_l = length / 2",
        "half_post = min(post / 2, 0.4 * half_l)",  # an end post's width: half a post
        "clear = half_l - half_post",               # half the span between the posts
        "embed = 0.3 * half_post",                  # how far a member reaches into a post
        "beam = min(1.2 * post, 0.12 * height)",
        "lintel_y = 0.62 * height",  # the lintel's underside
        "lintel = min(0.6 * post, 0.045 * height)",
        "tie = min(0.8 * post, 0.055 * height)",
        "sill = select(le(infill, 1), min(0.35 * post, 0.03 * height), min(0.8 * post, 0.06 * height))",
        "left = -half_l",
        "inner = -clear",
        "post_top = height - beam / 2",
        "half_post_z = post / 2",
        "back = -half_post_z",
        "beam_low = height - beam",
        "beam_z = 0.6 * post",
        "beam_back = -beam_z",
        "span = clear + embed",
        "low_left = -span",
        "sill_z = 0.42 * post",
        "sill_back = -sill_z",
        "lintel_top = lintel_y + lintel",
        "lintel_z = 0.45 * post",
        "lintel_back = -lintel_z",
        "tie_y = lintel_y + 0.35 * lintel",
        "tie_top = tie_y + tie",
        "tie_z = 0.62 * post",
        "tie_back = -tie_z"
    ], width=600)
    field = shape.formulas((340, 900), {name: sizes[name] for name in ("clear", "embed", "lintel_y", "lintel", "beam")} | {"height": height, "post": post}, [
        "right = clear + 0.7 * embed",
        "left = -right",
        "low = lintel_y + lintel / 2",
        "high = height - beam / 2",
        "z = 0.2 * post",
        "back = -z"
    ], width=380)

    along_x, along_y = {"map_mode": "along", "map_axis": "x"}, {"map_mode": "along", "map_axis": "y"}
    frame_boxes = (
        ((sizes["left"], 0.0, sizes["back"]), (sizes["inner"], sizes["post_top"], sizes["half_post_z"]), along_y),
        ((sizes["clear"], 0.0, sizes["back"]), (sizes["half_l"], sizes["post_top"], sizes["half_post_z"]), along_y),
        ((sizes["left"], sizes["beam_low"], sizes["beam_back"]), (sizes["half_l"], height, sizes["beam_z"]), along_x),
        ((sizes["low_left"], 0.0, sizes["sill_back"]), (sizes["span"], sizes["sill"], sizes["sill_z"]), along_x),
        ((sizes["low_left"], sizes["lintel_y"], sizes["lintel_back"]), (sizes["span"], sizes["lintel_top"], sizes["lintel_z"]), along_x),
        ((sizes["left"], sizes["tie_y"], sizes["tie_back"]), (sizes["half_l"], sizes["tie_top"], sizes["tie_z"]), along_x),
        ((field["left"], field["low"], field["back"]), (field["right"], field["high"], field["z"]), {"slot": 1})
    )
    members = [shape.box((1400, 520 * n), low, high, node=shape.part if n == 0 else None, **parameters) for n, (low, high, parameters) in enumerate(frame_boxes)]

    # Sliding screens side by side: a frame, a hip board under a mid rail and a lattice over paper.
    screens = shape.formulas((900, 3700), {name: sizes[name] for name in ("clear", "sill", "lintel_y", "lintel")} |
                             {"post": post, "panels": ("int", panels), "rails": ("int", rails), "infill": ("int", infill)}, [
        "gap = min(0.006, 0.02 * clear)",
        "width = (2 * clear - gap * (panels - 1)) / panels",
        "pitch = width + gap",
        "start = -clear",
        "foot = 0.7 * sill",
        "head = lintel_y + 0.3 * lintel",
        "half_z = 0.16 * post",
        "int count = panels * eq(infill, 1)",
        "int uprights = select(eq(panels, 1), 5, select(eq(panels, 2), 3, 2))",
        "int levels = 2 + 2 * rails"
    ], width=420)
    sources = {name: screens[name] for name in ("start", "pitch", "width", "foot", "head", "half_z")}
    with shape.for_each((1400, 3700), "Screens", "box", screens["count"], uprights=("int", screens["uprights"]), levels=("int", screens["levels"]), **sources) as each:
        one = each.formulas([
            "x0 = start + i * pitch",
            "x1 = x0 + width",
            "w = x1 - x0",
            "stile = min(0.04, 0.14 * w)",
            "bottom = 1.5 * stile",
            "hip_y = foot + 0.24 * (head - foot)",
            "bar = min(0.018, 0.4 * stile)",
            "a1 = x0 + stile",
            "b0 = x1 - stile",
            "rail0 = x0 + 0.6 * stile",
            "rail1 = x1 - 0.6 * stile",
            "top_low = head - stile",
            "bottom_high = foot + bottom",
            "board0 = x0 + stile / 2",
            "board1 = x1 - stile / 2",
            "board_low = foot + bottom / 2",
            "mid0 = x0 + 0.4 * stile",
            "mid1 = x1 - 0.4 * stile",
            "mid_low = hip_y - 0.3 * stile",
            "mid_high = hip_y + 0.7 * stile",
            "back = -half_z",
            "rail_z = 0.92 * half_z",
            "rail_back = -rail_z",
            "board_z = 0.45 * half_z",
            "board_back = -board_z",
            "mid_z = 0.9 * half_z",
            "mid_back = -mid_z",
            "field_high = head - stile",
            "paper_low = hip_y + 0.2 * stile",
            "paper_high = head - stile / 2",
            "paper_z = 0.2 * half_z",
            "paper_back = -paper_z"
        ], width=420)
        v = each.inputs
        each.boxes(
            ((one["x0"], v["foot"], one["back"]), (one["a1"], v["head"], v["half_z"]), along_y),
            ((one["b0"], v["foot"], one["back"]), (one["x1"], v["head"], v["half_z"]), along_y),
            ((one["rail0"], one["top_low"], one["rail_back"]), (one["rail1"], v["head"], one["rail_z"]), along_x),
            ((one["rail0"], v["foot"], one["rail_back"]), (one["rail1"], one["bottom_high"], one["rail_z"]), along_x),
            ((one["board0"], one["board_low"], one["board_back"]), (one["board1"], one["hip_y"], one["board_z"]), {}),
            ((one["mid0"], one["mid_low"], one["mid_back"]), (one["mid1"], one["mid_high"], one["mid_z"]), along_x)
        )
        with shape.for_each((1240, 3460), "Lattice uprights", "box", v["uprights"], x0=one["a1"], x1=one["b0"], low=one["mid_high"], high=one["field_high"],
                            bar=one["bar"], stile=one["stile"], half_z=v["half_z"], uprights=("int", v["uprights"])) as bars:
            bar = bars.formulas([
                "x = x0 + (x1 - x0) * (i + 1) / (uprights + 1)",
                "left = x - bar / 2",
                "right = x + bar / 2",
                "foot = low - 0.2 * stile",
                "head = high + 0.4 * stile",
                "z = 0.55 * half_z",
                "back = -z"
            ])
            bars.boxes(((bar["left"], bar["foot"], bar["back"]), (bar["right"], bar["head"], bar["z"]), along_y))
        shape.link(bars.node, each.output, "part")
        upright_bars = bars.node
        with shape.for_each((1240, 3900), "Lattice levels", "box", v["levels"], x0=one["a1"], x1=one["b0"], low=one["mid_high"], high=one["field_high"],
                            bar=one["bar"], stile=one["stile"], half_z=v["half_z"], levels=("int", v["levels"])) as bars:
            bar = bars.formulas([
                "y = low + (high - low) * (i + 1) / (levels + 1)",
                "left = x0 - 0.3 * stile",
                "right = x1 + 0.3 * stile",
                "foot = y - bar / 2",
                "head = y + bar / 2",
                "z = half_z / 2",
                "back = -z"
            ])
            bars.boxes(((bar["left"], bar["foot"], bar["back"]), (bar["right"], bar["head"], bar["z"]), along_x))
        shape.link(bars.node, each.output, "part")
        paper = shape.box((900, 3460), (one["board0"], one["paper_low"], one["paper_back"]), (one["board1"], one["paper_high"], one["paper_z"]), slot=1)
        shape.link(paper, each.output, "part")
    shoji = each.node

    # A plaster field from the sill up with its rails and studs, under the lintel or, of a half wall, under a cap rail.
    plaster = shape.formulas((700, 4700), {name: sizes[name] for name in ("clear", "embed", "sill", "lintel_y", "lintel")} |
                             {"height": height, "post": post, "panels": ("int", panels), "rails": ("int", rails), "infill": ("int", infill)}, [
        "half = eq(infill, 3)",
        "cap = min(0.6 * post, 0.045 * height)",
        "top_y = select(half, sill + 0.45 * (lintel_y - sill), lintel_y)",
        "top_embed = select(half, 0.3 * cap, 0.6 * lintel)",
        "field_right = clear + embed / 2",
        "field_left = -field_right",
        "field_low = sill / 2",
        "field_high = top_y + top_embed / 2",
        "field_z = 0.2 * post",
        "field_back = -field_z",
        "rail = min(0.45 * post, 0.035 * height)",
        "rail_right = clear + 0.8 * embed",
        "rail_left = -rail_right",
        "rail_z = 0.3 * post",
        "rail_back = -rail_z",
        "stud = min(0.6 * post, 0.3 * clear / panels)",
        "stud_low = 0.6 * sill",
        "stud_high = top_y + 0.7 * top_embed",
        "stud_z = 0.36 * post",
        "stud_back = -stud_z",
        "int rail_count = rails * ge(infill, 2)",
        "int stud_count = (panels - 1) * ge(infill, 2)",
        "cap_right = clear + 0.6 * embed",
        "cap_left = -cap_right",
        "cap_top = top_y + cap",
        "cap_z = 0.48 * post",
        "cap_back = -cap_z"
    ], width=600)
    sheet = shape.box((1400, 4700), (plaster["field_left"], plaster["field_low"], plaster["field_back"]),
                      (plaster["field_right"], plaster["field_high"], plaster["field_z"]), slot=1)
    names = ("top_y", "rail", "rail_left", "rail_right", "rail_back", "rail_z")
    with shape.for_each((1400, 5220), "Rails", "box", plaster["rail_count"], sill=sizes["sill"], rails=("int", rails), **{name: plaster[name] for name in names}) as each:
        place = each.formulas(["y = sill + (top_y - sill) * (i + 1) / (rails + 1)", "low = y - rail / 2", "high = y + rail / 2"])
        v = each.inputs
        each.boxes(((v["rail_left"], place["low"], v["rail_back"]), (v["rail_right"], place["high"], v["rail_z"]), along_x))
    lying = each.node
    names = ("stud", "stud_low", "stud_high", "stud_back", "stud_z")
    with shape.for_each((1400, 5660), "Studs", "box", plaster["stud_count"], clear=sizes["clear"], panels=("int", panels), **{name: plaster[name] for name in names}) as each:
        place = each.formulas(["x = clear * (2 * (i + 1) - panels) / panels", "left = x - stud / 2", "right = x + stud / 2"])
        v = each.inputs
        each.boxes(((place["left"], v["stud_low"], v["stud_back"]), (place["right"], v["stud_high"], v["stud_z"]), along_y))
    studs = each.node
    cap = shape.box((1400, 6100), (plaster["cap_left"], plaster["top_y"], plaster["cap_back"]), (plaster["cap_right"], plaster["cap_top"], plaster["cap_z"]))

    chosen = shape.part_node("switch_part", (1900, 4200), {"index": infill, "option 1": shoji})
    shape.join_option(chosen, 2, sheet, lying, studs)
    shape.join_option(chosen, 3, sheet, lying, studs, cap)

    output = shape.shape_output(
        (3200, 0), (2860, 0), members[0],
        id="architecture.timber_bay", kit="architecture", display_name="Timber bay",
        description="Japanese post-and-beam wall bay along X: half posts at its ends (two bays joined make a whole post), a top "
                    "beam, a sill, a lintel under a tie rail on both faces and a plaster field above it. Below the lintel it is "
                    "open, closed by sliding shoji screens (a lattice over paper above a hip board), plastered with rails and "
                    "studs, or half: a plastered wall under a cap rail, open above.",
        tags=["obstacle", "wall", "japanese", "tiles", "size:2x1"], material_slots=["wood", "wall"], collision="triangle_mesh",
        mirror_planes=["x", "z"]
    )
    shape.show_parts(*members[1:], chosen)

    ends = shape.formulas((2100, 900), {"half_l": sizes["half_l"], "z": sizes["half_post_z"], "back": sizes["back"], "left": sizes["left"]}, ["front = z"], width=240)
    shape.reaches = {"-x": ("x", sizes["left"]), "+x": ("x", sizes["half_l"]), "+y": ("y", height), "+z": ("z", ends["front"]), "-z": ("z", sizes["back"])}
    run = {"types": ["generic", "wall"]}
    connectors = box_connectors(shape, [
        ("start", "-x", run), ("end", "+x", run), ("base", "-y", {"types": ["wall-floor"]}), ("top", "+y", {"types": ["generic", "rail"], "rail_end": "host"}),
        ("front", "+z", {}), ("back", "-z", {})
    ], x=2520)
    wall_supplies(shape, connectors, length, height)
    wall_properties(shape, length, height)
    for side in ("+x", "-x"):
        shape.handle(length, side)
    shape.handle(height, "+y", "from_base")
    return shape


def author_buttress(editor):
    shape = Shape_author(editor, "Buttress", part="extrusion")
    shape.image_zoom = 0.28
    height = shape.length((0, 0), "height", "Size along Y", 1.0, (1.0, 16.0), (0.8, 1.2, 0.05), scale="wall_heights")
    depth = shape.length((0, 420), "depth", "Size along Z: how far the foot stands out of the wall", 1.0, (0.3, 6.0), (0.75, 1.5, 0.25))
    width = shape.length((0, 840), "width", "Size along X", 0.5, (0.2, 3.0), (0.4, 0.7, 0.05))
    steps = shape.seeded_int((0, 1260), "steps", "Stages", 3, (1, 4), (1, 4))
    cap = shape.choice((0, 1680), "cap", "A slope back to the wall, a gablet or a pinnacle", ("weathered", "gabled", "pinnacle"), default=1)
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"height": height, "depth": depth, "width": width, "steps": ("int", steps), "cap": ("int", cap)}, [
        "int count = clamp(steps, 1, 4)",
        "int lower = count - 1",                 # the stages under the last
        "int at = cap",
        "back = -0.5 * depth",
        "front = 0.5 * depth",
        "chamfer = min(0.06, min(0.08 * depth, 0.1 * width))",
        "plinth = min(0.12 * height, 0.35)",
        "half_w = 0.5 * width - chamfer",       # the lowest stage's
        "narrow = min(0.025, 0.04 * width)",    # each stage is this much narrower on both sides
        "reach = depth - chamfer",
        "drip = 0.5 * chamfer",
        "last_front = back + reach * (1 - 0.55 * lower / count)",
        "last_half = half_w - narrow * lower",
        "last_reach = last_front - back",
        "cap_height = select(eq(cap, 0), min(1.3 * last_reach, 0.22 * height), "
        "select(eq(cap, 1), min(1.9 * last_half, 0.2 * height), min(5 * last_half, 0.3 * height)))",
        "foot = 0.5 * plinth",
        "eaves = height - cap_height",
        "weights = 0.5 * count * (count + 3)",
        "right = 0.5 * width",
        "left = -right",
        "chamfer_front = front - chamfer",
        "chamfer_low = plinth - chamfer"
    ], width=620)

    plinth_outline = shape.formula_profile(
        (900, 0), {name: sizes[name] for name in ("back", "front", "plinth", "chamfer_front", "chamfer_low")},
        ["back; 0", "back; plinth", "chamfer_front; plinth", "front; chamfer_low", "front; 0"])
    base = shape.part_node("extrusion", (1280, 0), {"outline": plinth_outline, "front": sizes["right"], "back": sizes["left"]}, node=shape.part,
                           axis="x", map="along", map_space="piece")

    # The front's z, the half width and the front edges of stage k; the lower a stage, the higher it is.
    def edge(name, m):
        return f"{name} = select(eq({m}, 0), foot, foot + (eaves - foot) * (({m}) * (count + 1) - ({m}) * (({m}) - 1) / 2) / weights)"

    def stage_rows(k):
        return [
            f"x = half_w - narrow * {k}",
            "mx = -x",
            f"front = back + reach * (1 - 0.55 * {k} / count)",
            edge("e0", k), edge("e1", f"{k} + 1"), edge("before", f"max({k} - 1, 0)"),
            f"low = select(eq({k}, 0), foot, e0 - min(0.05, 0.1 * (e0 - before)))",
            "high = e1",
            "course = min(0.06, 0.2 * (high - low))",
            "under = high - course",
            "left = -(x + drip)",
            "right = x + drip",
            "lip = front + drip"
        ]

    stage_inputs = ("back", "reach", "half_w", "narrow", "foot", "eaves", "weights", "drip")

    def drip_box(position, source, place, node=None):
        return shape.box(position, (place["left"], place["under"], source), (place["right"], place["high"], place["lip"]), node=node,
                         map_mode="along", map_axis="x", slot=1)

    with shape.for_each((1280, 560), "Stages", "extrusion", sizes["lower"], total=("int", sizes["count"]),
                        **{name: ("float", sizes[name]) for name in stage_inputs}) as each:
        place = shape.formulas((340, 340), {"i": each.i, **{name: each.inputs[name] for name in stage_inputs}, "count": each.inputs["total"]}, stage_rows("i") + [
            "next = back + reach * (1 - 0.55 * (i + 1) / count)",
            edge("e2", "i + 2"),
            "shoulder = high + min(1.3 * (front - next), 0.5 * (e2 - high))"
        ], width=620)
        outline = shape.formula_profile((1020, 340), {"back": each.inputs["back"], **{name: place[name] for name in ("low", "shoulder", "next", "high", "front")}},
                                        ["back; low", "back; shoulder", "next; shoulder", "front; high", "front; low"])
        shape.part_node("extrusion", (1380, 340), {"outline": outline, "front": place["x"], "back": place["mx"]}, node=each.part,
                        axis="x", map="along", map_space="piece")
        course = drip_box((1380, 900), each.inputs["back"], place)
        shape.link(course, each.output, "part")
        shape.placed[each.output] = (1720, 340)

    last = shape.formulas((900, 640), {"height": height, "cap": ("int", sizes["at"]), "count": sizes["count"], "lower": sizes["lower"],
                                       **{name: sizes[name] for name in stage_inputs}},
                          stage_rows("lower") + ["top = select(eq(cap, 0), height, high)"], width=620)
    last_outline = shape.formula_profile((1620, 640), {"back": sizes["back"], **{name: last[name] for name in ("low", "top", "high", "front")}},
                                         ["back; low", "back; top", "front; high", "front; low"])
    last_stage = shape.part_node("extrusion", (1980, 640), {"outline": last_outline, "front": last["x"], "back": last["mx"]},
                                 axis="x", map="along", map_space="piece")
    last_course = drip_box((1980, 1200), sizes["back"], last)

    gable = shape.formulas((900, 1900), {"height": height, **{name: sizes[name] for name in ("back", "chamfer", "eaves", "cap_height", "last_front", "last_half")}}, [
        "x = last_half + chamfer",
        "mx = -x",
        "base = min(0.05, 0.15 * cap_height)",
        "inset = 0.3 * chamfer",
        "front = last_front + chamfer - inset",
        "top = eaves + base",
        "far = last_front + chamfer",
        "left = -(x - inset)",
        "right = x - inset",
        "y = eaves + 0.5 * base",
        "apex = height"
    ], width=340)
    slab = shape.box((1980, 1760), (gable["mx"], sizes["eaves"], sizes["back"]), (gable["x"], gable["top"], gable["far"]), map_mode="along", map_axis="x", slot=1)
    triangle = shape.formula_profile((1620, 2320), {name: gable[name] for name in ("left", "right", "y", "apex")}, ["left; y", "right; y", "0; apex"])
    gablet = shape.part_node("extrusion", (1980, 2320), {"outline": triangle, "front": gable["front"], "back": sizes["back"]},
                             axis="z", map="along", map_space="piece")

    spire_sizes = shape.formulas((900, 3000), {"height": height, **{name: sizes[name] for name in ("eaves", "cap_height", "last_front", "last_half", "last_reach", "drip")}}, [
        "side = min(last_half, 0.5 * last_reach)",
        "center = last_front - side",
        "base = min(0.06, 0.1 * cap_height)",
        "shaft = 0.3 * cap_height",
        "inside = 0.88 * side",
        "spire = 0.8 * side",
        "low = eaves + shaft + 0.5 * base",
        "w = side + drip",
        "mw = -w",
        "back_z = center - side - drip",
        "front_z = center + side + drip",
        "base_top = eaves + base",
        "band_low = eaves + shaft",
        "band_top = eaves + shaft + base",
        "mside = -side",
        "band_back = center - side",
        "band_front = center + side",
        "shaft_low = eaves + 0.5 * base",
        "shaft_top = eaves + shaft + 0.3 * base",
        "mi = -inside",
        "shaft_back = center - inside",
        "shaft_front = center + inside",
        "ms = -spire",
        "foot_back = center - spire",
        "foot_front = center + spire",
        "apex = height"
    ], width=340)
    s = spire_sizes
    foot_box = shape.box((1980, 2880), (s["mw"], sizes["eaves"], s["back_z"]), (s["w"], s["base_top"], s["front_z"]), slot=1)
    band = shape.box((1980, 3400), (s["mside"], s["band_low"], s["band_back"]), (s["side"], s["band_top"], s["band_front"]), slot=1)
    pillar = shape.box((1980, 3920), (s["mi"], s["shaft_low"], s["shaft_back"]), (s["inside"], s["shaft_top"], s["shaft_front"]))
    foot_outline = shape.formula_profile((1620, 4440), {name: s[name] for name in ("ms", "spire", "foot_back", "foot_front")},
                                         ["ms; foot_back", "spire; foot_back", "spire; foot_front", "ms; foot_front"])
    spire = shape.part_node("extrusion", (1980, 4440), {"outline": foot_outline, "front": s["low"], "back": s["apex"], "point 2": s["center"]},
                            axis="y", end="point", map_space="piece")

    top = shape.add("switch_part", (2400, 1200))
    shape.link(sizes["at"], top, "index")
    shape.join_option(top, 0, last_course)
    shape.join_option(top, 1, slab, gablet)
    shape.join_option(top, 2, foot_box, band, pillar, spire)

    shape.shape_output(
        (3060, 0), (2720, 0), base,
        id="architecture.buttress", kit="architecture", display_name="Buttress",
        description="Medieval buttress against a wall face at its back: stages of stone on a chamfered plinth, each standing less "
                    "far out and a little narrower than the one below, under a sloping offset over a drip course. The last stage "
                    "ends under a slope back to the wall, a gablet, or a pinnacle with a spire.",
        tags=["obstacle", "buttress", "medieval", "size:0.5x1"], material_slots=["stone", "trim"],
        default_shading="faceted", collision="convex_hull", mirror_planes=["x"]
    )
    shape.show_parts(each.node, last_stage, top)
    shape.connector((2400, 1900), "back", SIDES["-z"], at=("z", sizes["back"]))
    shape.connector((2400, 2110), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    for side in ("+x", "-x"):
        shape.handle(width, side)
    for side in ("+z", "-z"):
        shape.handle(depth, side, at=(0.5, 0.06, 0.5))
    shape.handle(height, "+y", "from_base", at=(0.5, 0.5, 0.1), only_if=(cap, ["weathered"]))
    shape.handle(height, "+y", "from_base", only_if=(cap, ["gabled"]))
    shape.from_base_handle(height, "+y", at=(0.5, 0.5, 0.6), only_if=(cap, ["pinnacle"]))
    # Room beside the wide formulas, and under the group of the stages.
    shape.placed = {node: (x + 400 if x >= 900 else x, y + 400 if (900 <= x < 2700) and (y >= 640) else y) for node, (x, y) in shape.placed.items()}
    return shape

def author_torii(editor):
    shape = Shape_author(editor, "Torii", part="prism")
    shape.image_zoom = 0.4
    width = shape.length((0, 0), "width", "Distance of the posts' feet", 3.0, (1.0, 12.0), (2.5, 5.0, 0.25), scale="meters")
    height = shape.length((0, 420), "height", "Height of the top lintel's top at the center", 3.6, (2.0, 15.0), (3.2, 4.8, 0.1), scale="meters")
    curve = shape.input((0, 840), name="curve", type="float", default=0.08, description="How far the top lintel's ends turn up, a share of the width",
                        unit="ratio", min=0.0, max=0.2, derive={"min": 0.0, "max": 0.15, "step": 0.01, "by_default": True})
    post = shape.length((0, 1260), "post_width", "Diameter of a post", 0.3, (0.1, 1.0), (0.2, 0.45, 0.01), scale="meters")
    lean = shape.input((0, 1680), name="lean", type="float", default=2.0, description="Inward lean of the posts", unit="degrees",
                       min=0.0, max=8.0, derive={"min": 0.0, "max": 4.0, "step": 0.5})
    shape.seed((-300, 0))
    segments = shape.seeded_int((0, 2100), "segments", "Stations along the lintels", 12, (2, 24))

    sizes = shape.formulas((340, 0), {"width": width, "height": height, "curve": curve, "post": post, "lean": lean}, [
        "slant = tan(rad(lean))",
        "rise = curve * width",
        "kasagi_height = 0.55 * post",
        "kasagi_depth = 1.25 * post",
        "kasagi_half = 0.75 * width + post",
        "shimaki_height = 0.45 * post",
        "shimaki_depth = 1.05 * post",
        "shimaki_half = kasagi_half - 0.3 * post",
        "nuki_y = 0.74 * height",
        "nuki_height = 0.5 * post",
        "nuki_depth = 0.45 * post",
        "nuki_half = 0.5 * width + 1.2 * post",
        "eaves = height - kasagi_height",            # the top lintel's underside at the middle
        # The posts end inside the lower lintel; their tops are closer than their feet.
        "top_x = 0.5 * width - slant * height",
        "post_top = eaves + rise * (top_x / kasagi_half) ^ 2 - 0.5 * shimaki_height",
        "left = -0.5 * width",
        "right = 0.5 * width",
        "vec3 left_foot = left; 0; 0",
        "vec3 right_foot = right; 0; 0",
        "lean_left = slant",
        "lean_right = -slant",
        "radius = 0.5 * post",
        "sleeve_radius = 0.62 * post",
        "sleeve_height = min(0.12 * height, 1.2 * post)",
        "half_depth = 0.5 * post",
        "back_depth = -0.5 * post"
    ], width=520)

    members = shape.formulas((340, 1100), {name: sizes[name] for name in ("nuki_y", "nuki_height", "nuki_depth", "nuki_half", "eaves", "shimaki_height")} |
                             {"post": post, "width": width, "slant": sizes["slant"]}, [
        "vec3 nuki_at = -nuki_half; nuki_y; 0",
        "nuki_length = 2 * nuki_half",
        "nuki_high = 0.5 * nuki_height",
        "nuki_low = -nuki_high",
        "nuki_front = 0.5 * nuki_depth",
        "nuki_back = -nuki_front",
        "strut_bottom = nuki_y + 0.5 * nuki_height - 0.02 * post",
        "strut_top = eaves - 0.5 * shimaki_height",
        "int strut = gt(strut_top, strut_bottom + 0.2 * post)",
        "strut_length = max(strut_top - strut_bottom, 0.01)",
        "vec3 strut_at = 0; strut_bottom; 0",
        "strut_high = 0.25 * post",
        "strut_low = -strut_high",
        "strut_front = 0.2 * post",
        "strut_back = -strut_front",
        # What check_combination and check_walkability measure.
        "top_clear = width - post - 2 * strut_top * slant",      # at the lower lintel's middle
        "clear_height = nuki_y - 0.5 * nuki_height"
    ], width=460)

    posts = []
    for n, side in enumerate(("left", "right")):
        frame = shape.part_node("frame", (900, 620 * n), {"origin": sizes[f"{side}_foot"], "lean x": sizes[f"lean_{side}"]}, form=2)
        posts.append(shape.part_node("prism", (1280, 620 * n), {"frame": frame, "radius": sizes["radius"], "high y": sizes["post_top"]},
                                     node=shape.part if n == 0 else None, segments=12, low_y=0.0))
        upright = shape.part_node("frame", (900, 620 * n + 300), {"origin": sizes[f"{side}_foot"]}, form=2)
        posts.append(shape.part_node("prism", (1280, 620 * n + 300), {"frame": upright, "radius": sizes["sleeve_radius"], "high y": sizes["sleeve_height"]},
                                     segments=12, low_y=0.0))

    def timber(y, at, direction, length, low, high, back, front):
        frame = shape.part_node("frame", (900, y), {"origin": at}, form=6, direction=direction)
        return shape.box((1280, y), (0.0, low, back), (length, high, front), frame=frame, map_mode="along", map_axis="x")

    nuki = timber(1300, members["nuki_at"], [1.0, 0.0, 0.0], members["nuki_length"], members["nuki_low"], members["nuki_high"],
                  members["nuki_back"], members["nuki_front"])
    strut = timber(1800, members["strut_at"], [0.0, 1.0, 0.0], members["strut_length"], members["strut_low"], members["strut_high"],
                   members["strut_back"], members["strut_front"])
    with_strut = shape.part_node("switch_part", (1640, 1800), {"index": members["strut"], "option 1": strut})

    # A lintel: a rectangle at each station, whose underside follows the curve. s is the length along it as 64 straight
    # stretches from the first end to the station measure it: the arc's length less the chords' shortfall.
    def lintel(y, half, depth, high, drop):
        inputs = {"half": sizes[half], "curve_rise": sizes["rise"], "eaves": sizes["eaves"], "kasagi_half": sizes["kasagi_half"],
                  "depth": sizes[depth], "beam": high, "drop": drop, "segments": ("int", segments)}
        station = [
            "int stations = 2 * max(1, floor(segments / 2))",   # even, so the stations mirror
            "x = (2 * i - stations) / stations * half"
        ]
        count = shape.formulas((900, y), {"segments": ("int", segments)}, ["int rings = 2 * max(1, floor(segments / 2)) + 1"], width=380)
        points = shape.formula_points((1640, y), inputs, station + [
            "low = eaves + curve_rise * (x / kasagi_half) ^ 2 - drop",
            "x; low; -depth / 2",
            "x; low + beam; -depth / 2",
            "x; low + beam; depth / 2",
            "x; low; depth / 2"
        ], count=count["rings"], width=520)
        along = shape.formula_profile((1640, y + 450), {name: inputs[name] for name in ("half", "curve_rise", "kasagi_half", "segments")}, station + [
            "bend = 2 * curve_rise / kasagi_half ^ 2",        # y'' of the curve
            "safe = select(eq(bend, 0), 1, bend)",
            "t = bend * x",
            "t0 = -bend * half",
            "arc = (t * sqrt(1 + t ^ 2) + ln(t + sqrt(1 + t ^ 2)) - t0 * sqrt(1 + t0 ^ 2) - ln(t0 + sqrt(1 + t0 ^ 2))) / (2 * safe)",
            "chords = ((x + half) / 64) ^ 2 / 24 * bend * (t / sqrt(1 + t ^ 2) - t0 / sqrt(1 + t0 ^ 2))",
            "select(eq(bend, 0), x + half, arc - chords); 0"
        ], count=count["rings"])
        shape.widths[along] = 700
        return shape.part_node("loft", (2400, y), {"points": points, "profile": along}, ring_points=4, map="along", along="profile")

    shimaki_beam = shape.formulas((900, 2100), {"shimaki_height": sizes["shimaki_height"], "post": post}, ["high = shimaki_height + 0.01 * post"], width=320)
    shimaki = lintel(2400, "shimaki_half", "shimaki_depth", shimaki_beam["high"], sizes["shimaki_height"])
    kasagi = lintel(3400, "kasagi_half", "kasagi_depth", sizes["kasagi_height"], 0.0)

    shape.shape_output(
        (3300, 0), (2950, 0), posts[0],
        id="architecture.torii", kit="architecture", display_name="Torii",
        description="Japanese gate across X standing at its origin: two posts on stone sleeves leaning in, a straight tie beam "
                    "through them with a strut, and a lower and a top lintel whose ends turn up by the curve; walk through it "
                    "along Z.",
        tags=["obstacle", "opening", "gate", "japanese", "size:3x1.2"], material_slots=["wood"],
        normal_style="smooth_with_hard_edges", hard_edge_angle=40.0, default_shading="smooth", collision="triangle_mesh",
        mirror_planes=["x", "z"]
    )
    shape.show_parts(*posts[1:], nuki, with_strut, shimaki, kasagi)
    shape.connector((2950, 500), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((2950, 710), "opening_front", SIDES["+z"], at=("z", sizes["half_depth"]))
    shape.connector((2950, 920), "opening_back", SIDES["-z"], at=("z", sizes["back_depth"]))
    shape.detail_count(segments)
    for side in ("+x", "-x"):
        shape.handle(width, side, kind="line", at=(0.5, 0.0, 0.5))
    shape.from_base_handle(height, "+y")
    shape.check((2950, 1300), "combination", "less",
                "posts leaning {c:2} degrees over a height of {d} m meet; lean less or widen the gate",
                members["top_clear"], post, lean, height)
    agent = shape.add("agent", (900, 4400))
    # The clear width between the leaning posts at the agent's height and margin.
    opening = shape.formulas((1280, 4400), {"width": width, "post": post, "slant": sizes["slant"], "reach": (agent, 5)}, [
        "between = width - post",
        "lost = 2 * reach * slant",                  # to the lean, from both sides
        "clear = between - lost"
    ], width=380)
    shape.check((2950, 1800), "walkability", "less", "opening width {a} m is narrower than the agent's {b} m",
                opening["clear"], (agent, 4))
    shape.check((2950, 2300), "walkability", "less", "opening height {a} m is lower than the agent's {b} m",
                members["clear_height"], (agent, 5))
    return shape


# (height share, radius share) of a baluster: a foot block, a belly, a neck and a head block; fewer rings when there are many.
BALUSTERS = {
    "fine": [(0.0, 0.66), (0.07, 0.66), (0.12, 0.94), (0.30, 1.0), (0.54, 0.52), (0.78, 0.42), (0.90, 0.64), (1.0, 0.64)],
    "medium": [(0.0, 0.66), (0.10, 0.94), (0.30, 1.0), (0.60, 0.46), (0.88, 0.62), (1.0, 0.62)],
    "coarse": [(0.0, 0.72), (0.28, 1.0), (0.72, 0.46), (1.0, 0.66)]
}


def author_railing(editor):
    shape = Shape_author(editor, "Railing")
    shape.image_zoom = 0.3
    length = shape.length((0, 0), "length", "Size along X", 2.0, (0.5, 16.0), (1.5, 4.0, 0.5))
    height = shape.length((0, 420), "height", "Height of the posts", 1.0, (0.4, 2.0), (0.9, 1.2, 0.05), scale="meters")
    bay_length = shape.length((0, 840), "bay_length", "Nominal length of a bay between posts; the bay count is the one whose bays are nearest to it",
                              1.0, (0.25, 8.0), (0.75, 2.0, 0.25))
    post_width = shape.length((0, 1260), "post_width", "Width and depth of a whole post; at most 0.35 of a bay", 0.12, (0.04, 0.3), (0.1, 0.16, 0.02), scale="meters")
    style = shape.choice((0, 1680), "style", "Rails, pickets, balusters or crossed slats", ("rail", "picket", "balustrade", "lattice"), default=2)
    infill = shape.seeded_int((0, 2100), "infill", "Pickets, balusters or crosses in a bay; the rail style has a rail for every two", 5, (1, 8), (3, 6))
    shape.seed((-300, 0))

    counts = shape.formulas((340, 0), {"length": length, "bay_length": bay_length, "infill_in": ("int", infill), "style": ("int", style)}, [
        "int infill = clamp(infill_in, 1, 8)",
        # As many bays as make each bay nearest the bay length.
        "ratio = min(length / bay_length, 32)",
        "int lower = clamp(floor(ratio), 1, 32)",
        "int upper = clamp(lower + 1, 1, 32)",
        "by_lower = length / lower",
        "by_upper = length / upper",
        "lower_error = abs(by_lower - bay_length)",
        "upper_error = abs(by_upper - bay_length)",
        "int bays = select(lt(upper_error, lower_error), upper, lower)",
        "ceiling = bays / 6",                                  # the triangle ceiling covers six bays
        "int posts = bays + 1",
        "int cells = bays * infill",
        "int rails = select(eq(style, 0), floor((infill + 1) / 2), 0)",
        "int pickets = select(eq(style, 1), cells, 0)",
        "int balusters = select(eq(style, 2), cells, 0)",
        "int crosses = select(eq(style, 3), cells, 0)",
        "int sides = select(le(cells, 6), 8, select(le(cells, 12), 6, 4))",
        "int rings = select(le(cells, 6), 0, select(le(cells, 24), 1, 2))"
    ], width=460)
    sizes = shape.formulas((340, 900), {"length": length, "height": height, "post_width": post_width, "style": ("int", style), "bays": ("int", counts["bays"])}, [
        "half_l = length / 2",
        "left = -half_l",
        "bay = 2 * half_l / bays",
        "post = min(post_width, 0.35 * bay)",
        "int collared = ge(style, 2)",                        # balusters and slats: a slab under each pyramid
        "point = min(select(eq(style, 1), 0.7, 0.3) * post, 0.1 * height)",   # height of a post's pyramid
        "collar = select(collared, min(0.2 * post, 0.04 * height), 0)",
        "half_post = post / 2",
        "shaft_top = height - point",
        "over = 0.14 * post",
        "collar_low = shaft_top - 1.6 * collar",
        "collar_high = shaft_top - 0.6 * collar",
        "collar_z = half_post + over",
        "collar_back = -collar_z",
        "span_top = shaft_top - 2.2 * collar",                # what stands between the posts stays under this
        "bar = min(0.09, 0.1 * height)"
    ], width=460)

    posts = {name: sizes[name] for name in ("half_l", "bay", "half_post", "shaft_top", "over", "collar_low", "collar_high", "collar_z", "collar_back")}
    with shape.for_each((1400, 0), "Posts", "loft", counts["posts"], bays=("int", counts["bays"]), height=height, collared=("int", sizes["collared"]), **posts) as each:
        v = each.inputs
        at = each.formulas([
            "x = -half_l + bay * i",
            "x0 = select(eq(i, 0), x, x - half_post)",
            "x1 = select(eq(i, bays), x, x + half_post)",
            "vec3 apex = x; height; 0",
            "c0 = select(eq(i, 0), x, x0 - over)",
            "c1 = select(eq(i, bays), x, x1 + over)"
        ])
        # The corners counter-clockwise seen from above, at the ground and under the pyramid.
        points = shape.formula_points((900, 340), {"x0": at["x0"], "x1": at["x1"], "half_post": v["half_post"], "shaft_top": v["shaft_top"]}, [
            "x1; i * shaft_top; -half_post", "x0; i * shaft_top; -half_post", "x0; i * shaft_top; half_post", "x1; i * shaft_top; half_post"
        ], count=2)
        shape.part_node("loft", (1500, 340), {"points": points, "last point": at["apex"]}, node=each.part, ring_points=4, last_end="point", map="along")
        collar = shape.box((1500, 900), (at["c0"], v["collar_low"], v["collar_back"]), (at["c1"], v["collar_high"], v["collar_z"]))
        with_collar = shape.part_node("switch_part", (1860, 900), {"index": v["collared"], "option 1": collar})
        shape.link(with_collar, each.output, "part")
        shape.placed[each.output] = (2200, 340)
    post_parts = each.node

    along_x = {"map_mode": "along", "map_axis": "x"}

    def run_box(position, low, high, back, front, **parameters):
        return shape.box(position, (sizes["left"], low, back), (sizes["half_l"], high, front), **parameters)

    # Level rails.
    rail_bar = {name: sizes[name] for name in ("left", "half_l", "span_top", "bar", "post")}
    with shape.for_each((1400, 700), "Rails", "box", counts["rails"], rails=("int", counts["rails"]), height=height, **rail_bar) as each:
        v = each.inputs
        at = each.formulas([
            "high = 0.9 * span_top",
            "low = 0.3 * height",
            "y = select(eq(rails, 1), high, low + (high - low) * i / max(rails - 1, 1))",
            "bottom = y - 0.5 * bar",
            "top = y + 0.5 * bar",
            "front = 0.3 * post",
            "back = -front"
        ])
        each.boxes(((v["left"], at["bottom"], at["back"]), (v["half_l"], at["top"], at["front"]), along_x))
    rails = each.node

    fence = shape.formulas((900, 1800), {"height": height} | {name: sizes[name] for name in ("span_top", "bar", "post")}, [
        "stringer = 0.8 * bar",
        "low_bottom = 0.26 * height - 0.5 * stringer",
        "low_top = 0.26 * height + 0.5 * stringer",
        "high_bottom = 0.72 * height - 0.5 * stringer",
        "high_top = 0.72 * height + 0.5 * stringer",
        "string_z = 0.22 * post",
        "string_back = -string_z",
        "picket_z = 0.38 * post",
        "picket_back = -picket_z",
        "plinth = 0.1 * height",
        "hand = span_top - bar",
        "plinth_z = 0.42 * post",
        "plinth_back = -plinth_z",
        "hand_z = 0.47 * post",
        "hand_back = -hand_z",
        "foot_y = 0.8 * plinth",
        "head_y = hand + 0.2 * bar",
        "low_rail = 0.12 * height",
        "low_rail_top = low_rail + bar",
        "rail_z = 0.3 * post",
        "rail_back = -rail_z",
        "slat_z = 0.16 * post",
        "slat_back = -slat_z",
        "slat_low = low_rail + 0.5 * bar",
        "slat_high = span_top - 0.5 * bar"
    ], width=420)

    cell_inputs = {"infill": ("int", counts["infill"]), **{name: sizes[name] for name in ("half_l", "bay", "post")}}

    def cell_rows():
        """The bay and the place in it of the cell i."""
        return [
            "int b = floor(i / infill)",
            "int k = i - b * infill",
            "start = -half_l + bay * b + 0.5 * post",
            "end = -half_l + bay * (b + 1) - 0.5 * post",
            "cell = (end - start) / infill"
        ]

    stringers = [run_box((1400, 1800), fence["low_bottom"], fence["low_top"], fence["string_back"], fence["string_z"], **along_x),
                 run_box((1400, 2300), fence["high_bottom"], fence["high_top"], fence["string_back"], fence["string_z"], **along_x)]
    with shape.for_each((1400, 2800), "Pickets", "extrusion", counts["pickets"], height=height, front=fence["picket_z"], back=fence["picket_back"],
                        **cell_inputs) as each:
        v = each.inputs
        at = each.formulas(cell_rows() + [
            "x = start + cell * (k + 0.5)",
            "half = 0.5 * min(0.08, 0.62 * cell)",
            "tip = 0.97 * height",
            "neck = tip - min(1.6 * half, 0.2 * height)",
            "foot = 0.08 * height",
            "left = x - half",
            "right = x + half"
        ])
        outline = shape.formula_profile((900, 340), {name: at[name] for name in ("left", "right", "x", "foot", "neck", "tip")},
                                        ["left; foot", "right; foot", "right; neck", "x; tip", "left; neck"])
        shape.part_node("extrusion", (1400, 340), {"outline": outline, "front": v["front"], "back": v["back"]}, node=each.part, axis="z")
        shape.placed[each.output] = (1760, 340)
    pickets = each.node

    plinth = run_box((1400, 3400), 0.0, fence["plinth"], fence["plinth_back"], fence["plinth_z"], **along_x)
    hand = run_box((1400, 3900), fence["hand"], sizes["span_top"], fence["hand_back"], fence["hand_z"], **along_x)
    with shape.for_each((1400, 4400), "Balusters", "switch_part", counts["balusters"], sides=("int", counts["sides"]), rings=("int", counts["rings"]),
                        foot_y=fence["foot_y"], head_y=fence["head_y"], **cell_inputs) as each:
        v = each.inputs
        at = each.formulas(cell_rows() + [
            "x = start + cell * (k + 0.5)",
            "radius = 0.5 * min(0.8 * post, 0.8 * cell)",
            "vec3 at = x; 0; 0",
            "int pointed = eq(sides, 6)"
        ])
        rows = [f"if eq(rings, {n}): radius * {r}; foot_y + (head_y - foot_y) * {y}" for n, name in enumerate(("fine", "medium", "coarse"))
                for y, r in BALUSTERS[name]]
        profile = shape.formula_profile((900, 340), {"radius": at["radius"], "foot_y": v["foot_y"], "head_y": v["head_y"], "rings": ("int", v["rings"])}, rows)
        frame = shape.part_node("frame", (900, 1000), {"origin": at["at"]}, form=0)
        flat = shape.part_node("lathe", (1400, 340), {"frame": frame, "profile": profile, "segments": v["sides"]}, phase="side")
        pointed = shape.part_node("lathe", (1400, 900), {"frame": frame, "profile": profile, "segments": v["sides"]}, phase="point")
        shape.part_node("switch_part", (1760, 340), {"index": at["pointed"], "option 0": flat, "option 1": pointed}, node=each.part)
        shape.placed[each.output] = (2100, 340)
    balusters = each.node

    low_rail = run_box((1400, 5000), fence["low_rail"], fence["low_rail_top"], fence["rail_back"], fence["rail_z"], **along_x)
    top_rail = run_box((1400, 5500), fence["hand"], sizes["span_top"], fence["rail_back"], fence["rail_z"], **along_x)
    with shape.for_each((1400, 6000), "Crosses", "extrusion", counts["crosses"], low=fence["slat_low"], high=fence["slat_high"], front=fence["slat_z"],
                        back=fence["slat_back"], **cell_inputs) as each:
        v = each.inputs
        at = each.formulas(cell_rows() + [
            "slat = min(0.05, 0.3 * cell)",
            "x0 = start + cell * (k + 0.04)",
            "x1 = start + cell * (k + 0.96)",
            "inner0 = x0 + slat",
            "inner1 = x1 - slat"
        ])
        corners = {name: at[name] for name in ("x0", "x1", "inner0", "inner1")} | {"low": v["low"], "high": v["high"]}
        rising = shape.formula_profile((900, 340), corners, ["x0; low", "inner0; low", "x1; high", "inner1; high"])
        falling = shape.formula_profile((900, 800), corners, ["inner1; low", "x1; low", "inner0; high", "x0; high"])
        shape.part_node("extrusion", (1400, 340), {"outline": rising, "front": v["front"], "back": v["back"]}, node=each.part, axis="z")
        second = shape.part_node("extrusion", (1400, 800), {"outline": falling, "front": v["front"], "back": v["back"]}, axis="z")
        shape.link(second, each.output, "part")
        shape.placed[each.output] = (1760, 340)
    crosses = each.node

    chosen = shape.part_node("switch_part", (2400, 700), {"index": style, "option 0": rails})
    shape.join_option(chosen, 1, *stringers, pickets)
    shape.join_option(chosen, 2, plinth, hand, balusters)
    shape.join_option(chosen, 3, low_rail, top_rail, crosses)

    shape.shape_output(
        (3100, 0), (2750, 0), post_parts,
        id="architecture.railing", kit="architecture", display_name="Railing",
        description="Railing or fence run along X in equal bays, as many as make each bay nearest the bay length (1 to 32): half "
                    "posts at its ends (two runs joined make a whole post) and a post between two bays, each under a pyramid. "
                    "Between the posts: level rails, pointed pickets on two stringers, turned balusters between a plinth and a "
                    "handrail, or crossed slats between two rails. A rider: its base stands on a wall's top or a floor edge's "
                    "rail connector and takes the host's length.",
        tags=["obstacle", "railing", "fence", "tiles", "size:2x1"], material_slots=["trim"],
        default_shading="smooth", collision="triangle_mesh", mirror_planes=["x", "z"]
    )
    shape.show_parts(chosen)
    shape.link(counts["ceiling"], shape.output, "ceiling scale")
    ends = shape.formulas((2400, 1500), {"half_l": sizes["half_l"]}, ["vec3 start = -half_l; 0; 0", "vec3 end = half_l; 0; 0"], width=300)
    shape.connector((2750, 500), "start", SIDES["-x"], at=("position", ends["start"]))
    shape.connector((2750, 710), "end", SIDES["+x"], at=("position", ends["end"]))
    shape.connector((2750, 920), "base", SIDES["-y"], up=(0.0, 0.0, 1.0), types=["generic", "rail"], rail_end="rider")
    shape.map_property("child.length", length)
    for side in ("+x", "-x"):
        shape.handle(length, side)
    shape.handle(height, "+y", "from_base", at=(0.03, 0.5, 0.5))
    return shape


def author_bridge_deck(editor):
    shape = Shape_author(editor, "Bridge deck")
    shape.image_zoom = 0.25
    length = shape.length((0, 0), "length", "Size along X", 4.0, (1.0, 32.0), (3.0, 8.0, 1.0))
    width = shape.input((0, 420), name="width", type="float", default=2.0, description="Size along Z; a parapet's walls and posts take about a third of it",
                        unit="m", min=1.2, max=8.0, default_scale="meters")
    thickness = shape.length((0, 840), "thickness", "Thickness of the slab; at most 0.4 of the height", 0.3, (0.1, 1.0), (0.2, 0.4, 0.05), scale="meters")
    height = shape.length((0, 1260), "height", "Height of the walking surface on piers or arches; a deck without supports lies on its beams", 0.75,
                          (0.5, 16.0), (0.5, 1.25, 0.05), scale="wall_heights")
    supports = shape.choice((0, 1680), "supports", "Beams alone, piers under beams, or arches between piers", ("none", "piers", "arched"), default=2)
    spans = shape.seeded_int((0, 2100), "spans", "Bays between supports", 1, (1, 4), (1, 2))
    parapet = shape.choice((0, 2520), "parapet", "Kerbs alone, walls under copings, or railings", ("none", "solid", "open"), default=1)
    parapet_height = shape.length((0, 2940), "parapet_height", "Height of the walls or railings over the walking surface", 0.7, (0.2, 1.5), (0.5, 1.0, 0.1),
                                  scale="meters")
    courses = shape.seeded_int((0, 3360), "courses", "Courses of paving stones along the deck", 8, (1, 16), (6, 10))
    shape.seed((-300, 0))

    # The deck's sizes; every member shrinks with a short, narrow or low deck.
    deck = shape.formulas((340, 0), {"length": length, "width": width, "thickness": thickness, "height": height, "supports": ("int", supports),
                                     "spans_in": ("int", spans), "courses_in": ("int", courses)}, [
        "int spans = clamp(spans_in, 1, 4)",
        "int courses = clamp(courses_in, 1, 16)",
        "half_l = length / 2",
        "left = -half_l",
        "half_w = width / 2",
        "back = -half_w",
        "bay = length / spans",
        "pier = min(clamp(0.16 * bay, 0.3, 0.9), 0.3 * bay)",
        "lip = clamp(0.06 * half_w, 0.03, 0.08)",    # the step between members
        "wall = clamp(0.15 * half_w, 0.1, 0.3)",     # thickness of a kerb and a parapet
        "bool beamed = eq(supports, 0)",
        "slab = select(beamed, thickness, min(thickness, 0.4 * height))",
        "under = select(beamed, clamp(0.8 * thickness, 0.1, 0.5), height - slab)",   # the slab's underside
        "beam = select(beamed, clamp(0.8 * thickness, 0.1, 0.5), min(0.8 * slab, 0.2 * under))",
        "top = under + slab",
        "paving = min(0.05, 0.25 * slab)",
        "lipped = half_w - lip",                             # in the code's steps: a check shows the width
        "inner = lipped - wall",                             # z of a kerb's inner face
        "slab_high = top - paving",
        "course = length / courses",
        "gap = min(0.015, 0.06 * course)",
        "half_p = inner - gap",                              # of the paving
        "stone_low = top - 1.5 * paving"
    ], width=560)
    out = shape.formulas((340, 900), {"parapet": ("int", parapet), "supports": ("int", supports), "spans": ("int", deck["spans"]),
                                      "half_l": deck["half_l"], "half_w": deck["half_w"], "inner": deck["inner"], "lip": deck["lip"], "top": deck["top"]}, [
        "vec3 start = -half_l; top; 0",
        "vec3 end = half_l; top; 0",
        "between = inner - lip",
        "clear = select(eq(parapet, 0), 2 * half_w, 2 * between)",   # the kerbs' outer edges, or a parapet's posts
        "int beams = select(lt(supports, 2), 2, 0)",
        "int crosses = select(eq(supports, 0), spans + 1, 0)",
        "int piers = select(eq(supports, 0), 0, spans + 1)",
        "int arches = select(eq(supports, 2), spans, 0)"
    ], width=420)

    slab = shape.box((900, 0), (deck["left"], deck["under"], deck["back"]), (deck["half_l"], deck["slab_high"], deck["half_w"]), node=shape.part, slot=2)

    # Courses of two and of three stones alternate from both ends, so the joints break and the deck mirrors.
    stones = {name: deck[name] for name in ("left", "course", "gap", "half_p", "stone_low", "top")}
    with shape.for_each((1400, 500), "Paving", "box", deck["courses"], courses=("int", deck["courses"]), **stones) as each:
        v = each.inputs
        at = each.formulas([
            "x0 = left + course * i + 0.5 * gap",
            "x1 = left + course * (i + 1) - 0.5 * gap",
            "int three = eq(min(i, courses - 1 - i) % 2, 1)",
            "third = half_p / 3",
            "z0 = -half_p",
            "z1 = select(three, -third - 0.5 * gap, -0.5 * gap)",
            "z2 = select(three, -third + 0.5 * gap, 0.5 * gap)",
            "z3 = select(three, third - 0.5 * gap, half_p)",
            "z4 = third + 0.5 * gap"
        ])
        each.boxes(
            ((at["x0"], v["stone_low"], at["z0"]), (at["x1"], v["top"], at["z1"]), {"slot": 1}),
            ((at["x0"], v["stone_low"], at["z2"]), (at["x1"], v["top"], at["z3"]), {"slot": 1})
        )
        third = shape.box((900, 1500), (at["x0"], v["stone_low"], at["z4"]), (at["x1"], v["top"], v["half_p"]), slot=1)
        with_third = shape.part_node("switch_part", (1240, 1500), {"index": at["three"], "option 1": third})
        shape.link(with_third, each.output, "part")
    paving = each.node

    # The kerbs, walls or railings of both sides.
    side_sizes = shape.formulas((900, 2000), {"parapet": ("int", parapet), "height": parapet_height, "spans": ("int", deck["spans"]),
                                              **{name: deck[name] for name in ("pier", "lip", "wall", "top", "paving", "inner", "half_w")}}, [
        "z_out = inner + wall",
        "low = top - 1.5 * paving",
        "coping = min(0.08, 0.2 * height)",
        "curb = min(0.12, 0.15 * height)",
        "post = 0.45 * pier",                                # half a post's size along X
        "post_low = top - 1.2 * paving",
        "post_top = top + height + 0.5 * coping",
        "cap_top = post_top + min(0.06, 0.12 * height)",
        "wall_top = select(eq(parapet, 0), top, select(eq(parapet, 1), top + height - coping, top + curb))",
        "shaft_in = inner - lip",
        "shaft_out = z_out + 0.6 * lip",
        "cap_in = inner - 1.3 * lip",
        "int posts = select(eq(parapet, 0), 0, spans + 1)",
        "int bays = select(eq(parapet, 0), 0, spans)"
    ], width=460)
    per_side = ("z_out", "low", "coping", "curb", "post", "post_low", "post_top", "cap_top", "wall_top", "shaft_in", "shaft_out", "cap_in")
    with shape.for_each((1400, 2000), "Sides", "box", shape.add("integer", (1100, 2900), value=2), height=parapet_height,
                        parapet=("int", parapet), spans=("int", deck["spans"]), posts=("int", side_sizes["posts"]), bays=("int", side_sizes["bays"]),
                        **{name: side_sizes[name] for name in per_side},
                        **{name: deck[name] for name in ("left", "half_l", "half_w", "bay", "lip", "wall", "top", "paving", "inner")}) as each:
        v = each.inputs
        side = each.formulas([
            "way = select(eq(i, 0), 1, -1)",
            "wall0 = min(way * inner, way * z_out)",
            "wall1 = max(way * inner, way * z_out)",
            "shaft0 = min(way * shaft_in, way * shaft_out)",
            "shaft1 = max(way * shaft_in, way * shaft_out)",
            "cap0 = min(way * cap_in, way * half_w)",
            "cap1 = max(way * cap_in, way * half_w)"
        ])
        shape.box((900, 340), (v["left"], v["low"], side["wall0"]), (v["half_l"], v["wall_top"], side["wall1"]), node=each.part)

        with shape.for_each((1240, 900), "Parapet posts", "box", v["posts"], spans=("int", v["spans"]), shaft0=side["shaft0"], shaft1=side["shaft1"],
                            cap0=side["cap0"], cap1=side["cap1"], **{name: v[name] for name in ("left", "bay", "post", "lip", "post_low", "post_top", "cap_top")}) as posts:
            p = posts.inputs
            at = posts.formulas([
                "x = left + bay * i",
                # Half a post at the deck's ends, so two decks joined make a whole one.
                "shaft_x0 = select(eq(i, 0), x, x - post)",
                "shaft_x1 = select(eq(i, spans), x, x + post)",
                "cap_x0 = select(eq(i, 0), x, x - post - 0.3 * lip)",
                "cap_x1 = select(eq(i, spans), x, x + post + 0.3 * lip)"
            ])
            posts.boxes(
                ((at["shaft_x0"], p["post_low"], p["shaft0"]), (at["shaft_x1"], p["post_top"], p["shaft1"]), {"map_mode": "along", "map_axis": "y"}),
                ((at["cap_x0"], p["post_top"], p["cap0"]), (at["cap_x1"], p["cap_top"], p["cap1"]), {"slot": 2})
            )
        shape.link(posts.node, each.output, "part")
        post_parts = posts.node

        # What runs between two posts reaches into both: a coping on a solid wall, or two rails over balusters.
        names = ("left", "bay", "post", "height", "lip", "wall", "top", "coping", "curb", "inner", "z_out")
        with shape.for_each((1240, 1500), "Parapet bays", "box", v["bays"], parapet=("int", v["parapet"]), spans=("int", v["spans"]), way=side["way"],
                            **{name: v[name] for name in names}) as bays:
            p = bays.inputs
            at = bays.formulas([
                "bool solid = eq(parapet, 1)",
                "embed = 0.2 * post",
                "right_of = left + bay * i + post",             # the faces of the two posts
                "left_of = left + bay * (i + 1) - post",
                "x0 = right_of - embed",
                "x1 = left_of + embed",
                "first_low = select(solid, top + height - coping, top + 0.82 * height)",
                "first_high = select(solid, top + height, top + 0.94 * height)",
                "first_in = select(solid, inner - 0.5 * lip, inner + 0.15 * wall)",
                "first_out = select(solid, z_out + 0.5 * lip, z_out - 0.15 * wall)",
                "first0 = min(way * first_in, way * first_out)",
                "first1 = max(way * first_in, way * first_out)",
                "second_low = top + 0.46 * height",
                "second_high = top + 0.54 * height",
                "second0 = min(way * (inner + 0.3 * wall), way * (z_out - 0.3 * wall))",
                "second1 = max(way * (inner + 0.3 * wall), way * (z_out - 0.3 * wall))",
                "int open = eq(parapet, 2)",
                "int balusters = select(open, select(le(spans, 2), 3, 2), 0)",
                "half = min(0.22 * wall, 0.1 * (x1 - x0))",
                "middle = 0.5 * (inner + z_out)",
                "baluster0 = min(way * (middle - half), way * (middle + half))",
                "baluster1 = max(way * (middle - half), way * (middle + half))",
                "foot = top + 0.5 * curb",
                "head = top + 0.86 * height"
            ])
            along_x = {"map_mode": "along", "map_axis": "x", "slot": 2}
            shape.box((900, 340), (at["x0"], at["first_low"], at["first0"]), (at["x1"], at["first_high"], at["first1"]), node=bays.part, **along_x)
            second = shape.box((900, 900), (at["x0"], at["second_low"], at["second0"]), (at["x1"], at["second_high"], at["second1"]), **along_x)
            with_second = shape.part_node("switch_part", (1240, 900), {"index": at["open"], "option 1": second})
            shape.link(with_second, bays.output, "part")
            with shape.for_each((1240, 1500), "Balusters", "box", at["balusters"], balusters=("int", at["balusters"]), x0=at["x0"], x1=at["x1"],
                                embed=at["embed"], half=at["half"], foot=at["foot"], head=at["head"], z0=at["baluster0"], z1=at["baluster1"]) as each_one:
                b = each_one.inputs
                one = each_one.formulas([
                    "x = x0 + embed + (x1 - x0 - 2 * embed) * (i + 1) / (balusters + 1)",
                    "low = x - half",
                    "high = x + half"
                ])
                each_one.boxes(((one["low"], b["foot"], b["z0"]), (one["high"], b["head"], b["z1"]), {"map_mode": "along", "map_axis": "y", "slot": 2}))
            shape.link(each_one.node, bays.output, "part")
        shape.link(bays.node, each.output, "part")
    sides = each.node

    # The supports: beams under the slab, with cross beams, piers or neither; piers on plinths; arches.
    support = shape.formulas((900, 4000), {"supports": ("int", supports), "half_w": deck["half_w"], "spans": ("int", deck["spans"]),
                                           **{name: deck[name] for name in ("pier", "lip", "under", "beam", "bay")}}, [
        "beam_half = clamp(0.12 * half_w, 0.05, 0.15)",
        "beam_low = under - beam",
        "cross_low = 0.35 * beam",
        "cross_front = half_w - 2 * lip",
        "cross_back = -cross_front",
        "plinth = min(0.25, 0.15 * under)",
        "half_plinth = 0.5 * plinth",
        "over = min(lip, 0.2 * pier)",
        "plinth_front = half_w - 0.5 * lip",
        "plinth_back = -plinth_front",
        "shaft_front = half_w - 1.5 * lip",
        "shaft_back = -shaft_front",
        "band_front = half_w - lip",
        "band_back = -band_front",
        "cap = min(0.15, 0.1 * under)",
        # One span's arch: the opening's half width, the rise, the springing line and the voussoirs' depth.
        "half = 0.5 * (bay - pier)",
        "crown = min(clamp(0.3 * half, 0.12, 0.5), 0.3 * under)",
        "rise = min(half, 0.85 * under - crown)",
        "spring = under - crown - rise",
        "depth = min(0.75 * crown, 0.4 * pier)",
        "band = min(0.12, 0.25 * spring)",
        "int segments = select(eq(spans, 1), 15, select(eq(spans, 2), 11, select(eq(spans, 3), 9, 7)))",
        "shaft_top = select(eq(supports, 1), under - beam - 0.5 * cap, under)",
        "band_low = select(eq(supports, 1), under - beam - cap, spring - band)",
        "band_high = select(eq(supports, 1), under - beam, spring)"
    ], width=620)

    with shape.for_each((1400, 4000), "Beams", "box", out["beams"], half_w=deck["half_w"], half=support["beam_half"], low=support["beam_low"],
                        high=deck["under"], left=deck["left"], right=deck["half_l"]) as each:
        v = each.inputs
        at = each.formulas([
            "z = select(eq(i, 0), -1, 1) * 0.5 * half_w",
            "z0 = z - half",
            "z1 = z + half"
        ])
        each.boxes(((v["left"], v["low"], at["z0"]), (v["right"], v["high"], at["z1"]), {"map_mode": "along", "map_axis": "x", "slot": 2}))
    beams = each.node

    support_range = lambda half: [
        "x = left + bay * i",
        f"x0 = select(eq(i, 0), x, x - {half})",
        f"x1 = select(eq(i, spans), x, x + {half})"
    ]
    with shape.for_each((1400, 4500), "Cross beams", "box", out["crosses"], spans=("int", deck["spans"]), left=deck["left"], bay=deck["bay"],
                        pier=deck["pier"], low=support["cross_low"], high=deck["under"], back=support["cross_back"], front=support["cross_front"]) as each:
        v = each.inputs
        at = each.formulas(support_range("0.25 * pier"))
        each.boxes(((at["x0"], v["low"], v["back"]), (at["x1"], v["high"], v["front"]), {"map_mode": "along", "map_axis": "z", "slot": 2}))
    crosses = each.node

    pier_sizes = ("plinth", "half_plinth", "over", "plinth_back", "plinth_front", "shaft_back", "shaft_front", "shaft_top", "band_back", "band_front",
                  "band_low", "band_high")
    with shape.for_each((1400, 5000), "Piers", "box", out["piers"], spans=("int", deck["spans"]), left=deck["left"], bay=deck["bay"], pier=deck["pier"],
                        **{name: support[name] for name in pier_sizes}) as each:
        v = each.inputs
        at = each.formulas(support_range("0.5 * pier") + [
            "wide0 = select(eq(i, 0), x, x - 0.5 * pier - over)",
            "wide1 = select(eq(i, spans), x, x + 0.5 * pier + over)"
        ])
        each.boxes(
            ((at["wide0"], 0.0, v["plinth_back"]), (at["wide1"], v["plinth"], v["plinth_front"]), {"map_mode": "along", "map_axis": "z"}),
            ((at["x0"], v["half_plinth"], v["shaft_back"]), (at["x1"], v["shaft_top"], v["shaft_front"]), {"map_mode": "along", "map_axis": "y"}),
            ((at["wide0"], v["band_low"], v["band_back"]), (at["wide1"], v["band_high"], v["band_front"]), {"slot": 2})
        )
    piers = each.node

    arch_sizes = ("half", "rise", "spring", "depth", "crown", "segments")
    with shape.for_each((1400, 5500), "Arches", "loft", out["arches"], segments=("int", support["segments"]), left=deck["left"], bay=deck["bay"],
                        half_w=deck["half_w"], lip=deck["lip"], under=deck["under"], **{name: support[name] for name in arch_sizes[:-1]}) as each:
        v = each.inputs
        at = each.formulas([
            "foot = left + bay * i + 0.5 * bay",
            "band_z = half_w - 2 * lip",
            "int stations = segments + 1",
            "int corners = 2 * stations",
            "wall_z = half_w - 3 * lip",
            "wall_back = -wall_z",
            "chord = half * pi / segments",
            "low = spring + rise - 0.15 * depth",
            "high = spring + rise + depth + 0.2 * crown",
            "narrow = 0.4 * chord",
            "wide = narrow + 0.25 * depth",
            "key_z = half_w - 1.7 * lip",
            "key_back = -key_z",
            "narrow0 = foot - narrow",
            "narrow1 = foot + narrow",
            "wide0 = foot - wide",
            "wide1 = foot + wide",
            "outer_half = half + depth",
            "outer_rise = rise + depth",
            "mid_half = half + 0.5 * depth",
            "mid_rise = rise + 0.5 * depth"
        ])

        # Point k of a round arch of `segments` from the right foot to the left, mirrored to the bit.
        def point(k):
            return [f"int k = {k}", "int back = min(k, segments - k)", "way = select(gt(2 * k, segments), -1, 1)",
                    "angle = pi * back / segments"]

        def arch_x(half):
            return f"foot + way * select(eq(back, 0), {half}, {half} * cos(angle))"

        def arch_y(rise):
            return f"spring + select(eq(back, 0), 0, {rise} * sin(angle))"

        common = {"segments": ("int", v["segments"]), "foot": at["foot"], "spring": v["spring"]}
        # The voussoirs stand out of the spandrel wall: a section of four corners at each station.
        inner_outer = common | {"half": v["half"], "rise": v["rise"], "outer_half": at["outer_half"], "outer_rise": at["outer_rise"], "z": at["band_z"]}
        points = shape.formula_points((900, 340), inner_outer, point("i") + [
            f"{arch_x('half')}; {arch_y('rise')}; z",
            f"{arch_x('outer_half')}; {arch_y('outer_rise')}; z",
            f"{arch_x('outer_half')}; {arch_y('outer_rise')}; -z",
            f"{arch_x('half')}; {arch_y('rise')}; -z"
        ], count=at["stations"], width=560)
        slots = shape.formula_profile((900, 800), {}, ["i; 0; select(eq(i % 2, 1), 2, 0)"], count=at["stations"])  # trim and stone in turn
        shape.part_node("loft", (1500, 340), {"points": points, "profile": slots}, node=each.part, ring_points=4, map="along", seam_point=0)
        # The wall from the voussoirs' middle up to the slab.
        outline = shape.formula_profile((900, 1100), common | {"mid_half": at["mid_half"], "mid_rise": at["mid_rise"], "under": v["under"]},
                                        ["bool over = le(i, segments)"] + point("select(over, i, 2 * segments + 1 - i)") + [
                                            f"{arch_x('mid_half')}; select(over, under, {arch_y('mid_rise')})"
                                        ], count=at["corners"])
        shape.widths[outline] = 560
        wall = shape.part_node("extrusion", (1500, 900), {"outline": outline, "front": at["wall_z"], "back": at["wall_back"], "piece count": v["segments"]},
                               axis="z", map="along", pieces=[["n-2-i", "n-1-i", "i", "i+1"]])
        keystone = shape.formula_profile((900, 1600), {name: at[name] for name in ("narrow0", "narrow1", "wide0", "wide1", "low", "high")},
                                         ["narrow0; low", "narrow1; low", "wide1; high", "wide0; high"])
        key = shape.part_node("extrusion", (1500, 1400), {"outline": keystone, "front": at["key_z"], "back": at["key_back"]}, axis="z", map="along", slot=2)
        shape.link(wall, each.output, "part")
        shape.link(key, each.output, "part")
        shape.placed[each.output] = (1860, 340)
    arches = each.node

    chosen = shape.part_node("switch_part", (2400, 4000), {"index": supports})
    shape.join_option(chosen, 0, beams, crosses)
    shape.join_option(chosen, 1, beams, piers)
    shape.join_option(chosen, 2, piers, arches)

    shape.shape_output(
        (3100, 0), (2750, 0), slab,
        id="architecture.bridge_deck", kit="architecture", display_name="Bridge deck",
        description="Walkable deck along X between its two ends: a slab under paving stones in broken courses between two kerbs, "
                    "walls under copings or open railings, with posts over the supports. It lies on two beams and cross beams, "
                    "stands on piers under beams, or on arches of voussoirs with a keystone between piers on plinths. Half piers "
                    "and half posts stand at the ends, so two decks joined make whole ones.",
        tags=["walkable", "bridge", "floor", "tiles", "size:4x2"], material_slots=["stone", "floor", "trim"],
        default_shading="faceted", collision="triangle_mesh", mirror_planes=["x", "z"]
    )
    shape.show_parts(paving, sides, chosen)
    shape.connector((2750, 500), "start", SIDES["-x"], at=("position", out["start"]))
    shape.connector((2750, 710), "end", SIDES["+x"], at=("position", out["end"]))
    shape.connector((2750, 920), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    for side in ("+x", "-x"):
        shape.handle(length, side)
    for side in ("+z", "-z"):
        shape.handle(width, side, at=(0.25, 0.93, 0.5))
    shape.from_base_handle(height, "+y", at=(0.5, 0.5, 1.0), only_if=(supports, ["piers", "arched"]))
    shape.check((2750, 1300), "walkability", "less", "the deck's clear width {a} m is narrower than the agent's {b} m", out["clear"],
                (shape.add("agent", (2400, 1300)), CLEAR_WIDTH))
    return shape


def author_stepped_platform(editor):
    shape = Shape_author(editor, "Stepped platform", part="loft")
    shape.image_zoom = 0.5
    width = shape.length((0, 0), "width", "Size along X", 4.0, (0.5, 64.0), (3.0, 8.0, 0.5))
    depth = shape.length((0, 420), "depth", "Size along Z", 4.0, (0.5, 64.0), (3.0, 8.0, 0.5))
    tiers = shape.seeded_int((0, 840), "tiers", "Slabs", 3, (1, 9), (1, 5))
    rise = shape.length((0, 1260), "tier_rise", "Height of each tier", 0.2, (0.05, 4.0), (0.15, 0.35, 0.05), scale="meters")
    inset = shape.length((0, 1680), "tier_inset", "Each tier's step in from the one below; it shrinks where the tiers would leave less than 0.4 of the smaller side",
                         0.3, (0.05, 8.0), (0.3, 0.5, 0.05), scale="meters")
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"width": width, "depth": depth, "tiers_in": ("int", tiers), "rise": rise, "inset_in": inset}, [
        "half_x = 0.5 * width",
        "half_z = 0.5 * depth",
        "minus_x = -half_x",
        "minus_z = -half_z",
        "int tiers = clamp(tiers_in, 1, 9)",
        "least = min(half_x, half_z)",
        "inset = min(inset_in, 0.6 * least / max(tiers - 1, 1))",
        "chamfer = min(min(0.06, 0.12 * rise), min(0.25 * inset, 0.1 * least))",
        "top = rise * tiers",
        "int rings = 3 * tiers + 1",
        "int collision = select(eq(tiers, 1), 3, 1)"           # one tier is a slab; more are steps to climb
    ], width=460)

    # One loft up the tiers: per tier the tread to its foot, the wall to the chamfer and the chamfer, then the rim around the
    # deck; the bottom and the deck are its ends.
    ring = [
        "int k = min(floor(i / 3), tiers - 1)",
        "int at = i - 3 * k",                                  # 0: a tread's foot, 1: a wall's top, 2: a chamfer's top, 3: the rim
        "shrink = inset * k",
        "wall_x = half_x - shrink",                              # in steps, as the code has them: a small chamfer's normal follows
        "wall_z = half_z - shrink",
        "cut = select(ge(at, 2), chamfer, 0)",
        "x = wall_x - cut",
        "z = wall_z - cut",
        "rim = select(eq(at, 3), min(0.18, 0.25 * min(x, z)), 0)",
        "a = x - rim",
        "b = z - rim",
        "foot = rise * k",
        "head = rise * (k + 1)",
        "y = select(eq(at, 0), foot, head - select(eq(at, 1), chamfer, 0))"
    ]
    points = shape.formula_points((900, 0), {"tiers": ("int", sizes["tiers"]), **{name: sizes[name] for name in ("half_x", "half_z", "inset", "chamfer")},
                                             "rise": rise}, ring + ["a; y; -b", "-a; y; -b", "-a; y; b", "a; y; b"], count=sizes["rings"], width=620)
    loft = shape.part_node("loft", (1600, 0), {"points": points}, node=shape.part, ring_points=4, first_slot=0, last_slot=1)

    output = shape.shape_output(
        (2300, 0), (1950, 0), loft,
        id="architecture.stepped_platform", kit="architecture", display_name="Stepped platform",
        description="Tiers of slabs, each inset from the one below, with chamfered edges and a deck inside a rim on top: a platform "
                    "with one tier, a stylobate, a stepped pyramid. With a tier rise within the agent's climb every side is stairs.",
        tags=["walkable", "obstacle", "platform", "classical", "tiles", "size:4x4"], material_slots=["stone", "floor"],
        default_shading="faceted", collision="triangle_mesh", mirror_planes=["x", "z"], seam_sides=["-y"]
    )
    shape.link(sizes["collision"], output, "collision")
    faces = shape.formulas((1600, 900), {"half_x": sizes["half_x"], "half_z": sizes["half_z"]}, [
        "vec3 front = 0; 0; half_z", "vec3 back = 0; 0; -half_z", "vec3 left = -half_x; 0; 0", "vec3 right = half_x; 0; 0"
    ], width=320)
    shape.base_and_top((1950, 500), sizes["top"])
    for n, (name, side) in enumerate((("front", "+z"), ("back", "-z"), ("left", "-x"), ("right", "+x"))):
        shape.connector((1950, 920 + 210 * n), name, SIDES[side], at=("position", faces[name]))
    for side in ("+x", "-x"):
        shape.handle(width, side, at=(0.5, 0.05, 0.5))
    for side in ("+z", "-z"):
        shape.handle(depth, side, at=(0.5, 0.05, 0.5))
    shape.from_base_handle(rise, "+y", at=(1.0, 0.5, 0.8))
    return shape


# The rings of the stone lantern's turned parts from the bottom up: scale in half widths, height in shares of the height.
LANTERN_PEDESTAL = [(0.86, 0.0), (0.86, 0.034), (0.78, 0.041), (0.78, 0.06), (0.7, 0.07), (0.58, 0.104), (0.42, 0.128), (0.36, 0.136)]
LANTERN_PLATFORM = [(0.3, 0.495), (0.38, 0.512), (0.62, 0.548), (0.72, 0.56), (0.72, 0.584), (0.66, 0.592)]
LANTERN_COLLAR = [(0.17, 0.895), (0.25, 0.918), (0.25, 0.927), (0.14, 0.927)]
LANTERN_JEWEL = [(0.1, 0.928), (0.185, 0.948), (0.195, 0.962), (0.13, 0.982)]
LANTERN_SHAFT = [("wide", 0.128), ("wide", 0.15), ("thin", 0.157), ("thin", 0.298), ("wide", 0.304), ("wide", 0.33),
                 ("thin", 0.336), ("thin", 0.478), ("wide", 0.485), ("wide", 0.5)]


def author_stone_lantern(editor):
    shape = Shape_author(editor, "Stone lantern", part="lathe")
    shape.image_zoom = 0.2
    height = shape.length((0, 0), "height", "Size along Y", 1.5, (0.6, 4.0), (1.2, 2.1, 0.1), scale="meters")
    width = shape.length((0, 420), "width", "Width of the cap along X; a hexagonal cap has two corners on X", 0.6, (0.3, 2.0), (0.5, 0.8, 0.05), scale="meters")
    cap = shape.choice((0, 840), "cap", "The plan of the cap, the light box, the platform and the pedestal", ["square", "hexagonal"], default=1)
    curve = shape.input((0, 1100), name="cap_curve", type="float", default=0.5, description="How far the cap's corners turn up and its sides bow in",
                        unit="ratio", min=0.0, max=1.0, derive={"min": 0.2, "max": 0.9, "step": 0.05, "by_default": True})
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"h": height, "width": width, "cap": ("int", cap), "curve": curve}, [
        "r = 0.5 * width",
        "bool hexagonal = eq(cap, 1)",
        "int corners = select(hexagonal, 6, 4)",
        "turn = select(hexagonal, 0, 0.5)",                      # where the first corner is, in steps from +X
        "apothem = select(hexagonal, sqrt(3) / 2, 1)",
        "panel_out = 0.5 * apothem * r",                         # the window panels' outer faces from the axis
        "core = (0.5 * apothem - 0.08) / apothem",               # the flame's scale: inside the panels
        "wide = select(hexagonal, 0.285, 0.25)",                 # the shaft's rings and the shaft
        "thin = select(hexagonal, 0.225, 0.195)",
        "low = 0.596 * h",                                       # the light box
        "high = 0.749 * h",
        "rise = 0.108 * h",                                      # the cap
        "eaves = 0.78 * h",
        "edge = 0.022 * h",
        "lift = curve * min(0.36 * r, 0.08 * h)",
        "bow = 0.07 * curve",
        "vec3 light = 0; 0.6725 * h; 0"
    ], width=420)
    def corner(name, step):
        """The angle of a corner of the plan, and where it is in half widths: on the unit circle, or at 1 in x and z of a square."""
        return [f"{name} = 2 * pi * ({step} + turn) / corners",
                f"{name}_x = select(hexagonal, cos({name}), sign(cos({name})))",
                f"{name}_z = -select(hexagonal, sin({name}), sign(sin({name})))"]

    plan_inputs = {"turn": sizes["turn"], "hexagonal": ("int", cap), "corners": ("int", sizes["corners"])}
    plan = shape.formula_profile((900, -500), plan_inputs, corner("at", "i") + ["at_x; at_z"], count=sizes["corners"])

    def turned(y, rings, node=None, top=None, names=(), on_plan=True, segments=None, **parameters):
        """A lathe of rings (scale, height share) between flat ends, or to a point at the height share top."""
        links = {name: sizes[name] for name in names}
        profile = shape.formula_profile((900, y), {"r": sizes["r"], "h": height, **links}, [f"r * {scale}; h * {share}" for scale, share in rings])
        ends = shape.formulas((900, y + 420), {"h": height}, [f"low = h * {rings[0][1]}", f"high = h * {top or rings[-1][1]}"], width=240)
        if segments is not None:
            parameters["segments"] = segments
        return shape.part_node("lathe", (1400, y), {"profile": profile, "bottom y": ends["low"], "top y": ends["high"], **({"plan": plan} if on_plan else {})},
                               node=node, bottom="point", top="point", **parameters)

    pedestal = turned(0, LANTERN_PEDESTAL, node=shape.part)
    # The shaft is round under a hexagonal cap.
    shaft = shape.part_node("switch_part", (1800, 600), {
        "index": cap, "option 0": turned(600, LANTERN_SHAFT, names=("wide", "thin")),
        "option 1": turned(1200, LANTERN_SHAFT, names=("wide", "thin"), on_plan=False, segments=12)
    })
    platform = turned(1800, LANTERN_PLATFORM)
    sill = turned(2400, [(0.57, 0.584), (0.57, 0.606)])
    head = turned(3000, [(0.57, 0.739), (0.57, 0.762)])

    # A side of the light box: a window panel around an opening, and the post on the corner before it.
    with shape.for_each((2300, 3600), "Windows", "weld", sizes["corners"], r=sizes["r"], turn=sizes["turn"], apothem=sizes["apothem"],
                        panel_out=sizes["panel_out"], low=sizes["low"], high=sizes["high"], hexagonal=("int", cap), corners=("int", sizes["corners"])) as each:
        side = each.formulas([
            "out = 2 * pi * (i + turn + 0.5) / corners",
            "vec3 center = panel_out * cos(out); (low + high) / 2; -panel_out * sin(out)",
            "vec3 across = -sin(out); 0; -cos(out)",             # to the right seen from outside
            "bool moon = lt(abs(sin(out)), 0.9)",                # the open windows are toward +Z and -Z
            "int around = select(moon, 12, 8)",
            "half_x = 0.97 * panel_out * select(hexagonal, 1 / sqrt(3), 1)",  # short of the corner: two panels share no point
            "half_y = (high - low) / 2",
            "back = -0.05 * r",
            *corner("at", "i"),
            "vec3 foot = panel_out / apothem * at_x; low; panel_out / apothem * at_z",
            "vec3 radial = cos(at); 0; -sin(at)",
            "post = 0.05 * r",
            "post_low = -post",
            "tall = high - low"
        ], width=480)
        panel = {"moon": ("bool", side["moon"]), "half_x": side["half_x"], "half_y": side["half_y"], "back": side["back"]}
        direction = [
            "a = 2 * pi * (j + select(moon, 0.5, 0)) / m",
            "to_square = 1 / max(abs(cos(a)), abs(sin(a)))",
            "least = min(half_x, half_y)"
        ]
        opening = direction + [                                  # a circle, or a rectangle in an even frame
            "x = cos(a) * select(moon, 0.64 * least, to_square * (half_x - 0.26 * least))",
            "y = sin(a) * select(moon, 0.64 * least, to_square * (half_y - 0.26 * least))"
        ]
        outline = direction + ["x = cos(a) * to_square * half_x", "y = sin(a) * to_square * half_y"]
        rings = ["x; y; 0", "x; y; back"]
        inner = shape.formula_points((960, 340), panel, opening + rings, around=side["around"])
        outer = shape.formula_points((960, 900), panel, outline + rings[::-1], around=side["around"])
        both = shape.formula_points((960, 1460), panel, outline + rings[::-1], around=side["around"])
        shape.link(inner, both, "before")
        frame = shape.part_node("frame", (960, 2020), {"origin": side["center"], "direction": side["across"]}, form=1)
        lofts = [shape.part_node("loft", (1550, 340 + 560 * n), {"frame": frame, "points": points, "ring points": side["around"]}, first_end="open", last_end="open")
                 for n, points in enumerate((inner, outer))]
        # The rings: the opening's front and back, the outline's back and front.
        plates = shape.faces((1550, 1460), both, {}, [
            "int next = (j + 1) % m",
            "3 * m + j; 3 * m + next; next; j",
            "m + j; m + next; 2 * m + next; 2 * m + j"
        ], around=side["around"], links={"frame": frame})
        shape.weld((2050, 340), *lofts, plates, node=each.part)
        post_frame = shape.part_node("frame", (960, 2300), {"origin": side["foot"], "direction": side["radial"]}, form=1)
        post = shape.box((1550, 2200), (side["post_low"], 0.0, side["post_low"]), (side["post"], side["tall"], side["post"]), frame=post_frame,
                         map_mode="along", map_axis="y")
        shape.link(post, each.output, "part")
        shape.placed[each.output] = (2400, 340)
    windows = each.node

    flame = turned(4200, [("0.3 * core", 0.604), ("0.36 * core", 0.624), ("0.12 * core", 0.646)], names=("core",), slot=1)

    # The cap from its underside out to the eaves, up their edge and up the slope, steep at the top and level at the eaves. A
    # ring's scale is s; toward the corners it rises, and its sides bow in.
    slope = {name: sizes[name] for name in ("r", "rise", "eaves", "edge", "lift", "bow")} | plan_inputs
    ring = [
        "steep = (1 - s) / 0.8",
        "y = eaves + select(eq(i, 1), 0, edge) + rise * steep * sqrt(steep)"
    ]
    cap_points = shape.formula_points((900, 4900), {**slope, "h": height}, [
        "s = select(eq(i, 0), 0.6, select(le(i, 2), 1, select(eq(i, 3), 0.76, select(eq(i, 4), 0.54, select(eq(i, 5), 0.35, 0.2)))))",
        *ring,
        "bool is_under = eq(i, 0)",
        "int run = m / corners",                                 # points to a side
        "int side = floor(j / run)",
        "share = (j - side * run) / run",
        *corner("a", "side"),
        *corner("b", "side + 1"),
        "middle = 1 - (1 - 2 * share) ^ 2",                      # 1 in the middle of a side, 0 at a corner
        "reach = r * s * (1 - select(is_under, 0, bow * s * middle))",
        "reach * ((1 - share) * a_x + share * b_x); select(is_under, 0.757 * h, y + lift * s ^ 3 * (1 - middle)); reach * ((1 - share) * a_z + share * b_z)"
    ], count=7, width=720)
    around = shape.formulas((900, 5700), {"hexagonal": ("bool", sizes["hexagonal"]), "h": height, "eaves": sizes["eaves"], "edge": sizes["edge"], "rise": sizes["rise"]}, [
        "int points = select(hexagonal, 36, 32)", "vec3 under = 0; 0.757 * h; 0", "vec3 tip = 0; eaves + edge + rise; 0"
    ], width=320)
    shape.link(around["points"], cap_points, "around")
    # A side's halves mirror, 6 points to a side of 36, 8 to one of 32; the hips are creases.
    in_side = "(j % select(eq(m, 36), 6, 8))"
    cap_part = shape.part_node("loft", (1800, 4900), {"points": cap_points, "ring points": around["points"], "first point": around["under"], "last point": around["tip"]},
                               first_end="point", last_end="point", along="longest_cell", cells=f"select(lt({in_side}, select(eq(m, 36), 3, 4)), 2, 1)",
                               hard_rings="eq(i, 6)", hard_lines=f"eq({in_side}, 0)")

    # A ridge down the slope to every corner: a three-sided beam over the corner's points.
    with shape.for_each((2300, 5700), "Ridges", "loft", sizes["corners"], h=height, **{name: source for name, source in slope.items() if name != "bow"}) as each:
        v = each.inputs
        ridge = shape.formula_points((500, 340), {"at": ("int", each.i), "h": v["h"], **{name: ("int", v[name]) if name in ("hexagonal", "corners") else v[name] for name in slope if name != "bow"}}, [
            "s = select(eq(i, 0), 1, select(eq(i, 1), 0.76, select(eq(i, 2), 0.54, select(eq(i, 3), 0.35, 0.2))))",
            "steep = (1 - s) / 0.8",
            "y = eaves + edge + rise * steep * sqrt(steep) + lift * s ^ 3",
            *corner("a", "at"),
            "wide = 0.045 * r",
            "x = r * s * a_x",
            "z = r * s * a_z",
            "foot_x = x - 1.25 * wide * cos(a)",                 # under the slope and inside the corner
            "foot_z = z + 1.25 * wide * sin(a)",
            "foot_y = y - min(1.5 * wide, 0.9 * edge)",
            "foot_x - wide * sin(a); foot_y; foot_z - wide * cos(a)",
            "foot_x + wide * sin(a); foot_y; foot_z + wide * cos(a)",
            "x; y + 0.014 * h; z"
        ], count=5, width=560)
        shape.part_node("loft", (1300, 340), {"points": ridge}, node=each.part, ring_points=3, map="along", cells="j", seam_point=0)
        shape.placed[each.output] = (1700, 340)
    ridges = each.node

    collar = turned(6400, LANTERN_COLLAR, on_plan=False, segments=8)
    jewel = turned(7000, LANTERN_JEWEL, top=1.0, on_plan=False, segments=8)

    shape.shape_output(
        (3200, 0), (2800, 0), pedestal,
        id="architecture.stone_lantern", kit="architecture", display_name="Stone lantern",
        description="Japanese stone lantern at its origin: a stepped pedestal, a shaft with a belt, a flaring platform, a light "
                    "box and a broad cap under a jewel. The light box has open windows toward +Z and -Z and round moon windows "
                    "on its other sides, around a glowing flame (slot glow) under its one point light. The cap's slope is "
                    "steep at the top and level at the eaves; its corners turn up with cap_curve. A hexagonal cap stands on a "
                    "round shaft, a square one on a square shaft.",
        tags=["decoration", "obstacle", "light", "lantern", "japanese", "size:0.6x1.5"], material_slots=["stone", "glow"], default_shading="smooth",
        collision="convex_hull", mirror_planes=["x", "z"]
    )
    shape.show_parts(shaft, platform, sill, head, windows, flame, cap_part, ridges, collar, jewel)
    shape.connector((2800, 500), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    # A flame behind stone: dimmer and shorter of reach than a lamp.
    shape.light_frame((2800, 760), "light", at=(("position", sizes["light"]),), direction=[0.0, -1.0, 0.0], color=[1.0, 0.72, 0.42], intensity=12.0, range=6.0)
    for side in ("+x", "-x"):
        shape.handle(width, side, at=(0.5, 0.79, 0.5))            # on the cap
    shape.handle(height, "+y", "from_base")
    return shape


def author_battlement(editor):
    shape = Shape_author(editor, "Battlement")
    shape.image_zoom = 0.3
    length = shape.length((0, 0), "length", "Size along X", 2.0, (0.5, 24.0), (1.0, 6.0, 0.5))
    height = shape.length((0, 420), "height", "Height of the crenels' sill", 0.9, (0.2, 3.0), (0.8, 1.2, 0.05), scale="meters")
    thickness = shape.length((0, 840), "thickness", "Size along Z", 0.25, (0.05, 4.0), (0.2, 0.6, 0.05), scale="meters")
    merlon_height = shape.length((0, 1260), "merlon_height", "Height of the merlons above the sill", 0.9, (0.2, 3.0), (0.7, 1.2, 0.05), scale="meters")
    merlon_width = shape.length((0, 1680), "merlon_width", "Nominal width of a merlon", 1.2, (0.4, 4.0), (0.8, 1.6, 0.1), scale="meters")
    crenel_width = shape.length((0, 2100), "crenel_width", "Nominal width of a crenel", 0.8, (0.3, 2.0), (0.5, 1.0, 0.05), scale="meters")
    style = shape.choice((0, 2520), "merlon", "Merlon top", ("square", "swallowtail", "pointed"))
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"length": length, "height": height, "thickness": thickness, "merlon_height": merlon_height,
                                      "merlon_width": merlon_width, "crenel_width": crenel_width, "style": ("int", style)}, [
        "half_l = length / 2",
        "left = -half_l",
        "half_t = thickness / 2",
        "back_t = -half_t",
        "top = height + merlon_height",                      # the copings' highest line
        # single(): a count from a length
        "int bays = clamp(round(single(2 * half_l / single(merlon_width + crenel_width))), 1, 22)",
        "pitch = 2 * half_l / bays",
        "merlon = pitch * merlon_width / (merlon_width + crenel_width)",
        "half = merlon / 2",
        "band = min(0.07, 0.25 * height)",                   # the sill band's height
        "overhang = min(0.035, 0.4 * half_t)",               # of the band and the copings beyond the faces
        "cap = min(0.12, 0.25 * merlon_height)",             # a coping's height
        "drop = select(eq(style, 0), 0, 0.3 * merlon_height)",  # a swallowtail's notch, a pointed merlon's shoulders
        "body = merlon_height - cap - drop",                 # the merlon's height under its lowest top line
        "chamfer = min(min(0.04, 0.08 * merlon), 0.35 * half_t)",
        "loop_half = min(0.05, 0.1 * merlon)",               # half the arrow loop's width
        "splay = min(min(0.06, 0.12 * merlon), 0.12 * body)",  # the loop's reveal on a face
        "splay_depth = min(splay, 0.5 * half_t)",
        "loop_bottom = height + 0.2 * body",
        "loop_top = loop_bottom + 0.55 * body",
        "z_side = half_t - chamfer",
        "z_loop = half_t - splay_depth",
        "y_edge = select(eq(style, 2), top - cap - drop, top - cap)",  # the body's top line at the merlon's sides
        "y_mid = select(eq(style, 1), top - cap - drop, top - cap)",   # and at its center
        "y_inset = y_edge + (y_mid - y_edge) * chamfer / half",        # at the chamfer's inner line
        "band_bottom = height - band",
        "band_width = half_t + overhang",
        "band_back = -band_width",
        "band_top = half_t + 0.3 * overhang",
        "band_edge = height - 0.4 * band"
    ], width=560)

    breast = shape.box((1000, -500), (sizes["left"], 0.0, sizes["back_t"]), (sizes["half_l"], sizes["band_bottom"], sizes["half_t"]), node=shape.part)

    # The sill band: a convex profile from the run's one end to the other.
    course = shape.formula_points((1000, 0), sizes.take("half_l", "band_bottom", "band_width", "band_back", "band_edge", "band_top") | {"height": height}, [
        "x = select(eq(i, 0), half_l, -half_l)",
        "x; band_bottom; band_back",
        "x; band_bottom; band_width",
        "x; band_edge; band_width",
        "x; height; band_top",
        "x; height; -band_top",
        "x; band_edge; band_back"
    ], count=2, width=420)
    band = shape.part_node("loft", (1600, 0), {"points": course}, ring_points=6, map="along", around="widest_cell", along="longest_cell", slot=1)

    # A bay is a merlon between two half crenels, so runs join into whole crenels and their ends are the breastwork's.
    merlon_sizes = {name: sizes[name] for name in ("half", "pitch", "half_t", "z_side", "z_loop", "chamfer", "loop_half", "splay", "loop_bottom", "loop_top",
                                                    "y_edge", "y_mid", "y_inset", "overhang", "cap", "drop", "top")}
    with shape.for_each((1400, 900), "Merlons", "faces", sizes["bays"], bays=("int", sizes["bays"]), style=("int", style), sill=height, **merlon_sizes) as each:
        v = each.inputs
        at = each.formulas([
            "center = (i + 0.5 - 0.5 * bays) * pitch",
            "x0 = center - half",
            "x1 = center + half",
            "hole0 = center - loop_half",
            "hole1 = center + loop_half",
            "int form = min(style, 1)",                        # the coping: a saddleback or a slab
            "reach = min(overhang, 0.2 * (pitch - 2 * half))",  # into the crenels
            "width = half_t + overhang",
            "width_back = -width",
            "bottom = top - cap",
            "eaves = bottom + 0.45 * cap",
            "edge = select(eq(style, 2), bottom - drop, bottom)",
            "middle = select(eq(style, 2), bottom, bottom - drop)"
        ])
        # The plan's corners counter-clockwise seen from above, from the front face's left end, each at the sill and at the top.
        corners = shape.formula_points((900, 340), {"x0": at["x0"], "x1": at["x1"], **{name: v[name] for name in ("chamfer", "half_t", "z_side", "sill", "y_edge", "y_inset")}}, [
            "x = select(eq(i, 0), x0 + chamfer, select(eq(i, 1), x1 - chamfer, select(lt(i, 4), x1, select(eq(i, 4), x1 - chamfer, select(eq(i, 5), x0 + chamfer, x0)))))",
            "z = select(lt(i, 2), half_t, select(or(eq(i, 2), eq(i, 7)), z_side, select(or(eq(i, 3), eq(i, 6)), -z_side, -half_t)))",
            "bool inset = or(lt(i, 2), or(eq(i, 4), eq(i, 5)))",
            "x; sill; z",
            "x; select(inset, y_inset, y_edge); z"
        ], count=8, width=620)
        # The reveal's and the loop's corners and the middle of the top line, each on the front face and its mirror image on the back.
        points = shape.formula_points((900, 900), {"center": at["center"], "hole0": at["hole0"], "hole1": at["hole1"],
                                                   **{name: v[name] for name in ("splay", "loop_bottom", "loop_top", "half_t", "z_loop", "y_mid")}}, [
            "low = loop_bottom - splay",
            "high = loop_top + splay",
            "left = hole0 - splay",
            "right = hole1 + splay",
            "left; low; half_t", "left; low; -half_t",
            "right; low; half_t", "right; low; -half_t",
            "right; high; half_t", "right; high; -half_t",
            "left; high; half_t", "left; high; -half_t",
            "hole0; loop_bottom; z_loop", "hole0; loop_bottom; -z_loop",
            "hole1; loop_bottom; z_loop", "hole1; loop_bottom; -z_loop",
            "hole1; loop_top; z_loop", "hole1; loop_top; -z_loop",
            "hole0; loop_top; z_loop", "hole0; loop_top; -z_loop",
            "center; y_mid; half_t", "center; y_mid; -half_t"
        ], count=1, width=520)
        shape.link(corners, points, "before")
        # Points: 2k and 2k + 1 the plan's corner k at the sill and the top; then front and back of the reveal (16), loop (24) and middle (32).
        shape.faces((1600, 340), points, {"style": ("int", v["style"])}, [
            "bool first = eq(i, 0)",
            "if first: 0; 2; 18; 16", "if first: 17; 19; 8; 10",
            "if first: 2; 3; 20; 18", "if first: 19; 21; 9; 8",
            "if first: 1; 0; 16; 22", "if first: 23; 17; 10; 11",
            "bool square = and(first, eq(style, 0))",
            "bool swallow = and(first, eq(style, 1))",
            "bool pointed = and(first, eq(style, 2))",
            "if square: 3; 1; 22; 20", "if square: 21; 23; 11; 9",
            "if square: 1; 3; 5; 7; 9; 11; 13; 15",
            "if pointed: 3; 32; 1; 22; 20", "if pointed: 21; 23; 11; 33; 9",
            "if swallow: 3; 32; 20", "if swallow: 21; 33; 9",
            "if swallow: 32; 22; 20", "if swallow: 21; 23; 33",
            "if swallow: 32; 1; 22", "if swallow: 23; 11; 33",
            "if swallow + pointed: 32; 3; 5; 7; 9; 33",
            "if swallow + pointed: 33; 11; 13; 15; 1; 32",
            # The loop's four sides: the reveal on both faces and the way through.
            "int r = 16 + 2 * i",
            "int rn = 16 + 2 * ((i + 1) % 4)",
            "int q = r + 8",
            "int qn = rn + 8",
            "r; rn; qn; q", "q + 1; qn + 1; rn + 1; r + 1", "q; qn; qn + 1; q + 1",
            "bool last = eq(i, 3)",
            "if last: 2; 4; 5; 3", "if last: 4; 6; 7; 5", "if last: 6; 8; 9; 7",
            "if last: 10; 12; 13; 11", "if last: 12; 14; 15; 13", "if last: 14; 0; 1; 15",
            "if last: 14; 12; 10; 8; 6; 4; 2; 0"
        ], node=each.part, count=4, map="planar", edges="around_faces")
        # A coping: a saddleback over a square merlon, a slab along the top lines of the two other forms. The rings run toward -X.
        saddle = shape.formula_points((900, 2000), {"x0": at["x0"], "x1": at["x1"], **{name: at[name] for name in ("reach", "width", "bottom", "eaves")}, "top": v["top"]}, [
            "x = select(eq(i, 0), x1 + reach, x0 - reach)",
            "x; bottom; -width",
            "x; bottom; width",
            "x; eaves; width",
            "x; top; 0",
            "x; eaves; -width"
        ], count=2, width=420)
        slab = shape.formula_points((900, 2500), {"x0": at["x0"], "x1": at["x1"], **{name: at[name] for name in ("center", "width", "edge", "middle")}, "cap": v["cap"]}, [
            "x = select(eq(i, 0), x1, select(eq(i, 1), center, x0))",
            "y = select(eq(i, 1), middle, edge)",
            "x; y; -width",
            "x; y; width",
            "x; y + cap; width",
            "x; y + cap; -width"
        ], count=3, width=420)
        lofts = [shape.part_node("loft", (1600, 2000 + 500 * n), {"points": rings}, ring_points=count, map="along", around="widest_cell", along="longest_cell", slot=1)
                 for n, (rings, count) in enumerate(((saddle, 5), (slab, 4)))]
        coping = shape.part_node("switch_part", (2000, 2000), {"index": at["form"], "option 0": lofts[0], "option 1": lofts[1]})
        shape.link(coping, each.output, "part")
        shape.placed[each.output] = (2400, 340)

    shape.shape_output(
        (2900, 0), (2550, 0), breast,
        id="architecture.battlement", kit="architecture", display_name="Battlement",
        description="Medieval parapet run along X on a wall top: a breastwork under a sill band and merlons with copings (square, "
                    "swallowtail or pointed), each with an arrow loop; a merlon at each bay's center and half crenels at the ends, "
                    "so runs join into whole crenels.",
        tags=["obstacle", "wall", "parapet", "medieval", "tiles", "size:2x0.6"], material_slots=["wall", "trim"], collision="triangle_mesh",
        mirror_planes=["x", "z"]
    )
    shape.show_parts(band, each.node)
    ends = shape.formulas((1600, -900), {"half_l": sizes["half_l"]}, ["left = -half_l", "right = half_l"], width=300)
    x, y = 2000, 800
    shape.connector((x, y), "base", SIDES["-y"], up=(0.0, 0.0, 1.0), types=["rail", "generic"])
    shape.connector((x, y + 210), "start", SIDES["-x"], at=("x", ends["left"]))
    shape.connector((x, y + 420), "end", SIDES["+x"], at=("x", ends["right"]))
    shape.map_property("child.length", length)
    shape.map_property("wall.thickness", thickness)
    for side in ("+x", "-x"):
        shape.handle(length, side, at=(0.5, (0.5, height), 0.5))                       # under the sill
    shape.from_base_handle(height, "+y", at=(0.5, 0.5, 1.0))
    shape.from_base_handle(merlon_height, "+y", at=(0.4, 0.5, 0.9), starts_at=height)  # off the middle, where an even count has a crenel
    for side in ("+z", "-z"):
        shape.handle(thickness, side, kind="line", at=(0.25, 0.2, 0.5))
    return shape


def pediment_rows():
    """The facets of one face of the body: i is 0 on the front and 1 on the back, whose facets are turned; o is the face's first point."""
    rows = [
        "int o = 23 * i",
        "bool front = eq(i, 0)",
        "bool once = eq(j, 0)",
        "bool cell = lt(j, 3)",
        "int k = (j + 1) % 3",
        "if once: o; o + select(front, 1, 5); o + 6; o + select(front, 5, 1)"
    ]
    rows += [f"if once: o + {a}; o + select(front, {b}, {c}); o + select(front, {c}, {b})"
             for a, b, c in ((1, 2, 6), (2, 3, 7), (2, 7, 6), (0, 5, 4), (4, 7, 3), (4, 5, 7))]
    # The step down along an outline and the band to the next, five strips of three cells.
    for start in (5, 8, 11, 14, 17):
        a0, a1, b0, b1 = f"o + {start} + j", f"o + {start} + k", f"o + {start + 3} + j", f"o + {start + 3} + k"
        rows.append(f"if cell: select(front, {a0}, {b0}); select(front, {a1}, {b1}); select(front, {b1}, {a1}); select(front, {b0}, {a0})")
    rows.append("if once: slot 1: o + 20; o + select(front, 21, 22); o + select(front, 22, 21)")
    # The ridges of the steps' rake risers.
    rows += [f"if once: hard o + {a}; o + {b}" for a, b in ((7, 10), (13, 16), (19, 22))]
    # Behind the back face: the bottom, the eaves and the rakes, between the two outer outlines, and their corners' creases.
    rows += [
        "if eq(i, 1): 23 + j; 23 + (j + 1) % 5; (j + 1) % 5; j",
        "if eq(i, 1): hard j; 23 + j"
    ]
    return rows


def author_pediment(editor):
    shape = Shape_author(editor, "Pediment", part="faces")
    shape.image_zoom = 0.35
    width = shape.length((0, 0), "width", "Size along X", 4.0, (1.0, 64.0), (2.0, 8.0, 0.5))
    pitch = shape.input((0, 420), name="pitch", type="float", default=18.0, description="Slope of the rakes", unit="degrees", min=8.0, max=45.0,
                        derive={"min": 12.0, "max": 30.0, "step": 1.0})
    depth = shape.length((0, 840), "depth", "Size along Z", 0.5, (0.1, 8.0), (0.3, 0.9, 0.05))
    recess = shape.length((0, 1260), "recess", "Depth of the field behind the cornice's bed; at most half of what the depth leaves behind the bed",
                          0.1, (0.01, 0.5), (0.05, 0.2, 0.01), scale="meters")
    dentils = shape.seeded_int((0, 1680), "dentils", "Dentils under each rake", 9, (0, 16), (6, 12))
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"width": width, "pitch": pitch, "depth": depth, "recess": recess, "dentils_in": ("int", dentils)}, [
        "half = width / 2",
        "left = -half",
        "slope = tan(pitch * pi / 180)",
        "unit = min(min(0.08 * half, 0.26 * half * slope), 1.2 * depth)",  # the mouldings' measure
        "eave = 0.55 * unit",                                # height of the upright ends
        "apex = eave + half * slope",
        "half_d = depth / 2",
        "tier = min(0.3 * unit, 0.07 * depth)",              # the bed lies two steps behind the corona, so the dentils can stand out
        "across = sqrt(1 + slope * slope)",                  # a band measured across a rake, over its measure upright
        "face_1 = half_d - tier",                            # z of the face inside each outline
        "face_2 = half_d - 3 * tier",
        "face_3 = face_2 - min(recess, 0.5 * face_2)",
        "int dentils = clamp(dentils_in, 0, 16)",
        "rake_2 = apex - 0.9 * unit * across",               # the apex of outlines 2 and 3, which the dentils lie between
        "rake_3 = apex - 1.55 * unit * across",
        "bottom_3 = 0.8 * unit",
        "half_3 = (rake_3 - bottom_3) / slope",
        "spacing = 0.98 * half_3 / (dentils + 0.25)",
        "proud = face_1 - face_2",
        "z_front = face_2 + 0.75 * proud",
        "z_back = face_2 - 0.25 * proud",
        "foot = 0.12 * unit",                                # above the field's edge
        "head = 0.05 * unit"                                 # into the corona
    ], width=520)
    # The front face's points and then the back's: the outer outline, then triangles inside the rakes (the base's ends and the apex),
    # outline k at the face before it and at the face inside it.
    points = shape.formula_points((1000, 0), {name: sizes[name] for name in ("half", "eave", "apex", "slope", "unit", "across", "half_d", "face_1", "face_2", "face_3")}, [
        "int l = i % 23",
        "side = select(lt(i, 23), 1, -1)",
        "int group = floor((l - 5) / 3)",
        "int corner = (l - 5) % 3",
        "int ring = floor(group / 2) + 1",                   # which outline
        "int within = floor((group + 1) / 2)",               # which face
        "inset = select(eq(ring, 1), 0.4, select(eq(ring, 2), 0.9, 1.55)) * unit",
        "base = select(eq(ring, 1), 0.3, select(eq(ring, 2), 0.55, 0.8)) * unit",
        "rake = apex - inset * across",
        "reach = (rake - base) / slope",
        "outer_x = select(eq(l, 0), -half, select(eq(l, 1), half, select(eq(l, 2), half, select(eq(l, 3), 0, -half))))",
        "outer_y = select(lt(l, 2), 0, select(eq(l, 3), apex, eave))",
        "x = select(lt(l, 5), outer_x, select(eq(corner, 0), -reach, select(eq(corner, 1), reach, 0)))",
        "y = select(lt(l, 5), outer_y, select(eq(corner, 2), rake, base))",
        "z = select(lt(l, 5), half_d, select(eq(within, 0), half_d, select(eq(within, 1), face_1, select(eq(within, 2), face_2, face_3))))",
        "x; y; side * z"
    ], count=46, width=620)
    body = shape.faces((1700, 0), points, {}, pediment_rows(), node=shape.part, count=2, around=5, width=620, map="planar")

    # Plumb dentils on the bed band, their heads inside the corona: on each face one under each rake.
    with shape.for_each((1700, 1300), "Dentils", "extrusion", sizes["dentils"],
                        **{name: sizes[name] for name in ("apex", "slope", "across", "unit", "spacing", "z_front", "z_back", "foot", "head")}) as each:
        v = each.inputs
        at = each.formulas([
            "x0 = (i + 0.25) * spacing",
            "x1 = x0 + 0.5 * spacing",
            "mx0 = -x0",
            "mx1 = -x1",
            "under_2 = apex - 0.9 * unit * across",
            "under_3 = apex - 1.55 * unit * across",
            "low0 = under_3 - x0 * slope + foot",
            "low1 = under_3 - x1 * slope + foot",
            "high0 = under_2 - x0 * slope + head",
            "high1 = under_2 - x1 * slope + head",
            "far = -z_front",
            "near_back = -z_back"
        ])
        right = shape.formula_profile((900, 340), {name: at[name] for name in ("x0", "x1", "low0", "low1", "high0", "high1")},
                                      ["x0; low0", "x1; low1", "x1; high1", "x0; high0"])
        mirrored = shape.formula_profile((900, 900), {name: at[name] for name in ("mx0", "mx1", "low0", "low1", "high0", "high1")},
                                         ["mx1; low1", "mx0; low0", "mx0; high0", "mx1; high1"])
        sides = ((right, v["z_front"], v["z_back"]), (mirrored, v["z_front"], v["z_back"]), (right, at["near_back"], at["far"]), (mirrored, at["near_back"], at["far"]))
        for n, (outline, front, back) in enumerate(sides):
            prism = shape.part_node("extrusion", (1400, 340 + 420 * n), {"outline": outline, "front": front, "back": back},
                                    node=each.part if n == 0 else None, axis="z")
            if n > 0:
                shape.link(prism, each.output, "part")
        shape.placed[each.output] = (1760, 340)

    shape.shape_output(
        (2900, 0), (2550, 0), body,
        id="architecture.pediment", kit="architecture", display_name="Pediment",
        description="Classical gable along X on an entablature: raking cornices of three steps over a recessed field, upright eave "
                    "ends, and plumb dentils under the rakes; both faces alike.",
        tags=["obstacle", "gable", "classical", "size:4x0.5"], material_slots=["trim", "wall"], collision="triangle_mesh",
        mirror_planes=["x", "z"], seam_sides=["-y"]
    )
    shape.show_parts(each.node)
    ends = shape.formulas((1700, -700), {"half": sizes["half"]}, ["left = -half", "right = half"], width=300)
    x, y = 2150, 700
    shape.connector((x, y), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((x, y + 210), "start", SIDES["-x"], at=("x", ends["left"]))
    shape.connector((x, y + 420), "end", SIDES["+x"], at=("x", ends["right"]))
    for side in ("+x", "-x"):
        shape.handle(width, side, at=(0.5, 0.07, 0.5))
    for side in ("+z", "-z"):
        shape.handle(depth, side, at=(0.25, 0.06, 0.5))      # on the frame
    return shape


# The bands of the entablature bottom to top, two fasciae and the taenia of the architrave, the frieze, the bed moulding, corona and
# cyma: (top as a share of the height, half depth over half the depth d and the cornice).
ENTABLATURE_BANDS = [("0.15", "half_d - 0.025"), ("0.30", "half_d"), ("0.35", "half_d + 0.02"), ("0.73", "half_d - 0.04"),
                     ("0.79", "half_d + 0.02 + 0.3 * cornice"), ("0.92", "half_d + 0.04 + cornice"), ("1", "half_d + 0.025 + 0.8 * cornice")]
# The end caps of each band, counter-clockwise seen from -X, by corners of the outline: f or b for the +Z or the -Z side, then the number
# from the bottom. A band whose neighbour is narrower is a middle quad and two side pieces, so the caps are their own mirror images.
ENTABLATURE_CAPS = [
    "b0 f0 f1 b1",
    "b1 f1 f3 b3", "f1 f2 f3", "b2 b1 b3",
    "b3 f3 f6 b6", "f3 f4 f5 f6", "b4 b3 b6 b5",
    "b6 f6 f7 b7",
    "b7 f7 f9 b9", "f7 f8 f9", "b8 b7 b9",
    "b9 f9 f12 b12", "f9 f10 f11 f12", "b10 b9 b12 b11",
    "b12 f12 f13 b13"
]


def entablature_rows():
    """The facets of the beam: the two sides' strips band by band, the soffit, the top and the end caps (i 12, the strips' last)."""
    # Point 8 k + 4 s + 2 t + e is of band k, side s (0 is +Z), its bottom or top t and end e of the run.
    start = lambda corner: 8 * (int(corner[1:]) // 2) + 2 * (int(corner[1:]) % 2) + (4 if corner[0] == "b" else 0)
    rows = [
        "int a = 8 * floor(i / 2) + 2 * (i % 2)",            # the corner i of the +Z side at the start, then the next one up
        "int c = 8 * floor((i + 1) / 2) + 2 * ((i + 1) % 2)",
        "bool once = eq(j, 0)",
        "bool last = eq(i, 12)",
        "if once: first_edge a; a + 1; c + 1; c",
        "if once: first_edge a + 5; a + 4; c + 4; c + 5",
        "if once * last: first_edge 4; 5; 1; 0",             # soffit
        f"if once * last: first_edge {start('f13')}; {start('f13') + 1}; {start('b13') + 1}; {start('b13')}"  # top
    ]
    for cap in ENTABLATURE_CAPS:
        corners = [start(corner) for corner in cap.split()]
        # j 0 is the cap at the start, j 1 the one at the end, which runs the other way round.
        points = [f"select(j, {end + 1}, {own})" for own, end in zip(corners, reversed(corners))]
        rows.append("if last: " + "; ".join(points))
    return rows


def author_entablature(editor):
    shape = Shape_author(editor, "Entablature", part="faces")
    shape.image_zoom = 0.35
    length = shape.length((0, 0), "length", "Size along X", 2.0, (0.5, 8.0), (1.0, 4.0, 0.5))
    height = shape.length((0, 420), "height", "Size along Y below the cornice's projection", 0.25, (0.2, 2.5), (0.2, 0.35, 0.01), scale="wall_heights")
    depth = shape.length((0, 840), "depth", "Size along Z of the architrave", 0.5, (0.2, 3.0), (0.3, 0.9, 0.05))
    cornice = shape.length((0, 1260), "cornice", "How far the cornice projects beyond the architrave", 0.15, (0.0, 0.3), (0.05, 0.3, 0.01), scale="meters")
    frieze = shape.choice((0, 1680), "frieze", "Frieze: triglyphs (doric) or plain", ("triglyph", "plain"))
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"length": length, "height": height, "depth": depth, "cornice": cornice, "frieze": ("int", frieze)}, [
        "half_l = length / 2",
        "left = -half_l",
        "half_d = depth / 2",
        "taenia_bottom = 0.30 * height",
        "frieze_bottom = single(0.35) * height",
        "frieze_top = single(0.73) * height",
        "frieze_height = frieze_top - frieze_bottom",
        "frieze_half = half_d - 0.04",
        # single(): a count from a length
        "int bays = clamp(round(single(2 * half_l / single(single(1.6) * frieze_height))), 1, 16)",
        "pitch = 2 * half_l / bays",
        "unit = min(0.6 * frieze_height, 0.4 * pitch) / 5",  # a bar or glyph's width
        "int triglyphs = select(eq(frieze, 0), bays + 1, 0)"
    ], width=520)
    bands = [f"select(eq(band, {k}), {top} * height" for k, (top, _) in enumerate(ENTABLATURE_BANDS[:-1])]
    halves = [f"select(eq(k, {k}), {half}" for k, (_, half) in enumerate(ENTABLATURE_BANDS[:-1])]
    points = shape.formula_points((1000, 0), {"half_l": sizes["half_l"], "half_d": sizes["half_d"], "height": height, "cornice": cornice}, [
        "int k = floor(i / 8)",
        "int side = floor(i / 4) % 2",
        "int upper = floor(i / 2) % 2",
        "int band = k - 1 + upper",                          # the one whose top the point is at; -1 is the ground
        "y = select(lt(band, 0), 0, " + ", ".join(bands) + ", height" + ")" * len(bands) + ")",
        "half = " + ", ".join(halves) + f", {ENTABLATURE_BANDS[-1][1]}" + ")" * len(halves),
        "select(i % 2, half_l, -half_l); y; select(side, -half, half)"
    ], count=56, width=900)
    body = shape.faces((2100, 0), points, {}, entablature_rows(), node=shape.part, count=13, around=2, width=700, map="planar")

    # Triglyphs over every bay's ends and centers, half ones at the piece's ends so joined runs make whole ones; each is three
    # bars with the glyphs between, and a regula under the taenia.
    with shape.for_each((2100, 1500), "Triglyphs", "switch_part", sizes["triglyphs"], bays=("int", sizes["bays"]), half_d=sizes["half_d"],
                        **{name: sizes[name] for name in ("half_l", "pitch", "unit", "frieze_bottom", "frieze_top", "frieze_height", "frieze_half",
                                                          "taenia_bottom")}) as each:
        v = each.inputs
        at = each.formulas([
            "center = (i - 0.5 * bays) * pitch",
            *(row for n, bar in enumerate((-2, 0, 2)) for row in (
                f"low_{n} = max(-half_l, center + ({bar} - 0.5) * unit)",
                f"high_{n} = min(half_l, center + ({bar} + 0.5) * unit)",
                f"int there_{n} = gt(high_{n}, low_{n})"
            )),
            "inner = frieze_half - 0.01",                    # z of the +Z side's members
            "outer = frieze_half + 0.055",                   # from the recessed frieze to just short of the taenia
            "minner = -inner",
            "mouter = -outer",
            "x0 = max(-half_l, center - 2.5 * unit)",
            "x1 = min(half_l, center + 2.5 * unit)",
            "under = taenia_bottom - 0.1 * frieze_height",
            "r0 = half_d - 0.01",
            "r1 = half_d + 0.018",
            "mr0 = -r0",
            "mr1 = -r1"
        ], width=460)
        parts = []
        for side, (back, front, regula_back, regula_front) in enumerate((("inner", "outer", "r0", "r1"), ("mouter", "minner", "mr1", "mr0"))):
            for n in range(3):
                y = 340 + 420 * len(parts)
                box = shape.box((900, y), (at[f"low_{n}"], v["frieze_bottom"], at[back]), (at[f"high_{n}"], v["frieze_top"], at[front]),
                                map_mode="along", map_axis="y")
                index = at[f"there_{n}"]
                parts.append(shape.part_node("switch_part", (1260, y), {"index": index, "option 1": box}, node=each.part if not parts else None))
            parts.append(shape.box((900, 340 + 420 * len(parts)), (at["x0"], at["under"], at[regula_back]),
                                   (at["x1"], v["taenia_bottom"], at[regula_front]), map_mode="along", map_axis="x"))
        for part in parts[1:]:
            shape.link(part, each.output, "part")
        shape.placed[each.output] = (1620, 340)

    shape.shape_output(
        (3300, 0), (2950, 0), body,
        id="architecture.entablature", kit="architecture", display_name="Entablature",
        description="Classical beam run along X resting on column tops: an architrave of two fasciae and a taenia, a frieze of "
                    "triglyphs or plain, and a projecting cornice; half triglyphs at its ends make whole ones where runs join.",
        tags=["obstacle", "beam", "classical", "tiles", "size:2x0.25"], material_slots=["trim"], collision="triangle_mesh",
        mirror_planes=["x", "z"]
    )
    shape.show_parts(each.node)
    ends = shape.formulas((2100, -700), {"half_l": sizes["half_l"]}, ["left = -half_l", "right = half_l"], width=300)
    x, y = 2500, 700
    shape.connector((x, y), "base", SIDES["-y"], up=(0.0, 0.0, 1.0), types=["rail", "generic"])
    shape.connector((x, y + 210), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", height))
    shape.connector((x, y + 420), "start", SIDES["-x"], at=("x", ends["left"]))
    shape.connector((x, y + 630), "end", SIDES["+x"], at=("x", ends["right"]))
    shape.map_property("child.length", length)
    for side in ("+x", "-x"):
        shape.handle(length, side)
    shape.handle(height, "+y", "from_base")
    for side in ("+z", "-z"):
        shape.handle(depth, side, kind="line", at=(0.5, 0.22, 0.5))
    return shape


def by_index(values, index="i"):
    """The formula that gives values[index]; the last one for any index past them."""
    text = values[-1]
    for n in reversed(range(len(values) - 1)):
        text = f"select(eq({index}, {n}), {values[n]}, {text})"
    return text


def stairs_wall_prisms(shape, position, label, count, inputs, rows):
    """The side walls of one place in the order of the parts: each is a solid under its stations' tops with a coping and a string
    course. rows give for the wall i its frame (ox, oz, rx, rz, bx, bz), its sides s0 and s1, its stations (q0, qm, qe and their
    tops h0, hm, he; stations is 3, or 2 without the middle one).

    A wall's texture repeats a whole number of times around its longest ring, and at round sizes one bit decides that number: the
    points and what they follow from are rounded as the float code rounds them (single())."""
    with shape.for_each(position, label, "loft", count, **inputs) as each:
        v = each.inputs
        at = each.formulas(rows + [
            "band = min(single(0.3) * wall, 0.5 * step_rise)",  # the string course's height
            "second_q = select(eq(stations, 3), qm, qe)",    # the station after the first and the one before the end
            "second_h = select(eq(stations, 3), hm, he)",
            "before_q = select(eq(stations, 3), qm, q0)",
            "before_h = select(eq(stations, 3), hm, h0)",
            "reach = single(0.15) * wall",                   # of the coping beyond the solid's sides
            "over = single(0.08) * wall",                    # and of the course
            "cs0 = s0 - reach",
            "cs1 = s1 + reach",
            "ks0 = s0 - over",
            "ks1 = s1 + over"
        ], width=520)
        station = {name: at[name] for name in ("ox", "oz", "rx", "rz", "bx", "bz", "q0", "qm", "qe", "h0", "hm", "he", "second_q", "second_h",
                                               "before_q", "before_h", "band")}
        station.update({name: v[name] for name in ("wall", "wall_height", "step_rise")})
        parts = []
        # The solid; its coping and its course end short of it, moved in along their end stretches.
        for n, (short, sides, low, high) in enumerate((("0", ("s0", "s1"), "0", "h"),
                                                       ("single(0.36) * wall", ("cs0", "cs1"), "h - single(single(0.1) * wall)", "h + single(single(0.3) * wall)"),
                                                       ("single(0.3) * wall", ("ks0", "ks1"), "top - band", "top"))):
            points = shape.formula_points((900, 340 + 900 * n), {**station, "a": at[sides[0]], "b": at[sides[1]]}, [
                f"short = {short}",
                "first = min(short / abs(second_q - q0), 0.4)",
                "final = min(short / abs(before_q - qe), 0.4)",
                "bool head = eq(i, 0)",
                "bool tail = eq(i, n - 1)",
                "q = select(head, q0 + single(first * single(second_q - q0)), select(tail, qe + single(final * single(before_q - qe)), qm))",
                "h = select(head, h0 + single(first * single(second_h - h0)), select(tail, he + single(final * single(before_h - he)), hm))",
                "top = single(single(h - wall_height) - 0.5 * step_rise) + 0.5 * band",  # the course's
                f"low = {low}",
                f"high = {high}",
                "single(ox + a * rx) + q * bx; low; single(oz + a * rz) + q * bz",
                "single(ox + a * rx) + q * bx; high; single(oz + a * rz) + q * bz",
                "single(ox + b * rx) + q * bx; high; single(oz + b * rz) + q * bz",
                "single(ox + b * rx) + q * bx; low; single(oz + b * rz) + q * bz"
            ], count=at["stations"], width=620)
            parts.append(shape.part_node("loft", (1620, 340 + 900 * n), {"points": points}, node=each.part if n == 0 else None, ring_points=4,
                                         map="along", slot=0 if n == 0 else 1))
        for part in parts[1:]:
            shape.link(part, each.output, "part")
        shape.placed[each.output] = (1980, 340)
    return each.node


def stairs_flight(shape, position, label, frame, treads, first_top, base_y, slab_top, turned, sizes, node=None):
    """A flight's stepped block from the ground and its tread slabs. frame is (ox, oz, rx, rz, bx, bz), treads the source of their count,
    turned the source that is 1 where the flight's right runs along z. Returns the block and the slabs."""
    x, y = position
    names = dict(zip(("ox", "oz", "rx", "rz", "bx", "bz"), frame))
    counts = shape.formulas((x, y), {"treads": ("int", treads)}, [
        "int points = select(gt(treads, 0), 4 * treads + 4, 0)",
        "int cells = select(gt(treads, 0), 4 * treads + 2, 0)",
        "int side = 2 * treads + 2",                         # the points of one side
        "int there = gt(treads, 0)"
    ], width=380)
    # The side profile of the block, from the front's foot over every riser's top and tread's end to the back's foot; left, then right.
    points = shape.formula_points((x + 500, y), {**names, "first_top": first_top, "step_rise": sizes["step_rise"], "tread": sizes["tread"],
                                                 "half_w": sizes["body_half"], "treads": ("int", treads)}, [
        "int side = 2 * treads + 2",
        "int k = i % side",
        "int stair = floor((k - 1) / 2)",
        "bool foot = or(eq(k, 0), eq(k, side - 1))",
        "s = select(lt(i, side), -half_w, half_w)",
        "y = select(foot, 0, first_top + step_rise * stair)",
        "q = select(eq(k, 0), 0, select(eq(k, side - 1), -tread * treads, -tread * (stair + (k - 1) % 2)))",
        "ox + s * rx + q * bx; y; oz + s * rz + q * bz"
    ], count=counts["points"], width=620)
    body = shape.faces((x + 1200, y), points, {"treads": ("int", treads), "c": ("int", counts["side"])}, [
        "int apex = c - 1",                                  # the back's foot, which fans cover the stepped sides from
        "bool once = eq(j, 0)",
        "bool fan = lt(i, 2 * treads)",
        "if fan: apex + j * c; select(j, i + 1 + c, i); select(j, i + c, i + 1)",
        "int rung = i - 2 * treads",                            # the risers and treads
        "if once * ge(rung, 0) * lt(rung, 2 * treads): rung; rung + c; rung + 1 + c; rung + 1",
        "if once * eq(rung, 2 * treads): apex; apex - 1; apex - 1 + c; apex + c",
        "if once * eq(rung, 2 * treads + 1): 0; apex; apex + c; c"
    ], count=counts["cells"], around=2, width=620, map="planar")
    block = shape.part_node("switch_part", (x + 1900, y), {"index": counts["there"], "option 1": body}, node=node)

    with shape.for_each((x + 1200, y + 700), label, "switch_part", treads, treads=("int", treads), slab_top=("int", slab_top), turned=("int", turned),
                        base_y=base_y, **names, **{name: sizes[name] for name in ("step_rise", "tread", "slab", "nosing", "tread_half")}) as each:
        v = each.inputs
        at = each.formulas([
            "high = base_y + step_rise * (i + 1)",
            "low = high - slab",
            "front = -tread * i + nosing",
            "bool last = and(slab_top, eq(i + 1, treads))",  # it ends just inside the back; the others reach under the next riser
            "back = -tread * (i + 1) + select(last, 0.15, -0.4) * nosing",
            "xa = ox - tread_half * rx + front * bx",
            "xb = ox + tread_half * rx + back * bx",
            "za = oz - tread_half * rz + front * bz",
            "zb = oz + tread_half * rz + back * bz",
            "x0 = min(xa, xb)", "x1 = max(xa, xb)", "z0 = min(za, zb)", "z1 = max(za, zb)",
            "int along_z = turned"
        ], width=460)
        along_x = shape.box((900, 340), (at["x0"], at["low"], at["z0"]), (at["x1"], at["high"], at["z1"]), map_mode="along", map_axis="x", slot=1)
        along_z = shape.box((900, 900), (at["x0"], at["low"], at["z0"]), (at["x1"], at["high"], at["z1"]), map_mode="along", map_axis="z", slot=1)
        shape.part_node("switch_part", (1260, 340), {"index": at["along_z"], "option 0": along_x, "option 1": along_z}, node=each.part)
        shape.placed[each.output] = (1620, 340)
    return block, each.node


def author_stairs_with_walls(editor):
    shape = Shape_author(editor, "Stairs with side walls", part="switch_part")
    shape.image_zoom = 0.2
    form = shape.choice((0, 0), "form", "One flight, a quarter turn or a half turn at a landing", ("walled", "l_landing", "u_landing"))
    rise = shape.length((0, 420), "rise", "Total height climbed", 1.0, (0.2, 12.0), (0.25, 1.5, 0.05), scale="wall_heights")
    width = shape.length((0, 840), "width", "Clear width between the walls", 1.2, (0.3, 8.0), (1.0, 2.0, 0.1), scale="meters")
    limit = shape.input((0, 1260), name="step_rise_limit", type="float", default=0.2, description="Highest allowed single step", unit="m",
                        min=0.05, max=1.0, default_scale="meters")
    wall_height = shape.length((0, 1680), "wall_height", "Height of the walls above the steps' edges", 0.9, (0.05, 1.5), (0.3, 1.1, 0.1), scale="meters")
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"form_in": ("int", form), "rise": rise, "width": width, "limit": limit, "wall_height": wall_height}, [
        # single(): a count from a length
        "int counted = max(1, ceil(single(single(rise / limit) - single(1e-4))))",
        "int steps = min(counted, 64)",
        "int form = select(lt(steps, 2), 0, form_in)",       # a landing needs a step on each side
        "bool walled = eq(form, 0)",
        "bool landed = not(walled)",
        "bool u_form = eq(form, 2)",
        "int first = select(walled, steps, floor(steps / 2))",  # risers up to the landing
        "int second = steps - first",
        "step_rise = rise / steps",
        "tread = 1.5 * step_rise",
        "half_w = width / 2",
        "wall = clamp(single(0.15) * width, 0.1, 0.35)",  # thickness of the side walls; single() as the walls'
        "slab = min(0.05, 0.3 * step_rise)",                 # thickness of a tread slab
        "nosing = min(0.03, 0.15 * tread)",
        "body_half = half_w + 0.5 * wall",
        "tread_half = half_w + 0.2 * wall",
        "side = half_w + 0.5 * wall",                        # a wall's center line
        "landing_y = step_rise * first",
        "landing_z = -tread * (first - 1)",                  # the landing's front edge
        "spread = single(1.6) * wall",
        "second_x = width + spread",                         # u: the second flight's center line
        "run_2 = tread * second",
        # The middle of the steps' and the landing's footprint; the first riser's foot is this far from the origin.
        "center_x = select(walled, 0, select(u_form, 0.5 * second_x, 0.5 * tread * second))",
        "center_z = select(walled, -0.5 * tread * steps, select(u_form, landing_z + 0.5 * single(run_2 - width), 0.5 * (landing_z - width)))",
        "ox = -center_x",
        "oz = -center_z"
    ], width=900)
    sizes["width"] = width
    frames = shape.formulas((340, 1600), {name: sizes[name] for name in ("ox", "oz", "center_x", "center_z", "half_w", "width", "wall", "tread", "landing_z", "second_x")} |
                            {"u_form": ("bool", sizes["u_form"]), "walled": ("bool", sizes["walled"]), "first": ("int", sizes["first"]),
                             "second": ("int", sizes["second"]), "step_rise": sizes["step_rise"], "rise": rise}, [
        "one = 1",
        "zero = 0",
        "minus = -1",
        # The second flight's frame: toward +X from the landing's right edge, or back toward +Z from its front edge.
        "ox2 = select(u_form, second_x, 0.5 * width) - center_x",
        "oz2 = select(u_form, landing_z, single(landing_z - 0.5 * width)) - center_z",
        "rx2 = select(u_form, -1, 0)",
        "rz2 = select(u_form, 0, 1)",
        "bx2 = select(u_form, 0, -1)",
        "bz2 = select(u_form, -1, 0)",
        "int turned = not(u_form)",                          # the second flight's right runs along z
        "int treads_1 = select(walled, first, first - 1)",   # the first flight's last riser is the landing's front
        "int treads_2 = select(walled, 0, second)",
        "int slab_1 = walled",
        "int slab_2 = 1",
        "int never = 0",
        "int walls = 2",                                     # of a flight
        "base_2 = step_rise * first",
        "top_1 = step_rise - 0.5 * min(0.05, 0.3 * step_rise)",
        "top_2 = base_2 + top_1",
        "vec3 bottom = ox; 0; oz",
        "vec3 top = select(walled, ox, ox2 - tread * second * bx2); rise; select(walled, oz - tread * first, oz2 - tread * second * bz2)",
        "vec3 bottom_out = 0; 0; 1",
        "vec3 top_out = select(walled, 0, -bx2); 0; select(walled, -1, -bz2)"
    ], width=900)

    frame_1 = (sizes["ox"], sizes["oz"], frames["one"], frames["zero"], frames["zero"], frames["one"])
    frame_2 = tuple(frames[name] for name in ("ox2", "oz2", "rx2", "rz2", "bx2", "bz2"))
    block_1, slabs_1 = stairs_flight(shape, (1400, 0), "Treads", frame_1, frames["treads_1"], frames["top_1"], frames["zero"], frames["slab_1"],
                                     frames["never"], sizes, node=shape.part)

    lap_rows = ["lap = single(0.18) * wall", "level = landing_y + wall_height"]  # a wall reaches into a landing's pier; the landing walls' top
    wall_inputs = {name: sizes[name] for name in ("wall", "step_rise", "tread", "half_w")} | {"wall_height": wall_height}

    def flight_rows(frame_rows, steps, base, slab_top, lead):
        """The stations of a flight's two walls: from the lead before the first riser on the steps' slope, over the last riser,
        and level to the end of a top tread or a little onto the landing."""
        return lap_rows[:1] + frame_rows + [
            f"last = -tread * ({steps} - 1)",
            f"slope = select(ge({steps}, 2), step_rise / tread, 0)",
            f"int stations = select(ge({steps}, 2), 3, 2)",
            f"q0 = {lead}",
            f"h0 = single(single({base} + step_rise) + wall_height) - single(slope * q0)",
            "qm = last",
            f"hm = single({base} + single(step_rise * {steps})) + wall_height",
            f"qe = select({slab_top}, last - tread, last - lap)",
            "he = hm",
            "s0 = select(eq(i, 0), -(half_w + wall), half_w)",
            "s1 = select(eq(i, 0), -half_w, half_w + wall)"
        ]

    walls_1 = stairs_wall_prisms(shape, (4200, 0), "Walls of the first flight", frames["walls"], {
        **wall_inputs, "first": ("int", sizes["first"]), "walled": ("int", sizes["walled"]), "ox_world": sizes["ox"], "oz_world": sizes["oz"]
    }, flight_rows(["ox = ox_world", "oz = oz_world", "rx = 1", "rz = 0", "bx = 0", "bz = 1"], "first", "0", "walled", "0"))

    landed = {name: sizes[name] for name in ("half_w", "wall", "width", "slab", "nosing", "landing_y", "landing_z", "second_x", "ox", "oz")}
    landing = shape.formulas((1400, 2600), landed | {"u_form": ("bool", sizes["u_form"])}, [
        "right = select(u_form, second_x + half_w, half_w)",  # the landing's right edge
        "x0 = ox - (half_w + 0.45 * wall)",
        "x1 = ox + right + 0.45 * wall",
        "z0 = oz + landing_z - width - 0.45 * wall",
        "z1 = oz + landing_z",
        "high = landing_y - 0.45 * slab",
        "tx0 = ox - (half_w + 0.2 * wall)",
        "tx1 = ox + right + 0.25 * wall",
        "tz0 = oz + landing_z - width - 0.2 * wall",
        "tz1 = oz + landing_z + nosing",
        "low = landing_y - slab"
    ], width=460)
    stone = shape.box((2100, 2600), (landing["x0"], 0.0, landing["z0"]), (landing["x1"], landing["high"], landing["z1"]))
    stone = shape.part_node("switch_part", (2460, 2600), {"index": sizes["landed"], "option 1": stone})
    trim = shape.box((2100, 3100), (landing["tx0"], landing["low"], landing["tz0"]), (landing["tx1"], sizes["landing_y"], landing["tz1"]), slot=1)
    trim = shape.part_node("switch_part", (2460, 3100), {"index": sizes["landed"], "option 1": trim})

    block_2, slabs_2 = stairs_flight(shape, (1400, 3600), "Treads of the second flight", frame_2, frames["treads_2"], frames["top_2"], frames["base_2"],
                                     frames["slab_2"], frames["turned"], sizes)

    second_frame = {name: frames[name] for name in ("ox2", "oz2", "rx2", "rz2", "bx2", "bz2")}
    walls_2 = stairs_wall_prisms(shape, (4200, 700), "Walls of the second flight", frames["walls"], {
        **wall_inputs, "second": ("int", sizes["second"]), "base_2": frames["base_2"], **second_frame
    }, flight_rows(["ox = ox2", "oz = oz2", "rx = rx2", "rz = rz2", "bx = bx2", "bz = bz2"], "second", "base_2", "1", "single(0.6) * lap"))
    second_walls = shape.part_node("switch_part", (4600, 700), {"index": sizes["landed"], "option 1": walls_2})

    landing_counts = shape.formulas((3600, 1400), {"walled": ("bool", sizes["walled"]), "u_form": ("bool", sizes["u_form"])},
                                    ["int walls = select(walled, 0, select(u_form, 3, 2))"], width=380)
    # The landing's walls start and end inside the piers: the west one, a u's back wall toward +X, and the right one, an l's back
    # wall or the one forward to a u's second flight.
    walls_l = stairs_wall_prisms(shape, (4200, 1400), "Walls of the landing", landing_counts["walls"], {
        **wall_inputs, "ox_world": sizes["ox"], "oz_world": sizes["oz"], **{name: sizes[name] for name in ("landing_y", "landing_z", "second_x", "width", "center_x", "center_z", "side")},
        "u_form": ("int", sizes["u_form"]), **second_frame
    }, lap_rows + [
        "bool west = eq(i, 0)",
        "bool north = and(u_form, eq(i, 1))",
        "back = single(landing_z - width) - 0.5 * wall",     # the back wall's center line
        "right = second_x + half_w",
        "ox = select(west, ox_world, select(north, -center_x, ox2))",
        "oz = select(west, oz_world, select(north, back - center_z, oz2))",
        "rx = select(west, 1, select(north, 0, rx2))",
        "rz = select(west, 0, select(north, 1, rz2))",
        "bx = select(west, 0, select(north, -1, bx2))",
        "bz = select(west, 1, select(north, 0, bz2))",
        "s0 = select(north, -0.5 * wall, -(half_w + wall))",
        "s1 = select(north, 0.5 * wall, -half_w)",
        "q0 = select(west, landing_z + lap, select(north, side, width + 0.5 * wall))",
        "qe = select(west, back, select(north, -(right + 0.5 * wall), -lap))",
        "qm = 0",
        "h0 = level",
        "hm = level",
        "he = level",
        "int stations = 2"
    ])

    # The piers, each (frame, s, q, top, half width in wall thicknesses); a flight of one riser has none at its foot.
    walled_piers = [("0", "-side", "0", "foot", "0.72"), ("0", "-side", "end_1", "crown", "0.76"),
                    ("0", "side", "0", "foot", "0.72"), ("0", "side", "end_1", "crown", "0.76")]
    shared = [("0", "-side", "0", "foot", "0.72"), ("0", "side", "0", "foot", "0.72"), ("0", "-side", "landing_z", "level", "0.70"),
              ("0", "-side", "back", "level", "0.78")]
    ends = [("1", "-side", "end_2", "crown", "0.76"), ("1", "side", "end_2", "crown", "0.76")]
    l_piers = shared + [("0", "half_w", "back", "high", "0.74"), ("0", "side", "landing_z + 0.5 * wall", "high", "0.80")] + ends
    u_piers = shared + [("0", "right + 0.5 * wall", "back", "level", "0.74"), ("0", "right + 0.5 * wall", "landing_z", "high", "0.71"),
                        ("0", "half_w + 0.8 * wall", "landing_z", "high", "1")] + ends
    pier_counts = shape.formulas((3600, 2100), {"walled": ("bool", sizes["walled"]), "u_form": ("bool", sizes["u_form"]), "first": ("int", sizes["first"])}, [
        "int skip = select(not(walled) * lt(first, 2), 2, 0)",
        "int piers = select(walled, 4, select(u_form, 9, 8) - skip)"
    ], width=380)
    with shape.for_each((4200, 2100), "Piers", "box", pier_counts["piers"], skip=("int", pier_counts["skip"]), form=("int", sizes["form"]),
                        steps=("int", sizes["steps"]), second=("int", sizes["second"]), rise=rise, wall_height=wall_height,
                        **{name: sizes[name] for name in ("wall", "step_rise", "tread", "half_w", "side", "width", "landing_y", "landing_z", "second_x", "ox", "oz")},
                        **{name: frames[name] for name in ("ox2", "oz2", "rx2", "rz2", "bx2", "bz2")}) as each:
        v = each.inputs
        at = each.formulas([
            "int k = i + skip",
            "back = landing_z - width - 0.5 * wall",
            "right = second_x + half_w",
            "foot = step_rise + wall_height",                # a wall's top over the first riser
            "level = landing_y + wall_height",               # the landing walls' top
            "high = level + step_rise",                      # the second flight's walls at its foot
            "crown = rise + wall_height",
            "end_1 = single(-tread * steps) + single(single(0.76) * wall)",
            "end_2 = single(-tread * second) + single(single(0.76) * wall)",
            *(f"{name} = select(eq(form, 0), {by_index([p[n] for p in walled_piers], 'k')}, select(eq(form, 1), {by_index([p[n] for p in l_piers], 'k')}, "
              f"{by_index([p[n] for p in u_piers], 'k')}))" for n, name in enumerate(("frame", "s", "q", "top", "size"))),
            # The box between two corners of the frame, rounded as the float code rounds them: one bit moves a piece's bounds.
            "half = size * wall",
            "over = single(0.12) * wall",
            "head = top + 0.5 * wall",
            "low = head - single(single(0.1) * wall)",
            "cap = head + single(single(0.3) * wall)",
            "sa = s - half", "sb = s + half", "qa = q - half", "qb = q + half",
            "ta = sa - over", "tb = sb + over", "ua = qa - over", "ub = qb + over",
        ], width=900)
        corners = shape.formulas((900, 340), {name: at[name] for name in ("sa", "sb", "qa", "qb", "ta", "tb", "ua", "ub")} |
                                 {"frame": at["frame"]} | {name: v[name] for name in ("ox", "oz", "ox2", "oz2", "rx2", "rz2", "bx2", "bz2")}, [
            "bool own = eq(frame, 0)",
            "px = select(own, ox, ox2)", "pz = select(own, oz, oz2)",
            "rx = select(own, 1, rx2)", "rz = select(own, 0, rz2)", "bx = select(own, 0, bx2)", "bz = select(own, 1, bz2)",
            *(f"{n}{corner} = single(p{axis} + single({s_} * r{axis})) + single({q_} * b{axis})"
              for name, s_a, s_b, q_a, q_b in (("", "sa", "sb", "qa", "qb"), ("t", "ta", "tb", "ua", "ub"))
              for corner, s_, q_ in (("a", s_a, q_a), ("b", s_b, q_b)) for axis, n in (("x", name + "x"), ("z", name + "z"))),
            "x0 = min(xa, xb)", "x1 = max(xa, xb)", "z0 = min(za, zb)", "z1 = max(za, zb)",
            "tx0 = min(txa, txb)", "tx1 = max(txa, txb)", "tz0 = min(tza, tzb)", "tz1 = max(tza, tzb)",
        ], width=900)
        shape.box((1400, 340), (corners["x0"], 0.0, corners["z0"]), (corners["x1"], at["head"], corners["z1"]), node=each.part, map_mode="along", map_axis="y")
        cap = shape.box((1400, 900), (corners["tx0"], at["low"], corners["tz0"]), (corners["tx1"], at["cap"], corners["tz1"]), slot=1)
        shape.link(cap, each.output, "part")
        shape.placed[each.output] = (1760, 340)
    piers = each.node

    shape.shape_output(
        (6000, 0), (5650, 0), block_1,
        id="architecture.stairs", kit="architecture", display_name="Stairs with side walls",
        description="Stone stairs between side walls: steps under tread slabs with a nosing (slot trim), walls that follow the "
                    "flight under a coping, and a pier with a cap at every wall end. Walled: one straight flight rising toward -Z. "
                    "L landing: half the steps up to a square landing, the rest to the right of it. U landing: the second flight "
                    "comes back beside the first. Steps follow the rules of the straight stairs.",
        tags=["walkable", "stairs", "size:1xNx1"], material_slots=["stone", "trim"], collision="triangle_mesh",
        origin_rule="base_contains_origin"
    )
    shape.show_parts(slabs_1, walls_1, stone, trim, block_2, slabs_2, second_walls, walls_l, piers)

    x, y = 5200, 1400
    for n, (name, at_, out) in enumerate((("bottom", "bottom", "bottom_out"), ("top", "top", "top_out"))):
        connector = shape.connector((x, y + 210 * n), name, SIDES["+z"], at=("position", frames[at_]))
        shape.link(frames[out], connector, "outward")
    shape.connector((x, y + 420), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.check((5200, 2400), "combination", "greater", "'rise' {c} m over 'step_rise_limit' {d} m makes {a:0} steps, more than {b:0}",
                sizes["counted"], 64.0, rise, limit)
    one_step = shape.check((5200, 2700), "combination", "less", "a landing needs a step on each side, 'rise' {c} m makes one step", sizes["counted"], 2.0, rise)
    is_landing = shape.formulas((4800, 2700), {"form": ("int", form)}, ["bool landing = gt(form, 0)"], width=300)
    shape.link(is_landing["landing"], one_step, "only if")
    walk = shape.formulas((4800, 3000), {"rise": rise, "counted": ("int", sizes["counted"])}, [
        "step_rise = rise / counted",
        "tread = 1.5 * step_rise",
        "slope = atan2(step_rise, tread) * 180 / pi"  # degrees
    ], width=620)
    agent = shape.add("agent", (4800, 3400))
    shape.check((5200, 3000), "walkability", "greater", "step rise {a} m is higher than the agent's climb {b} m", walk["step_rise"], (agent, "max climb"))
    shape.check((5200, 3300), "walkability", "greater", "slope {a:2} degrees is steeper than the agent's {b:2} degrees", walk["slope"], (agent, "max slope"))
    shape.check((5200, 3600), "walkability", "less", "'width' {a} m is narrower than the agent's {b} m", width, (agent, CLEAR_WIDTH))
    shape.from_base_handle(rise, "+y", at=(0.5, 0.5, 0.03), only_if=(form, ["walled"]))
    shape.from_base_handle(rise, "+y", at=(0.97, 0.5, 0.15), only_if=(form, ["l_landing"]))        # on the last tread
    shape.from_base_handle(rise, "+y", at=((0.62, width), 0.5, 0.97), only_if=(form, ["u_landing"]))
    for side in ("+x", "-x"):
        shape.handle(width, side, "proportional", only_if=(form, ["walled", "u_landing"]))
    return shape


def author_arch(editor):
    shape = Shape_author(editor, "Arch", part="weld")
    shape.image_zoom = 0.3
    span = shape.length((0, 0), "span", "Clear width of the opening at the base", 2.0, (0.3, 32.0), (2.0, 4.0, 0.25))
    rise = shape.length((0, 420), "rise", "Clear height of the opening", 0.8, (0.2, 32.0), (0.8, 1.2, 0.05), scale="wall_heights")
    depth = shape.length((0, 840), "depth", "Size along Z", 0.5, (0.05, 16.0), (0.3, 1.0, 0.05))
    thickness = shape.length((0, 1260), "thickness", "Thickness of the ring", 0.3, (0.05, 8.0), (0.2, 0.5, 0.05), scale="meters")
    segments = shape.input((0, 1680), name="segments", type="int", default=12, description="Segments along the curve", unit="count", min=2, max=48)
    shape.seed((-300, 0))

    # The stones: a springer at each foot, voussoirs that lie back, the keystone. A segment is fpu fine steps of the angle from a
    # foot to the crown; joints are 2 fpu apart from the springer's end.
    sizes = shape.formulas((340, 0), {"span": span, "rise": rise, "depth": depth, "thickness": thickness, "segments": ("int", segments)}, [
        "half_span = 0.5 * span",
        "half_depth = 0.5 * depth",
        "recess = 0.05 * thickness",                    # the voussoirs' intrados outside the opening's curve
        "drop = 0.16 * thickness",                      # their extrados inside the envelope
        "inset = min(0.16 * half_depth, 0.5 * thickness)",
        "groove = min(0.09 * thickness, 0.24 * half_depth)",
        "int fpu = max(1, floor((15 + segments) / segments))",
        "int rest = segments - 1",
        "int springer = select(eq(rest, 1), 1, select(eq(rest % 2, 0), 2, 3))",  # in half segments
        "int v = (rest - springer) / 2",                # voussoirs of a half
        "int fc = segments * fpu",                      # fine steps to the crown
        "fine = 0.5 * single(pi) / fc",
        "int j0 = springer * fpu",
        "int period = 2 * fpu",
        "int n0 = 3 * (fc + 1)",                        # section slots of the right half: three to a fine step
        "int slots = 3 * (2 * fc + 1)",
        "int cells = 2 * slots",
        "int sum_count = n0 + slots",
        "int foot_slot = gt(v, 0)",
        "int last_point = 8 * (slots - 1)",
        "end_x = half_span + thickness",
        "start_x = -end_x",
        "top_y = rise + thickness"
    ], width=620)

    # Section slot g: the right half from the foot by fine step and part, then the left half from the crown. A joint between
    # unlike stones is a step (two sections), one between like stones a groove (three, the middle one cut back).
    # single(): a step is a face 0.05 of the thickness high, whose planar map turns one bit of a point into 1e-4 of a tile.
    decode = [
        "bool right = lt(g, n0)",
        "int f = select(right, floor(g / 3), fc - 1 - floor((g - n0) / 3))",
        "int sub = select(right, g % 3, 2 - (g - n0) % 3)",
        "int jm = floor((f - j0) / period)",
        "bool joint = and(and(ge(f, j0), eq((f - j0) % period, 0)), lt(f, fc))",
        "bool jstep = and(joint, and(gt(v, 0), or(eq(jm, 0), eq(jm, v))))"
    ]
    geometry = decode + [
        "int k = select(gt(f, j0), floor((f - j0 - 1) / period) + 1, 0)",   # stones before the step
        "int stone = select(joint, jm + jstep * sub, k)",
        "bool back = and(ge(stone, 1), le(stone, v))",                       # a voussoir
        "bool cut = and(joint, and(not(jstep), eq(sub, 1)))",
        "at = fine * f",
        "c0 = select(eq(f, fc), 0, cos(at))",
        "s0 = sin(at)",
        "speed = sqrt(half_span * half_span * s0 * s0 + rise * rise * c0 * c0)",
        "delta = min(0.6 * groove / speed, 0.4 * fine)",
        "turn = select(and(joint, not(jstep)), sub - 1, 0) * delta",
        "angle = at + turn",
        "c = select(eq(turn, 0), c0, cos(angle))",
        "s = select(eq(turn, 0), s0, sin(angle))",
        "io = back * recess + cut * groove",
        "oo = thickness - back * drop - cut * groove",
        "hd = single(half_depth - back * inset) - cut * groove",
        "nx = rise * c",
        "ny = half_span * s",
        "inv = 1 / single(sqrt(single(single(nx * nx) + single(ny * ny))))",
        "mirror = select(right, 1, -1)",
        "ix = mirror * (single(half_span * c) + io * nx * inv)",
        "iy = single(rise * s) + io * ny * inv",
        "ox = mirror * (single(half_span * c) + single(oo * single(nx * inv)))",
        "oy = single(rise * s) + single(oo * single(ny * inv))"
    ]
    shared = {"rise": rise, **sizes.take("half_span", "half_depth", "recess", "drop", "inset", "groove", "fine", v="int", fc="int", j0="int",
                                         period="int", n0="int"), "thickness": thickness}

    # Eight points to a section, one for each face's own use of a corner: intrados IF IB, front OF IF, back IB OB, extrados OF OB.
    # The weld makes them the four corners, in the order IF IB OF OB.
    points = shape.formula_points((1100, 0), shared, ["int g = i"] + geometry + [
        "ix; iy; hd", "ix; iy; -hd", "ox; oy; hd", "ix; iy; hd", "ix; iy; -hd", "ox; oy; -hd", "ox; oy; hd", "ox; oy; -hd"
    ], count=sizes["slots"], width=1300)

    # The texture: s along the face's measured edge, summed from the right foot through the sections that are there (a first run
    # over the right half sums the half length, which the back face measures from), t across.
    texture = shape.formula_points((1100, 1600), {**shared, "slots": ("int", sizes["slots"])}, [
        "bool summing = lt(i, n0)",
        "int g = select(summing, i, i - n0)"
    ] + geometry + [
        "bool present = lt(sub, 1 + joint * (2 - jstep))",
        "bool restart = or(eq(i, 0), eq(i, n0))",
        "d_in = sqrt((ix - last_in.x) * (ix - last_in.x) + (iy - last_in.y) * (iy - last_in.y) + (hd - last_in.z) * (hd - last_in.z))",
        "d_out = sqrt((ox - last_out.x) * (ox - last_out.x) + (oy - last_out.y) * (oy - last_out.y) + (hd - last_out.z) * (hd - last_out.z))",
        "si = select(restart, 0, si + select(present, d_in, 0))",
        "so = select(restart, 0, so + select(present, d_out, 0))",
        "vec3 last_in = select(present, ix, last_in.x); select(present, iy, last_in.y); select(present, hd, last_in.z)",
        "vec3 last_out = select(present, ox, last_out.x); select(present, oy, last_out.y); select(present, hd, last_out.z)",
        "half = select(and(summing, eq(g, 3 * fc)), so, half)",
        "if not(summing): si; half_depth + hd; 0",
        "if not(summing): si; half_depth - hd; 0",
        "if not(summing): so; oo; 0",
        "if not(summing): so; io; 0",
        "if not(summing): 2 * half - so; io; 0",
        "if not(summing): 2 * half - so; oo; 0",
        "if not(summing): so; half_depth - hd; 0",
        "if not(summing): so; half_depth + hd; 0"
    ], count=sizes["sum_count"], width=1300)

    # A cell runs from section slot g to the next section that is there.
    cell = ["int face = floor(i / slots)", "int g = i % slots"] + decode + [
        "int parts = 1 + joint * (2 - jstep)",
        "int jm_low = floor((f - 1 - j0) / period)",
        "int parts_low = 1 + and(ge(f - 1, j0), eq((f - 1 - j0) % period, 0)) * (2 - and(gt(v, 0), or(eq(jm_low, 0), eq(jm_low, v))))",
        "int jm_top = floor((fc - 1 - j0) / period)",
        "int parts_top = 1 + and(ge(fc - 1, j0), eq((fc - 1 - j0) % period, 0)) * (2 - and(gt(v, 0), or(eq(jm_top, 0), eq(jm_top, v))))",
        "int to = select(right, select(lt(sub, parts - 1), g + 1, select(lt(f, fc), 3 * f + 3, n0 + 3 - parts_top)), select(gt(sub, 0), g + 1, n0 + 3 * (fc - f) + 3 - parts_low))",
        "bool cell = and(lt(sub, parts), lt(g, slots - 1))",
        "bool inner = select(right, lt(sub, parts - 1), gt(sub, 0))",     # both sections of one joint
        "bool stepped = and(inner, jstep)",
        "bool grooved = and(inner, not(jstep))",
        # The accent slot: the keystone, and the springers where voussoirs lie between (else the springers are the ring).
        "int between = select(right, select(ge(f, j0), floor((f - j0) / period) + 1, 0), select(gt(f, j0), floor((f - j0 - 1) / period) + 1, 0))",
        "int low = select(right, sub, sub - 1)",
        "int stone = select(stepped, jm, select(grooved, jm + low, between))",
        "bool accent = or(gt(stone, v), and(eq(stone, 0), gt(v, 0)))",
        "bool accent_next = or(gt(jm + 1, v), and(eq(jm + 1, 0), gt(v, 0)))",
        "int slot_of = select(stepped, or(accent, accent_next), accent)",
        "int a = 8 * g",
        "int b = 8 * to"
    ]
    numbers = {"slots": ("int", sizes["slots"]), **sizes.take(v="int", fc="int", j0="int", period="int", n0="int")}
    # Intrados, then extrados.
    round_faces = shape.faces((2700, 0), points, numbers, cell + [
        "int o0 = select(face, 7, 0)",
        "int o1 = select(face, 6, 1)",
        "if and(cell, not(stepped)): slot slot_of: a + o0; b + o0; b + o1; a + o1",
        "if and(cell, stepped): slot slot_of: planar a + o0; b + o0; b + o1; a + o1",
        "if cell: hard a + o0; b + o0",                        # the arrises
        "if cell: hard a + o1; b + o1",
        "if and(cell, inner): hard a + o0; a + o1",            # the creases across the faces at grooves and steps
        "if and(cell, inner): hard b + o0; b + o1"
    ], count=sizes["cells"], width=1500, map="given", edges="named", links={"texture points": texture})
    # Front, then back; a groove's wall on them is not flat: two triangles from the joint's inner corner.
    side_faces = shape.faces((2700, 1600), points, numbers, cell + [
        "int o0 = 2 + 2 * face",
        "int o1 = 3 + 2 * face",
        "bool first = eq(sub, 1)",                           # the cell starts at the cut section
        "if and(cell, not(inner)): slot slot_of: a + o0; b + o0; b + o1; a + o1",
        "if and(cell, stepped): slot slot_of: planar a + o0; b + o0; b + o1; a + o1",
        "if and(cell, grooved): slot slot_of: select(face, a + 4, a + 3); select(face, select(first, b + 5, b + 4), a + 2); select(face, a + 5, select(first, b + 2, b + 3))",
        "if and(cell, grooved): slot slot_of: select(face, select(first, a + 4, a + 5), select(first, a + 3, a + 2)); select(face, b + 4, b + 2); select(face, b + 5, b + 3)",
        "if and(cell, inner): hard a + o0; a + o1",
        "if and(cell, inner): hard b + o0; b + o1"
    ], count=sizes["cells"], width=1500, map="given", edges="named", links={"texture points": texture})
    # The feet, with their edges.
    feet = shape.faces((2700, 3200), points, {"foot_slot": ("int", sizes["foot_slot"]), "l": ("int", sizes["last_point"])}, [
        "slot foot_slot: 0; 1; 7; 6",
        "slot foot_slot: l + 6; l + 7; l + 1; l",
        "hard 0; 1; 7; 6; 0",
        "hard l; l + 1; l + 7; l + 6; l"
    ], count=1, width=500, map="planar", edges="named")
    shape.weld((3900, 0), round_faces, side_faces, feet, node=shape.part, edges="named")

    # The narrowest of the opening up to the agent's head, over the segments of the curve on the +X side.
    agent = shape.add("agent", (3900, 900))
    opening = shape.formulas((4200, 900), {"span": span, "rise": rise, "segments": ("int", segments), "h": (agent, CLEAR_HEIGHT)}, [
        "a = 0.5 * span",
        "int last = floor(segments / 2)",
        "top = rise * sin(pi * last / segments)",
        "int i0 = clamp(ceil(atan2(h, sqrt(max(rise * rise - h * h, 0))) * segments / pi) - 1, 0, last)",
        "x0 = a * select(eq(2 * i0, segments), 0, cos(pi * i0 / segments))",
        "y0 = rise * select(eq(i0, 0), 0, sin(pi * i0 / segments))",
        "x1 = a * select(eq(2 * (i0 + 1), segments), 0, cos(pi * (i0 + 1) / segments))",
        "y1 = rise * sin(pi * (i0 + 1) / segments)",
        "t = select(gt(y1, y0), (h - y0) / (y1 - y0), 0)",
        "clear = 2 * max(0, x0 + t * (x1 - x0))",
        "width = select(and(gt(x0, 0), le(h, top)), clear, 0)"
    ], width=600)

    shape.shape_output((5200, 0), (4850, 0), shape.part,
        id="architecture.arch", kit="architecture", display_name="Arch",
        description="Free-standing arch ring across X with a half-elliptic opening of the span and rise, standing on its two feet; "
                    "its faces point toward +Z and -Z.",
        tags=["obstacle", "opening", "arch", "size:2x1"], material_slots=["trim", "stone"], normal_style="smooth_with_hard_edges",
        hard_edge_angle=45.0, default_shading="smooth", collision="triangle_mesh", mirror_planes=["x", "z"])
    shape.connector((4850, 700), "start", SIDES["-x"], at=("x", sizes["start_x"]))
    shape.connector((4850, 910), "end", SIDES["+x"], at=("x", sizes["end_x"]))
    shape.connector((4850, 1120), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((4850, 1330), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", sizes["top_y"]))
    shape.check((5200, 900), "walkability", "less", "opening width {a} m is narrower than the agent's {b} m", opening["width"], (agent, CLEAR_WIDTH))
    shape.check((5200, 1200), "walkability", "less", "opening height {a} m is lower than the agent's {b} m", rise, (agent, CLEAR_HEIGHT))
    for side in ("+x", "-x"):
        shape.handle(span, side, kind="line", at=(0.5, 0.0, 1.0))
    shape.from_base_handle(rise, "+y", at=(0.5, 0.5, 1.0))
    shape.from_base_handle(thickness, "+y", at=(0.5, 0.5, 1.0), starts_at=rise)
    for side in ("+z", "-z"):
        shape.handle(depth, side, at=(0.05, 0.1, 0.5))            # on a foot
    return shape


def author_spiral_stairs(editor):
    shape = Shape_author(editor, "Spiral stairs", part="prism")
    shape.image_zoom = 0.4
    rise = shape.length((0, 0), "rise", "Total height climbed", 1.0, (0.2, 12.0), (0.5, 1.5, 0.05), scale="wall_heights")
    radius = shape.length((0, 420), "radius", "Radius of the steps' outer edge", 1.25, (0.6, 4.0), (1.15, 1.6, 0.05), scale="meters")
    limit = shape.input((0, 840), name="step_rise_limit", type="float", default=0.2, description="Highest allowed single step", unit="m",
                        min=0.05, max=0.4, default_scale="meters")
    turn = shape.choice((0, 1260), "turn", "The way the stairs turn going up", ("left", "right"))
    newel_width = shape.length((0, 1680), "newel_width", "Width of the newel", 0.3, (0.1, 1.0), (0.25, 0.4, 0.05), scale="meters")
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"rise": rise, "radius": radius, "limit": limit, "turn": ("int", turn), "newel_width": newel_width}, [
        # single(): a count from a length
        "int counted = max(1, ceil(single(single(rise / limit) - single(1e-4))))",
        "int steps = min(counted, 96)",
        "step_rise = rise / steps",
        # single(): the angles add up over the steps.
        "angle = single(single(2 * pi) * step_rise) / single(2.4)",   # of a step: 2.4 m are climbed in a turn
        "thickness = 1.35 * step_rise",
        "newel = 0.5 * newel_width",             # its radius
        "side = select(eq(turn, 1), -1, 1)",     # a right turn is the mirror image of a left one across x = 0
        "plinth = min(0.12, 0.3 * rise)",
        "collar = min(0.10, 0.25 * rise)",
        "shaft_top = rise - 0.5 * collar",
        "collar_low = rise - collar",
        "plinth_radius = 1.3 * newel",
        "collar_radius = 1.22 * newel",
        "clear = radius - newel",
        "headroom = 2.4 - thickness",
        # The connectors stand at the middle of the steps' width, at the first riser and over the last step.
        "middle = 0.5 * (newel + radius)",
        "climbed = angle * steps",
        "vec3 bottom = side * middle; 0; 0",
        "vec3 top = side * middle * cos(climbed); rise; -middle * sin(climbed)",
        "vec3 top_out = -side * sin(climbed); 0; -cos(climbed)"
    ], width=620)

    # One step: a wedge from the newel to the radius, lapping the step below, extruded from its top down.
    with shape.for_each((1100, 0), "Steps", "extrusion", sizes["steps"], step_rise=sizes["step_rise"], angle=sizes["angle"], thickness=sizes["thickness"],
                        newel=sizes["newel"], radius=radius, side=sizes["side"]) as each:
        v = each.inputs
        at = each.formulas([
            "front = single(i - single(0.12)) * angle",
            "back = single(i + single(1.1)) * angle",
            "top = step_rise * (i + 1)",
            "bottom = max(top - thickness, 0)"
        ])
        # Counter-clockwise seen from above, which a mirror image turns around: (radius r, angle a) of each corner.
        outline = shape.formula_profile((900, 800), {"front": at["front"], "back": at["back"], "newel": v["newel"], "radius": v["radius"], "side": v["side"]}, [
            "int k = select(lt(side, 0), 4 - i, i)",
            "r = select(or(eq(k, 0), eq(k, 4)), 0.5 * newel, radius)",
            "a = select(lt(k, 2), front, select(eq(k, 2), 0.5 * single(front + back), back))",
            "side * r * cos(a); -r * sin(a)"
        ], count=5)
        shape.widths[outline] = 460
        shape.part_node("extrusion", (1500, 340), {"outline": outline, "front": at["top"], "back": at["bottom"]}, node=each.part, axis="y", front_slot=1,
                        back_slot=0)
    steps = each.node

    # The newel, its plinth and its collar.
    shaft = shape.part_node("prism", (1100, 900), {"radius": sizes["newel"], "high y": sizes["shaft_top"]}, node=shape.part, segments=10, low_y=0.0)
    plinth = shape.part_node("prism", (1100, 1300), {"radius": sizes["plinth_radius"], "high y": sizes["plinth"]}, segments=10, low_y=0.0, phase="side")
    collar = shape.part_node("prism", (1100, 1700), {"radius": sizes["collar_radius"], "low y": sizes["collar_low"], "high y": rise}, segments=10, phase="side")

    shape.shape_output(
        (2800, 0), (2450, 0), steps,
        id="architecture.spiral_stairs", kit="architecture", display_name="Spiral stairs",
        description="Medieval spiral stairs about a newel at the origin: a wedge of stone for each step, lapping the one below, "
                    "the treads slot trim; the newel stands on a plinth under a collar. The first riser lies along X and the steps "
                    "rise toward -Z, turning left or right, 2.4 m to the turn at every step rise.",
        tags=["walkable", "stairs", "medieval", "size:3xNx3"], material_slots=["stone", "trim"], default_shading="smooth",
        collision="triangle_mesh", origin_rule="base_contains_origin"
    )
    shape.show_parts(shaft, plinth, collar)
    shape.connector((2450, 400), "bottom", SIDES["+z"], at=("position", sizes["bottom"]))
    top = shape.connector((2450, 610), "top", SIDES["+x"], at=("position", sizes["top"]))
    shape.link(sizes["top_out"], top, "outward")
    shape.connector((2450, 820), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    agent = shape.add("agent", (340, 1400))
    # The going on the line the agent's center walks closest to the newel.
    walk = shape.formulas((700, 1400), {"angle": sizes["angle"], "newel": sizes["newel"], "step_rise": sizes["step_rise"], "agent_radius": (agent, "radius")}, [
        "tread = angle * (newel + agent_radius)",
        "slope = atan2(step_rise, tread) * 180 / pi"    # degrees
    ], width=460)
    shape.check((2450, 1100), "combination", "greater", "'rise' {c} m over 'step_rise_limit' {d} m makes {a:0} steps, more than {b:0}",
                sizes["counted"], 96.0, rise, limit)
    shape.check((2450, 1400), "combination", "greater", "'newel_width' {a} m is more than 'radius' {b} m, which leaves less than half the radius for the steps",
                newel_width, radius)
    shape.check((2450, 1700), "walkability", "greater", "step rise {a} m is higher than the agent's climb {b} m", sizes["step_rise"], (agent, "max climb"))
    shape.check((2450, 2000), "walkability", "greater", "slope {a:2} degrees is steeper than the agent's {b:2} degrees", walk["slope"], (agent, "max slope"))
    shape.check((2450, 2300), "walkability", "less", "'width' {a} m is narrower than the agent's {b} m", sizes["clear"], (agent, CLEAR_WIDTH))
    shape.check((2450, 2600), "walkability", "less", "headroom {a} m under the turn above is lower than the agent's {b} m", sizes["headroom"],
                (agent, CLEAR_HEIGHT))
    shape.handle(rise, "+y", "from_base")
    for side, label in (("+x", "left"), ("-x", "right")):                        # on the first step
        shape.handle(radius, side, "proportional", at=(0.5, (0.08, None), (0.0, None)), only_if=(turn, [label]))
    return shape


def author_roof(editor):
    shape = Shape_author(editor, "Roof", part="switch_part")
    shape.image_zoom = 0.3
    form = shape.choice((0, 0), "form", "Gable, hip, shed or pyramid", ("gable", "hip", "shed", "pyramid"))
    width = shape.length((0, 420), "width", "Size along X between the wall lines", 4.0, (1.0, 32.0), (2.0, 8.0, 0.5))
    depth = shape.length((0, 840), "depth", "Size along Z between the wall lines", 4.0, (1.0, 32.0), (2.0, 8.0, 0.5))
    pitch = shape.input((0, 1260), name="pitch", type="float", default=35.0, description="Slope of the roof", unit="degrees", min=15.0, max=60.0,
                        derive={"min": 20.0, "max": 45.0, "step": 5.0})
    overhang = shape.length((0, 1680), "overhang", "How far the eaves reach out beyond the wall lines", 0.3, (0.0, 0.6), (0.1, 0.5, 0.05), scale="meters")
    curve = shape.input((0, 2100), name="curve", type="float", default=0.0, description="How much the eaves flatten and the ridge steepens", unit="ratio",
                        min=0.0, max=0.3, derive={"min": 0.0, "max": 0.3, "step": 0.05})
    shape.seed((-300, 0))

    # The sizes. A slab of thickness t rises over the run; its underside at s (0 at the eave, 1 at the ridge) is
    # rise * (s - bend * s * (1 - s)). single(): the outer sizes and the angle decide counts, here and below.
    sizes = shape.formulas((340, 0), {"form": ("int", form), "width": width, "depth": depth, "pitch": pitch, "overhang": overhang, "curve": curve}, [
        "bool gable = eq(form, 0)",
        "bool shed = eq(form, 2)",
        "bool pyr = eq(form, 3)",
        "outer_x = single(0.5 * width) + overhang",
        "outer_z = single(0.5 * depth) + overhang",
        "least = min(outer_x, outer_z)",
        "run = select(gable, outer_z, select(shed, 2 * outer_z, least))",
        "angle = pitch * single(pi / 180)",
        "rise = run * single(tan(angle))",
        "int courses = clamp(round(single(single(run / single(cos(angle))) / single(0.32))), 2, 14)",   # tile courses up a slope
        "bend = 2.5 * curve",
        "t = 0.15",
        "body_x = single(0.5 * width) - single(0.02)",              # the body stands inside the wall lines
        "body_z = single(0.5 * depth) - single(0.02)",
        # A section along X: a chain of stations from the +Z eave over the ridge (gable) or up the whole slope (shed).
        "int top = select(gable, 2 * courses, courses)",
        "int chain = top + 1",                       # points of the slab's section, top or bottom
        "half_x = 0.5 * width",
        "left = -half_x",
        "half_z = 0.5 * depth",
        "back = -half_z"
    ], width=620)
    # The body of the gable and the shed keeps the stations from i0 to top - i0, those inside its walls, and has one at each wall.
    inside = "lt(abs(select(shed, single(outer_z - single(single(2 * outer_z) * single({q} / courses))), single(outer_z * single(1 - single({q} / courses))))), lim)"
    kept = shape.formulas((340, 1300), {"outer_z": sizes["outer_z"], "body_z": sizes["body_z"], **sizes.take(gable="bool", shed="bool", courses="int", top="int")}, [
        "lim = body_z - single(0.02)",
        "int g = select(gable, 1, 0.5) * courses * (1 - lim / outer_z)",    # the station nearest to the wall: i0, or the one before it
        "bool at = " + inside.format(q="g"),
        "int i0 = select(at, g, g + 1)",
        "int body_chain = top - 2 * i0 + 3"
    ], width=760)
    # The hip and the pyramid: rings of four corners from the eave to the ridge, which is a point where it would be short.
    rings = shape.formulas((340, 2000), {name: sizes[name] for name in ("outer_x", "outer_z", "least", "body_x", "body_z", "bend", "rise")}
                           | sizes.take(pyr="bool", courses="int"), [
        "bool point = or(pyr, lt(abs(outer_x - outer_z), single(2 * single(0.05))))",
        "int ridge = select(point, 1, select(gt(outer_x, outer_z), 2, 3))",   # the last ring: a point, along X, along Z
        "scale = min(body_x / outer_x, body_z / outer_z)",
        "wall_x = select(pyr, scale * outer_x, body_x)",
        "wall_z = select(pyr, scale * outer_z, body_z)",
        "wall_s = select(pyr, 1 - scale, single(outer_x - body_x) / least)",
        "s_min = wall_s + single(0.02)",     # the body's rings start beyond the wall
        "int h = s_min * courses",           # the ring nearest to it
        "int k0 = select(gt(single(h / courses), s_min), h, h + 1)",
        "int slope_rings = courses - k0 + 1",
        "sag = 0.25 * bend * rise",                  # of a hip's middle
        "int cap_pieces = select(ge(sag, single(0.01)), max(1, floor(courses / 2)), 1)"
    ], width=760)
    # The ridge cap, or the finial of a pyramid or a short ridge.
    crest = shape.formulas((340, 2800), {"outer_x": sizes["outer_x"], "outer_z": sizes["outer_z"], "least": sizes["least"], "rise": sizes["rise"],
                                         "t": sizes["t"], **sizes.take(gable="bool"), **rings.take(point="bool")}, [
        "ridge_y = rise + t + 0.012",
        "hip_x = select(point, 0, outer_x - least)",
        "hip_z = select(point, 0, outer_z - least)",
        "bool along_z = and(not(gable), gt(hip_z, 0))",
        "reach = select(gable, outer_x + 0.03, select(along_z, hip_z + 0.1, hip_x + 0.1))",
        "vec3 start = select(along_z, 0, -reach); ridge_y; select(along_z, reach, 0)",
        "vec3 way = select(along_z, 0, 1); 0; select(along_z, -1, 0)",
        "length = 2 * reach",
        "int finial = and(not(gable), and(eq(hip_x, 0), eq(hip_z, 0)))",
        "finial_low = ridge_y - 0.1",
        "finial_high = ridge_y + 0.2"
    ], width=620)

    # The slab and the body of the gable and the shed: a loft of two sections, at x = -x and x.
    def extruded(x, y, body):
        names = ["outer_x", "outer_z", "rise", "bend", "t"] + (["body_x", "body_z"] if body else [])
        inputs = {name: sizes[name] for name in names} | sizes.take(shed="bool", gable="bool", courses="int", top="int")
        if body:
            inputs |= kept.take(i0="int", body_chain="int")
        count = "body_chain" if body else "chain"
        rows = ["int c = select(lt(j, half), half - 1 - j, j - half)", "bool up = lt(j, half)"]
        if body:
            rows = ["int half = body_chain"] + rows + [
                "bool first = eq(c, 0)",
                "bool last = eq(c, body_chain - 1)",
                "int q = i0 + c - 1"]
        else:
            rows = ["int half = top + 1"] + rows + ["int q = c"]
        rows += [
            "bool over = and(gable, gt(q, courses))",
            "s = select(over, 2 * courses - q, q) / courses",
            "z = select(shed, outer_z - 2 * outer_z * s, select(over, -1, 1) * outer_z * (1 - s))"]
        if body:
            rows += [
                "wall = select(first, body_z, -body_z)",
                "s_wall = select(shed, (outer_z - wall) / (2 * outer_z), 1 - abs(wall) / outer_z)",
                "s_at = select(or(first, last), s_wall, s)",
                "z_at = select(or(first, last), wall, z)",
                "y = select(up, rise * (s_at - bend * s_at * (1 - s_at)) + 0.5 * t, 0)",
                "select(eq(i, 0), -body_x, body_x); y; z_at"]
        else:
            rows += [
                "y = rise * (s - bend * s * (1 - s)) + select(up, t, 0)",
                "select(eq(i, 0), -outer_x, outer_x); y; z"]
        lists = shape.formulas((x, y - 260), {"half": ("int", (kept if body else sizes)[count])}, ["int around = 2 * half", "int seam = 2 * half - 1", "int pieces = half - 1"], width=300)
        points = shape.formula_points((x + 340, y), inputs, rows, count=2, around=lists["around"], width=900)
        return shape.part_node("loft", (x + 1300, y), {"points": points, "ring points": lists["around"], "seam point": lists["seam"], "piece count": lists["pieces"]},
                               map="along", pieces=[["n/2+i", "n/2+i+1", "n/2-2-i", "n/2-1-i"]], slot=1 if body else 0)

    slab_loft = extruded(1200, 0, False)
    body_loft = extruded(1200, 900, True)

    # The slab of the hip and the pyramid: the underside's rings from the ridge out to the eave, then the top's back in.
    ring_inputs = {name: sizes[name] for name in ("outer_x", "outer_z", "least", "rise", "bend", "t")} | sizes.take(pyr="bool", courses="int") | rings.take(point="bool")
    corner = ["select(le(j, 1), hx, -hx)", "select(or(eq(j, 0), eq(j, 3)), hz, -hz)"]
    ring = [
        "s = st / courses",
        "bool tip = and(eq(st, courses), point)",
        "hx = select(tip, 0, select(pyr, (1 - s) * outer_x, outer_x - s * least))",
        "hz = select(tip, 0, select(pyr, (1 - s) * outer_z, outer_z - s * least))",
        "under = rise * (s - bend * s * (1 - s))"
    ]
    slab_count = shape.formulas((2900, -300), {"courses": ("int", sizes["courses"])}, ["int number = 2 * courses + 2", "int facets = 8 * courses + 4"], width=300)
    slab_points = shape.formula_points((2900, 0), ring_inputs, [
        "bool upper = gt(i, courses)",
        "int st = select(upper, i - courses - 1, courses - i)"
    ] + ring + [f"{corner[0]}; under + select(upper, t, 0); {corner[1]}"], count=slab_count["number"], around=4, width=700)
    body_count = shape.formulas((2900, 700), {"slope_rings": ("int", rings["slope_rings"])}, ["int number = slope_rings + 2", "int facets = 4 * slope_rings + 5"], width=300)
    body_points = shape.formula_points((2900, 1000), ring_inputs | {name: rings[name] for name in ("wall_x", "wall_z", "wall_s")} | rings.take(k0="int"), [
        "bool wall = lt(i, 2)",
        "int st = k0 + i - 2"
    ] + ring + [
        "wall_under = rise * (wall_s - bend * wall_s * (1 - wall_s))",
        "hx_at = select(wall, wall_x, hx)",
        "hz_at = select(wall, wall_z, hz)",
        "y = select(eq(i, 0), 0, select(wall, wall_under, under) + 0.5 * t)",
        "select(le(j, 1), hx_at, -hx_at); y; select(or(eq(j, 0), eq(j, 3)), hz_at, -hz_at)"
    ], count=body_count["number"], around=4, width=700)

    # A facet lies between the rings ra and ra + 1 on side j. Where a side of the ridge has closed it is a triangle: the
    # corner of a ring that stands for corner c is its first at that place.
    def canon(c, st):
        return f"select(ne({st}, courses), {c}, select(eq(ridge, 1), 0, select(eq(ridge, 2), select(le({c}, 1), 0, 2), select(or(eq({c}, 0), eq({c}, 3)), 0, 1))))"

    def band_faces(position, points, inputs, head, count):
        rows = head + [
            "int k = (side + 1) % 4",
            f"int a = 4 * ra + {canon('side', 'sta')}",
            f"int b = 4 * ra + {canon('k', 'sta')}",
            f"int c = 4 * ra + 4 + {canon('k', 'stb')}",
            f"int d = 4 * ra + 4 + {canon('side', 'stb')}",
            "bool ab = and(band, ne(a, b))",
            "bool cd = and(band, ne(c, d))",
            "if and(ab, cd): a; b; c; d",
            "if and(ab, and(band, not(cd))): a; b; c",
            "if and(cd, and(band, not(ab))): a; c; d",
            "if band: hard a; d",                        # the hip lines
            "if and(ab, front): hard a; b",              # the loops of a face's first and last ring
            "if and(cd, back): hard d; c"
        ]
        return shape.faces(position, points, inputs, rows, count=count, width=900, map="unrolled", edges="named")

    slab_bands = band_faces((3900, 0), slab_points, sizes.take(courses="int") | rings.take(ridge="int"), [
        "bool band = gt(1, 0)",
        "bool under = lt(i, 4 * courses)",
        "bool fascia = and(not(under), lt(i, 4 * courses + 4))",
        "int at = select(under, i, i - 4 * courses - 4)",
        "int side = select(fascia, i - 4 * courses, floor(at / courses))",
        "int r = at % courses",
        "int ra = select(under, r, select(fascia, courses, courses + 1 + r))",
        "int sta = select(under, courses - r, select(fascia, 0, r))",
        "int stb = select(under, courses - r - 1, select(fascia, 0, r + 1))",
        "bool front = or(fascia, eq(r, 0))",
        "bool back = or(fascia, eq(r, courses - 1))"
    ], slab_count["facets"])
    # The body: its closed underside, the wall up to the slab, then the slope inside the slab.
    body_bands = band_faces((3900, 800), body_points, sizes.take(courses="int") | rings.take(ridge="int", k0="int", slope_rings="int"), [
        "bool band = gt(i, 0)",
        "bool wall = lt(i, 5)",
        "int per = slope_rings",
        "int at = i - 5",
        "int side = select(wall, i - 1, floor(at / per))",
        "int r = at % per",
        "int ra = select(wall, 0, 1 + r)",
        "int sta = select(wall, -1, select(eq(r, 0), -1, k0 + r - 1))",    # -1: a ring at the wall
        "int stb = select(wall, -1, k0 + r)",
        "bool front = or(wall, eq(r, 0))",
        "bool back = or(wall, eq(r, per - 1))",
        "if not(band): planar 3; 2; 1; 0"
    ], body_count["facets"])
    shape.set(body_bands, slot=1)

    # Tile courses: a wedge each, its butt at the lower edge, its upper edge pulled 0.02 m back. A course runs along X or Z
    # ("along"), mirrored about its middle: a0 and b0 are the lower and upper edges' first ends, p0 the point of the lower edge
    # the upper end is pulled toward, lo and uo the edges' places across.
    def course_points(position, inputs, head, count):
        rows = head + [
            "k = min(0.25, 0.02 / sqrt((p0 - b0) * (p0 - b0) + (ly - uy) * (ly - uy) + (lo - uo) * (lo - uo)))",
            "v = b0 + k * (p0 - b0)",
            "vo = uo + k * (lo - uo)",
            "vy = uy + k * (ly - uy)"
        ]
        for along, across, y in (("a0", "lo", "ly - 0.01"), ("-a0", "lo", "ly - 0.01"), ("a0", "lo", "ly + 0.05"), ("-a0", "lo", "ly + 0.05"),
                                 ("v", "vo", "vy - 0.01"), ("-v", "vo", "vy - 0.01"), ("v", "vo", "vy + 0.012"), ("-v", "vo", "vy + 0.012")):
            rows.append(f"select(runs_x, {along}, {across}); {y}; select(runs_x, {across}, {along})")
        return shape.formula_points(position, inputs, rows, count=count, width=800)

    # Eight points to a course; a course that ends in a point has one upper corner, 4 below and 6 above.
    def course_faces(position, points, inputs, head, count):
        rows = head + [
            "int a = 8 * i",
            "a; a + 1; a + 3; a + 2",                                  # the butt
            "if not(tip): a + 2; a + 3; a + 7; a + 6",
            "if tip: a + 2; a + 3; a + 6",
            "if not(tip): a; a + 4; a + 5; a + 1",
            "if tip: a; a + 4; a + 1",
            "if not(tip): a + 5; a + 4; a + 6; a + 7",
            "a; a + 2; a + 6; a + 4",
            "if not(tip): a + 1; a + 5; a + 7; a + 3",
            "if tip: a + 1; a + 4; a + 6; a + 3"
        ]
        return shape.faces(position, points, inputs, rows, count=count, width=420, map="planar", edges="around_faces")

    # Gable and shed: a course the width of the slab per station, on the gable front and back in turn.
    straight_count = shape.formulas((1200, 1800), {"top": ("int", sizes["top"])}, ["int number = top"], width=260)
    straight = course_points((1540, 1800), {name: sizes[name] for name in ("outer_x", "outer_z", "rise", "bend", "t")} | sizes.take(gable="bool", shed="bool", courses="int", top="int"), [
        "bool runs_x = gt(1, 0)",
        "bool far = and(gable, eq(i % 2, 1))",
        "int level = select(gable, floor(i / 2), i)",
        "s0 = level / courses",
        "s1 = (level + 1) / courses",
        "way = select(far, -1, 1)",
        "a0 = -way * outer_x",
        "b0 = a0",
        "p0 = a0",
        "lo = select(shed, outer_z - 2 * outer_z * s0, way * outer_z * (1 - s0))",
        "uo = select(shed, outer_z - 2 * outer_z * s1, way * outer_z * (1 - s1))",
        "ly = rise * (s0 - bend * s0 * (1 - s0)) + t",
        "uy = rise * (s1 - bend * s1 * (1 - s1)) + t"
    ], straight_count["number"])
    straight_faces = course_faces((2500, 1800), straight, {}, ["bool tip = gt(0, 1)"], straight_count["number"])

    # Hip and pyramid: four courses to a station, one to a face, short of the hip lines: faces +x, -z, -x, +z.
    hip_count = shape.formulas((2900, 1800), {"courses": ("int", sizes["courses"])}, ["int number = 4 * courses"], width=260)
    upper = [
        "int level = floor(i / 4)",
        "bool runs_x = eq(i % 2, 1)",
        "ro = select(runs_x, outer_x, outer_z)",                       # the half size along the course
        "s1 = (level + 1) / courses",
        "bool apex = and(eq(level + 1, courses), point)",
        "run1 = select(apex, 0, select(pyr, single(1 - s1) * ro, ro - single(s1 * least)))",
        "bool tip = le(single(2 * run1), single(4 * single(0.015)))"    # too short for both gaps
    ]
    hip = course_points((3240, 1800), ring_inputs, upper + [
        "oo = select(runs_x, outer_z, outer_x)",                       # and across it
        "s0 = level / courses",
        "out = select(eq((i + 1) % 4, 0), 1, select(eq(i % 4, 0), 1, -1))",
        "a0 = select(lt(i % 4, 2), 1, -1) * (select(pyr, (1 - s0) * ro, ro - s0 * least) - 0.015)",
        "b0 = select(tip, 0, select(lt(i % 4, 2), 1, -1) * (run1 - 0.015))",
        "p0 = select(tip, 0, a0)",
        "lo = out * select(pyr, (1 - s0) * oo, oo - s0 * least)",
        "uo = out * select(apex, 0, select(pyr, (1 - s1) * oo, oo - s1 * least))",
        "ly = rise * (s0 - bend * s0 * (1 - s0)) + t",
        "uy = rise * (s1 - bend * s1 * (1 - s1)) + t"
    ], hip_count["number"])
    hip_faces = course_faces((4200, 1800), hip, ring_inputs, upper, hip_count["number"])

    # The caps along the hips, a beam to a piece; a curved roof has pieces of two courses.
    cap_count = shape.formulas((2900, 2900), {"cap_pieces": ("int", rings["cap_pieces"])}, ["int caps = 4 * cap_pieces"], width=260)
    cap_inputs = {name: ("float", sizes[name]) for name in ("outer_x", "outer_z", "least", "rise", "bend", "t")}
    cap_inputs |= {"pieces": ("int", rings["cap_pieces"]), "form": ("int", form)}
    def corner_of(name, c, ring_name):
        return [f"{name}x = select(le({c}, 1), {ring_name}x, -{ring_name}x)",
                f"{name}z = select(or(eq({c}, 0), eq({c}, 3)), {ring_name}z, -{ring_name}z)"]
    with shape.for_each((3300, 2900), "Hip caps", "box", cap_count["caps"], **cap_inputs) as each:
        rows = ["int side = floor(i / pieces)", "int p = i % pieces", "s0 = p / pieces", "s1 = (p + 1) / pieces", "bool pyr = eq(form, 3)",
                "bool point = or(pyr, lt(abs(outer_x - outer_z), single(2 * single(0.05))))"]
        # single() for rise and the ends' y: the end faces of a beam map by a normal of points metres from the origin, where
        # one bit of them shows.
        for end, s in (("a", "s0"), ("b", "s1")):
            rows += [
                f"bool {end}_end = ge({s}, 1)",
                f"{end}x = select({end}_end, select(point, 0, outer_x - least), select(pyr, (1 - {s}) * outer_x, outer_x - {s} * least))",
                f"{end}z = select({end}_end, select(point, 0, outer_z - least), select(pyr, (1 - {s}) * outer_z, outer_z - {s} * least))",
                f"{end}y = single(single(rise * single({s} - single(single(bend * {s}) * single(1 - {s})))) + t) + single(0.012)"]
        rows += corner_of("c", "side", "a") + corner_of("d", "side", "b") + [
            "vec3 start = cx; ay; cz",
            "vec3 run = dx - cx; by - ay; dz - cz",
            "more = select(eq(p + 1, pieces), 0, 0.02 / sqrt(run.x * run.x + run.y * run.y + run.z * run.z))",   # into the next piece
            "vec3 end = dx + more * run.x; by + more * run.y; dz + more * run.z",
            "vec3 way = end.x - cx; end.y - ay; end.z - cz",
            "length = sqrt(way.x * way.x + way.y * way.y + way.z * way.z)"
        ]
        cap = each.formulas(rows, width=700, position=(340, 340))
        frame = shape.add("frame", (1150, 340), form=6)
        shape.link(cap["start"], frame, "origin")
        shape.link(cap["way"], frame, "direction")
        shape.box((1450, 340), (0.0, -0.05, -0.08), (cap["length"], 0.05, 0.08), node=each.part, frame=frame, map_mode="along", map_axis="x")
        shape.placed[each.output] = (1800, 340)
    caps = each.node

    # The ridge: a beam along the gable's or the hip's ridge, a finial where there is none.
    frame = shape.add("frame", (4800, 2500), form=6)
    shape.link(crest["start"], frame, "origin")
    shape.link(crest["way"], frame, "direction")
    beam = shape.box((5100, 2500), (0.0, -0.06, -0.1), (crest["length"], 0.06, 0.1), frame=frame, map_mode="along", map_axis="x")
    finial = shape.box((5100, 3100), (-0.1, crest["finial_low"], -0.1), (0.1, crest["finial_high"], 0.1))
    ridge = shape.part_node("switch_part", (5500, 2700), {"index": crest["finial"], "option 0": beam, "option 1": finial})

    for option, parts in enumerate(((slab_loft, body_loft, straight_faces, beam), (slab_bands, body_bands, hip_faces, caps, ridge),
                                    (slab_loft, body_loft, straight_faces), (slab_bands, body_bands, hip_faces, caps, ridge))):
        shape.join_option(shape.part, option, *parts)
    shape.link(form, shape.part, "index")
    shape.placed[shape.part] = (5900, 900)

    shape.shape_output(
        (7000, 900), (6300, 0), shape.part,
        id="architecture.roof", kit="architecture", display_name="Roof",
        description="Roof over a width by depth rectangle of wall lines, its base at the walls' top: a gable, hip, shed (rising toward "
                    "-Z) or pyramid slab of real thickness with an eaves overhang, rows of tiles and ridge and hip caps, closed below by "
                    "a body inside the wall lines whose ends are the gable ends; the curve flattens the eaves (the Japanese roof). Its "
                    "front, back, left and right connectors join the tops of walls whose fronts face out.",
        tags=["obstacle", "roof", "size:4x4x2"], material_slots=["roof", "trim"], default_shading="faceted", collision="triangle_mesh",
        mirror_planes=["x"], origin_rule="base_contains_origin"
    )
    down = SIDES["-y"]
    shape.connector((6300, 300), "base", down, up=(0.0, 0.0, 1.0))
    shape.connector((6300, 510), "left", down, up=(-1.0, 0.0, 0.0), at=("x", sizes["left"]))
    shape.connector((6300, 720), "right", down, up=(1.0, 0.0, 0.0), at=("x", sizes["half_x"]))
    shape.connector((6300, 930), "front", down, up=(0.0, 0.0, 1.0), at=("z", sizes["half_z"]))
    shape.connector((6300, 1140), "back", down, up=(0.0, 0.0, -1.0), at=("z", sizes["back"]))
    for side in ("+x", "-x"):
        shape.handle(width, side, kind="line", at=(0.5, 0.0, 0.25))
    for side in ("+z", "-z"):
        shape.handle(depth, side, kind="line", at=(0.25, 0.0, 0.5))
    return shape


def author_window_wall(editor):
    shape = Shape_author(editor, "Wall with window opening", part="weld")
    shape.image_zoom = 0.3
    length = shape.length((0, 0), "length", "Size along X", 4.0, (2.0, 64.0), (2.5, 6.0, 0.5))
    height = shape.length((0, 420), "height", "Size along Y", 1.0, (2.5, 32.0), (0.85, 1.25, 0.05), scale="wall_heights")
    thickness = shape.length((0, 840), "thickness", "Size along Z", 0.25, (0.02, 4.0), (0.15, 0.4, 0.05), scale="meters")
    opening_width = shape.length((0, 1260), "opening_width", "Clear width of the window", 1.0, (0.3, 4.0), (0.8, 1.6, 0.1), scale="meters")
    opening_height = shape.length((0, 1680), "opening_height", "Clear height of the window to its crown", 1.2, (0.3, 6.0), (1.0, 1.3, 0.05), scale="meters")
    sill_height = shape.length((0, 2100), "sill_height", "Height of the sill above the base", 0.9, (0.1, 4.0), (0.7, 1.0, 0.05), scale="meters")
    head = shape.choice((0, 2520), "head", "Flat lintel, round arch or pointed arch", ("flat", "round", "pointed"))
    mullions = shape.seeded_int((0, 2940), "mullions", "Upright bars in the opening", 1, (0, 4), (0, 2))
    transoms = shape.seeded_int((0, 3360), "transoms", "Level bars in the opening", 1, (0, 3), (0, 1))
    shape.seed((-300, 0))
    segments = shape.seeded_int((0, 3780), "segments", "Segments along a curved head; an odd count uses one less", 12, (4, 32))

    # The head's right half, from the springing line to the crown: (rx * cos(angle) - cx, ry * sin(angle)) at `half` even steps of
    # the angle up to `sweep`. A flat head is one of no rise and one step, the corner, whose crown is no point of the outline.
    form = shape.formulas((340, 0), {"opening_width": opening_width, "opening_height": opening_height, "sill": sill_height, "head": ("int", head), "segments": ("int", segments)}, [
        "bool flat = eq(head, 0)",
        "bool pointed = eq(head, 2)",
        "a = 0.5 * opening_width",
        "rise = select(flat, 0, select(pointed, min(1.5 * a, 0.6 * opening_height), min(a, 0.5 * opening_height)))",
        "spring = sill + opening_height - rise",                 # of a flat head its top
        "tall = spring - sill",
        "circle = max(rise, 1.2 * a)",                           # the rise of a pointed head's circles, which are flattened to it
        "cx = select(pointed, (circle * circle - a * a) / (2 * a), 0)",
        "rx = a + cx",
        "ry = select(pointed, rx * rise / circle, rise)",
        "sweep = select(pointed, atan2(circle, cx), pi / 2)",
        "int half = select(flat, 1, max(1, floor(segments / 2)))",
        "int fine = select(flat, 1, 32)",                        # steps of the outline that measures the texture, whatever the segments
        "int corners = select(flat, 4, 2 * half + 3)",           # points of the outline: the sill's two, then the head's
        "int crown = select(flat, 2, 2 + half)",                 # the last point of the top right corner's fan
        "int left = select(flat, 3, crown)"                      # the first of the top left corner's
    ], width=620)
    outline = form.take("a", "rx", "cx", "ry", "sweep", "spring", flat="bool", half="int")

    # The head's point k and how it moves for a metre the outline moves out: mitred between the normals of the edges beside it.
    head_point = [
        "turn = sweep / half",
        "bn = sqrt((ry * cos(turn * (k - 0.5))) ^ 2 + (rx * sin(turn * (k - 0.5))) ^ 2)",
        "bx = select(eq(k, 0), 1, ry * cos(turn * (k - 0.5)) / bn)",       # the edge before; a jamb at the springing line
        "by = select(eq(k, 0), 0, rx * sin(turn * (k - 0.5)) / bn)",
        "an = sqrt((ry * cos(turn * (k + 0.5))) ^ 2 + (rx * sin(turn * (k + 0.5))) ^ 2)",
        "ax = select(eq(k, half), -bx, ry * cos(turn * (k + 0.5)) / an)",  # the edge after; the mirror image at the crown
        "ay = select(eq(k, half), by, rx * sin(turn * (k + 0.5)) / an)",
        "ox = (bx + ax) / (1 + bx * ax + by * ay)",
        "oy = (by + ay) / (1 + bx * ax + by * ay)",
        "px = select(eq(k, half), 0, rx * cos(turn * k) - cx)",
        "py = ry * sin(turn * k)"
    ]

    # Half the outline's length, what it grows by for a metre the jambs and the head move out, and how far the outline moves in
    # before an edge closes: the last point of a list has the sums and the least value over the edges.
    def measure(y, half):
        points = shape.formula_points((1100, y), {**form.take("a", "rx", "cx", "ry", "sweep", "tall"), "half": ("int", half)}, ["int k = i"] + head_point + [
            "edge = sqrt((px - last_x) ^ 2 + (py - last_y) ^ 2)",
            "more = ((ox - last_ox) * (px - last_x) + (oy - last_oy) * (py - last_y)) / max(edge, 0.000001)",
            "length = select(eq(k, 0), a + tall, length + edge)",
            "growth = select(eq(k, 0), 1 + oy, growth + more)",
            "room = select(eq(k, 0), min(a, tall / (1 + oy)), min(room, edge / max(more, 0.000001)))",
            "last_x = px",
            "last_y = py",
            "last_ox = ox",
            "last_oy = oy",
            "if eq(i, n - 1): length; growth; room"
        ], count=shape.formulas((780, y), {"half": ("int", half)}, ["int points = half + 1"], width=260)["points"], width=700)
        return shape.part_node("point_at", (1860, y), {"points": points}, index=-1)

    coarse = measure(0, form["half"])
    fine = measure(1100, form["fine"])

    # The surround keeps its sizes where the jambs and the header are 0.32 m wide and the sill 0.38 m high; the sill slopes down over
    # a wider splay.
    sizes = shape.formulas((2160, 0), {"length": length, "height": height, "thickness": thickness, "opening_width": opening_width, "opening_height": opening_height,
                                       "sill": sill_height, **form.take(flat="bool", corners="int"), "room": (coarse, "z"), "half_outline": (fine, "x"),
                                       "growth": (fine, "y")}, [
        "jamb = 0.5 * (length - opening_width)",
        "header = height - sill - opening_height",
        "scale = min(1, min(jamb, header) / 0.32)",
        "low = min(1, sill / 0.38)",
        "half_length = 0.5 * length",
        "start = -half_length",
        "front = 0.5 * thickness",
        "behind = -front",
        "reveal = min(0.054 * scale, 0.28 * thickness)",
        "cut = min(0.03 * scale, 0.16 * thickness)",                           # the groove's depth
        "girth = select(flat, 0, 2) * (half_outline + growth * 0.22 * scale + 0.28 * low)",   # of the outermost ring; 0 measures the ring
        "casing = min(0.05, 0.4 * room)",
        "embed = 0.2 * casing",                                                # the casing's outer edge inside the wall
        "casing_depth = min(0.03, 0.5 * (front - reveal))",
        "casing_girth = select(flat, 0, 2) * (half_outline + growth * embed + embed)",
        "int surround_points = 10 * corners"
    ], width=620)

    # A ring of the outline: the jambs and the head moved out by d, the sill by ds.
    def ring_points(position, inputs, rows, count):
        return shape.formula_points(position, {**outline, "sill": sill_height, **inputs}, rows + [
            "bool mirrored = select(flat, eq(j, 3), gt(j - 2, half))",
            "int k = select(flat, 0, select(mirrored, 2 * half - (j - 2), j - 2))"
        ] + head_point + [
            "x = select(lt(j, 2), a + d, px + d * ox)",
            "select(or(eq(j, 0), mirrored), -x, x); select(lt(j, 2), sill - ds, spring + py + d * oy); z"
        ], count=count, around=form["corners"], width=760)

    # The surround is an open loft through the wall: the front's five rings from the outermost in, then the back's out again. Ring q
    # from the opening: the reveal's edge, the splay's end on the face, the flat band's, the groove's middle and its end.
    ring = [
        "int q = select(lt(i, 5), 4 - i, i - 5)",
        "d = scale * select(eq(q, 0), 0, select(eq(q, 1), 0.06, 0.16 + 0.03 * (q - 2)))",
        "ds = low * select(eq(q, 0), 0, select(eq(q, 1), 0.13, 0.22 + 0.03 * (q - 2)))",
        "z = select(lt(i, 5), 1, -1) * (front - select(eq(q, 0), reveal, select(eq(q, 3), cut, 0)))"
    ]
    ring_sizes = sizes.take("scale", "low", "front", "reveal", "cut")
    surround_points = ring_points((3000, 0), ring_sizes, ring, 10)
    # Along, a band is as long as its longest cell, that at a square corner; the wall has its slot to the groove's middle.
    along = shape.formula_profile((3000, 1000), ring_sizes, ring + [
        "more = sqrt((d - last_d) ^ 2 + max((d - last_d) ^ 2, (ds - last_ds) ^ 2) + (z - last_z) ^ 2)",
        "t = select(eq(i, 0), 0, t + more)",
        "last_d = d",
        "last_ds = ds",
        "last_z = z",
        "t; 0; select(or(eq(i, 1), eq(i, 9)), 0, 1)"
    ], count=10)
    shape.widths[along] = 620
    surround = shape.part_node("loft", (3900, 0), {"points": surround_points, "ring points": form["corners"], "profile": along, "around length": sizes["girth"]},
                               first_end="open", last_end="open", along="profile", hard_rings="or(eq(i, 0), eq(i, n - 1))")

    # The wall around it on the surround's outermost rings: fans about the top corners, a quad under the sill, and the four ends. The
    # wall's corners follow the rings: bottom left, bottom right, top right, top left, the front's and the back's of each in turn.
    wall_points = shape.formula_points((3900, 1000), {"half_length": sizes["half_length"], "height": height, "front": sizes["front"]}, [
        "x = select(or(eq(i, 0), eq(i, 3)), -half_length, half_length)",
        "y = select(lt(i, 2), 0, height)",
        "x; y; front",
        "x; y; -front"
    ], before=surround_points, count=4, width=560)
    cells = shape.formulas((3900, 1500), form.take(corners="int", crown="int", left="int"), [
        "int per = crown + corners - left + 3",                                # facets of a side
        "int facets = 2 * per"
    ], width=360)
    wall = shape.faces((4600, 1000), wall_points, form.take(flat="bool", corners="int", crown="int", left="int") | cells.take(per="int"), [
        "int back = floor(i / per)",
        "int f = i % per",                                                     # under the sill, the right end's, fans, the top's, fans, the left end's
        "bool top = eq(f, crown + 1)",
        "bool last = eq(f, per - 1)",
        "bool beyond = gt(f, crown + 1)",
        "int o = 9 * corners * back",                                          # the side's ring, and the wall's corners w, w + 2, w + 4, w + 6
        "int w = 10 * corners + back",
        "int a = o + select(beyond, left + f - crown - 2, f - 1)",             # a fan's edge of the ring, from a to b
        "int b = o + (a - o + 1) % corners",
        "int peak = o + crown",
        "if eq(f, 0): w; select(back, o, w + 2); o + 1; select(back, w + 2, o)",
        "if eq(f, 1): w + 2; select(back, o + 1, w + 4); select(back, w + 4, o + 1)",
        "if and(gt(f, 1), not(or(top, last))): w + select(beyond, 6, 4); select(back, a, b); select(back, b, a)",
        "if and(top, flat): w + 4; select(back, peak, w + 6); peak + 1; select(back, w + 6, peak)",
        "if and(top, not(flat)): w + 4; select(back, peak, w + 6); select(back, w + 6, peak)",
        "if last: w + 6; select(back, o, w); select(back, w, o)",
        "if eq(i, n - 1): w + 1; w + 2; w + 4; w + 3",                         # the ends: +x, -x, the top and the bottom; w is the back's
        "if eq(i, n - 1): w - 1; w + 5; w + 6; w",
        "if eq(i, n - 1): w + 5; w + 3; w + 4; w + 6",
        "if eq(i, n - 1): w - 1; w; w + 2; w + 1"
    ], count=cells["facets"], width=700, map="planar")
    shape.weld((5400, 0), surround, wall, node=shape.part)

    # The casing in the middle of the wall: a loop of four rings around the opening, its outer edge inside the wall.
    casing_points = ring_points((3000, 1900), sizes.take("casing", "embed", "casing_depth"), [
        "d = select(or(eq(i, 0), eq(i, 3)), embed, -casing)",
        "ds = d",
        "z = select(lt(i, 2), casing_depth, -casing_depth)"
    ], 4)
    casing = shape.part_node("loft", (3900, 1900), {"points": casing_points, "ring points": form["corners"], "around length": sizes["casing_girth"]},
                             first_end="loop", last_end="loop", slot=2)

    # Mullions stand on the sill and end in the wall over the head.
    bar_sizes = sizes.take("casing", "embed", "casing_depth")
    with shape.for_each((3000, 2900), "Mullions", "box", mullions, bars=("int", mullions), **form.take("a", "rx", "cx", "ry", "spring"), sill=sill_height, **bar_sizes) as each:
        at = each.formulas([
            "x = a * (2 * i + 1 - bars) / (bars + 1)",
            "bar = 0.7 * casing",
            "left = x - bar / 2",
            "right = x + bar / 2",
            "low = sill - embed",
            "over = (max(abs(x) - bar / 2, 0) + cx) / rx",                    # the cosine of the head's angle there
            "high = spring + ry * sqrt(max(1 - over * over, 0)) + embed",
            "front = 0.75 * casing_depth",
            "back = -front"
        ], width=460)
        shape.box((1100, 340), (at["left"], at["low"], at["back"]), (at["right"], at["high"], at["front"]), node=each.part, map_mode="along", map_axis="y", slot=2)
        shape.placed[each.output] = (1440, 340)
    upright = each.node
    # Transoms share the height; under a curved head the highest lies under the springing line.
    share = shape.formulas((2160, 3700), {"sill": sill_height, "casing": sizes["casing"], "transoms": ("int", transoms), **form.take("tall", flat="bool")}, [
        "pace = tall / max(transoms + flat, 1)",
        "first = sill + pace - select(flat, 0, 0.35 * casing)"
    ], width=460)
    with shape.for_each((3000, 3700), "Transoms", "box", transoms, a=form["a"], **share.take("pace", "first"), **bar_sizes) as each:
        at = each.formulas([
            "bar = 0.7 * casing",
            "y = first + pace * i",
            "low = y - bar / 2",
            "high = y + bar / 2",
            "right = a + embed",
            "left = -right",
            "front = 0.55 * casing_depth",
            "back = -front"
        ], width=460)
        shape.box((1100, 340), (at["left"], at["low"], at["back"]), (at["right"], at["high"], at["front"]), node=each.part, map_mode="along", map_axis="x", slot=2)
        shape.placed[each.output] = (1440, 340)
    level = each.node

    shape.shape_output(
        (6500, 0), (6100, 0), shape.part,
        id="architecture.window_wall", kit="architecture", display_name="Wall with window opening",
        description="Wall along X with a window opening at its center: a surround of a splayed reveal, a band and a groove on both "
                    "faces over a sloping sill, a flat, round or pointed head, and a casing with mullions and transoms in the "
                    "middle of the wall. Ends, top and bottom meet plain walls.",
        tags=["obstacle", "wall", "window", "tiles", "size:4x1"], material_slots=["wall", "trim", "wood"], collision="triangle_mesh",
        mirror_planes=["x", "z"], seam_sides=["-x", "+x", "-y", "+y"]
    )
    shape.show_parts(casing, upright, level)
    run = {"types": ["generic", "wall"]}
    x, y = 5700, 700
    connectors = {
        "start": shape.connector((x, y), "start", SIDES["-x"], at=("x", sizes["start"]), **run),
        "end":   shape.connector((x, y + 210), "end", SIDES["+x"], at=("x", sizes["half_length"]), **run),
        "base":  shape.connector((x, y + 420), "base", SIDES["-y"], up=(0.0, 0.0, 1.0), types=["wall-floor"]),
        "top":   shape.connector((x, y + 630), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", height), types=["generic", "rail"], rail_end="host")
    }
    shape.connector((x, y + 840), "front", SIDES["+z"], at=("z", sizes["front"]))
    shape.connector((x, y + 1050), "back", SIDES["-z"], at=("z", sizes["behind"]))
    wall_supplies(shape, connectors, length, height, thickness)
    wall_properties(shape, length, height, thickness)
    shape.detail_count(segments)

    for n, (what, room) in enumerate((("beside", sizes["jamb"]), ("above", sizes["header"]))):
        shape.check((x, y + 1300 + 300 * n), "combination", "less", f"the opening leaves {{a}} m of wall {what} it, less than {{b}} m", room, 0.15)
    # A sill the agent climbs makes the window a doorway, which then has to fit the agent.
    agent = shape.add("agent", (4900, 2700))
    doorway = shape.formulas((5200, 2700), {"sill": sill_height, "climb": (agent, "max climb")}, ["bool doorway = le(sill, climb)"], width=300)
    for n, (what, than, size, need) in enumerate((("width", "narrower", opening_width, CLEAR_WIDTH), ("height", "lower", opening_height, CLEAR_HEIGHT))):
        check = shape.check((x, y + 1900 + 300 * n), "walkability", "less", f"opening {what} {{a}} m is {than} than the agent's {{b}} m", size, (agent, need))
        shape.link(doorway["doorway"], check, "only if")

    for side in ("+x", "-x"):
        shape.handle(length, side)
    shape.handle(height, "+y", "from_base")
    for side in ("+z", "-z"):
        shape.handle(thickness, side, at=(0.12, 0.5, 0.5))        # beside the opening
    for side in ("+x", "-x"):
        shape.handle(opening_width, side, "inside", kind="line", at=(0.5, 0.5, 1.0))
    shape.from_base_handle(sill_height, "+y", at=(0.5, 0.5, 1.0))
    shape.from_base_handle(opening_height, "+y", at=(0.5, 0.5, 1.0), starts_at=sill_height)
    return shape


def author_tower(editor):
    shape = Shape_author(editor, "Tower", part="ring_wall")
    shape.image_zoom = 0.3
    profile = shape.choice((0, 0), "profile", "Plan", ("round", "square"))
    # In meters: the doorway and the agent fix the least width, whatever the module.
    width = shape.length((0, 420), "width", "Outer width above the batter", 3.0, (2.5, 16.0), (3.0, 6.0, 0.5), scale="meters")
    height = shape.length((0, 840), "height", "Height of the top floor", 1.5, (3.5, 30.0), (1.2, 3.0, 0.1), scale="wall_heights")
    batter = shape.input((0, 1260), name="batter", type="float", default=4.0, description="Outward slope of the walls below the door's head", unit="degrees",
                         min=0.0, max=10.0, derive={"min": 0.0, "max": 8.0, "step": 0.5})
    wall = shape.length((0, 1680), "wall", "Wall thickness", 0.4, (0.2, 0.7), (0.3, 0.6, 0.05), scale="meters")
    opening_width = shape.input((0, 2100), name="opening_width", type="float", default=1.2, description="Clear width of the doorway", unit="m", min=0.8, max=1.8)
    opening_height = shape.input((0, 2520), name="opening_height", type="float", default=2.2, description="Clear height of the doorway, under the lintel", unit="m",
                                 min=2.0, max=3.4)
    top = shape.choice((0, 2940), "top", "Top: a crenellated parapet, or flat for stacking", ("battlement", "flat"))
    slit_rows = shape.seeded_int((0, 3360), "slit_rows", "Rows of arrow slits above the doorway, as many as the height has room for", 1, (0, 2), (0, 2))
    shape.seed((-300, 0))

    # The plan is a polygon: 15 or 18 sides, three to a merlon with one across the front, or four. Corner k of it lies at the angle
    # (2 * k + start) * pi / sides from the front (+Z) toward +X, at the distance `corner` from the axis for a wall at 1.
    plan = shape.formulas((340, 0), {"profile": ("int", profile), "width": width, "wall": wall, "opening_width": opening_width}, [
        "bool is_round = eq(profile, 0)",
        "radius = width / 2",
        "inner = radius - wall",
        "int sides = select(is_round, 3 * clamp(round(single(single(single(2 * pi) * radius) / single(1.6))), 5, 6), 4)",
        "int start = 1 - sides + sides % 2",
        "corner = select(is_round, 1, sqrt(2))",
        "inscribe = select(is_round, cos(pi / sides), 1)",       # a side's distance from the axis over its corners'
        "door_half = opening_width / 2",
        "cut_half = door_half + single(0.04)"                            # the wall's cut is wider than the doorway's frame
    ], width=480)
    # single() in the rows of `slits`: a comparison decides how many rows of slits fit under the corbels or the top floor.
    levels = shape.formulas((340, 1000), {"top": ("int", top), "height": height, "batter": batter, "opening_height": opening_height, "slit_rows": ("int", slit_rows)}, [
        "bool battlement = eq(top, 0)",
        "cut = opening_height + single(0.1)",                    # the head of the wall's cut and of the battered base
        "soffit = height - single(0.3)",                         # the ceiling inside and the parapet's underside
        "wall_top = height - 0.18",                              # inside the top floor
        "corbel = min(0.4, single(soffit - cut) - single(0.2))",
        "lintel = min(0.3, 0.5 * (soffit - cut))",
        "lean = cut * single(tan(single(batter * single(pi / 180))))",                         # the batter's reach at the ground
        "limit = select(battlement, single(soffit - corbel) - single(0.15), soffit - single(0.2))",
        "first_top = single(cut + single(0.4)) + single(0.9)",
        "second_top = single(single(cut + single(0.4)) + 1.5) + single(0.9)",
        "int slits = min(slit_rows, le(first_top, limit) + le(second_top, limit))"
    ], width=620)
    around = plan.take("corner", sides="int", start="int")
    on_wall = plan.take("radius", "inner", "cut_half", is_round="bool")

    def distance(lateral, scale):
        """How far a point of a wall line at `scale` lies from the axis toward the wall's front, `lateral` along the wall from it."""
        return f"select(is_round, sqrt(max(single(single({scale} ^ 2) - single(({lateral}) ^ 2)), 0)), {scale})"

    def plan_corner(index):
        """The rows of a corner (at_x, at_z) of the plan at 1. single(): a last bit decides which corners lie beside an opening, and
        whether half a tile more goes around."""
        return [
            f"angle = single((2 * {index} + start) * single(pi)) / sides",
            "at_x = select(eq(corner, 1), sin(angle), round(corner * sin(angle)))",    # a square's corners are whole
            "at_z = select(eq(corner, 1), cos(angle), round(corner * cos(angle)))"
        ]

    outer, inner = [shape.formula_profile((1000, 400 * n), {**around, "scale": plan[scale]}, [
        *plan_corner("i"),
        "scale * at_x; scale * at_z"
    ], count=plan["sides"]) for n, scale in enumerate(("radius", "inner"))]
    # The doorway: its side at -X from the outer face to the inner one on the ground, then that at +X at the head of the cut.
    doorway = shape.formula_points((1000, 800), {**on_wall, "cut": levels["cut"]}, [
        "outside = " + distance("cut_half", "radius"),
        "inside = " + distance("cut_half", "inner"),
        "-cut_half; 0; outside",
        "-cut_half; 0; inside",
        "cut_half; cut; outside",
        "cut_half; cut; inside"
    ], width=560)
    # Arrow slits: on a round tower a sixth of a turn to either side of the ways left and right, those at the front where the doorway
    # leaves them room; on a square one two in each side and the back. Points 0 to 2 are the first side, outer, narrowest and inner.
    slit_count = shape.formulas((680, 1300), {**plan.take(is_round="bool"), "slits": ("int", levels["slits"])}, ["int slits_around = select(is_round, 4, 6)", "int count = slits_around * slits"], width=300)
    slits = shape.formula_points((1000, 1300), {**on_wall, "wall": wall, "cut": levels["cut"], "slits": ("int", levels["slits"])}, [
        "int row = i % slits",
        "int at = floor(i / slits)",
        "inner_half = min(single(0.22), single(0.2) * inner)",
        "front_outer = asin(cut_half / radius) + 0.14 / radius + asin(0.14 / radius)",   # the angle a slit at the front needs
        "front_inner = asin(cut_half / inner) + 0.14 / inner + asin(inner_half / inner)",
        "bool there = or(not(is_round), or(eq(at % 3, 0), lt(max(front_outer, front_inner), pi / 3)))",
        "turn = select(is_round, (at - 2 + ge(at, 2)) * pi / 3, select(ge(at, 2), floor(at / 2), -1) * pi / 2)",
        "along = select(is_round, 0, (at % 2 - 0.5) * inner)",
        "int through = j % 3",
        "lateral = along + select(lt(j, 3), -1, 1) * select(eq(through, 0), 0.14, select(eq(through, 1), 0.045, inner_half))",
        "scale = select(eq(through, 0), radius, select(eq(through, 1), radius - single(single(0.4) * wall), inner))",
        "out = " + distance("lateral", "scale"),
        "low = cut + 0.4 + 1.5 * row",
        # single(): the node leaves out a corner of the plan by its distance from a slit.
        "way_x = select(is_round, sin(turn), round(sin(turn)))",
        "way_z = select(is_round, cos(turn), round(cos(turn)))",
        "if there: single(lateral * way_z) + single(out * way_x); select(lt(j, 3), low, low + 0.9); single(out * way_z) - single(lateral * way_x)"
    ], count=slit_count["count"], around=6, width=860)
    shape.part_node("ring_wall", (1900, 0), {"outer": outer, "inner": inner, "high y": levels["wall_top"], "openings": doorway, "splayed openings": slits},
                    node=shape.part, clearance=0.07)

    # The battered base from one side of the doorway's frame to the other: a plinth course and the batter over it, whose back lies in
    # the wall. Its ends are in the jamb stones; the plan's corners between them go from -X around the back to +X.
    base = shape.formulas((680, 1900), {**plan.take("radius", "door_half", sides="int", start="int", is_round="bool"), "cut": levels["cut"], "lean": levels["lean"]}, [
        # single(): a corner of the plan is a point of the base or not by the angle of the end.
        "slope = cut - single(single(0.35) + single(0.07))",     # its height
        "sink = max(min(single(0.025), single(single(0.15) * lean) / slope), single(0.005))",
        "back = radius - sink",
        "rise = min(0.15, sink * slope / max(lean, 0.000001))",
        "foot = radius + lean + 0.07",
        "end_x = door_half + single(0.14)",
        "end_angle = single(atan2(end_x, single(" + distance("end_x", "back") + "))) + single(single(0.07) / radius)",
        "int nearest = (end_angle * sides / pi - start) / 2",    # the corner nearest to the end at +X
        "int last = nearest + le(single(single((2 * nearest + start) * single(pi)) / sides), end_angle)",   # the first beyond it
        "int rings = 2 * (sides - last) - sides % 2 + 2",
        "frame_front = " + distance("end_x", "foot") + " + 0.06"  # the doorway's frame stands out of the plinth
    ], width=620)
    base_points = shape.formula_points((1300, 1900), {**around, **plan.take("radius", is_round="bool"), "cut": levels["cut"], "lean": levels["lean"],
                                                      **base.take("back", "foot", "rise", "end_x", last="int")}, [
        "angle = (2 * (last + n - 2 - i) + start) * pi / sides",
        "bool at_end = or(eq(i, 0), eq(i, n - 1))",
        "r = select(or(eq(j, 0), eq(j, 4)), back, select(eq(j, 3), radius + lean, foot))",
        "y = select(lt(j, 2), 0, select(eq(j, 2), 0.35, select(eq(j, 3), 0.42, cut + rise)))",
        "x = select(at_end, select(eq(i, 0), -end_x, end_x), r * corner * sin(angle))",
        "x; y; select(at_end, " + distance("end_x", "r") + ", r * corner * cos(angle))"
    ], count=base["rings"], around=5, width=700)
    long_loft = {"map": "along", "around": "widest_cell", "along": "longest_cell"}
    battered = shape.part_node("loft", (2100, 1900), {"points": base_points}, ring_points=5, cells="2 * or(eq(i, 0), eq(i, n - 2))",
                               pieces=[["3", "4", "0"], ["3", "0", "1"], ["3", "1", "2"]], **long_loft)
    # The string course over it, around the whole tower.
    course_points = shape.formula_points((1300, 2600), {**around, "radius": plan["radius"], "cut": levels["cut"]}, [
        *plan_corner("(n - 1 - i)"),
        "scale = select(or(eq(j, 0), eq(j, 3)), radius - single(0.03), radius + single(0.06))",
        "scale * at_x; cut + select(eq(j, 0), -0.02, select(eq(j, 1), 0.02, select(eq(j, 2), 0.09, 0.15))); scale * at_z"
    ], count=plan["sides"], around=4, width=700)
    course = shape.part_node("loft", (2100, 2600), {"points": course_points}, ring_points=4, first_end="loop", last_end="loop", slot=1, **long_loft)

    # The doorway's surround: two jamb stones through the batter, and a gabled lintel on them.
    door = shape.formulas((1300, 3200), {**plan.take("radius", "door_half", is_round="bool"), "opening_height": opening_height, "lintel": levels["lintel"]}, [
        "jamb = door_half + 0.28",
        "lintel_end = jamb + 0.07",
        "jamb_back = " + distance("jamb", "radius") + " - 0.05",  # inside the wall's face at the stone's outer edge
        "lintel_back = " + distance("lintel_end", "radius") + " - 0.05",
        "jamb_top = opening_height + lintel / 2",
        "jamb_left = -jamb",
        "door_left = -door_half",
        "high = opening_height + lintel",
        "peak = high + lintel / 2"
    ], width=460)
    stones = [shape.box((2100, 3200 + 520 * n), (low, 0.0, door["jamb_back"]), (high, door["jamb_top"], base["frame_front"]), map_mode="along", map_axis="y", slot=1)
              for n, (low, high) in enumerate(((door["jamb_left"], door["door_left"]), (plan["door_half"], door["jamb"])))]

    def solid(position, points, bands, ring_points, node=None, **parameters):
        """The flat faces over bands between rings of points, and the polygons at its two ends, as a loft has them."""
        ends = [f"{k}" for k in reversed(range(ring_points))], [f"{ring_points} * n + {k}" for k in range(ring_points)]
        return shape.faces(position, points, {}, [
            f"int a = {ring_points} * i + j",
            f"int b = {ring_points} * i + (j + 1) % {ring_points}",
            f"a; b; b + {ring_points}; a + {ring_points}",
            *(f"if and(eq(i, n - 1), eq(j, 0)): {'; '.join(end)}" for end in ends)
        ], node=node, count=bands, around=ring_points, width=420, map="planar", edges="around_faces", **parameters)

    lintel_points = shape.formula_points((1750, 4300), {**door.take("lintel_end", "lintel_back", "high", "peak"), "low": opening_height, "front": base["frame_front"]}, [
        "z = select(i, front + 0.04, lintel_back)",
        "-lintel_end; low; z",
        "lintel_end; low; z",
        "lintel_end; high; z",
        "0; peak; z",
        "-lintel_end; high; z"
    ], count=2, width=380)
    lintel = solid((2300, 4300), lintel_points, 1, 5, slot=1)

    # The top floor behind the parapet, or a flat course a little proud of the wall.
    head = shape.formulas((1300, 5000), {"width": width, **plan.take("radius", "corner", is_round="bool", sides="int"), "height": height}, [
        "outer = radius + 0.25",
        "walk = outer - 0.35",                                   # the inside of the parapet
        "sill = height + 1",
        "int crenels = clamp(round(single(width / single(2.6))), 1, 6)",     # on a side of a square tower; single(): a count
        "crenel = 2 / (1.6 * (crenels + 1) + crenels)",          # its width, where the tower's half width is 1
        "merlon = 1.6 * crenel",
        "int merlons = select(is_round, sides / 3, 4 * crenels)",
        "spread = corner * sides * sin(pi / sides) / pi",       # the plan's length around over that of a circle
        "int between = clamp(round(single(width / 0.75)) - 1, 1, 7)",        # corbels on a side between those at the corners
        "int corbels = select(is_round, sides, 4 * (between + 1))"
    ], width=560)
    def turned(y, inputs, rows):
        """The tower's plan carried up through rows of (scale, y, slot of the band below), between a ceiling and a floor. The texture takes a
        scale for the radius of a circle as long as the plan."""
        given = {"height": height, "soffit": levels["soffit"], **inputs}
        rings = shape.formula_profile((1650, y), {"spread": head["spread"], **given}, [f"spread * ({scale}); {top_y}; {slot}" for scale, top_y, slot in rows])
        scale = rows[-1][0]
        for k in range(len(rows) - 2, -1, -1):
            scale = f"select(le(i, {k}), {rows[k][0]}, {scale})" if rows[k][0] != rows[k + 1][0] else scale
        corners = shape.formula_points((1950, y), {**inputs, **around}, [
            *plan_corner("j"),
            f"scale = {scale}",
            "scale * at_x; p.y; scale * at_z"
        ], over=rings, around=plan["sides"], width=320)
        return shape.part_node("loft", (2300, y), {"points": corners, "ring points": plan["sides"], "profile": rings}, along="profile", first_slot=0, last_slot=2)

    floor = turned(5000, head.take("outer", "walk", "sill"), [
        ("outer", "soffit", 1), ("outer", "height", 1), ("outer", "sill", 0), ("walk", "sill", 1), ("walk", "height", 0)
    ])
    flat = turned(5600, {"radius": plan["radius"]}, [("radius + 0.04", "soffit", 1), ("radius + 0.04", "height", 1)])

    # A merlon follows the parapet: over three corners of a round tower, around each corner of a square one and straight between.
    with shape.for_each((2300, 6200), "Merlons", "faces", head["merlons"], **around, **plan.take(is_round="bool"), **head.take("outer", "walk", "sill", "crenel", "merlon", crenels="int")) as each:
        run = each.formulas([
            "int side = floor(i / crenels)",
            "int nth = i % crenels",                             # along a side, 0 at the corner
            "int rings = select(or(is_round, eq(nth, 0)), 3, 2)",
            "int bands = rings - 1",
            "angle = select(is_round, 2 * floor(sides / 2) + 6 * i + start, 2 * side + start) * pi / sides",   # of the first corner
            "turn = (side - 1) * pi / 2",                        # the direction out of the side
            "from = nth * (crenel + merlon)",
            "top = sill + 0.76",
            "peak = sill + 0.9"
        ], width=560)

        def rings(y, points):
            return shape.formula_points((1000, y), {
                "is_round": ("bool", each.inputs["is_round"]), "sides": ("int", each.inputs["sides"]), **{name: each.inputs[name] for name in ("corner", "outer", "walk", "sill", "merlon")},
                **run.take("angle", "turn", "from", "top", "peak", nth="int")
            }, [
                "int t = n - 1 - i",                             # from the run's last point back to its first
                "at = angle + select(is_round, t * 2 * pi / sides, 0)",
                "along = select(is_round, 0, select(eq(nth, 0), max(t - 1, 0), from / merlon + t) * merlon)",
                "before = select(or(is_round, nth + t), 0, merlon)",      # around the corner, on the side before
                "x = corner * sin(at) + along * cos(turn) - before * sin(turn)",
                "z = corner * cos(at) - along * sin(turn) - before * cos(turn)",
                *(f"({r}) * x; {y_}; ({r}) * z" for r, y_ in points)
            ], count=run["rings"], width=700)

        body = rings(340, [("walk + 0.02", "sill"), ("outer - 0.02", "sill"), ("outer - 0.02", "top"), ("walk + 0.02", "top")])
        solid((1900, 340), body, run["bands"], 4, node=each.part)
        coping = shape.part_node("loft", (1900, 1100), {"points": rings(1100, [("walk - 0.04", "top"), ("outer + 0.04", "top"), ("outer + 0.04", "top + 0.056"),
                                                                              ("(walk + outer) / 2", "peak"), ("walk - 0.04", "top + 0.056")])}, ring_points=5, slot=1, **long_loft)
        shape.link(coping, each.output, "part")
        shape.placed[each.output] = (2400, 340)
    merlons = each.node

    # The corbels under it: one at each corner, and along a square tower's sides, with a nose that slopes back to the wall.
    with shape.for_each((2300, 6800), "Corbels", "loft", head["corbels"], **around, **plan.take("radius", is_round="bool"), between=("int", head["between"]), **levels.take("soffit", "corbel")) as each:
        points = shape.formula_points((340, 700), {"k": ("int", each.i), **{name: (type_name, each.inputs[name]) for name, type_name in (
            ("corner", "float"), ("sides", "int"), ("start", "int"), ("radius", "float"), ("is_round", "bool"), ("between", "int"), ("soffit", "float"), ("corbel", "float"))}}, [
            "int side = select(is_round, k, floor(k / (between + 1)))",
            "int nth = select(is_round, 0, k % (between + 1))",  # along a side, 0 at the corner
            "angle = (2 * side + start) * pi / sides",
            "turn = select(nth, (side - 1) * pi / 2, angle)",    # the way out
            "along = 2 * nth / (between + 1)",
            "x = radius * (corner * sin(angle) + along * cos(turn))",
            "z = radius * (corner * cos(angle) - along * sin(turn))",
            # Its sides stay inside the wall at their back and under the parapet at their nose.
            "half = select(is_round, clamp(0.4 * radius * sin(pi / sides), 0.08, 0.3), 0.09)",
            "bend = half * select(nth, 0, tan(pi / sides))",
            "back = 0.06 + bend",
            "reach = 0.25 * select(or(is_round, nth), 1, sqrt(2)) - bend - 0.05",
            "lateral = select(i, -half, half)",
            "out = select(lt(j, 2), -back, reach)",
            "x + lateral * cos(turn) + out * sin(turn); select(or(eq(j, 0), eq(j, 3)), soffit + 0.03, soffit - corbel * select(eq(j, 1), 1, 0.3)); z - lateral * sin(turn) + out * cos(turn)"
        ], count=2, around=4, width=860)
        shape.part_node("loft", (1400, 700), {"points": points}, node=each.part, ring_points=4, slot=1, **long_loft)
        shape.placed[each.output] = (1800, 700)
    crown = shape.part_node("switch_part", (2700, 5000), {"index": top, "option 0": floor, "option 1": flat})
    shape.join_option(crown, 0, merlons, each.node)

    shape.shape_output(
        (3500, 0), (3100, 0), shape.part,
        id="architecture.tower", kit="architecture", display_name="Tower",
        description="Medieval tower segment, round or square, standing at its origin: a plinth and a battered base under a string "
                    "course, a doorway in a stone surround at the front (+Z) into the hollow inside, rows of splayed arrow slits away "
                    "from the side connectors, and a walkable top floor at the height behind a parapet on corbels with coped merlons, "
                    "or a flat top a further segment stands on.",
        tags=["walkable", "obstacle", "opening", "tower", "medieval", "size:3x3x1.5"], material_slots=["wall", "trim", "floor"],
        normal_style="smooth_with_hard_edges", hard_edge_angle=30.0, default_shading="smooth", collision="triangle_mesh", origin_rule="base_contains_origin"
    )
    shape.show_parts(battered, course, *stones, lintel, crown)
    x, y = 3100, 700
    shape.base_and_top((x, y), height)
    # Walls joined to the sides end inside the tower's wall.
    reach = shape.formulas((2700, 700), {"width": width, "height": height, "wall": wall, "opening_width": opening_width, "opening_height": opening_height,
                                         **plan.take("inner", "inscribe"), "walk": head["walk"]}, [
        "right = (width - wall) / 2",
        "left = -right",
        "inside = width - 2 * wall",
        "least_inside = opening_width + 0.4",
        "least_height = opening_height + 0.9",
        "room = 2 * inner * inscribe",
        "walkway = 2 * walk * inscribe"
    ], width=460)
    shape.connector((x, y + 420), "opening_front", SIDES["+z"], at=("z", base["frame_front"]))
    shape.connector((x, y + 630), "left", SIDES["-x"], at=("x", reach["left"]))
    shape.connector((x, y + 840), "right", SIDES["+x"], at=("x", reach["right"]))
    shape.connector((x, y + 1050), "back", SIDES["-z"], at=("z", reach["left"]))
    shape.check((x, y + 1300), "combination", "less", "the inside, {a} m wide, is narrower than the doorway's {c} m and 0.4 m", reach["inside"], reach["least_inside"], opening_width)
    shape.check((x, y + 1600), "combination", "less", "height {a} m leaves no top floor above the doorway's {c} m and 0.9 m", height, reach["least_height"], opening_height)
    agent = shape.add("agent", (2700, 2000))
    for n, (what, than, size, need) in enumerate((("width", "narrower", opening_width, CLEAR_WIDTH), ("height", "lower", opening_height, CLEAR_HEIGHT))):
        shape.check((x, y + 1900 + 300 * n), "walkability", "less", f"opening {what} {{a}} m is {than} than the agent's {{b}} m", size, (agent, need))
    shape.check((x, y + 2500), "walkability", "less", "the inside is narrower than the agent's {b} m", reach["room"], (agent, CLEAR_WIDTH))
    walkway = shape.check((x, y + 2800), "walkability", "less", "the walkway is narrower than the agent's {b} m", reach["walkway"], (agent, CLEAR_WIDTH))
    shape.link(levels["battlement"], walkway, "only if")

    shape.from_base_handle(height, "+y")
    for side in ("+x", "-x"):
        shape.handle(opening_width, side, "inside", kind="line", at=(0.5, 0.15, 1.0))
    shape.from_base_handle(opening_height, "+y", at=(0.5, 0.5, 1.0))
    for side in ("+x", "-x"):
        shape.handle(width, side, kind="line", at=(0.5, 0.6, 0.5))
    return shape


def author_tunnel(editor):
    shape = Shape_author(editor, "Tunnel", part="faces")
    shape.image_zoom = 0.3
    length = shape.length((0, 0), "length", "Size along X", 2.0, (1.0, 32.0), (2.0, 6.0, 1.0))
    bore_width = shape.input((0, 420), name="bore_width", type="float", default=2.0, description="Clear width of the bore", unit="m", min=1.2, max=8.0,
                             default_scale="meters")
    bore_height = shape.input((0, 840), name="bore_height", type="float", default=2.4, description="Clear height of the bore", unit="m", min=2.3, max=8.0,
                              default_scale="meters")
    wall = shape.length((0, 1260), "wall", "Thickness of the stone beside and over the bore", 0.3, (0.1, 2.0), (0.2, 0.5, 0.05), scale="meters")
    profile = shape.choice((0, 1680), "profile", "A round head, a pointed head, or a lintel", ("round", "pointed", "square"))
    shape.seed((-300, 0))
    segments = shape.input((0, 2100), name="segments", type="int", default=12, description="Segments along a round or a pointed head", unit="count",
                           min=2, max=48)

    # The head: n segments over the jambs, on a circle's arc for a pointed head, pressed down where it is lower than 1.2 of its half
    # width.
    form = shape.formulas((340, 0), {"length": length, "bore_width": bore_width, "bore": bore_height, "wall": wall, "profile": ("int", profile),
                                     "segments": ("int", segments)}, [
        "bool pointed = eq(profile, 1)",
        "bool square = eq(profile, 2)",
        "a = 0.5 * bore_width",
        "deck = 0.1",                                            # the walking surface over the base
        "rise = min(select(pointed, 1.3 * a, a), 0.6 * bore)",
        "int steps = select(pointed, 2 * floor(segments / 2), segments)",     # of the head
        "int corners = select(square, 4, steps + 3)",              # points of the bore's outline, from the right foot
        "int edges = corners - 1",
        "int crown = floor(corners / 2)",
        "jamb = bore - rise",
        "shift = deck + bore - rise",                             # of the head over the base
        "steep = max(rise, 1.2 * a)",                            # the rise of a pointed head's circle
        "center = (steep * steep - a * a) / (2 * a)",
        "radius = a + center",
        "squash = rise / steep",
        "apex = atan2(steep, center)",
        "half_l = 0.5 * length",
        "start = -half_l",
        "outer = a + wall",
        "height = deck + bore + wall"
    ], width=560)

    # The outline in (z, y).
    outline = shape.formula_profile((1100, 0), {**form.take("a", "rise", "deck", "shift", "center", "radius", "squash", "apex", pointed="bool",
                                                          square="bool", steps="int", corners="int"), "bore": bore_height}, [
        "int h = i - 1",
        "bool mirrored = gt(2 * h, steps)",
        "int g = select(mirrored, steps - h, h)",
        "angle = select(pointed, apex * 2 * g / steps, pi * g / steps)",
        "x = select(eq(g, 0), a, select(eq(2 * g, steps), 0, select(pointed, radius * cos(angle) - center, a * cos(angle))))",
        "y = select(eq(g, 0), 0, select(eq(2 * g, steps), rise, select(pointed, squash * radius, rise) * sin(angle)))",
        "bool foot = or(eq(i, 0), eq(i, corners - 1))",
        "z = select(square, select(lt(i, 2), a, -a), select(foot, select(eq(i, 0), a, -a), select(mirrored, -x, x)))",
        "up = select(square, select(or(eq(i, 1), eq(i, 2)), deck + bore, deck), select(foot, deck, y + shift))",
        "z; up"
    ], count=form["corners"])
    shape.widths[outline] = 900

    # Each section point at the start and at the end: the block's eight, then the outline's.
    corners = shape.formula_points((2100, 0), form.take("half_l", "outer", "a", "deck", "height"), [
        "x = select(eq(j, 0), -half_l, half_l)",
        "z = select(lt(i, 4), select(eq(i, 0), -outer, select(eq(i, 1), -a, select(eq(i, 2), a, outer))), select(lt(i, 6), outer, -outer))",
        "y = select(lt(i, 4), 0, select(or(eq(i, 4), eq(i, 7)), deck, height))",
        "x; y; z"
    ], count=8, around=2, width=640)
    points = shape.formula_points((2100, 500), form.take("half_l"), [
        "select(eq(j, 0), -half_l, half_l); p.y; p.x"
    ], over=outline, around=2, before=corners)

    # Each outline point's length from the right foot along the head's curve, not its segments: the curve is measured in 64 samples,
    # and a head point j at t = j / steps reads between two of them. steps is at most 48, so no two read the same pair.
    along = shape.formula_profile((2100, 1000), {**form.take("a", "rise", "center", "radius", "squash", "apex", "jamb", pointed="bool",
                                                          square="bool", steps="int"), "bore": bore_height}, [
        "u = i / 64",
        "bool mirrored = gt(i, 32)",
        "v = select(mirrored, 1 - u, u)",
        "angle = select(pointed, apex * 2 * v, pi * v)",
        "x = select(pointed, radius * cos(angle) - center, a * cos(angle))",
        "y = select(pointed, squash * radius, rise) * sin(angle)",
        "z = select(mirrored, -x, x)",
        "before = sum",
        "sum = select(eq(i, 0), 0, sum + sqrt((z - last_z) ^ 2 + (y - last_y) ^ 2))",
        "last_z = z",
        "last_y = y",
        "int j = ceil((i - 1) * steps / 64)",
        "at = j * 64 / steps",
        "int low = min(floor(at), 63)",
        "square_at = select(eq(i, 0), 0, select(eq(i, 1), bore, select(eq(i, 2), bore + 2 * a, 2 * bore + 2 * a)))",
        "head_at = select(eq(i, 0), 0, jamb + before + (at - low) * (sum - before))",
        # Two rows: a profile takes 256 points over all indices, met or not.
        "if select(square, lt(i, 4), or(eq(i, 0), eq(low, i - 1))): select(square, square_at, head_at); 0",
        "if and(not(square), eq(i, 64)): 2 * jamb + sum; 0"
    ], count=65)
    shape.widths[along] = 900
    # The bore maps along X: u along X from the start, v around the outline. The block's points are on planar faces alone.
    texture = shape.formula_points((3100, 500), {"length": length}, [
        "j * length; p.x; 0"
    ], over=along, around=2, before=corners)

    # The narrowest of the bore up to the agent's head, over the outline's edges on the +Z side.
    agent = shape.add("agent", (2100, 2100))
    walk = shape.formula_points((3100, 2100), {**form.take("a", "deck"), "bore": bore_height, "h": (agent, CLEAR_HEIGHT)}, [
        "level = deck + h",
        "bool edge = and(gt(i, 0), and(gt(last_z, 0), and(gt(p.y, last_y), and(le(last_y, level), ge(p.y, level)))))",
        "at = last_z + (p.x - last_z) * (level - last_y) / select(edge, p.y - last_y, 1)",
        "clear = select(eq(i, 0), 2 * a, select(edge, min(clear, 2 * max(at, 0)), clear))",
        "last_z = p.x",
        "last_y = p.y",
        "if eq(i, n - 1): select(gt(level, single(deck + bore)), 0, clear); 0; 0"
    ], over=outline, width=900)
    width = shape.part_node("point_at", (4100, 2100), {"points": walk}, index=-1)

    # One facet to an index, in the order of the C++ shape: under the floor line and the fans at both ends by turns (the fans'
    # triangles go around the section), the block's eight sides, the bore from its left foot to its right one, the floor. A point
    # of the section has its point at the start and the next one at the end; the outline's are 8 on.
    facets = shape.formulas((3100, 0), form.take(edges="int"), [
        "int fans = 6 + 2 * (edges + 3)",                                  # where the fans end, and the sides and the bore after
        "int sides = fans + 8",
        "int facets = sides + edges + 1"
    ], width=360)
    bore_faces = shape.faces((4100, 0), points, {**form.take(corners="int", edges="int", crown="int"), **facets.take(fans="int", sides="int")}, [
        "int left = corners + 7",                                          # the section's point at the left foot; 8 is the right one
        # Under the floor line: three quads.
        "int q = floor(i / 2)",
        "int qc = select(eq(q, 0), left, select(eq(q, 1), 8, 4))",
        "int qd = select(eq(q, 0), 7, select(eq(q, 1), left, 8))",
        "if and(lt(i, 6), eq(i % 2, 0)): planar 2 * q; 2 * q + 2; 2 * qc; 2 * qd",
        "if and(lt(i, 6), eq(i % 2, 1)): planar 2 * qd + 1; 2 * qc + 1; 2 * q + 3; 2 * q + 1",
        # The fans: triangle t is the edge `edge` of the outline to a corner of the block, or one of the three between two fans.
        "int t = floor((i - 6) / 2)",
        "bool between = or(eq(t, 1), or(eq(t, crown + 1), eq(t, edges + 1)))",
        "int edge = select(eq(t, 0), 0, select(le(t, crown), t - 1, select(eq(t, edges + 2), edges - 1, t - 2)))",
        "int hub = select(eq(edge, 0), 4, select(eq(edge, edges - 1), 7, select(lt(edge, crown), 5, 6)))",
        "int u = select(between, select(eq(t, 1), 4, select(eq(t, edges + 1), 6, 5)), hub)",
        "int v = select(between, select(eq(t, 1), 5, select(eq(t, edges + 1), 7, 6)), edge + 9)",
        "int w = select(between, select(eq(t, 1), 9, select(eq(t, edges + 1), left - 1, crown + 8)), edge + 8)",
        "bool fan = and(ge(i, 6), lt(i, fans))",
        "if and(fan, eq(i % 2, 0)): planar 2 * u; 2 * v; 2 * w",
        "if and(fan, eq(i % 2, 1)): planar 2 * w + 1; 2 * v + 1; 2 * u + 1",
        # The block's sides, the bore and the floor, each along X.
        "int k = i - fans",
        "int r = (k + 1) % 8",
        "if and(ge(i, fans), lt(i, sides)): planar 2 * r; 2 * k; 2 * k + 1; 2 * r + 1",
        "int s = 16 + 2 * (edges - 1 - (i - sides))",                      # the bore's edge at the start
        "if and(ge(i, sides), lt(i, sides + edges)): s; s + 2; s + 3; s + 1",
        "if eq(i, sides + edges): slot 1: planar 2 * left; 16; 17; 2 * left + 1"
    ], node=shape.part, count=facets["facets"], map="given", links={"texture points": texture}, width=900)

    shape.shape_output((5200, 0), (4850, 0), shape.part,
        id="architecture.tunnel", kit="architecture", display_name="Tunnel",
        description="Tunnel segment along X: a block of stone with a bore through it over a flat floor (slot floor) 0.1 m over "
                    "the base. The bore has jambs under a round head, a pointed head, or a lintel. Segments join end to "
                    "start.",
        tags=["walkable", "opening", "tunnel", "tiles", "size:2x2.6x2.8"], material_slots=["stone", "floor"],
        normal_style="smooth_with_hard_edges", hard_edge_angle=46.0, default_shading="smooth", collision="triangle_mesh",
        mirror_planes=["x"])
    for k, (name, side, x) in enumerate((("start", "-x", "start"), ("end", "+x", "half_l"))):
        connector = shape.connector((4850, 700 + 210 * k), name, SIDES[side], at=("x", form[x]))
        shape.link(form["deck"], connector, "y")
    shape.connector((4850, 1120), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.check((5200, 900), "walkability", "less", "opening width {a} m is narrower than the agent's {b} m", (width, "x"), (agent, CLEAR_WIDTH))
    shape.check((5200, 1200), "walkability", "less", "opening height {a} m is lower than the agent's {b} m", bore_height, (agent, CLEAR_HEIGHT))
    shape.detail_count(segments)
    for side in ("+x", "-x"):
        shape.handle(length, side, at=(0.5, 0.95, 0.5))                  # over the opening
    for side in ("+z", "-z"):
        shape.handle(bore_width, side, kind="line", at=(1.0, 0.25, 0.5))
    shape.from_base_handle(bore_height, "+y", at=(0.05, 0.5, 0.5))
    return shape


# By order: doric, ionic, corinthian. Lengths in shaft diameters; the rings are (radius, y above the plinth) of the base, whose
# first one is under the plinth's top, and (radius beyond the shaft's top, y above it) of the capital, whose last one is in the abacus.
COLUMN_ORDERS = ["doric", "ionic", "corinthian"]
ATTIC_BASE = [(0.66, -0.02), (0.71, 0.04), (0.69, 0.10), (0.61, 0.13), (0.56, 0.17), (0.58, 0.21), (0.61, 0.24), (0.60, 0.28), (0.53, 0.32)]
COLUMN_BASES = [[(0.60, 0.0), (0.63, 0.03), (0.63, 0.09), (0.58, 0.13), (0.53, 0.16)], ATTIC_BASE, ATTIC_BASE]
COLUMN_CAPITALS = [
    [(0.005, 0.0), (0.02, 0.03), (0.005, 0.05), (0.02, 0.07), (0.07, 0.12), (0.11, 0.19)],
    [(0.005, 0.0), (0.04, 0.05), (0.07, 0.28)],
    [(0.005, 0.0), (0.02, 0.35), (0.06, 0.75), (0.14, 1.01)]
]


def author_column(editor):
    shape = Shape_author(editor, "Column", part="lathe")
    shape.image_zoom = 0.5
    order = shape.choice((0, 0), "order", "Classical order: base and capital", COLUMN_ORDERS)
    height = shape.length((0, 420), "height", "Size along Y, to the top of the abacus", 1.0, (0.5, 24.0), (0.8, 1.6, 0.05), scale="wall_heights")
    width = shape.length((0, 840), "width", "Diameter of the shaft at its foot", 0.5, (0.1, 4.0), (0.3, 0.9, 0.05))
    flutes = shape.seeded_int((0, 1260), "flutes", "Flutes around the shaft; 0 for a plain shaft", 20, (0, 24), (12, 24))
    taper = shape.input((0, 1680), name="taper", type="float", default=0.15, description="How much narrower the shaft's top is than its foot", unit="ratio", min=0.0, max=0.3,
                        derive={"min": 0.0, "max": 0.2, "step": 0.01})
    shape.seed((-300, 0))
    segments = shape.input((0, 2100), name="segments", type="int", default=16, min=8, max=20, unit="count", description="Sides of the base and the capital")

    # single(): the leaves are 2.5 mm thick on the thinnest column, so their normals show the last bit of a height.
    high = {name: f"single({pick('order', values)})" for name, values in {"plinth": (0, 0.14, 0.14), "base": (0.16, 0.32, 0.32), "capital": (0.18, 0.27, 1.0),
                                                                                             "abacus": (0.16, 0.08, 0.13)}.items()}
    sizes = shape.formulas((400, 0), {"order": ("int", order), "height": height, "wide": width, "taper": taper}, [
        f"parts = {mul(add(high['plinth'], high['base'], high['capital'], high['abacus']), 'wide')}",
        "up = min(1, single(height / 2 / parts)) * wide",        # a diameter upright: base and capital keep to half the height
        f"foot = {high['plinth']} * up",
        f"abacus = height - {mul(high['abacus'], 'up')}",
        f"neck = abacus - {mul(high['capital'], 'up')}",         # where the capital begins
        "bell = abacus - neck",
        f"base_low = foot + {mul(constant(pick('order', (0, -0.02, -0.02))), 'up')}",  # the first and the last ring to the bit, so that the caps are flat
        f"base_high = foot + {mul(high['base'], 'up')}",
        "top_radius = 0.5 * wide * single(1 - taper)",
        f"capital_high = neck + {mul(constant(pick('order', (0.19, 0.28, 1.01))), 'up')}",
        "plinth_side = 0.75 * wide",
        "plinth_back = -plinth_side",
        f"side = 0.5 * wide * {pick('order', (1.26, 1.15, 1.45))}",
        "back = -side",
        "bool has_plinth = gt(order, 0)",
        "int scrolls = select(eq(order, 1), 2, 0)",
        "int leaves = select(eq(order, 2), 16, 0)",
        "int corners = select(eq(order, 2), 4, 0)"
    ], width=560)

    def rings(y, options, links):
        """A profile of the order, in diameters, at its place."""
        chosen = shape.add("switch_profile", (1500, y))
        shape.link(order, chosen, "index")
        for n, rows in enumerate(options):
            profile = shape.part_node("profile", (1140, y + 200 * n), links, rows=[list(row) for row in rows])
            shape.link(profile, chosen, f"option {n}")
        return chosen

    plinth = shape.box((1500, -500), (sizes["plinth_back"], 0.0, sizes["plinth_back"]), (sizes["plinth_side"], sizes["foot"], sizes["plinth_side"]))
    chosen = shape.part_node("switch_part", (1860, -500), {"index": sizes["has_plinth"], "option 1": plinth})
    base = shape.lathe((1860, 0), rings(0, COLUMN_BASES, {"scale x": width, "scale y": sizes["up"], "offset y": sizes["foot"]}),
                       {"segments": segments, "bottom y": sizes["base_low"], "top y": sizes["base_high"]}, node=shape.part, bottom="point", top="point")

    # The shaft's section is unit wide: plain sides, or flutes with rounded grooves between sharp edges (doric) or flat fillets.
    # It keeps its width to a third of its height, then tapers.
    flute = shape.formulas((400, 900), {"order": ("int", order), "flutes": ("int", flutes), "sides": ("int", segments)}, [
        "int edges = select(eq(order, 0), 1, 2)",
        "int grooves = max(2, round(single(2 * sides / max(flutes, 1))) - edges)",
        "int around = select(eq(flutes, 0), 2 * sides, flutes * (edges + grooves))",
        "deep = select(eq(order, 0), 0.07, 0.08)",
        "span = 2 * pi / max(flutes, 1)",
        "fillet = select(eq(order, 0), 0, 0.2) * span"
    ])
    section = shape.formula_profile((1140, 900), {"flutes": ("int", flutes), **flute.take("deep", "span", "fillet", edges="int", grooves="int")}, [
        "int per = edges + grooves",
        "int m = i % per",
        "bool edge = lt(m, edges)",
        "s = (m - edges + 1) / (grooves + 1)",
        "from_center = select(edge, select(eq(edges, 1), 0, (m - 0.5) * fillet), fillet / 2 + (span - fillet) * s)",
        "angle = select(eq(flutes, 0), 2 * pi * i / n, span * floor(i / per) + from_center)",
        "r = select(or(eq(flutes, 0), edge), 1, 1 - deep * sin(pi * s))",
        "r * cos(angle); -r * sin(angle)"
    ], count=flute["around"])
    ends = shape.formulas((1140, 1500), {"wide": width, **sizes.take("up", "neck", "base_high", "top_radius")}, [
        "low = base_high - 0.03 * up", "high = neck + 0.02 * up", "radius = wide / 2"])
    stations = shape.formula_profile((1500, 1500), {**ends.take("low", "high", "radius"), **sizes.take("top_radius")}, [
        "radius; low", "radius; low + (high - low) / 3", "top_radius; high"])
    shaft = shape.lathe((1860, 900), stations, {"plan": section, "bottom y": ends["low"], "top y": ends["high"]}, bottom="point", top="point")

    capital = shape.lathe((1860, 2100), rings(2100, COLUMN_CAPITALS, {"scale x": width, "scale y": sizes["up"], "offset x": sizes["top_radius"], "offset y": sizes["neck"]}),
                          {"segments": segments, "bottom y": sizes["neck"], "top y": sizes["capital_high"]}, bottom="point", top="point")
    abacus = shape.box((1860, 2700), (sizes["back"], sizes["abacus"], sizes["back"]), (sizes["side"], height, sizes["side"]))

    # Ionic: two scrolls along Z on the sides, each with an eye standing out of its faces, and the channel between them.
    scroll = shape.formulas((1140, 3200), {"wide": width, **sizes.take("up", "abacus")}, [
        "radius = 0.17 * up", "eye = 0.06 * up", "x = wide / 2", "left = -x", "y = abacus - radius", "top = abacus + 0.01 * up",
        "front = 0.42 * wide", "back = -front", "out = front + 0.03 * wide", "in = -out"])
    channel = shape.box((1500, 3200), (scroll["left"], scroll["y"], scroll["back"]), (scroll["x"], scroll["top"], scroll["front"]))
    channels = shape.part_node("switch_part", (1860, 3200), {"index": sizes["scrolls"], "option 1": channel})
    with shape.for_each((1860, 3700), "Scrolls", "transform_part", sizes["scrolls"], segments=("int", segments), **scroll.take("radius", "eye", "x", "y", "front", "back", "out", "in")) as each:
        read = each.inputs
        place = shape.formulas((340, 0), {"i": each.i, "x": read["x"], "y": read["y"]}, ["vec3 at = (2 * i - 1) * x; y; 0"])
        drum = shape.part_node("prism", (720, 0), {"segments": read["segments"], "radius": read["radius"], "low y": read["back"], "high y": read["front"]})
        eye = shape.part_node("prism", (720, 400), {"radius": read["eye"], "low y": read["in"], "high y": read["out"]}, segments=8)
        lying = shape.part_node("transform_part", (1100, 0), {"in": drum, "translation": place["at"]}, node=each.part, rotation=[90.0, 0.0, 0.0])
        shape.link(eye, lying, "in")
        shape.placed[each.output] = (1460, 0)
    scrolls = each.node

    def leaves(y, label, count, rows, thick):
        """Leaves around the bell that rise and curl out; rows are those of row, start, rise, out and wide."""
        with shape.for_each((1860, y), label, "leaf", count, wide=width, **sizes.take("neck", "bell", "top_radius")) as each:
            along = lambda reach: f"{add('base.x', mul(reach, 'ahead'))}; %s; {add('base.z', '-' + mul(reach, 'aside'))}"
            leaf = each.formulas([
                *rows,
                f"angle = {mul(TURN, 'turn')} / 8",
                f"ahead = {cosine('angle')}",
                f"aside = {sine('angle')}",
                "climb = rise * bell",
                f"foot = top_radius + {mul(constant(0.01), 'wide')}",
                f"vec3 base = foot * ahead; {add('neck', mul('start', 'bell'))}; -foot * aside",
                f"vec3 base_handle = {along(mul(constant(0.05), 'wide')) % add('base.y', mul(constant(0.45), 'climb'))}",
                f"vec3 tip_handle = {along(mul(constant(0.4), 'out', 'wide')) % add('base.y', mul(constant(0.95), 'climb'))}",
                f"vec3 tip = {along(mul('out', 'wide')) % add('base.y', mul(constant(0.82), 'climb'))}",
                "across = broad * wide",
                "thickness = single(0.025) * wide"
            ], width=520)
            shape.part_node("leaf", (980, 0), {"base": leaf["base"], "base handle": leaf["base_handle"], "tip handle": leaf["tip_handle"], "tip": leaf["tip"], "width": leaf["across"],
                                               "thickness": leaf["thickness"]}, node=each.part, section="thick" if thick else "flat", widest_at=0.45, base_width=0.5, steps=3)
            shape.placed[each.output] = (1360, 0)
        return each.node

    # Corinthian: two rows of eight leaves, and four scrolls that reach for the corners of the abacus.
    acanthus = leaves(4100, "Leaves", sizes["leaves"], [
        "bool upper = ge(i, 8)", "turn = i % 8 + select(upper, 0.5, 0)", "start = select(upper, 0.05, 0.02)", "rise = select(upper, 0.75, 0.45)",
        "out = select(upper, 0.20, 0.16)", "broad = select(upper, 0.30, 0.34)"], thick=False)
    corners = leaves(4500, "Corner scrolls", sizes["corners"], ["turn = 2 * i + 1", "start = 0.5", "rise = 0.48", "out = 0.42", "broad = 0.09"], thick=True)

    shape.shape_output(
        (2700, 0), (2340, 0), chosen,
        id="architecture.column", kit="architecture", display_name="Column",
        description="Classical column standing at its origin: a base (a torus for doric, a plinth and an Attic base for ionic and "
                    "corinthian), a fluted shaft with entasis and taper, and a capital (an echinus, two volutes, or a bell of leaves) "
                    "under a square abacus whose top is the column's height.",
        tags=["obstacle", "pillar", "classical", "size:0.5x1"], material_slots=["trim"], hard_edge_angle=50.0, default_shading="smooth", collision="convex_hull"
    )
    shape.show_parts(base, shaft, capital, abacus, channels, scrolls, acanthus, corners)
    shape.base_and_top((2340, 1300), height)
    shape.detail_count(segments)
    shape.handle(height, "+y", "from_base")
    for side in ("+x", "-x"):
        shape.handle(width, side, kind="line", at=(0.5, 0.35, 0.5))
    return shape


def author_window_row(editor):
    shape = Shape_author(editor, "Wall with a row of windows", part="extrude_region")
    shape.image_zoom = 0.4
    length = shape.length((0, 0), "length", "Size along X", 4.0, (1.0, 64.0), (2.0, 6.0, 0.5))
    # The least height holds every sill and window a seed gives, and the defaults at every wall height.
    height = shape.length((0, 260), "height", "Size along Y", 1.0, (2.5, 32.0), (0.85, 1.25, 0.05), scale="wall_heights")
    thickness = shape.length((0, 520), "thickness", "Size along Z", 0.25, (0.05, 4.0), (0.15, 0.4, 0.05), scale="meters")
    windows = shape.seeded_int((0, 780), "windows", "Windows along the wall, as many of them as the length has room for", 3, (1, 8), (2, 4))
    window_width = shape.length((0, 1040), "window_width", "Clear width of a window", 0.7, (0.3, 8.0), (0.5, 0.9, 0.05), scale="meters")
    window_height = shape.length((0, 1300), "window_height", "Clear height of a window from its sill to its crown", 1.4, (0.3, 8.0), (1.0, 1.3, 0.05), scale="meters")
    sill_height = shape.length((0, 1560), "sill_height", "Height of the sills above the base", 0.9, (0.1, 4.0), (0.7, 1.0, 0.05), scale="meters")
    arch_radius = shape.length((0, 1820), "arch_radius", "Radius of the upper corners of a window: 0 is a flat head, half the width a round arch", 0.35, (0.0, 4.0),
                               (0.0, 0.45, 0.05), scale="meters")
    # No value of a seed: a wall with boards is wider than its ends, and is no seam side there.
    sill_depth = shape.input((0, 2080), name="sill_depth", type="float", default=0.0, unit="m", min=0.0, max=0.3, default_scale="meters",
                             description="How far a sill board under each window stands out of the faces; 0 is a wall without them, whose ends, top and bottom are seam sides")
    shape.seed((-300, 0))
    arc = shape.add("detail", (0, 2340), own=8, least=4, most=16)  # edges of a quarter turn of an arch

    # Along the wall its length decides: every window keeps a pier of 0.15 m to the next one, half of it to an end of the wall, so
    # walls in a row have one rhythm. Upward the sill and the height of a window are as stated, since they have handles, and a
    # check refuses what leaves no wall over the crown. A radius is none, a corner of its own, or the round arch: never an arc or a
    # flat of a millimetre, which a long wall could not tell from a point.
    sizes = shape.formulas((340, 0), {"length": length, "height": height, "thickness": thickness, "windows": ("int", windows), "window_width": window_width,
                                      "window_height": window_height, "sill_height": sill_height, "arch_radius": arch_radius, "sill_depth": sill_depth,
                                      "arc": ("int", (arc, "count"))}, [
        "int count = clamp(windows, 1, max(1, floor(length / 0.45)))",
        "bay = length / count",
        "width = min(window_width, bay - 0.15)",
        "sill = sill_height",
        "tall = window_height",
        "header = height - sill_height - window_height",      # the wall over the crown
        "fits = min(arch_radius, min(width / 2, tall - 0.05))",
        "radius = select(lt(fits, 0.02), 0, select(gt(fits, width / 2 - 0.01), width / 2, fits))",
        "chord = max(1.05 * radius * (1 - cos(pi / (4 * arc))), 0.00001)",
        "first = -bay * (count - 1) / 2",                      # the middle of the first window
        "twice_tall = 2 * tall",                               # the window is the upper half of a rounded rectangle about its sill
        "two_bays = 2 * bay",
        "four_bays = 4 * bay",
        "bool boards = ge(sill_depth, 0.005)",
        "bool plain = not(boards)",
        "int board_count = select(boards, count, 0)",
        "foot = sill - select(boards, 0.02, 0)",               # the opening's lower edge: inside the board
        "over = height - foot",
        "clip_at = (height + foot) / 2",
        "middle = height / 2",
        "half_length = length / 2",
        "start = -half_length",
        "front = thickness / 2",
        "behind = -front"
    ], width=560)

    # One window, then two, four and eight of them a bay apart.
    window = shape.part_node("region_rectangle", (1000, 600), {"size x": sizes["width"], "size y": sizes["twice_tall"], "corner radius": sizes["radius"],
                                                               "chord error": sizes["chord"]})
    row = shape.part_node("region_transform", (1340, 600), {"region": window, "x": sizes["first"], "y": sizes["sill"]})
    for n, step in enumerate(("bay", "two_bays", "four_bays")):
        moved = shape.part_node("region_transform", (1680 + 680 * n, 1000), {"region": row, "x": sizes[step]})
        if n == 2:
            break
        row = shape.part_node("region_boolean", (2020 + 680 * n, 600), {"a": row, "b": moved}, operation="union")

    # The wall's length keeps the windows it has room for, and the height from the sills up their upper halves.
    kept = shape.part_node("region_rectangle", (2700, 200), {"size x": length, "size y": sizes["over"]})
    kept_at = shape.part_node("region_transform", (3040, 200), {"region": kept, "y": sizes["clip_at"]})
    openings = shape.add("region_boolean", (3380, 600), operation="intersection")
    shape.link(kept_at, openings, "a")
    for source in (row, moved):
        shape.link(source, openings, "b")
    face = shape.part_node("region_rectangle", (3040, -200), {"size x": length, "size y": height})
    face_at = shape.part_node("region_transform", (3380, -200), {"region": face, "y": sizes["middle"]})
    wall = shape.add("region_boolean", (3720, 200), operation="difference")
    shape.link(face_at, wall, "a")
    shape.link(openings, wall, "b")
    shape.part_node("extrude_region", (4060, 200), {"region": wall, "front": sizes["front"], "back": sizes["behind"]}, node=shape.part, hole_slot=1)

    # A board under each window, through the wall and out of both faces.
    with shape.for_each((4060, 1000), "Sill boards", "box", sizes["board_count"], **sizes.take("first", "bay", "width", "sill", "front"), depth=sill_depth) as each:
        at = each.formulas([
            "x = first + bay * i",
            "left = x - width / 2 - 0.04",
            "right = x + width / 2 + 0.04",
            "low = sill - 0.06",
            "out = front + depth",
            "back = -out"
        ], width=420)
        shape.box((1000, 340), (at["left"], at["low"], at["back"]), (at["right"], each.inputs["sill"], at["out"]), node=each.part, map_mode="along", map_axis="x", slot=1)
        shape.placed[each.output] = (1340, 340)
    boards = each.node

    output = shape.shape_output(
        (5100, 200), (4760, 200), shape.part,
        id="architecture.window_row", kit="architecture", display_name="Wall with a row of windows",
        description="Wall along X with a row of windows at even distances, made as a 2D region: the face of the wall minus the windows, "
                    "extruded. A window has a flat head, rounded upper corners or a round arch, by its radius, and a sill board if "
                    "asked for. The ends keep half a pier, so walls in a row have one rhythm; ends, top and bottom meet plain walls.",
        tags=["obstacle", "wall", "window", "tiles", "size:4x1"], material_slots=["wall", "trim"], collision="triangle_mesh",
        hard_edge_angle=40.0, default_shading="smooth", require_closed=True,
        mirror_planes=["x", "z"]
    )
    for side in ("-x", "+x", "-y", "+y"):
        shape.link(sizes["plain"], output, f"seam {side}")
    shape.show_parts(boards)
    run = {"types": ["generic", "wall"]}
    x, y = 4420, 1000
    connectors = {
        "start": shape.connector((x, y), "start", SIDES["-x"], at=("x", sizes["start"]), **run),
        "end":   shape.connector((x, y + 210), "end", SIDES["+x"], at=("x", sizes["half_length"]), **run),
        "base":  shape.connector((x, y + 420), "base", SIDES["-y"], up=(0.0, 0.0, 1.0), types=["wall-floor"]),
        "top":   shape.connector((x, y + 630), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", height), types=["generic", "rail"], rail_end="host")
    }
    shape.connector((x, y + 840), "front", SIDES["+z"], at=("z", sizes["front"]))
    shape.connector((x, y + 1050), "back", SIDES["-z"], at=("z", sizes["behind"]))
    wall_supplies(shape, connectors, length, height, thickness)
    wall_properties(shape, length, height, thickness)

    shape.check((x, y + 1300), "combination", "less", "the windows leave {a} m of wall over them, less than {b} m", sizes["header"], 0.15)

    for side in ("+x", "-x"):
        shape.handle(length, side)
    shape.handle(height, "+y", "from_base")
    # Lines, as sill boards widen the bounds beyond the thickness: over the windows near an end, apart from the other grips.
    for side, along in (("+z", 0.06), ("-z", 0.94)):
        shape.handle(thickness, side, kind="line", at=(along, 0.95, 0.5))
    shape.from_base_handle(sill_height, "+y", at=(0.5, 0.5, (0.5, thickness)))
    shape.from_base_handle(window_height, "+y", at=(0.5, 0.5, (0.5, thickness)), starts_at=sill_height)
    return shape


def author_gutter(editor):
    shape = Shape_author(editor, "Gutter", part="sweep")
    shape.image_zoom = 0.4
    length = shape.length((0, 0), "length", "Size along X", 2.0, (1.0, 16.0), (1.0, 4.0, 0.5))
    width = shape.length((0, 260), "width", "Width of the channel over its rims", 0.15, (0.08, 0.4), (0.12, 0.2, 0.02), scale="meters")
    wall = shape.length((0, 520), "wall", "Thickness of the sheet; at least 0.06 and at most 0.3 of half the width", 0.008, (0.003, 0.05),
                        (0.006, 0.012, 0.002), scale="meters")
    brackets = shape.seeded_int((0, 780), "brackets", "Brackets along the piece, at even distances that go on in the next piece", 2, (1, 8), (2, 4))
    ends = shape.choice((0, 1040), "ends", "A stop end closes the channel at the start (-X), at the end (+X) or at both; an open end goes on in the next piece",
                        ("open", "start", "end", "both"))
    shape.seed((-300, 0))
    arc = shape.add("detail", (0, 1300), own=8, least=4, most=16)  # edges of a quarter turn of the channel and of a bracket

    # Every size of the section is a share of the width, so every value in range gives a gutter. The strap of a bracket begins
    # inside the sheet, and its plate stands behind the channel.
    sizes = shape.formulas((340, 0), {"length": length, "width": width, "wall": wall, "ends": ("int", ends), "arc": ("int", (arc, "count"))}, [
        "radius = width / 2",
        "sheet = clamp(wall, 0.06 * radius, 0.3 * radius)",
        "quarter_chord = 1.05 * (1 - cos(pi / (4 * arc)))",     # the chord error of a quarter turn of the radius 1 with `arc` edges
        "chord = radius * quarter_chord",
        "strap = 1.1 * radius",                                # the outside of a bracket's strap
        "strap_chord = strap * quarter_chord",
        "seat = 0.97 * radius",                                # its inside
        "seat_chord = seat * quarter_chord",
        "axis = strap",                                        # height of the rims: the straps stand on the base
        "low = -radius / 2",                                   # the middle of what the section keeps of the circle
        "cut = 4 * radius",
        "clip_at = 0.08 * radius - radius",                    # a strap ends over the rim
        "cut_y = 2 * radius",
        "plate_x = 0.16 * radius",                             # the plate: from 0.99 to 1.15 of the radius behind the axis
        "plate_y = 0.9 * radius",
        "plate_at_x = -1.07 * radius",
        "plate_at_y = 0.15 * radius",
        "back = -1.15 * radius",
        "band = 0.15 * radius",                                # half the width of a strap along the piece
        "band_back = -band",
        "half = length / 2",
        "start = -half",
        "bool open_start = or(eq(ends, 0), eq(ends, 2))",
        "bool open_end = or(eq(ends, 0), eq(ends, 1))",
    ], width=600)

    # The section, seen from the end: region x is z and region y is up from the axis. The lower half of a circle, whose flat side
    # has the name top; the ends of the solid have the tags start and end.
    circle = shape.part_node("region_circle", (1060, 0), {"radius": sizes["radius"], "chord error": sizes["chord"]}, edge_name="round")
    lower = shape.part_node("region_rectangle", (1060, 420), {"size x": sizes["cut"], "size y": sizes["radius"]}, edge_name="top")
    lower_at = shape.part_node("region_transform", (1400, 380), {"region": lower, "y": sizes["low"]})
    section = shape.part_node("region_boolean", (1740, 0), {"a": circle, "b": lower_at}, operation="intersection")
    path = shape.formula_points((1400, 940), sizes.take("start", "half", "axis"), ["start; axis; 0", "half; axis; 0"], width=320)
    solid = shape.part_node("sweep", (2080, 0), {"centers": path, "region": section}, node=shape.part)
    mesh = shape.part_node("part_to_geometry", (2420, 0), {"part": solid})

    # What the shell opens: the flat top, and each end that has no stop. A stop end is the end of the solid, with the sheet's thickness.
    top = shape.add("select_tag", (2080, 620), tag="top")
    start = shape.add("select_tag", (2080, 780), tag="start")
    end = shape.add("select_tag", (2080, 940), tag="end")
    top_start = shape.part_node("select_combine", (2420, 620), {"a": top, "b": start}, operation="or")
    top_end = shape.part_node("select_combine", (2420, 860), {"a": top, "b": end}, operation="or")
    all_open = shape.part_node("select_combine", (2420, 1100), {"a": top_start, "b": end}, operation="or")
    opened = shape.part_node("switch_selection", (2760, 620), {"index": ends, "option 0": all_open, "option 1": top_end, "option 2": top_start, "option 3": top})
    channel = shape.part_node("shell", (2760, 0), {"geometry": mesh, "selection": opened, "thickness": sizes["sheet"]})
    # Each face maps in its own plane, so the faces of the round sheet are flat shaded.
    mapped = shape.part_node("kit_map", (3100, 0), {"in": channel})
    part = shape.part_node("geometry_part", (3440, 0), {"geometry": mapped}, edges="hard")

    # A bracket: a strap under the channel that ends over both rims, and a plate behind it for the wall.
    outside = shape.part_node("region_circle", (1060, 1500), {"radius": sizes["strap"], "chord error": sizes["strap_chord"]})
    clip = shape.part_node("region_rectangle", (1060, 1920), {"size x": sizes["cut"], "size y": sizes["cut_y"]})
    clip_at = shape.part_node("region_transform", (1400, 1920), {"region": clip, "y": sizes["clip_at"]})
    cradle = shape.part_node("region_boolean", (1740, 1500), {"a": outside, "b": clip_at}, operation="intersection")
    plate = shape.part_node("region_rectangle", (1060, 2340), {"size x": sizes["plate_x"], "size y": sizes["plate_y"]})
    plate_at = shape.part_node("region_transform", (1400, 2340), {"region": plate, "x": sizes["plate_at_x"], "y": sizes["plate_at_y"]})
    held = shape.part_node("region_boolean", (2080, 1500), {"a": cradle, "b": plate_at}, operation="union")
    inside = shape.part_node("region_circle", (1740, 2340), {"radius": sizes["seat"], "chord error": sizes["seat_chord"]})
    outline = shape.part_node("region_boolean", (2420, 1500), {"a": held, "b": inside}, operation="difference")
    bracket = shape.part_node("extrude_region", (2760, 1500), {"region": outline, "front": sizes["band"], "back": sizes["band_back"]}, axis="x")
    bracket_mesh = shape.part_node("part_to_geometry", (3100, 1500), {"part": bracket})
    # One at the middle of each of `brackets` equal stretches, so the distance goes on over the joint to the next piece.
    places = shape.formula_points((2420, 2340), {"length": length, "axis": sizes["axis"]}, ["length * ((i + 0.5) / n - 0.5); axis; 0"], count=brackets, width=420)
    copies = shape.part_node("instance", (3440, 1500), {"points": places, "instance": bracket_mesh}, align=False)
    hung = shape.part_node("realize", (3780, 1500), {"instances": copies})
    bracket_part = shape.part_node("geometry_part", (4120, 1500), {"geometry": hung})

    shape.shape_output(
        (4800, 0), (4460, 0), part,
        id="architecture.gutter", kit="architecture", display_name="Gutter",
        description="Half round roof gutter along X on brackets: the lower half of a circle as a 2D region, swept along the piece and "
                    "shelled to a sheet, open at the top and at each end that has no stop. A bracket is a strap under the channel with a "
                    "plate behind it, at -Z, for the wall. The ends connect piece to piece, and the brackets keep their distance "
                    "over the joint.",
        tags=["decoration", "roof", "gutter", "size:2x0.15"], material_slots=["metal"], collision="triangle_mesh",
        hard_edge_angle=40.0, default_shading="smooth", require_closed=True, origin_rule="bounds_contain_origin"
    )
    shape.show_parts(bracket_part)
    x, y = 4120, 620
    for row, (name, side, along, is_open) in enumerate((("start", "-x", "start", "open_start"), ("end", "+x", "half", "open_end"))):
        connector = shape.connector((x, y + 210 * row), name, SIDES[side], at=("x", sizes[along]), only_if=sizes[is_open])
        shape.link(sizes["axis"], connector, "y")
    shape.connector((x, y + 420), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    behind = shape.connector((x, y + 630), "back", SIDES["-z"], at=("z", sizes["back"]))
    shape.link(sizes["axis"], behind, "y")
    # The ends of the channel at its lowest line, and the rims, which the plates and the straps stand out of.
    for side in ("+x", "-x"):
        shape.handle(length, side, at=(0.5, (0.05, width), (0.0, None)))
    for side in ("+z", "-z"):
        shape.handle(width, side, kind="line", at=(0.5, (0.55, width), 0.5))
    return shape


AUTHORS = {"architecture.gutter": author_gutter, "architecture.column": author_column, "architecture.tower": author_tower, "architecture.tunnel": author_tunnel, "architecture.window_wall": author_window_wall, "architecture.roof": author_roof, "architecture.arch": author_arch, "architecture.spiral_stairs": author_spiral_stairs, "architecture.battlement": author_battlement, "architecture.stairs": author_stairs_with_walls, "architecture.entablature": author_entablature, "architecture.pediment": author_pediment, "architecture.stone_lantern": author_stone_lantern, "architecture.door_wall": author_door_wall, "architecture.stepped_platform": author_stepped_platform, "architecture.bridge_deck": author_bridge_deck, "architecture.railing": author_railing, "architecture.torii": author_torii, "architecture.buttress": author_buttress, "architecture.wall": author_wall, "architecture.pillar": author_pillar, "architecture.opening_wall": author_opening_wall, "architecture.window_row": author_window_row, "architecture.timber_bay": author_timber_bay}
