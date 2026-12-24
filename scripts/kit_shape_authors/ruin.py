"""Kit ruin."""

from .common import SIDES, Shape_author, drawn


# The rows of the angle of station g of an arm that reaches `reach` from its foot: even, or even up to the crown and one
# segment beyond it, so that no segment lies across the crown. A reach just past the crown is even too: a segment there would
# have no length. single(): a ring 32 m across is 1.5e-5 m off its C++ shape without it.
EVEN = "le(reach, single(single(1.0001) * single(pi / 2)))"


def arm_angle(g):
    return [
        "half_turn = pi / 2",
        f"even_part = reach * {g}",
        "even = even_part / bands",
        f"crown_part = half_turn * {g}",
        "crown = crown_part / (bands - 1)",
        f"along = select({EVEN}, even, select(eq({g}, bands), reach, crown))"
    ]


def arch_arm(shape, position, sizes, reach, left, node=None):
    """One arm of the ring, from the foot at +X (or, left, up to the foot at -X); it is cut across the ring at its broken end."""
    x, y = position
    inputs = {"reach": reach, "bands": ("int", sizes["bands"])}
    ring = {name_: sizes[name_] for name_ in ("half_span", "rise", "thickness")}
    if left:
        station = ["int g = bands - i", *arm_angle("g"), "straight = pi", "angle = straight - along", "bool foot = eq(i, bands)", "way = -1"]
    else:
        station = [*arm_angle("i"), "angle = along", "bool foot = eq(i, 0)", "way = 1"]
    station += [
        "cx = cos(angle)",
        "cy = sin(angle)",
        "out_x = half_span + thickness",
        "out_y = rise + thickness",
        "inner_x = select(foot, way * half_span, half_span * cx)",
        "inner_y = select(foot, 0, rise * cy)",
        "outer_x = select(foot, way * out_x, out_x * cx)",
        "outer_y = select(foot, 0, out_y * cy)"
    ]
    centers = shape.formula_points((x, y), {**inputs, **ring}, station + ["inner_x; inner_y; 0"], count=sizes["stations"], width=620)
    ups = shape.formula_points((x, y + 650), {**inputs, **ring}, station + ["outer_x - inner_x; outer_y - inner_y; 0"], count=sizes["stations"], width=620)

    # s is the length of the ring's outer edge as 64 straight stretches measure it, so it does not follow `segments`: the
    # rows walk the samples and give a point at each station that a stretch passes, at most two in one.
    def passed(t):
        """The stations at or before the share t of the arm's angle."""
        if left:
            return f"select(ge({t}, 1), bands + 1, select(lt({t}, 0), 0, 1 + max(bands - max(ceil((1 - {t}) / each), 0), 0)))"
        return f"select(ge({t}, 1), bands + 1, select(lt({t}, 0), 0, min(floor({t} / each), bands - 1) + 1))"

    def share(j):
        """Where station j lies, as a share of the arm's angle."""
        if left:
            return f"select(eq({j}, 0), 0, 1 - (bands - {j}) * each)"
        return f"select(eq({j}, bands), 1, {j} * each)"

    at = "(at_cum + (u_{0} * 64 - (i - 1)) * (cum - at_cum))"
    lengths = shape.formula_profile((x, y + 1300), {**inputs, "half_span": sizes["half_span"], "rise": sizes["rise"], "thickness": sizes["thickness"],
                                                    "first": sizes["gap_end"] if left else 0.0, "span_angle": sizes["left_reach"] if left else reach}, [
        f"each = select({EVEN}, 1 / bands, pi / 2 / (bands - 1) / reach)",
        "angle = first + i / 64 * span_angle",
        "px = (half_span + thickness) * cos(angle)",
        "py = (rise + thickness) * sin(angle)",
        "at_cum = cum",                                                    # the length up to the sample before
        "cum = cum + select(eq(i, 0), 0, sqrt((px - last_x) ^ 2 + (py - last_y) ^ 2))",
        "last_x = px",
        "last_y = py",
        f"int before = {passed('(i - 1) / 64')}",
        f"int after = {passed('i / 64')}",
        "int j_0 = before",
        "int j_1 = before + 1",
        f"u_0 = {share('j_0')}",
        f"u_1 = {share('j_1')}",
        f"if lt(j_0, after): {at.format(0)}; 0",
        f"if lt(j_1, after): {at.format(1)}; 0"
    ], count=65)
    shape.widths[lengths] = 720
    section = shape.formula_profile((x, y + 2000), {}, ["1; 0", "1; 1", "-1; 1", "-1; 0"])
    return shape.part_node("sweep", (x + 800, y), {"centers": centers, "ups": ups, "profile": lengths, "section": section,
                                                   "side scale": sizes["half_depth"]}, node=node, side=[0.0, 0.0, 1.0], up_scale=1.0, along="profile")


def author_broken_arch(editor):
    shape = Shape_author(editor, "Broken arch", part="sweep")
    shape.image_zoom = 0.3
    span = shape.length((0, 0), "span", "Clear width between the feet", 2.0, (0.3, 32.0), (2.0, 4.0, 0.25))
    rise = shape.length((0, 420), "rise", "Height of the whole ring's opening", 0.8, (0.2, 32.0), (0.8, 1.2, 0.05), scale="wall_heights")
    depth = shape.length((0, 840), "depth", "Size along Z", 0.5, (0.05, 16.0), (0.3, 1.0, 0.05))
    thickness = shape.length((0, 1260), "thickness", "Thickness of the ring", 0.3, (0.05, 8.0), (0.2, 0.5, 0.05), scale="meters")
    segments = shape.seeded_int((0, 1680), "segments", "Segments along the whole ring; each arm has one more than half of them", 12, (2, 48))
    gap = shape.input((0, 2100), name="gap", type="float", default=0.3, description="Share of the ring that is gone", unit="ratio",
                      min=0.15, max=0.5, derive={"min": 0.15, "max": 0.5, "step": 0.05, "by_default": True})
    center = shape.input((0, 2520), name="gap_center", type="float", default=0.5, description="Where the gap's middle lies along the ring, from the foot at +X",
                         unit="ratio", min=0.25, max=0.75, derive={"min": 0.25, "max": 0.75, "step": 0.05, "by_default": True})
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"span": span, "rise": rise, "depth": depth, "thickness": thickness, "segments": ("int", segments),
                                      "gap": gap, "center": center}, [
        "half_span = 0.5 * span",
        "half_depth = 0.5 * depth",
        # Each arm has a segment more than half the arch's: an arm may be longer than half the ring.
        "int bands = floor(max(segments, 2) / 2) + 1",
        "int stations = bands + 1",
        # The angles the arms end at: the gap's share of the ring about its center, each arm at least 0.08 of the ring.
        "low = clamp(center - 0.5 * gap, 0.08, 0.84)",
        "high = clamp(center + 0.5 * gap, low + 0.08, 0.92)",
        "straight = pi",
        "right_reach = straight * low",
        "gap_end = straight * high",
        "left_reach = straight - gap_end",
        "half = 0.5 * span + thickness",
        "vec3 start = -half; 0; 0",
        "vec3 end = half; 0; 0"
    ], width=460)
    ring = {name: sizes[name] for name in ("bands", "stations", "half_span", "half_depth", "gap_end", "left_reach")} | {"rise": rise, "thickness": thickness}
    right = arch_arm(shape, (1000, 0), ring, sizes["right_reach"], False, node=shape.part)
    left = arch_arm(shape, (1000, 2300), ring, sizes["left_reach"], True)

    shape.shape_output(
        (2900, 0), (2550, 0), right,
        id="ruin.broken_arch", kit="ruin", display_name="Broken arch",
        description="Ruined arch across X with the parameters of the arch: its ring stands from each foot up to a break, and "
                    "the gap's share of the ring about the gap's center is gone, cut across the ring at both breaks.",
        tags=["obstacle", "arch", "ruin", "size:2x1"], material_slots=["trim"],
        normal_style="smooth_with_hard_edges", hard_edge_angle=45.0, default_shading="smooth", collision="triangle_mesh",
        origin_rule="base_contains_origin"
    )
    shape.show_parts(left)
    shape.connector((2550, 500), "start", SIDES["-x"], at=("position", sizes["start"]))
    shape.connector((2550, 710), "end", SIDES["+x"], at=("position", sizes["end"]))
    shape.connector((2550, 920), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.detail_count(segments)
    for side in ("+x", "-x"):
        shape.handle(span, side, kind="line", at=(0.5, 0.0, 1.0))
    for side in ("+z", "-z"):
        shape.handle(depth, side, at=(0.05, 0.1, 0.5))  # on a foot
    shape.handle(rise, "+y", "proportional", at=(0.35, 0.5, 0.5))  # on the higher stub, beside the gap
    return shape


def cut_prism(shape, position, inputs, slope, turn, links, node=None):
    """A prism of `segments` sides around y, `length` long, under a cut that rises by `slope` for each meter toward the angle `turn`:
    inputs has these and the radius."""
    x, y = position
    rings = shape.formula_points((x, y), {**inputs, "slope": slope, "turn": turn}, [
        "angle = pi * (2 * j + 1) / m",                          # a side faces +X
        "x = radius * cos(angle)",
        "z = -radius * sin(angle)",
        "x; select(i, length + slope * (x * cos(turn) + z * sin(turn)), 0); z"
    ], count=2, around=links["ring points"])
    return shape.part_node("loft", (x + 560, y), {"points": rings, **links}, node=node, along="longest_cell")


def author_broken_pillar(editor):
    shape = Shape_author(editor, "Broken pillar", part="loft")
    shape.image_zoom = 0.6
    profile = shape.choice((0, 0), "profile", "Cross section", ("square", "round"))
    width = shape.length((0, 260), "width", "Width or diameter", 0.5, (0.05, 16.0), (0.3, 1.0, 0.05))
    height = shape.length((0, 680), "height", "Height of the whole pillar", 1.0, (0.1, 64.0), (0.5, 1.5, 0.05), scale="wall_heights")
    segments = shape.seeded_int((0, 1100), "segments", "Sides of a round pillar", 12, (3, 64))
    standing = shape.input((0, 1360), name="standing", type="float", default=0.4, description="Height of the stump in heights", unit="ratio", min=0.2, max=0.7,
                           derive={"min": 0.2, "max": 0.7, "step": 0.05, "by_default": True})
    fallen = shape.seeded_int((0, 1780), "fallen", "Fallen drums", 2, (0, 3), (0, 3), by_default=True)
    seed = shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"is_round": ("int", profile), "width": width, "height": height, "segments": ("int", segments), "standing": standing,
                                      "seed": ("int", seed)}, [
        "int sides = select(is_round, max(segments, 3), 4)",
        "radius = width * select(is_round, 0.5, 0.5 * sqrt(2))",    # of the ring; a square pillar's is its four corners
        "around = 2 * pi * radius",
        "length = standing * height",
        # The break: how steep, and toward which angle.
        f"slope = min({drawn(0, 0.15, 0.45)}, 0.6 * length / radius)",
        f"turn = {drawn(1, 0, '2 * pi')}",
        f"start = {drawn(2, 0, '2 * pi')}"                       # of the drums' sectors
    ])
    ring = {"ring points": sizes["sides"], "around length": sizes["around"]}
    stump = cut_prism(shape, (1100, 0), sizes.take("radius", "length"), sizes["slope"], sizes["turn"], ring, node=shape.part)

    # Each drum lies on a side in its own sector about the stump, one end broken on a slant.
    with shape.for_each((1660, 560), "Drums", "loft", fallen, seed=("int", seed), width=width, sides=("int", sizes["sides"]),
                        **{name: sizes[name] for name in ("radius", "around", "start")}) as each:
        drum = each.formulas([
            "int first = 3 + 6 * i",                             # the number of its first draw
            f"angle = (start + 2 * pi * (i + {drawn('first', -0.25, 0.25)}) / n) % (2 * pi)",
            f"away = width * {drawn('first + 1', 1.3, 2)}",
            f"length = width * {drawn('first + 2', 0.7, 1.3)}",
            f"heading = {drawn('first + 3', 0, '2 * pi')}",
            f"slope = min({drawn('first + 4', 0.1, 0.35)}, 0.4 * length / radius)",
            f"turn = {drawn('first + 5', 0, '2 * pi')}",
            "off = away + length / 2",
            "vec3 along = cos(heading); 0; -sin(heading)",
            "vec3 at = off * cos(angle) - length / 2 * along.x; radius * cos(pi / sides); -off * sin(angle) - length / 2 * along.z"
        ], width=560, seed=("int", each.inputs["seed"]), n=("int", each.n), sides=("int", each.inputs["sides"]))
        lying = shape.part_node("frame", (1000, 0), {"origin": drum["at"], "direction": drum["along"]}, form=5)
        cut_prism(shape, (1000, 420), {"radius": each.inputs["radius"], "length": drum["length"]}, drum["slope"], drum["turn"],
                  {"frame": lying, "ring points": each.inputs["sides"], "around length": each.inputs["around"]}, node=each.part)
        shape.placed[each.output] = (1960, 420)

    shape.shape_output(
        (2500, 0), (2120, 0), stump,
        id="ruin.broken_pillar", kit="ruin", display_name="Broken pillar",
        description="Ruined pillar at its origin with the parameters of the pillar: its stump, standing a share of the height "
                    "under a slanting break, and fallen drums lying on their sides about it, each with one slanting end.",
        tags=["obstacle", "pillar", "ruin", "size:0.5x1"], material_slots=["trim"],
        normal_style="smooth_with_hard_edges", hard_edge_angle=50.0, default_shading="smooth", collision="triangle_mesh"
    )
    shape.show_parts(each.node)
    shape.connector((2120, 500), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.detail_count(segments, least=6)
    for side in ("+x", "-x"):
        shape.handle(width, side, kind="line", at=(0.5, 0.1, (0.0, None)))  # the stump at the origin
    return shape


def author_broken_wall(editor):
    shape = Shape_author(editor, "Broken wall", part="faces")
    shape.image_zoom = 0.5
    length = shape.length((0, 0), "length", "Size along X", 4.0, (0.1, 64.0), (1.0, 6.0, 0.5))
    height = shape.length((0, 420), "height", "Size along Y at the start", 1.0, (0.1, 32.0), (0.75, 1.25, 0.05), scale="wall_heights")
    thickness = shape.length((0, 840), "thickness", "Size along Z", 0.25, (0.02, 4.0), (0.15, 0.4, 0.05), scale="meters")
    intact = shape.input((0, 1260), name="intact", type="float", default=0.55, description="Share of the wall's face left standing", unit="ratio", min=0.3, max=0.8,
                         derive={"min": 0.3, "max": 0.8, "step": 0.05, "by_default": True})
    form = shape.choice((0, 1680), "break", "Level tops in courses, teeth, or a slope with notches", ("stepped", "jagged", "slope"))
    course = shape.length((0, 1940), "course", "Height of a course: the steps of a stepped break, the teeth of a jagged one", 0.25, (0.05, 1.0), (0.2, 0.3, 0.05),
                          scale="meters")
    steps = shape.seeded_int((0, 2360), "steps", "Columns the top falls in", 8, (3, 24), (6, 12))
    seed = shape.seed((-300, 0))

    # The top falls from the whole height to a low stub, 0.15 of it, between two shares of the length; its mean is `intact`.
    sizes = shape.formulas((340, 0), {"length": length, "height": height, "thickness": thickness, "intact": intact, "course": course, "steps_in": ("int", steps)}, [
        "int columns = clamp(steps_in, 3, 24)",
        "int ends = columns + 1",
        "center = (intact - 0.15) / 0.85",
        "reach = 0.9 * min(center, min(1 - center, 0.3))",
        "from = center - reach",
        "to = center + reach",
        "fall = min(0.12 * course, 0.4 * height / columns)",     # the least from a level top to the next
        "tooth = min(course, 0.6 * height / columns)",
        "left = -length / 2", "right = length / 2",
        "front = thickness / 2", "back = -thickness / 2"
    ])

    def cut(name, index, count):
        """The share of the length at which the column `index` begins: even, and moved by a draw but at the wall's ends."""
        return f"{name} = ({index} + select(and(gt({index}, 0), lt({index}, {count})), {drawn(index, -0.38, 0.38)}, 0)) / {count}"

    draws = {"seed": ("int", seed), "length": length}
    feet = shape.formula_profile((1000, 0), draws, [cut("u", "i", "(n - 1)"), "length * (u - 0.5); 0"], count=sizes["ends"])
    # A column's top from its left end to its right one, which is over the next column's left end.
    tops = shape.formula_profile((1000, 420), {**draws, "form": ("int", form), "height": height, "course": course, **sizes.take("from", "to", "fall", "tooth")}, [
        cut("u0", "i", "n"),
        cut("u1", "(i + 1)", "n"),
        f"first = {drawn('n + 1 + 2 * i')}",
        f"second = {drawn('n + 2 + 2 * i')}",
        "line0 = height * (1 - 0.85 * smoothstep(from, to, u0))",
        "line1 = height * (1 - 0.85 * smoothstep(from, to, u1))",
        # single(): the course a top stands on is a rounded number.
        "line = height * (1 - 0.85 * smoothstep(from, to, 0.5 * single(u0 + u1)))",
        "middle = line + single(course * single(single(single(1.6) * first) - single(0.8)))",
        "level = max(min(min(course * round(single(middle / course)), height), before - fall), height * (n - i) / n / 4)",  # on a course
        "teeth = max(min(line0 - 0.8 * first * tooth, before - tooth / 2), 0.03 * height)",
        "slope = min(line0 - 0.02 * first * height, before - 0.012 * height)",
        "low = select(eq(i, 0), height, select(eq(form, 0), level, select(eq(form, 1), teeth, slope)))",
        "high = select(eq(form, 0), low, min(line1 + select(eq(form, 1), (0.5 + 0.7 * second) * tooth, (0.01 + 0.03 * second) * height), height))",
        "before = high",                                         # the rows above read that of the column before
        "length * (u0 - 0.5); low",
        "length * (u1 - 0.5); high"
    ], count=sizes["columns"], before=feet)
    shape.widths[tops] = 800
    front = shape.formula_points((2000, 0), sizes.take("front"), ["p.x; p.y; front"], over=tops, width=300)
    points = shape.formula_points((2000, 420), sizes.take("back"), ["p.x; p.y; back"], over=tops, before=front, width=300)

    # The points of a side: the feet, then two for each column's top.
    wall = shape.faces((2500, 0), points, {}, [
        "bool last = eq(i, n - 1)",
        "int side = 3 * n + 1",                                  # from a point at the front to that behind it
        "int foot = i",
        "int low = n + 1 + 2 * i",
        "int high = low + 1",
        "int next = low + 2",
        "int f = foot + side", "int l = low + side", "int h = high + side", "int x = next + side",
        "if last: foot; foot + 1; high; low",
        "if last: f + 1; f; l; h",
        # The face under the next column's start, and the triangle up to this column's end.
        "if not(last): foot; foot + 1; next; low",
        "if not(last): low; next; high",
        "if not(last): f + 1; f; l; x",
        "if not(last): x; l; h",
        "if not(last): next; x; h; high",                        # the broken face over the next column
        "low; high; h; l",
        "foot; f; f + 1; foot + 1",
        "if last: side; 0; n + 1; n + 1 + side",                 # the wall's start and its end
        "if last: foot + 1; f + 1; h; high"
    ], node=shape.part, count=sizes["columns"], map="planar", map_space="piece", edges="around_faces")

    shape.shape_output(
        (3400, 0), (3000, 0), wall,
        id="ruin.broken_wall", kit="ruin", display_name="Broken wall",
        description="Ruined wall along X with the parameters of the wall: full height at its start (-X), where it meets an intact "
                    "wall, its top falling in columns toward its end (+X). The break is stepped (level tops in courses), "
                    "jagged (teeth) or a slope with notches; intact is the share of the wall's face left standing.",
        tags=["obstacle", "wall", "ruin", "tiles", "size:4x1"], material_slots=["wall"], collision="triangle_mesh", seam_sides=["-x", "-y"]
    )
    for n, (name, side, axis, reach) in enumerate((("start", "-x", "x", "left"), ("end", "+x", "x", "right"), ("base", "-y", None, None),
                                                   ("front", "+z", "z", "front"), ("back", "-z", "z", "back"))):
        up = (0.0, 0.0, 1.0) if name == "base" else (0.0, 1.0, 0.0)
        shape.connector((3000, 700 + 210 * n), name, SIDES[side], up=up, at=None if axis is None else (axis, sizes[reach]))
    for side in ("+x", "-x"):
        shape.handle(length, side, at=(0.5, 0.07, 0.5))          # on the low stub at +x
    shape.handle(height, "+y", "from_base", at=(0.06, 0.5, 0.5))  # the top is whole at -x only
    for side in ("+z", "-z"):
        shape.handle(thickness, side, at=(0.06, 0.5, 0.5))
    return shape


def author_rubble(editor):
    shape = Shape_author(editor, "Rubble", part="transform_part")
    shape.image_zoom = 0.6
    radius = shape.length((0, 0), "radius", "Radius of the footprint", 1.0, (0.3, 8.0), (0.5, 2.0, 0.25), by_default=True)
    height = shape.input((0, 420), name="height", type="float", default=0.4, description="Height of the heap in radii", unit="ratio", min=0.2, max=0.6,
                         derive={"min": 0.2, "max": 0.6, "step": 0.05, "by_default": True})
    blocks = shape.seeded_int((0, 840), "blocks", "Blocks", 16, (4, 48), (8, 24))
    block_size = shape.length((0, 1100), "block_size", "Length of a block; at most 0.7 of the radius", 0.4, (0.1, 1.5), (0.25, 0.5, 0.05), scale="meters")
    seed = shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"radius": radius, "share": height, "blocks_in": ("int", blocks), "block_size": block_size}, [
        "int blocks = clamp(blocks_in, 4, 48)",
        "high = share * radius",
        "size = min(block_size, 0.7 * radius)",
        "int ground = max(4, floor((blocks + 1) / 2))",          # the blocks that lie flat around the mound's foot
        "wide = 0.85 * radius",                                  # the mound, lower than the heap by about a block
        "mound = max(0.35 * high, high - 0.45 * size)"
    ])

    # Three points for each block: its middle; its half sizes; its turn before the tilt, the tilt, and the angle of the level axis
    # it tilts about. The last point is the heap's top.
    heap = shape.formula_points((1000, 0), {"seed": ("int", seed), "radius": radius, **sizes.take("size", "wide", "mound", ground="int")}, [
        "int first = 9 * i",                                     # the number of its first draw
        f"vec3 half = size * {drawn('first', 0.4, 0.65)}; size * {drawn('first + 1', 0.2, 0.35)}; size * {drawn('first + 2', 0.25, 0.4)}",
        f"yaw = {drawn('first + 3', 0, '2 * pi')}",
        f"off = {drawn('first + 4', -1, 1)}",
        f"out = {drawn('first + 5')}",
        "bool tumbled = ge(i, ground)",
        f"tilt = select(tumbled, {drawn('first + 6', 0.15, 0.55)}, 0)",
        f"roll = {drawn('first + 7', 0, '2 * pi')}",
        f"sink = {drawn('first + 8')}",
        "room = radius - sqrt(half.x ^ 2 + half.z ^ 2)",
        "angle = select(tumbled, (2.39996323 * i + off) % (2 * pi), 2 * pi * (i + 0.5 + 0.3 * off) / ground)",
        "away = room * select(tumbled, 0.6 * sqrt(out), 0.5 + 0.5 * out)",
        # From the middle up to its highest corner.
        "drop = half.x * abs(sin(tilt) * sin(yaw - roll)) + half.y * cos(tilt) + half.z * abs(sin(tilt) * cos(yaw - roll))",
        "slope = mound * (1 - min(away / wide, 1) ^ 2)",
        "y = select(tumbled, max(slope + drop * (0.3 + 0.5 * sink), 1.05 * drop), half.y)",  # half sunk into the mound, on the ground
        "top = max(select(eq(i, 0), mound, top), y + drop)",
        "away * cos(angle); y; -away * sin(angle)",
        "half.x; half.y; half.z",
        "yaw - roll; deg(tilt); deg(roll)",
        "if eq(i, n - 1): top; 0; 0"
    ], count=sizes["blocks"], width=900)
    top = shape.part_node("point_at", (2000, -260), {"points": heap}, index=-1)

    rows = shape.formula_profile((2000, 0), sizes.take("wide", "mound"), ["share = select(i, 0.75 - 0.35 * (i - 1), 1)", "share * wide; mound * (1 - share ^ 2)"], count=3)
    debris = shape.lathe((2400, 0), rows, {"top y": sizes["mound"]}, segments=8, top="point")

    with shape.for_each((2400, 480), "Blocks", "transform_part", sizes["blocks"], heap=("points", heap)) as each:
        number = shape.formulas((340, 0), {"i": each.i}, ["int at = 3 * i", "int half = at + 1", "int turn = at + 2"], width=240)
        read = {name: shape.part_node("point_at", (660, 300 * n), {"points": each.inputs["heap"], "index": number[name]}) for n, name in enumerate(("at", "half", "turn"))}
        block = shape.formulas((980, 0), {**{f"{name}_{axis}": (read[name], axis) for name in read for axis in "xyz"}}, [
            "vec3 at = at_x; at_y; at_z",
            "vec3 ahead = cos(turn_x); 0; -sin(turn_x)",
            "vec3 tilted = turn_y; turn_z; 0",                   # about x, then about y
            "left = -half_x", "low = -half_y", "back = -half_z"
        ], width=300)
        turned = shape.part_node("frame", (1360, 0), {"direction": block["ahead"]}, form=1)
        box = shape.box((1740, 0), (block["left"], block["low"], block["back"]), tuple((read["half"], axis) for axis in "xyz"), frame=turned)
        shape.part_node("transform_part", (2120, 0), {"in": box, "translation": block["at"], "rotation": block["tilted"]}, node=each.part)
        shape.placed[each.output] = (2480, 0)

    # The heap's top is the height: every point moves in proportion.
    squeeze = shape.formulas((2400, -260), {"high": sizes["high"], "top": top}, ["vec3 squeeze = 1; high / top; 1"], width=300)
    squeezed = shape.part_node("transform_part", (2860, 0), {"in": debris, "scale": squeeze["squeeze"]}, node=shape.part)
    shape.link(each.node, squeezed, "in")

    shape.shape_output(
        (3560, 0), (3200, 0), squeezed,
        id="ruin.rubble", kit="ruin", display_name="Rubble",
        description="Heap of tumbled ashlar blocks about its origin within a round footprint: half of the blocks lie flat "
                    "around the foot of a low mound of debris, the others lie tilted on it. The heap's top is the height, a "
                    "share of the radius.",
        tags=["obstacle", "decoration", "ruin", "rubble", "size:2x0.4"], material_slots=["stone"], collision="convex_hull"
    )
    shape.from_base_handle(radius, "+x", at=(0.5, 0.25, 0.5))
    return shape


def author_cracked_floor(editor):
    shape = Shape_author(editor, "Cracked floor", part="faces")
    shape.image_zoom = 0.5
    width = shape.length((0, 0), "width", "Size along X", 2.0, (0.1, 64.0), (1.0, 4.0, 0.5))
    depth = shape.length((0, 420), "depth", "Size along Z", 2.0, (0.1, 64.0), (1.0, 4.0, 0.5))
    thickness = shape.length((0, 840), "thickness", "Size along Y", 0.2, (0.01, 4.0), (0.1, 0.4, 0.05), scale="meters")
    fragments = shape.seeded_int((0, 1260), "fragments", "Fragments", 9, (3, 24), (6, 16))
    tilt = shape.input((0, 1680), name="tilt", type="float", default=2.0, description="The most a fragment tilts", unit="degrees", min=0.0, max=4.0,
                       derive={"min": 0.0, "max": 4.0, "step": 0.5, "by_default": True})
    missing = shape.input((0, 2100), name="missing", type="float", default=0.1, description="Share of fragments that are missing", unit="ratio", min=0.0, max=0.2,
                          derive={"min": 0.0, "max": 0.2, "step": 0.05, "by_default": True})
    seed = shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"width": width, "depth": depth, "thickness": thickness, "fragments": ("int", fragments), "tilt": tilt, "missing": missing}, [
        "int pieces = clamp(fragments, 3, 24)",
        "int rows = floor(sqrt(pieces))",                        # across Z; the first rows take the fragments left over
        "int each = floor(pieces / rows)",
        "int extra = pieces % rows",
        "steep = tan(rad(tilt))",
        "least = 0.000006 * max(max(1, width), max(depth, thickness))",   # a corner off a cut, so two over it are no near miss
        "left = -width / 2", "right = width / 2",
        "back = -depth / 2", "front = depth / 2",
        "vec3 at_left = left; thickness; 0", "vec3 at_right = right; thickness; 0", "vec3 at_back = 0; thickness; back", "vec3 at_front = 0; thickness; front",
        # Every fragment in place and level, sunk at most half the thickness, is the whole slab: a box, else a triangle mesh.
        # single(): a comparison with a length.
        "int collision = select(and(eq(missing, 0), and(eq(tilt, 0), ge(thickness, single(0.04)))), 3, 1)",
        # The step between two fragments is at most this: one at the top, the other sunk and tilted, or missing.
        "uneven = max(min(0.2 * gt(tilt, 0) + 0.02, 0.7 * thickness), min(0.85 * thickness, 0.3) * gt(missing, 0))"
    ], width=560)

    # The cuts are straight and seeded: those between rows from the slab's -X side to its +X side, those across a row from its
    # near cut to its far one.
    def cut(index, count, draw):
        """Where the cut `index` of `count` stands, as a share: even, and moved by a draw but at the slab's sides."""
        return f"(({index} + select(and(gt({index}, 0), lt({index}, {count})), {drawn(draw, -0.22, 0.22)}, 0)) / {count} - 0.5)"

    def corner(x, z):
        """The point at x on the row cut z, which goes from z.x at -X to z.y at +X."""
        return f"{x}; 0; lerp({z}.x, {z}.y, {x} / width + 0.5)"

    def pick(a, b, c, d):
        """For the corners a, b, c0 and d of the fragment these points."""
        return "; ".join("0" if axis == "y" else f"select(lt(j, 2), select(j, {b}.{axis}, {a}.{axis}), select(j - 2, {d}.{axis}, {c}.{axis}))" for axis in "xyz")

    numbers = {"width": width, "depth": depth, "thickness": thickness, "missing": missing, "seed": ("int", seed),
               **sizes.take("steep", "least", rows="int", each="int", extra="int")}
    corners = [
        "int r = select(lt(i, extra * (each + 1)), floor(i / (each + 1)), floor((i - extra) / each))",
        "int cells = each + lt(r, extra)",
        "int k = i - r * each - min(r, extra)",
        "int first = 2 * (rows + 1) + 6 * (i - k) + 2 * r",      # the number of the row's first draw: two for a cut, four for a fragment
        f"vec3 low = depth * {cut('r', 'rows', '2 * r')}; depth * {cut('r', 'rows', '2 * r + 1')}; 0",
        f"vec3 high = depth * {cut('(r + 1)', 'rows', '2 * r + 2')}; depth * {cut('(r + 1)', 'rows', '2 * r + 3')}; 0",
        f"vec3 start = width * {cut('k', 'cells', 'first + 2 * k')}; width * {cut('k', 'cells', 'first + 2 * k + 1')}; 0",
        f"vec3 end = width * {cut('(k + 1)', 'cells', 'first + 2 * k + 2')}; width * {cut('(k + 1)', 'cells', 'first + 2 * k + 3')}; 0",
        f"vec3 a = {corner('start.x', 'low')}",
        f"vec3 b = {corner('start.y', 'high')}",
        f"vec3 c0 = {corner('end.y', 'high')}",
        f"vec3 d = {corner('end.x', 'low')}",
        "vec3 mid = (a.x + b.x + c0.x + d.x) / 4; 0; (a.z + b.z + c0.z + d.z) / 4",
        "reach = sqrt(max(max((a.x - mid.x) ^ 2 + (a.z - mid.z) ^ 2, (b.x - mid.x) ^ 2 + (b.z - mid.z) ^ 2), "
        "max((c0.x - mid.x) ^ 2 + (c0.z - mid.z) ^ 2, (d.x - mid.x) ^ 2 + (d.z - mid.z) ^ 2)))",
        "int own = first + 2 * (cells + 1) + 4 * k",             # the number of the fragment's first draw
        f"heading = {drawn('own', 0, '2 * pi')}",
        # The top is a plane through the middle, tilted toward the heading; its highest corner is at most the slab's top.
        f"rise = min(steep * {drawn('own + 1', 0.3, 1)} * reach, 0.1)",
        f"lower = {drawn('own + 2', 0, 0.02)}",
        "fit = min(1, 0.7 * thickness / max(2 * rise + lower, 0.000001))",
        "bool gone = lt(draw(seed, own + 3), missing)",
        "level = thickness - select(gone, min(0.85 * thickness, 0.3), fit * (rise + lower))",
        "slope = select(gone, 0, fit * rise / reach)",
        # A crack around it: a corner stands back toward the middle, but along the slab's sides.
        f"vec3 at = {pick('a', 'b', 'c0', 'd')}",
        "bool free_x = select(lt(j, 2), gt(k, 0), lt(k, cells - 1))",
        "bool free_z = select(eq(j % 3, 0), gt(r, 0), lt(r, rows - 1))",
        "back = min(0.012, 0.06 * reach) / sqrt((at.x - mid.x) ^ 2 + (at.z - mid.z) ^ 2)",
        "step_x = select(free_x, back * (mid.x - at.x), 0)",
        "step_z = select(free_z, back * (mid.z - at.z), 0)",
        # In a long narrow fragment that is almost along a cut: the corner goes on along both cuts until it is `least` off each.
        f"vec3 beside = {pick('d', 'c0', 'b', 'a')}",            # the next corner along the row's cut, then along the other
        f"vec3 beyond = {pick('b', 'a', 'd', 'c0')}",
        "vec3 along = beside.x - at.x; 0; beside.z - at.z",
        "vec3 across = beyond.x - at.x; 0; beyond.z - at.z",
        "area = along.x * across.z - along.z * across.x",
        "more_along = select(free_x, max(0, least * sqrt(across.x ^ 2 + across.z ^ 2) / abs(area) - (step_x * across.z - step_z * across.x) / area), 0)",
        "more_across = select(free_z, max(0, least * sqrt(along.x ^ 2 + along.z ^ 2) / abs(area) - (along.x * step_z - along.z * step_x) / area), 0)",
        "x = at.x + step_x + more_along * along.x + more_across * across.x",
        "z = at.z + step_z + more_along * along.z + more_across * across.z",
        "y = level + slope * (cos(heading) * (x - mid.x) + sin(heading) * (z - mid.z))"
    ]
    # Eight points for each fragment: its foot, then its top, counter-clockwise seen from above.
    points = shape.formula_points((1200, 0), numbers, corners + ["x; 0; z", "x; y; z"], count=sizes["pieces"], around=4, width=1300)
    # The texture of a top by the plane's own heading, as the planar map has it: the corners of a nearly level top do not tell it.
    texture = shape.formula_points((1200, 1400), numbers, corners + [
        "bool tilted = gt(slope, 0.0001)",
        "0; 0; 0",                                               # the foot has the planar map
        "select(tilted, cos(heading) * z - sin(heading) * x, x); select(tilted, -(cos(heading) * x + slope * y + sin(heading) * z) / sqrt(1 + slope ^ 2), z); 0"
    ], count=sizes["pieces"], around=4, width=1300)

    floor = shape.faces((2700, 0), points, {}, [
        "int a = 8 * i + j",                                     # a side's corners at the foot, and those over them
        "int b = 8 * i + (j + 1) % 4",
        "int foot = 8 * i",
        "a; b; b + 4; a + 4",
        "if eq(j, 0): foot + 3; foot + 2; foot + 1; foot",
        "if eq(j, 0): given foot + 4; foot + 5; foot + 6; foot + 7",
        "hard a; a + 4"
    ], node=shape.part, count=sizes["pieces"], around=4, map="planar", map_space="piece", links={"texture points": texture})

    output = shape.shape_output(
        (3600, 0), (3200, 0), floor,
        id="ruin.cracked_floor", kit="ruin", display_name="Cracked floor",
        description="Ruined floor slab with the parameters of the floor slab: seeded straight cuts split it into rows and each "
                    "row into fragments with a crack around each. A fragment lies a little sunk and tilted under the slab's "
                    "top; a missing one lies deep. Its sides are the slab's.",
        tags=["walkable", "floor", "ruin", "tiles", "size:2x2"], material_slots=["floor"], collision="triangle_mesh"
    )
    shape.link(sizes["collision"], output, "collision")
    shape.base_and_top((3200, 700), thickness)
    for n, (name, side) in enumerate((("front", "+z"), ("back", "-z"), ("left", "-x"), ("right", "+x"))):
        shape.connector((3200, 1120 + 210 * n), name, SIDES[side], at=("position", sizes[f"at_{name}"]))
    shape.check((3200, 2000), "walkability", "greater", "the step {a} m between fragments is higher than the agent's climb {b} m", sizes["uneven"],
                (shape.add("agent", (2800, 2000)), "max climb"))
    for parameter, sides in ((width, ("+x", "-x")), (depth, ("+z", "-z"))):
        for side in sides:
            shape.handle(parameter, side)
    shape.from_base_handle(thickness, "+y", at=(1.0, 0.5, 1.0))
    return shape


AUTHORS = {"ruin.broken_arch": author_broken_arch, "ruin.broken_pillar": author_broken_pillar, "ruin.broken_wall": author_broken_wall,
           "ruin.rubble": author_rubble, "ruin.cracked_floor": author_cracked_floor}
