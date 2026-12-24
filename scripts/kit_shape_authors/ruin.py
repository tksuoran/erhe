"""Kit ruin."""

from .common import SIDES, Shape_author


# The rows of the angle of station g of an arm that reaches `reach` from its foot: even, or even up to the crown and one
# segment beyond it, so that no segment lies across the crown. A reach just past the crown is even too: a segment there would
# have no length. single(): a ring 32 m across is 1.5e-5 m off its C++ shape without it.
def arm_angle(g):
    return [
        "half_turn = single(pi / 2)",
        f"even_part = reach * {g}",
        "even = even_part / bands",
        f"crown_part = half_turn * {g}",
        "crown = crown_part / (bands - 1)",
        f"along = select(le(reach, 1.0001 * half_turn), even, select(eq({g}, bands), reach, crown))"
    ]


def arch_arm(shape, position, sizes, reach, left, node=None):
    """One arm of the ring, from the foot at +X (or, left, up to the foot at -X); it is cut across the ring at its broken end."""
    x, y = position
    inputs = {"reach": reach, "bands": ("int", sizes["bands"])}
    ring = {name_: sizes[name_] for name_ in ("half_span", "rise", "thickness")}
    if left:
        station = ["int g = bands - i", *arm_angle("g"), "straight = single(pi)", "angle = straight - along", "bool foot = eq(i, bands)", "way = -1"]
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
        "each = select(le(reach, 1.0001 * pi / 2), 1 / bands, pi / 2 / (bands - 1) / reach)",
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
        "straight = single(pi)",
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


AUTHORS = {"ruin.broken_arch": author_broken_arch}
