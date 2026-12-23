"""Kit architecture."""

from .common import ALL_SIDES, FACE_HANDLES, SIDES, Shape_author, box_connectors, box_part, wall_properties, wall_supplies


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

AUTHORS = {"architecture.buttress": author_buttress, "architecture.wall": author_wall, "architecture.pillar": author_pillar, "architecture.opening_wall": author_opening_wall, "architecture.timber_bay": author_timber_bay}
