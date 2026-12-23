"""Kit light."""

from .common import AROUND, SIDES, Shape_author


def beam(shape, position, start, end, width, height, node=None, **parameters):
    """A box from start to end as add_beam() has it; width and height are (low, high) sources."""
    frame = shape.part_node("frame", (position[0] - 380, position[1]), {"origin": start, "direction": end["direction"]}, form=6)
    return shape.box(position, (0.0, height[0], width[0]), (end["length"], height[1], width[1]), node=node, frame=frame, map_mode="along", map_axis="x",
                     **parameters)


def lathe(shape, position, profile, links=None, node=None, **parameters):
    return shape.part_node("lathe", position, {"profile": profile, **(links or {})}, node=node, **parameters)


def author_lantern(editor):
    shape = Shape_author(editor, "Lantern", part="lathe")
    shape.image_zoom = 0.26
    mount = shape.choice((0, 0), "mount", "Standing, hanging on a chain, or on a wall bracket", ["standing", "hanging", "bracket"])
    size = shape.length((0, 260), "size", "Width of the lantern", 0.3, (0.15, 1.5), (0.25, 0.4, 0.05), scale="meters")
    chain = shape.length((0, 680), "chain_length", "Length of a hanging lantern's chain", 0.5, (0.1, 4.0), (0.3, 1.0, 0.1), scale="meters")
    sides = shape.seeded_int((0, 1100), "sides", "Sides of the cage", 6, (4, 8), (4, 8))
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"mount": ("int", mount), "s": size, "chain": chain, "sides": ("int", sides)}, [
        "int around = clamp(sides, 4, 8)",
        "body = 1.7 * s",
        "int links = select(eq(mount, 1), 5, 0)",
        "int brackets = select(eq(mount, 2), 1, 0)",
        "top = select(eq(mount, 1), body + chain, body)",
        "back_y = select(eq(mount, 2), (1.7 + 0.25) * s, 0.5 * 1.7 * s)",
        "back_z = select(eq(mount, 2), -1.3 * s, -0.5 * s)",
        "vec3 back = 0; back_y; back_z",
        "vec3 light = 0; 0.93 * s; 0",
    ], width=340)

    def profile(y, rows):
        return shape.formula_profile((900, y), {"s": size}, rows)

    plate = lathe(shape, (1280, 0), profile(0, ["0.42 * s; 0", "0.5 * s; 0.06 * s", "0.5 * s; 0.12 * s"]), node=shape.part, segments=6)
    shape.link(sizes["around"], plate, "segments")
    core = lathe(shape, (1280, 520), profile(520, ["0.3 * s; 0.1 * s", "0.4 * s; 0.85 * s"]), {"segments": sizes["around"]}, slot=1)

    with shape.for_each((1700, 1040), "Bars", "box", sizes["around"], total=("int", sizes["around"]), s=size) as each:
        bar = each.formulas(AROUND + [
            "vec3 foot = 0.45 * s * cx; 0.1 * s; 0.45 * s * cz",
            "vec3 head = 0.53 * s * cx; 1.04 * s; 0.53 * s * cz",
            "vec3 along = head.x - foot.x; head.y - foot.y; head.z - foot.z",
            "length = sqrt(along.x ^ 2 + along.y ^ 2 + along.z ^ 2)",
            "high = 0.025 * s", "low = -0.025 * s",
        ])
        beam(shape, (1240, 340), bar["foot"], {"direction": bar["along"], "length": bar["length"]}, (bar["low"], bar["high"]), (bar["low"], bar["high"]),
             node=each.part)
    bars = each.node

    eaves = lathe(shape, (1280, 1560), profile(1560, ["0.6 * s; 1.0 * s", "0.62 * s; 1.08 * s"]), {"segments": sizes["around"]})
    roof_ends = shape.formulas((900, 2340), {"s": size}, ["tip = 1.56 * s"], width=240)
    roof = lathe(shape, (1280, 2080), profile(2080, ["0.57 * s; 1.06 * s", "0.2 * s; 1.38 * s", "0.11 * s; 1.47 * s"]),
                 {"segments": sizes["around"], "top y": roof_ends["tip"]}, top="point")
    loop_rows = shape.formulas((900, 2600), {"s": size, "body": sizes["body"]}, [
        "left = -0.05 * s", "right = 0.05 * s", "low = 1.5 * s", "back = -0.018 * s", "front = 0.018 * s",
    ], width=300)
    loop = shape.box((1280, 2600), (loop_rows["left"], loop_rows["low"], loop_rows["back"]), (loop_rows["right"], sizes["body"], loop_rows["front"]),
                     map_mode="along", map_axis="y")

    with shape.for_each((1700, 3120), "Chain", "box", sizes["links"], s=size, chain=chain, body=sizes["body"]) as each:
        link = each.formulas([
            "link = chain / 5",
            "y0 = body + link * (i - 0.3)",
            "y1 = body + link * (i + 1)",
            "wide = select(eq(i % 2, 0), 0.014 * s, 0.04 * s)",
            "thin = select(eq(i % 2, 0), 0.04 * s, 0.014 * s)",
            "left = -wide", "back = -thin",
        ])
        each.boxes(((link["left"], link["y0"], link["back"]), (link["wide"], link["y1"], link["thin"]), {}))
    chain_links = each.node

    with shape.for_each((1700, 3640), "Bracket", "box", sizes["brackets"], s=size, body=sizes["body"]) as each:
        arm = each.formulas([
            "reach = 1.3 * s",
            "arm = body + 0.25 * s",
            "link_left = -0.014 * s", "link_right = 0.014 * s", "link_low = body - 0.04 * s", "link_high = arm + 0.02 * s",
            "link_back = -0.04 * s", "link_front = 0.04 * s",
            "arm_left = -0.04 * s", "arm_right = 0.04 * s", "arm_high = arm + 0.08 * s", "arm_back = -reach + 0.02 * s", "arm_front = 0.12 * s",
            "plate_left = -0.13 * s", "plate_right = 0.13 * s", "plate_low = arm - 0.7 * s", "plate_high = arm + 0.2 * s",
            "plate_back = -reach", "plate_front = -reach + 0.05 * s",
            "vec3 foot = 0; arm - 0.6 * s; -reach + 0.03 * s",
            "vec3 head = 0; arm + 0.03 * s; -0.35 * reach",
            "vec3 along = head.x - foot.x; head.y - foot.y; head.z - foot.z",
            "length = sqrt(along.y ^ 2 + along.z ^ 2)",
            "high = 0.025 * s", "low = -0.025 * s",
        ])
        each.boxes(
            ((arm["link_left"], arm["link_low"], arm["link_back"]), (arm["link_right"], arm["link_high"], arm["link_front"]),
             {"map_mode": "along", "map_axis": "y"}),
            ((arm["arm_left"], arm["arm"], arm["arm_back"]), (arm["arm_right"], arm["arm_high"], arm["arm_front"]),
             {"map_mode": "along", "map_axis": "z"}),
            ((arm["plate_left"], arm["plate_low"], arm["plate_back"]), (arm["plate_right"], arm["plate_high"], arm["plate_front"]), {}),
        )
        strut = beam(shape, (900, 1900), arm["foot"], {"direction": arm["along"], "length": arm["length"]}, (arm["low"], arm["high"]),
                     (arm["low"], arm["high"]))
        shape.link(strut, each.output, "part")
    bracket = each.node

    shape.shape_output(
        (2600, 0), (2200, 0), plate,
        id="light.lantern", kit="light", display_name="Lantern",
        description="Cage lantern at its origin: bars around a glowing core between a plate and a pointed roof under a loop, "
                    "1.7 sizes high. It stands on its plate, hangs on a chain of five links, or hangs from an arm on a plate "
                    "on the wall behind it (-Z, 1.3 sizes from its axis). It carries one point light inside its cage.",
        tags=["decoration", "light", "lantern", "size:0.3x0.5"], material_slots=["metal", "glow"], default_shading="smooth",
        collision="convex_hull"
    )
    shape.show_parts(core, bars, eaves, roof, loop, chain_links, bracket)
    shape.base_and_top((2200, 640), sizes["top"])
    shape.connector((2200, 1100), "back", SIDES["-z"], at=("position", sizes["back"]))
    shape.light_frame((2200, 1360), "light", at=(("position", sizes["light"]),), direction=[0.0, -1.0, 0.0])
    for side in ("+x", "-x"):
        shape.handle(size, side, at=(0.5, (1.0, size), (0.0, None)), kind="line")
    return shape


# A head of the lamp post in its group: the direction of the arm i and where the head stands.
def head_rows():
    return AROUND + ["arm = select(eq(arms, 0), 0, arm_length)", "vec3 at = arm * cx; anchor_y; arm * cz"]


def author_lamp_post(editor):
    shape = Shape_author(editor, "Lamp post", part="lathe")
    shape.image_zoom = 0.3
    height = shape.length((0, 0), "height", "Size along Y", 1.2, (1.5, 12.0), (1.0, 1.4, 0.1), scale="wall_heights")
    arms = shape.seeded_int((0, 420), "arms", "Arms with a head each; none: one head on the post", 0, (0, 4), (0, 4))
    arm_length = shape.length((0, 840), "arm_length", "From the post's axis to a head on an arm", 0.6, (0.3, 2.0), (0.5, 0.9, 0.1), scale="meters")
    head = shape.choice((0, 1260), "head", "Lantern, globe or hood", ["lantern", "globe", "hood"])
    shape.seed((-300, 0))
    segments = shape.seeded_int((0, 1520), "segments", "Points around the post", 8, (6, 16))

    sizes = shape.formulas((340, 0), {"h": height, "arms_in": ("int", arms), "arm_length": arm_length, "head": ("int", head), "segments": ("int", segments)}, [
        "int arms = clamp(arms_in, 0, 4)",
        "int around = max(segments, 5)",
        "unit = clamp(0.028 * h, 0.045, 0.16)",
        "radius = select(eq(head, 0), 1.65, select(eq(head, 1), 1.6, 2.5))",  # of a head, in its units
        "tall = select(eq(head, 0), 4.6, select(eq(head, 1), 3.95, 3.6))",
        "free = (arm_length - 1.2 * unit - 0.01) / radius",                 # a head keeps clear of the collar
        "head_unit = select(eq(arms, 0), unit, min(unit, free))",
        "shaft_top = select(eq(arms, 0), h - tall * unit, h - 3 * unit)",
        "arm_y = select(eq(arms, 0), shaft_top, shaft_top - 2.5 * unit)",
        "bool hangs = and(eq(head, 2), gt(arms, 0))",
        "anchor_y = select(eq(arms, 0), shaft_top, select(hangs, arm_y - 2 * head_unit, arm_y + 0.3 * unit))",
        "int heads = max(arms, 1)",
        "int finials = select(gt(arms, 0), 1, 0)",
        "int lanterns = select(eq(head, 0), heads, 0)",
        "int globes = select(eq(head, 1), heads, 0)",
        "int posts = select(and(eq(head, 2), eq(arms, 0)), heads, 0)",
        "int hangers = select(hangs, heads, 0)",
    ], width=360)

    post_rows = shape.formula_profile((900, 0), {"m": sizes["unit"], "h": height, "top": sizes["shaft_top"]}, [
        "2 * m; 0", "2 * m; 0.05 * h", "1.4 * m; 0.07 * h", "1.4 * m; 0.2 * h", "m; 0.22 * h",
        "0.75 * m; top - 1.2 * m", "1.2 * m; top - m", "1.2 * m; top - 0.4 * m", "0.8 * m; top",
    ])
    post = lathe(shape, (1280, 0), post_rows, {"segments": sizes["around"]}, node=shape.part)

    with shape.for_each((1700, 640), "Finial", "lathe", sizes["finials"], m=sizes["unit"], top=sizes["shaft_top"], h=height,
                        around=("int", sizes["around"])) as each:
        rows = shape.formula_profile((900, 340), {"m": each.inputs["m"], "top": each.inputs["top"]},
                                     ["0.6 * m; top - 0.1 * m", "0.95 * m; top + 0.9 * m", "0.95 * m; top + 1.5 * m", "0.35 * m; top + 2.5 * m"])
        shape.part_node("lathe", (1240, 340), {"profile": rows, "segments": each.inputs["around"], "top y": each.inputs["h"]}, node=each.part, top="point")
    finial = each.node

    with shape.for_each((1700, 1100), "Arms", "box", sizes["arms"], total=("int", sizes["heads"]), arms=("int", sizes["arms"]), m=sizes["unit"],
                        arm_length=arm_length, arm_y=sizes["arm_y"]) as each:
        arm = each.formulas(AROUND + [
            "drop = min(0.5 * arm_length, 5 * m)",
            "vec3 a = 0.2 * m * cx; arm_y; 0.2 * m * cz",
            "vec3 b = (arm_length + 0.5 * m) * cx; arm_y; (arm_length + 0.5 * m) * cz",
            "vec3 c = 0.6 * m * cx; arm_y - drop; 0.6 * m * cz",
            "vec3 d = 0.62 * arm_length * cx; arm_y - 0.2 * m; 0.62 * arm_length * cz",
            "vec3 ab = b.x - a.x; b.y - a.y; b.z - a.z",
            "vec3 cd = d.x - c.x; d.y - c.y; d.z - c.z",
            "ab_length = sqrt(ab.x ^ 2 + ab.y ^ 2 + ab.z ^ 2)",
            "cd_length = sqrt(cd.x ^ 2 + cd.y ^ 2 + cd.z ^ 2)",
            "wide = 0.25 * m", "narrow = -0.25 * m", "tall = 0.3 * m", "low = -0.3 * m",
            "strut_wide = 0.15 * m", "strut_narrow = -0.15 * m", "strut_tall = 0.2 * m", "strut_low = -0.2 * m",
        ])
        beam(shape, (1240, 340), arm["a"], {"direction": arm["ab"], "length": arm["ab_length"]}, (arm["narrow"], arm["wide"]), (arm["low"], arm["tall"]),
             node=each.part)
        strut = beam(shape, (1240, 900), arm["c"], {"direction": arm["cd"], "length": arm["cd_length"]}, (arm["strut_narrow"], arm["strut_wide"]),
                     (arm["strut_low"], arm["strut_tall"]))
        shape.link(strut, each.output, "part")
    arm_beams = each.node

    common = {"total": ("int", sizes["heads"]), "arms": ("int", sizes["arms"]), "arm_length": arm_length, "anchor_y": sizes["anchor_y"],
              "m": sizes["head_unit"]}

    with shape.for_each((1700, 1600), "Lantern heads", "box", sizes["lanterns"], **common) as each:
        offsets = []
        for k, (sx, sz) in enumerate(((-1, -1), (-1, 1), (1, -1), (1, 1))):
            for end, reach, y in (("foot", 0.98, 0.7), ("head", 1.42, 3.1)):
                px, pz = f"{sx * reach} * m", f"{sz * reach} * m"
                offsets.append(f"vec3 {end}{k} = ax + cx * ({px}) - cz * ({pz}); ay + {y} * m; az + cz * ({px}) + cx * ({pz})")
            offsets += [f"vec3 along{k} = head{k}.x - foot{k}.x; head{k}.y - foot{k}.y; head{k}.z - foot{k}.z",
                        f"length{k} = sqrt(along{k}.x ^ 2 + along{k}.y ^ 2 + along{k}.z ^ 2)"]
        head_values = each.formulas(head_rows() + [
            "vec3 out = cx; 0; cz",
            "neck = 0.5 * m", "neck_low = -0.5 * m", "neck_high = 0.55 * m",
            "plate = 1.15 * m", "plate_low = -1.15 * m", "plate_high = 0.8 * m",
            "eaves = 1.65 * m", "eaves_near = -1.65 * m", "eaves_low = 3 * m", "eaves_high = 3.22 * m",
            "wide = 0.1 * m", "narrow = -0.1 * m", "tip = 4.6 * m",
            "ax = arm * cx", "ay = anchor_y", "az = arm * cz",
        ], width=360)
        bars = shape.formulas((340, 1500), {**{name: head_values[name] for name in ("ax", "ay", "az", "cx", "cz")}, "m": each.inputs["m"]},
                              offsets, width=420)
        frame = shape.part_node("frame", (900, 340), {"origin": head_values["at"], "direction": head_values["out"]}, form=1)
        v = head_values
        shape.box((1300, 340), (v["neck_low"], 0.0, v["neck_low"]), (v["neck"], v["neck_high"], v["neck"]), node=each.part, frame=frame)
        plate = shape.box((1300, 860), (v["plate_low"], v["neck"], v["plate_low"]), (v["plate"], v["plate_high"], v["plate"]), frame=frame)
        core_rows = shape.formula_profile((900, 1380), {"m": each.inputs["m"]}, ["0.72 * sqrt(2) * m; 0.75 * m", "1.05 * sqrt(2) * m; 2.4 * m"])
        core = lathe(shape, (1300, 1380), core_rows, {"frame": frame}, segments=4, phase="side", slot=1)
        parts = [plate, core]
        for k in range(4):
            parts.append(beam(shape, (1300, 1900 + 520 * k), bars[f"foot{k}"], {"direction": bars[f"along{k}"], "length": bars[f"length{k}"]},
                              (v["narrow"], v["wide"]), (v["narrow"], v["wide"])))
        parts.append(shape.box((1300, 3980), (v["eaves_near"], v["eaves_low"], v["eaves_near"]), (v["eaves"], v["eaves_high"], v["eaves"]), frame=frame))
        roof_rows = shape.formula_profile((900, 4500), {"m": each.inputs["m"]},
                                          ["1.5 * sqrt(2) * m; 3.2 * m", "0.42 * sqrt(2) * m; 4.02 * m", "0.24 * sqrt(2) * m; 4.22 * m"])
        parts.append(lathe(shape, (1300, 4500), roof_rows, {"frame": frame, "top y": v["tip"]}, segments=4, phase="side", top="point"))
        for part in parts:
            shape.link(part, each.output, "part")
        shape.placed[each.output] = (1800, 340)
    lanterns = each.node

    with shape.for_each((1700, 2100), "Globe heads", "lathe", sizes["globes"], around=("int", sizes["around"]), **common) as each:
        v = each.formulas(head_rows() + [
            "radius = 1.6 * m", "center = 0.75 * m + radius", "low = center - radius", "high = center + radius",
        ], width=360)
        frame = shape.part_node("frame", (900, 340), {"origin": v["at"]})
        cup_rows = shape.formula_profile((900, 700), {"m": each.inputs["m"]}, ["0.7 * m; 0", "0.75 * m; 0.25 * m", "1.15 * m; 0.7 * m", "1.15 * m; 0.95 * m"])
        lathe(shape, (1300, 340), cup_rows, {"frame": frame, "segments": each.inputs["around"]}, node=each.part)
        globe_rows = shape.add_formulas("formula_profile", (900, 1100), {"radius": v["radius"], "center": v["center"]},
                                        rows=["radius * sin(pi * (i + 1) / 6); center - radius * cos(pi * (i + 1) / 6)"])
        count = shape.add("integer", (560, 1100), value=5)
        shape.link(count, globe_rows, "count")
        globe = lathe(shape, (1300, 860), globe_rows, {"frame": frame, "bottom y": v["low"], "top y": v["high"]}, segments=8, slot=1,
                      bottom="point", top="point")
        shape.link(globe, each.output, "part")
        shape.placed[each.output] = (1800, 340)
    globes = each.node

    with shape.for_each((1700, 2600), "Hood heads", "lathe", sizes["posts"], around=("int", sizes["around"]), **common) as each:
        offsets = []
        for k, (sx, sz) in enumerate(((-1, -1), (-1, 1), (1, -1), (1, 1))):
            for end, reach, y in (("foot", 0.7, 0.35), ("head", 1.3, 2.3)):
                offsets.append(f"vec3 {end}{k} = at.x + {sx * reach} * m; at.y + {y} * m; at.z + {sz * reach} * m")
            offsets += [f"vec3 along{k} = head{k}.x - foot{k}.x; head{k}.y - foot{k}.y; head{k}.z - foot{k}.z",
                        f"length{k} = sqrt(along{k}.x ^ 2 + along{k}.y ^ 2 + along{k}.z ^ 2)"]
        v = each.formulas(head_rows() + ["wide = 0.07 * m", "narrow = -0.07 * m", "tip = 3.6 * m"] + offsets, width=420)
        frame = shape.part_node("frame", (900, 340), {"origin": v["at"]})
        cup_rows = shape.formula_profile((900, 700), {"m": each.inputs["m"]}, ["0.7 * m; 0", "1.2 * m; 0.25 * m", "1.2 * m; 0.45 * m"])
        lathe(shape, (1300, 340), cup_rows, {"frame": frame, "segments": each.inputs["around"]}, node=each.part)
        bulb_rows = shape.formula_profile((900, 1100), {"m": each.inputs["m"]},
                                          ["0.55 * m; 0.4 * m", "0.8 * m; 0.75 * m", "0.8 * m; 1.15 * m", "0.5 * m; 1.5 * m"])
        parts = [lathe(shape, (1300, 860), bulb_rows, {"frame": frame, "segments": each.inputs["around"]}, slot=1)]
        for k in range(4):
            parts.append(beam(shape, (1300, 1380 + 520 * k), v[f"foot{k}"], {"direction": v[f"along{k}"], "length": v[f"length{k}"]},
                              (v["narrow"], v["wide"]), (v["narrow"], v["wide"])))
        hat_rows = shape.formula_profile((900, 3460), {"m": each.inputs["m"]}, ["2.6 * m; 2.2 * m", "2.7 * m; 2.36 * m", "0.5 * m; 3.3 * m"])
        parts.append(lathe(shape, (1300, 3460), hat_rows, {"frame": frame, "segments": each.inputs["around"], "top y": v["tip"]}, top="point"))
        for part in parts:
            shape.link(part, each.output, "part")
        shape.placed[each.output] = (1800, 340)
    hoods = each.node

    with shape.for_each((1700, 3100), "Hanging hoods", "box", sizes["hangers"], around=("int", sizes["around"]), **common) as each:
        v = each.formulas(head_rows() + [
            "wide = 0.22 * m", "narrow = -0.22 * m", "low = 0.9 * m", "high = 2.2 * m", "tip = 1.25 * m",
        ], width=360)
        frame = shape.part_node("frame", (900, 340), {"origin": v["at"]})
        shape.box((1300, 340), (v["narrow"], v["low"], v["narrow"]), (v["wide"], v["high"], v["wide"]), node=each.part, frame=frame,
                  map_mode="along", map_axis="y")
        shade_rows = shape.formula_profile((900, 700), {"m": each.inputs["m"]}, ["2.4 * m; 0", "2.5 * m; 0.16 * m", "m; 0.9 * m", "0.45 * m; 1.05 * m"])
        shade = lathe(shape, (1300, 860), shade_rows, {"frame": frame, "segments": each.inputs["around"], "top y": v["tip"]}, top="point")
        disc_rows = shape.formula_profile((900, 1400), {"m": each.inputs["m"]}, ["1.5 * m; -0.25 * m", "1.75 * m; 0.05 * m"])
        disc = lathe(shape, (1300, 1380), disc_rows, {"frame": frame, "segments": each.inputs["around"]}, slot=1)
        for part in (shade, disc):
            shape.link(part, each.output, "part")
        shape.placed[each.output] = (1800, 340)
    hangers = each.node

    rows = [
        "off = select(eq(head, 0), 2.72, select(eq(head, 1), 3.95 + 0.3, select(hangs, -0.55, 1.85)))",
        "y = anchor_y + off * head_unit",
        "arm = select(eq(arms, 0), 0, arm_length)",
    ]
    for k in range(4):
        rows += [f"angle{k} = 2 * pi * {k} / heads",
                 f"vec3 light{k} = arm * cos(angle{k}); y; -arm * sin(angle{k})",
                 f"bool point{k} = and(ne(head, 2), gt(heads, {k}))",
                 f"bool spot{k} = and(eq(head, 2), gt(heads, {k}))"]
    lights = shape.formulas((2200, 1000), {"head": ("int", head), "arms": ("int", sizes["arms"]), "heads": ("int", sizes["heads"]),
                                          "hangs": ("bool", sizes["hangs"]), "anchor_y": sizes["anchor_y"], "head_unit": sizes["head_unit"],
                                          "arm_length": arm_length}, rows, width=420)

    shape.shape_output(
        (3200, 0), (2800, 0), post,
        id="light.lamp_post", kit="light", display_name="Lamp post",
        description="Lamp post at its origin: a post on a plinth with a head on its top, or under a finial with a head on "
                    "each of one to four arms, the first toward +X. Lantern: a glowing core between four bars under a "
                    "pointed roof. Globe: a glowing globe in a cup. Hood: a glowing bulb under a wide hat on the post, a "
                    "shade over a glowing disc hanging from an arm. Each head carries one light: a point light, a spot "
                    "shining down under a hood.",
        tags=["decoration", "obstacle", "light", "lamp", "size:0.4x3.6"], material_slots=["metal", "glow"], default_shading="smooth",
        collision="convex_hull", mirror_planes=["z"]
    )
    shape.show_parts(finial, arm_beams, lanterns, globes, hoods, hangers)
    shape.connector((2800, 500), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    number = 0
    for kind, extra in (("point", {}), ("spot", {"type": "spot", "inner_spot_angle": 1.2, "outer_spot_angle": 2.0})):
        for k in range(4):
            node = shape.light_frame((2800, 700 + 340 * number), f"light_{k + 1}", at=(("position", lights[f"light{k}"]),),
                                     direction=[0.0, -1.0, 0.0], **extra)
            shape.link(lights[f"{kind}{k}"], node, "only if")
            number += 1
    shape.detail_count(segments)
    shape.handle(height, "+y", "from_base", at=((0.0, None), 0.5, (0.0, None)))
    return shape


AUTHORS = {"light.lantern": author_lantern, "light.lamp_post": author_lamp_post}
