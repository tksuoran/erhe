"""Kit architecture."""

from .common import ALL_SIDES, CLEAR_HEIGHT, CLEAR_WIDTH, FACE_HANDLES, SIDES, Shape_author, box_connectors, box_part, wall_properties, wall_supplies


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
        "half_post = min(post / 2, single(0.4) * half_l)",           # an end post's width: half a post
        "clear = half_l - half_post",                                # half the span between the posts
        "embed = single(0.3) * half_post",                           # how far a member reaches into a post
        "beam = min(single(1.2) * post, single(0.12) * height)",
        "lintel_y = single(0.62) * height",                          # the lintel's underside
        "lintel = min(single(0.6) * post, single(0.045) * height)",
        "tie = min(single(0.8) * post, single(0.055) * height)",
        "sill = select(le(infill, 1), min(single(0.35) * post, single(0.03) * height), min(single(0.8) * post, single(0.06) * height))",
        "left = -half_l",
        "inner = -clear",
        "post_top = height - beam / 2",
        "half_post_z = post / 2",
        "back = -half_post_z",
        "beam_low = height - beam",
        "beam_z = single(0.6) * post",
        "beam_back = -beam_z",
        "span = clear + embed",
        "low_left = -span",
        "sill_z = single(0.42) * post",
        "sill_back = -sill_z",
        "lintel_top = lintel_y + lintel",
        "lintel_z = single(0.45) * post",
        "lintel_back = -lintel_z",
        "tie_y = lintel_y + single(0.35) * lintel",
        "tie_top = tie_y + tie",
        "tie_z = single(0.62) * post",
        "tie_back = -tie_z"
    ], width=600)
    field = shape.formulas((340, 900), {name: sizes[name] for name in ("clear", "embed", "lintel_y", "lintel", "beam")} | {"height": height, "post": post}, [
        "right = clear + single(0.7) * embed",
        "left = -right",
        "low = lintel_y + lintel / 2",
        "high = height - beam / 2",
        "z = single(0.2) * post",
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
        "gap = min(single(0.006), single(0.02) * clear)",
        "width = (2 * clear - gap * (panels - 1)) / panels",
        "pitch = width + gap",
        "start = -clear",
        "foot = single(0.7) * sill",
        "head = lintel_y + single(0.3) * lintel",
        "half_z = single(0.16) * post",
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
            "stile = min(single(0.04), single(0.14) * w)",
            "bottom = single(1.5) * stile",
            "hip_y = foot + single(0.24) * (head - foot)",
            "bar = min(single(0.018), single(0.4) * stile)",
            "a1 = x0 + stile",
            "b0 = x1 - stile",
            "rail0 = x0 + single(0.6) * stile",
            "rail1 = x1 - single(0.6) * stile",
            "top_low = head - stile",
            "bottom_high = foot + bottom",
            "board0 = x0 + stile / 2",
            "board1 = x1 - stile / 2",
            "board_low = foot + bottom / 2",
            "mid0 = x0 + single(0.4) * stile",
            "mid1 = x1 - single(0.4) * stile",
            "mid_low = hip_y - single(0.3) * stile",
            "mid_high = hip_y + single(0.7) * stile",
            "back = -half_z",
            "rail_z = single(0.92) * half_z",
            "rail_back = -rail_z",
            "board_z = single(0.45) * half_z",
            "board_back = -board_z",
            "mid_z = single(0.9) * half_z",
            "mid_back = -mid_z",
            "field_high = head - stile",
            "paper_low = hip_y + single(0.2) * stile",
            "paper_high = head - stile / 2",
            "paper_z = single(0.2) * half_z",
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
                "foot = low - single(0.2) * stile",
                "head = high + single(0.4) * stile",
                "z = single(0.55) * half_z",
                "back = -z"
            ])
            bars.boxes(((bar["left"], bar["foot"], bar["back"]), (bar["right"], bar["head"], bar["z"]), along_y))
        shape.link(bars.node, each.output, "part")
        upright_bars = bars.node
        with shape.for_each((1240, 3900), "Lattice levels", "box", v["levels"], x0=one["a1"], x1=one["b0"], low=one["mid_high"], high=one["field_high"],
                            bar=one["bar"], stile=one["stile"], half_z=v["half_z"], levels=("int", v["levels"])) as bars:
            bar = bars.formulas([
                "y = low + (high - low) * (i + 1) / (levels + 1)",
                "left = x0 - single(0.3) * stile",
                "right = x1 + single(0.3) * stile",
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
        "cap = min(single(0.6) * post, single(0.045) * height)",
        "top_y = select(half, sill + single(0.45) * (lintel_y - sill), lintel_y)",
        "top_embed = select(half, single(0.3) * cap, single(0.6) * lintel)",
        "field_right = clear + embed / 2",
        "field_left = -field_right",
        "field_low = sill / 2",
        "field_high = top_y + top_embed / 2",
        "field_z = single(0.2) * post",
        "field_back = -field_z",
        "rail = min(single(0.45) * post, single(0.035) * height)",
        "rail_right = clear + single(0.8) * embed",
        "rail_left = -rail_right",
        "rail_z = single(0.3) * post",
        "rail_back = -rail_z",
        "stud = min(single(0.6) * post, single(0.3) * clear / panels)",
        "stud_low = single(0.6) * sill",
        "stud_high = top_y + single(0.7) * top_embed",
        "stud_z = single(0.36) * post",
        "stud_back = -stud_z",
        "int rail_count = rails * ge(infill, 2)",
        "int stud_count = (panels - 1) * ge(infill, 2)",
        "cap_right = clear + single(0.6) * embed",
        "cap_left = -cap_right",
        "cap_top = top_y + cap",
        "cap_z = single(0.48) * post",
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
        "nuki_y = single(0.74) * height",            # as the code has it: a check shows the number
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
                             {"post": post, "width": width, "slant": sizes["slant"], "post_top": sizes["post_top"]}, [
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
        "top_clear = width - post - 2 * post_top * slant",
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
                "posts leaning {c} degrees over a height of {d} m meet; lean less or widen the gate",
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
        "lip = clamp(single(0.06) * half_w, 0.03, 0.08)",    # the step between members that stand out of one another
        "wall = clamp(single(0.15) * half_w, 0.1, 0.3)",     # thickness of a kerb and a parapet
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


AUTHORS = {"architecture.stone_lantern": author_stone_lantern, "architecture.door_wall": author_door_wall, "architecture.stepped_platform": author_stepped_platform, "architecture.bridge_deck": author_bridge_deck, "architecture.railing": author_railing, "architecture.torii": author_torii, "architecture.buttress": author_buttress, "architecture.wall": author_wall, "architecture.pillar": author_pillar, "architecture.opening_wall": author_opening_wall, "architecture.timber_bay": author_timber_bay}
