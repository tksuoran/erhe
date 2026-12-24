"""Kit traversal."""

from .common import CLEAR_WIDTH, SIDES, Shape_author, drawn


def author_ladder(editor):
    shape = Shape_author(editor, "Ladder")
    shape.image_zoom = 0.6
    height = shape.length((0, 0), "height", "Size along Y", 1.0, (0.5, 12.0), (0.75, 1.25, 0.05), scale="wall_heights")
    width = shape.length((0, 1050), "width", "Size along X", 0.5, (0.3, 1.5), (0.4, 0.6, 0.05))
    spacing = shape.input((0, 160), name="rung_spacing", type="float", default=0.3, description="The most from a rung to the next", unit="m", min=0.15, max=0.5)
    lean = shape.input((0, 420), name="lean", type="float", default=10.0, description="How far the ladder leans toward -Z from upright",
                       unit="degrees", min=0.0, max=20.0, derive={"min": 0.0, "max": 20.0, "step": 5.0})
    shape.seed((-300, 0))

    # Equal steps from the ground to the top, each at most the spacing; the rungs are one less.
    rungs = shape.expression((320, 80), "ceil(single(single(a / b) - single(0.0001))) - 1", height, spacing)
    rise = shape.expression((640, 80), "a / (b + 1)", height, rungs)
    count = shape.add("integer", (640, -20))
    shape.link(rungs, count, "value")
    # How far a point goes along Z per meter up.
    lean_z = shape.expression((320, 420), "-tan(rad(a))", lean)
    step = shape.add("vector", (1280, 80))
    shape.link(rise, step, "y")
    shape.link(shape.expression((960, 160), "a * b", rise, lean_z), step, "z")
    place = shape.add("frame", (1600, 80))
    shape.link(step, place, "origin")

    leaning = shape.add("frame", (640, 420), form=2)
    shape.link(lean_z, leaning, "lean z")
    rail = shape.expression((320, 1050), "clamp(0.09 * a, 0.025, 0.06)", width)
    left, right = shape.times((640, 640), width, -0.5), shape.times((640, 1160), width, 0.5)
    back, front = shape.times((640, 900), rail, -0.8), shape.times((640, 1030), rail, 0.8)
    rails = [shape.part, shape.add("box", (1280, 960))]
    for box, low_x, high_x in ((rails[0], left, shape.expression((960, 640), "a + b", left, rail)), (rails[1], shape.expression((960, 1110), "a - b", right, rail), right)):
        shape.set(box, map_mode="along", map_axis="y")
        for source, pin in ((leaning, "frame"), (low_x, "low x"), (back, "low z"), (high_x, "high x"), (height, "high y"), (front, "high z")):
            shape.link(source, box, pin)

    # A rung ends in the middle of the rails. One map runs over all of them, so that their textures differ.
    rung = shape.expression((640, 1420), "clamp(0.06 * a, 0.018, 0.035)", width)
    reach = shape.expression((960, 1340), "0.5 * (a - b)", width, rail)
    member = shape.add("box", (1600, 1340), map_mode="along", map_axis="x", map_space="piece")
    shape.link(place, member, "frame")
    for i, (source, factor, pin) in enumerate(((reach, -1.0, "low x"), (rung, -0.5, "low y"), (rung, -0.6, "low z"), (rung, 0.5, "high y"), (rung, 0.6, "high z"))):
        shape.link(shape.times((1280, 1520 + 130 * i), source, factor), member, pin)
    shape.link(reach, member, "high x")
    repeat = shape.add("repeat_part", (1920, -20))
    for source, pin in ((member, "in"), (count, "count"), (place, "step")):
        shape.link(source, repeat, pin)

    output = shape.shape_output(
        (2560, -20), (2240, 1204), shape.part,
        id="traversal.ladder", kit="traversal", display_name="Ladder",
        description="Ladder standing on its origin: two rails with level feet and tops, and rungs in equal steps of at most "
                    "the rung spacing. It stands upright or leans toward -Z, its top connector on the rails' tops facing -Z.",
        tags=["traversal", "ladder", "climb", "size:0.5x3"], material_slots=["wood"], collision="triangle_mesh", mirror_planes=["x"]
    )
    for source in (rails[1], repeat):
        shape.link(source, output, "mesh")
    shape.placed[shape.part] = (1280, 420)
    shape.connector((2240, 720), "bottom", SIDES["-y"], up=(0.0, 0.0, 1.0))
    top = shape.connector((2240, 930), "top", SIDES["-z"], at=("y", height))
    shape.link(shape.expression((1920, 930), "a * b", height, lean_z), top, "z")
    shape.handle(width, "+x")
    shape.handle(width, "-x")
    shape.handle(height, "+y", "from_base", at=(0.05, 0.5, 0.05))
    return shape


def author_trestle(editor):
    shape = Shape_author(editor, "Trestle")
    shape.image_zoom = 0.45
    height = shape.length((0, 0), "height", "Height of the cap beam's top", 1.0, (0.5, 16.0), (0.5, 1.25, 0.25), scale="wall_heights")
    width = shape.length((0, 420), "width", "Length of the cap beam along Z", 1.0, (0.5, 8.0), (1.0, 2.0, 0.5))
    splay = shape.input((0, 840), name="splay", type="float", default=8.0, description="How far each leg leans outward toward its foot",
                        unit="degrees", min=0.0, max=15.0, derive={"min": 0.0, "max": 15.0, "step": 2.5})
    braces = shape.seeded_int((0, 1260), "braces", "Braces between the legs", 2, (0, 3), (0, 3))
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"height": height, "width": width, "splay": splay, "braces_in": ("int", braces)}, [
        "hw = 0.5 * width",
        "lean = tan(rad(splay))",                                  # along Z per meter up
        "int braces = clamp(braces_in, 0, 3)",
        "leg = clamp(0.16 * hw, 0.06, 0.18)",
        "low = 0.3 * leg",
        "high = height - 0.7 * leg",
        "foot_z = hw - 0.8 * leg + (high - low) * lean",           # a leg's middle at its foot
        "run = high - low",
        "lean_left = lean", "lean_right = -lean",
        "vec3 left_at = 0; low; -foot_z", "vec3 right_at = 0; low; foot_z",
        "sill_x = 0.7 * leg", "sill_left = -0.7 * leg", "sill_high = 0.6 * leg",
        "sill_front = foot_z + leg", "sill_back = -(foot_z + leg)",
        "cap_low = height - leg", "back = -hw",
        "leg_half = 0.5 * leg", "leg_left = -0.5 * leg",
    ], width=360)

    sill = shape.box((1300, 0), (sizes["sill_left"], 0.0, sizes["sill_back"]), (sizes["sill_x"], sizes["sill_high"], sizes["sill_front"]),
                     node=shape.part, map_mode="along", map_axis="z")
    cap = shape.box((1300, 620), (sizes["sill_left"], sizes["cap_low"], sizes["back"]), (sizes["sill_x"], height, sizes["hw"]),
                    map_mode="along", map_axis="z")
    legs = []
    for n, side in enumerate(("left", "right")):
        frame = shape.part_node("frame", (900, 1240 + 620 * n), {"origin": sizes[f"{side}_at"], "lean z": sizes[f"lean_{side}"]}, form=2)
        legs.append(shape.box((1300, 1240 + 620 * n), (sizes["leg_left"], 0.0, sizes["leg_left"]), (sizes["leg_half"], sizes["run"], sizes["leg_half"]),
                              frame=frame, map_mode="along", map_axis="y"))

    with shape.for_each((1700, 2500), "Braces", "box", sizes["braces"], total=("int", sizes["braces"]), height=height, leg=sizes["leg"], lean=sizes["lean"],
                        low=sizes["low"], foot_z=sizes["foot_z"]) as each:
        v = each.formulas([
            "bottom = 1.2 * leg",
            "top = height - 1.6 * leg",
            "y0 = bottom + (top - bottom) * i / total",
            "y1 = bottom + (top - bottom) * (i + 1) / total",
            "mid = 0.5 * (y0 + y1)",
            "reach = foot_z - (mid - low) * lean",                 # a leg's middle at that height
            "way = select(eq(i % 2, 0), 1, -1)",
            "slope = way * 0.7 * (y1 - y0) / (2 * reach)",
            "vec3 at = 0; mid; 0",
            "right = 0.22 * leg", "left = -0.22 * leg", "up = 0.35 * leg", "down = -0.35 * leg", "back = -reach",
        ])
        frame = shape.part_node("frame", (900, 340), {"origin": v["at"], "slope": v["slope"]}, form=3)
        shape.box((1300, 340), (v["left"], v["down"], v["back"]), (v["right"], v["up"], v["reach"]), node=each.part, frame=frame,
                  map_mode="along", map_axis="z")

    shape.shape_output(
        (2500, 0), (2100, 0), sill,
        id="traversal.trestle", kit="traversal", display_name="Trestle",
        description="Support under a deck at its origin: two legs across Z, splayed outward toward their feet, on a sill "
                    "under a cap beam the width long, whose top is the height. Braces cross the bays between the legs, each "
                    "the other way from the one below.",
        tags=["obstacle", "traversal", "trestle", "support", "size:1x3"], material_slots=["wood"], collision="triangle_mesh", mirror_planes=["x"]
    )
    shape.show_parts(cap, *legs, each.node)
    shape.base_and_top((2100, 500), height)
    shape.handle(height, "+y", "from_base")
    for side in ("+z", "-z"):
        shape.handle(width, side, at=(1.0, 1.0, 0.5), kind="line")
    return shape


def author_scaffold(editor):
    shape = Shape_author(editor, "Scaffold")
    shape.image_zoom = 0.3
    width = shape.length((0, 0), "width", "Size along X", 2.0, (1.0, 8.0), (2.0, 3.0, 0.5))
    depth = shape.length((0, 420), "depth", "Size along Z; the agent fixes the least", 1.0, (1.0, 4.0), (1.0, 1.5, 0.25))
    levels = shape.seeded_int((0, 840), "levels", "Decks", 2, (1, 6), (1, 3))
    level_height = shape.input((0, 1100), name="level_height", type="float", default=2.4, description="From a deck to the next", unit="m",
                               min=2.2, max=6.0, default_scale="meters")
    braces = shape.choice((0, 1360), "braces", "Braces across the back face under every deck", ["none", "single", "cross"], default=2)
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"width": width, "depth": depth, "levels_in": ("int", levels), "level": level_height, "braces": ("int", braces)}, [
        "int levels = clamp(levels_in, 1, 6)",
        "hw = 0.5 * width", "hd = 0.5 * depth",
        "pole = clamp(0.03 * width, 0.05, 0.07)",
        "top = level * levels",
        "clear = 2 * (hd - 0.02 - pole)",  # between the poles of the two faces
        "headroom = level - 0.12",
        "x_mid = hw - 0.02 - 0.5 * pole",                                 # a pole's middle
        "z_mid = hd - 0.02 - 0.5 * pole",
        "inner_z = z_mid - 0.5 * pole - 0.005",
        "rail = top + 1 - 0.02",
        "left = -hw", "back = -hd",
        "vec3 left_at = -hw; 0; 0", "vec3 right_at = hw; 0; 0", "vec3 front_at = 0; 0; hd", "vec3 back_at = 0; 0; -hd",
    ], width=420)

    corners = shape.add("integer", (560, 700), value=4)
    with shape.for_each((900, 700), "Poles", "box", corners, pole=sizes["pole"], x_mid=sizes["x_mid"], z_mid=sizes["z_mid"], top=sizes["top"]) as each:
        v = each.formulas([
            "x = select(ge(i, 2), x_mid, -x_mid)",
            "z = select(eq(i % 2, 0), -z_mid, z_mid)",
            "foot_x0 = x - 0.5 * pole - 0.02", "foot_x1 = x + 0.5 * pole + 0.02",
            "foot_z0 = z - 0.5 * pole - 0.02", "foot_z1 = z + 0.5 * pole + 0.02",
            "x0 = x - 0.5 * pole", "x1 = x + 0.5 * pole", "z0 = z - 0.5 * pole", "z1 = z + 0.5 * pole",
            "plate = 0.03", "start = 0.02", "end = top + 1",
        ])
        each.boxes(
            ((v["foot_x0"], 0.0, v["foot_z0"]), (v["foot_x1"], v["plate"], v["foot_z1"]), {"slot": 1}),
            ((v["x0"], v["start"], v["z0"]), (v["x1"], v["end"], v["z1"]), {"map_mode": "along", "map_axis": "y"}),
        )
    poles = each.node

    with shape.for_each((900, 1400), "Levels", "box", sizes["levels"], braces=("int", braces), level=level_height, hw=sizes["hw"], pole=sizes["pole"],
                        x_mid=sizes["x_mid"], z_mid=sizes["z_mid"], inner_z=sizes["inner_z"]) as each:
        rows = [
            "deck = level * (i + 1)",
            "plank_left = -(hw - 0.004)", "plank_right = hw - 0.004", "plank_low = deck - 0.04",
            "pitch = 2 * inner_z / 3",
        ]
        for k in range(3):
            rows += [f"z0_{k} = -inner_z + pitch * {k} + 0.005", f"z1_{k} = -inner_z + pitch * {k + 1} - 0.005"]
        v = each.formulas(rows + [
            "neg_x = -x_mid", "neg_z = -z_mid",
            "ledger_low = deck - 0.1", "ledger_high = deck - 0.035",
            "transom_low = deck - 0.12", "transom_high = deck - 0.06",
        ], width=360)
        u = shape.formulas((340, 1100), {"deck": v["deck"], "pole": each.inputs["pole"], "x_mid": each.inputs["x_mid"], "z_mid": each.inputs["z_mid"],
                                         "level": each.inputs["level"], "i": each.i}, [
            "back_z0 = -z_mid - 0.3 * pole", "back_z1 = -z_mid + 0.3 * pole", "front_z0 = z_mid - 0.3 * pole", "front_z1 = z_mid + 0.3 * pole",
            "left_x0 = -x_mid - 0.3 * pole", "left_x1 = -x_mid + 0.3 * pole", "right_x0 = x_mid - 0.3 * pole", "right_x1 = x_mid + 0.3 * pole",
            "low = deck - level + 0.15", "high = deck - 0.25",
            "slope = (high - low) / (2 * x_mid)",
            "way = select(eq((i + 1) % 2, 0), -1, 1)",
            "rise = way * slope", "fall = -way * slope",
            "vec3 first = 0; 0.5 * (low + high); -z_mid - 0.25 * pole",
            "vec3 second = 0; 0.5 * (low + high); -z_mid + 0.25 * pole",
            "up = 0.02", "down = -0.02", "out = 0.012", "in = -0.012",
        ], width=360)
        along_x = {"map_mode": "along", "map_axis": "x"}
        along_z = {"map_mode": "along", "map_axis": "z"}
        each.boxes(
            *[((v["plank_left"], v["plank_low"], v[f"z0_{k}"]), (v["plank_right"], v["deck"], v[f"z1_{k}"]), along_x) for k in range(3)],
            ((v["neg_x"], v["ledger_low"], u["back_z0"]), (each.inputs["x_mid"], v["ledger_high"], u["back_z1"]), along_x),
            ((u["left_x0"], v["transom_low"], v["neg_z"]), (u["left_x1"], v["transom_high"], each.inputs["z_mid"]), along_z),
            ((v["neg_x"], v["ledger_low"], u["front_z0"]), (each.inputs["x_mid"], v["ledger_high"], u["front_z1"]), along_x),
            ((u["right_x0"], v["transom_low"], v["neg_z"]), (u["right_x1"], v["transom_high"], each.inputs["z_mid"]), along_z),
        )
        braced = []
        for n, (at, rise) in enumerate((("first", "rise"), ("second", "fall"))):
            frame = shape.part_node("frame", (900, 4000 + 520 * n), {"origin": u[at], "rise": u[rise]}, form=4)
            braced.append(shape.box((1300, 4000 + 520 * n), (v["neg_x"], u["down"], u["in"]), (each.inputs["x_mid"], u["up"], u["out"]), frame=frame,
                                    slot=1, **along_x))
        chosen = shape.part_node("switch_part", (1700, 4000), {"index": each.inputs["braces"], "option 1": braced[0]})
        shape.join_option(chosen, 2, *braced)
        shape.link(chosen, each.output, "part")
        shape.placed[each.output] = (2100, 340)
    decks = each.node

    rail = shape.formulas((340, 1100), {"rail": sizes["rail"], "pole": sizes["pole"], "x_mid": sizes["x_mid"], "z_mid": sizes["z_mid"]}, [
        "neg_x = -x_mid", "neg_z = -z_mid",
        "back_low = rail - 0.06", "back_z0 = -z_mid - 0.25 * pole", "back_z1 = -z_mid + 0.25 * pole",
        "side_low = rail - 0.08", "side_high = rail - 0.02",
        "left_x0 = -x_mid - 0.25 * pole", "left_x1 = -x_mid + 0.25 * pole", "right_x0 = x_mid - 0.25 * pole", "right_x1 = x_mid + 0.25 * pole",
    ], width=360)
    back_rail = shape.box((1700, 2100), (rail["neg_x"], rail["back_low"], rail["back_z0"]), (sizes["x_mid"], sizes["rail"], rail["back_z1"]),
                          node=shape.part, map_mode="along", map_axis="x")
    side_rails = [shape.box((1700, 2720 + 620 * n), (rail[f"{side}_x0"], rail["side_low"], rail["neg_z"]),
                            (rail[f"{side}_x1"], rail["side_high"], sizes["z_mid"]), map_mode="along", map_axis="z")
                  for n, side in enumerate(("left", "right"))]

    shape.shape_output(
        (2900, 0), (2500, 0), poles,
        id="traversal.scaffold", kit="traversal", display_name="Scaffold",
        description="One scaffold bay at its origin: four poles on base plates (slot metal), and at every level a walkable "
                    "deck of three planks along X on ledgers. Braces (slot metal) cross the back face (-Z) under every deck, "
                    "one or two to a level, and a guard rail runs along the back and the sides 1 m over the top deck. Bays "
                    "join side to side and back to front.",
        tags=["walkable", "traversal", "scaffold", "tiles", "size:2x1x6"], material_slots=["wood", "metal"], collision="triangle_mesh"
    )
    agent = shape.add("agent", (2100, 2600))
    shape.check((2400, 2300), "walkability", "less", "the decks' clear depth {a} m is narrower than the agent's {b} m",
                sizes["clear"], (agent, 4))
    shape.check((2400, 2800), "walkability", "less", "the headroom {a} m under a deck is lower than the agent's {b} m",
                sizes["headroom"], (agent, 5))
    shape.show_parts(decks, back_rail, *side_rails)
    shape.base_and_top((2500, 500), sizes["top"])
    for n, (name, side, at) in enumerate((("left", "-x", "left_at"), ("right", "+x", "right_at"), ("front", "+z", "front_at"), ("back", "-z", "back_at"))):
        shape.connector((2500, 920 + 210 * n), name, SIDES[side], at=("position", sizes[at]))
    for parameter, sides in ((width, ("+x", "-x")), (depth, ("+z", "-z"))):
        for side in sides:
            shape.handle(parameter, side, at=(0.5, (1.0, level_height), 0.5))
    return shape


def author_rope_bridge(editor):
    shape = Shape_author(editor, "Rope bridge")
    shape.drop_first_part()
    shape.image_zoom = 0.45
    span = shape.length((0, 0), "span", "From end to end along X", 6.0, (2.0, 16.0), (4.0, 10.0, 1.0))
    width = shape.input((0, 420), name="width", type="float", default=1.0, description="Size along Z between the hand ropes", unit="m", min=1.0, max=3.0,
                        default_scale="meters")
    sag = shape.input((0, 680), name="sag", type="float", default=0.06, description="How far the deck's middle hangs under its ends, in spans", unit="ratio",
                      min=0.03, max=0.1, derive={"min": 0.03, "max": 0.1, "step": 0.01, "by_default": True})
    plank_gap = shape.input((0, 1100), name="plank_gap", type="float", default=0.03, description="The gap between two planks", unit="m", min=0.01, max=0.04,
                            default_scale="meters")
    missing = shape.input((0, 1360), name="missing", type="float", default=0.08, description="Share of planks that lie loose and leave a gap", unit="ratio",
                          min=0.0, max=0.15, derive={"min": 0.0, "max": 0.15, "step": 0.01, "by_default": True})
    rail = shape.length((0, 1780), "rail_height", "Height of the hand ropes over the deck at the ends", 1.0, (0.6, 1.5), (0.9, 1.2, 0.1), scale="meters")
    seed = shape.seed((-300, 0))

    # The deck hangs in a parabola: its walking surface is at low + drop * (2 * x / span) ^ 2.
    sizes = shape.formulas((340, 0), {"span": span, "width": width, "sag": sag, "gap": plank_gap, "missing": missing, "rail": rail}, [
        # single(): a count from a length
        "int planks = clamp(round(single(span / single(single(0.2) + gap))), 4, 64)",
        "pitch = span / planks",                                 # a plank and its gap
        "wide = pitch * 0.2 / (0.2 + gap)",                      # of a plank
        "drop = sag * span",
        "low = max(0.08 - drop / 225, 0.12 - drop)",             # the lowest point: the deck ropes beside the middle, or the posts' feet
        "half_w = width / 2",
        "half_l = span / 2",
        "ends = low + drop",
        "vec3 start = -half_l; ends; 0", "vec3 end = half_l; ends; 0",
        "int hangers = 2 * ceil((planks - 2) / 4)",              # a pair at every fourth plank
        # What the checks ask for.
        "clear = width - 0.04",                                  # between the hand ropes
        "steepest = deg(atan(4 * sag))",
        "widest = select(missing, 2 * pitch - wide, pitch - wide)"
    ], width=560)

    # Which planks lie loose: not the first two, not the last two, and never two in a row.
    loose = shape.formula_points((1000, -420), {"seed": ("int", seed), "missing": missing}, [
        "bool loose = and(lt(draw(seed, 5 * i), missing), and(not(loose), and(gt(i, 1), lt(i, n - 2))))",
        "loose; 0; 0"
    ], count=sizes["planks"], width=520)
    form = sizes.take("low", "drop", "half_w")
    with shape.for_each((1700, 0), "Planks", "transform_part", sizes["planks"], loose=("points", loose), seed=("int", seed), span=span, **form,
                        **sizes.take("pitch", "wide")) as each:
        is_loose = shape.part_node("point_at", (0, 1700), {"points": each.inputs["loose"], "index": each.i})
        plank = shape.formulas((340, 0), {"i": each.i, "loose": (is_loose, "x"), "seed": ("int", each.inputs["seed"]),
                                          **{name: each.inputs[name] for name in ("span", "low", "drop", "half_w", "pitch", "wide")}}, [
            "x = pitch * (i + 0.5 + loose) - span / 2 - 0.2 * wide * loose",
            "slope = 8 * drop * x / span ^ 2",
            # A loose plank lies turned on the next one, raised by the deck's bend at its corners' reach so that they stay over it.
            f"turn = select(loose, {drawn('5 * i + 3', 0.25, 0.6)} * select(lt(draw(seed, 5 * i + 4), 0.5), -1, 1), 0)",
            "reach = wide / 2 * cos(turn) + half_w * abs(sin(turn))",
            f"lift = select(loose, drop * (2 * reach / span) ^ 2 + 0.044, {drawn('5 * i + 2', 0, -0.008)})",
            f"vec3 at = x; low + drop * (2 * x / span) ^ 2 + lift; {drawn('5 * i + 1', -0.02, 0.02)}",
            "vec3 ahead = cos(turn); 0; -sin(turn)",
            "right = wide / 2", "left = -right", "back = -half_w"
        ], width=560)
        turned = shape.part_node("frame", (1000, 0), {"direction": plank["ahead"]}, form=1)
        rising = shape.part_node("frame", (1000, 340), {"origin": plank["at"], "rise": plank["slope"]}, form=4)
        board = shape.box((1380, 0), (plank["left"], -0.04, plank["back"]), (plank["right"], 0.0, each.inputs["half_w"]), frame=turned, map_mode="along", map_axis="z")
        shape.part_node("transform_part", (1760, 0), {"in": board, "matrix": rising}, node=each.part)
        shape.placed[each.output] = (2120, 0)
    planks = each.node

    # Two ropes under the planks and two hand ropes, which hang a little deeper than the deck.
    four = shape.add("integer", (1340, 480), value=4)
    with shape.for_each((1700, 480), "Ropes", "sweep", four, span=span, rail=rail, **form) as each:
        centers = shape.formula_points((340, 0), {"k": each.i, **{name: each.inputs[name] for name in ("span", "rail", "low", "drop", "half_w")}}, [
            "bool hand = k % 2",
            "side = select(ge(k, 2), 1, -1)",
            "share = 2 * i / 15 - 1",
            "share * span / 2; low + drop * share ^ 2 + select(hand, rail * (0.78 + 0.22 * share ^ 2), -0.06); side * half_w * select(hand, 1, 0.84)"
        ], count=16, width=640)
        shape.part_node("sweep", (1040, 0), {"centers": centers}, node=each.part, side=[0.0, 0.0, -1.0], up=[0.0, 1.0, 0.0], side_scale=0.02, up_scale=0.02,
                        shading="smooth", slot=1)
        shape.placed[each.output] = (1400, 0)
    ropes = each.node

    # A hanger from each hand rope to the deck's edge, thin and upright.
    with shape.for_each((1700, 960), "Hangers", "box", sizes["hangers"], span=span, rail=rail, pitch=sizes["pitch"], **form) as each:
        at = each.formulas([
            "x = pitch * (4 * floor(i / 2) + 2.5) - span / 2",
            "z = select(i % 2, 1, -1) * (half_w - 0.012)",
            "deck = low + drop * (2 * x / span) ^ 2",
            "x0 = x - 0.008", "y0 = deck - 0.032", "z0 = z - 0.008",
            "x1 = x + 0.008", "y1 = deck + rail * (0.78 + 0.22 * (2 * x / span) ^ 2)", "z1 = z + 0.008"
        ], width=460)
        each.boxes(((at["x0"], at["y0"], at["z0"]), (at["x1"], at["y1"], at["z1"]), {"map_mode": "along", "map_axis": "y", "slot": 1}))
    hangers = each.node

    # Two posts at each end carry the hand ropes.
    with shape.for_each((1700, 1440), "Posts", "box", four, half_l=sizes["half_l"], half_w=sizes["half_w"], ends=sizes["ends"], rail=rail) as each:
        at = each.formulas([
            "x = select(ge(i, 2), 1, -1) * (half_l - 0.06)",
            "z = select(i % 2, 1, -1) * (half_w + 0.05)",
            "x0 = x - 0.06", "y0 = ends - 0.12", "z0 = z - 0.06",
            "x1 = x + 0.06", "y1 = ends + rail + 0.1", "z1 = z + 0.06"
        ])
        each.boxes(((at["x0"], at["y0"], at["z0"]), (at["x1"], at["y1"], at["z1"]), {"map_mode": "along", "map_axis": "y"}))
    posts = each.node

    shape.shape_output(
        (2700, 0), (2300, 0), planks,
        id="traversal.rope_bridge", kit="traversal", display_name="Rope bridge",
        description="Rope bridge along X between its two ends: planks across two ropes that hang in a parabola, under two hand "
                    "ropes (slot cloth) on hangers, between two posts at each end. With missing, a seeded share of the planks "
                    "lie loose on the next plank and leave a gap. The origin is under mid span at the lowest point; the ends "
                    "of the walking surface are the connectors.",
        tags=["walkable", "traversal", "bridge", "rope", "size:6x1"], material_slots=["wood", "cloth"], default_shading="smooth", collision="triangle_mesh"
    )
    shape.show_parts(ropes, hangers, posts)
    shape.connector((2300, 700), "start", SIDES["-x"], at=("position", sizes["start"]))
    shape.connector((2300, 910), "end", SIDES["+x"], at=("position", sizes["end"]))
    agent = shape.add("agent", (1950, 1300))
    shape.check((2300, 1200), "walkability", "less", "the clear width {a} m between the hand ropes is narrower than the agent's {b} m", sizes["clear"], (agent, CLEAR_WIDTH))
    shape.check((2300, 1500), "walkability", "greater", "the deck's ends rise at {a:2} degrees, steeper than the agent's {b:2}", sizes["steepest"], (agent, "max slope"))
    shape.check((2300, 1800), "walkability", "greater", "the widest gap {a} m between planks is wider than the agent's radius {b} m", sizes["widest"], (agent, "radius"))
    for side in ("+x", "-x"):
        shape.handle(span, side, at=(0.5, 0.75, 0.05))           # on an end post
    for side in ("+z", "-z"):
        shape.handle(width, side, kind="line", at=(0.02, 0.9, 0.5))  # on the end posts, over the span's grip
    return shape


AUTHORS = {"traversal.ladder": author_ladder, "traversal.trestle": author_trestle, "traversal.scaffold": author_scaffold,
           "traversal.rope_bridge": author_rope_bridge}
