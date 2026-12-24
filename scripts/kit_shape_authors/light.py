"""Kit light."""

from .common import SIDES, Shape_author, circle_point, drawn


def beam(shape, position, start, end, width, height, node=None, **parameters):
    """A box from start to end as add_beam() has it; width and height are (low, high) sources."""
    frame = shape.part_node("frame", (position[0] - 380, position[1]), {"origin": start, "direction": end["direction"]}, form=6)
    return shape.box(position, (0.0, height[0], width[0]), (end["length"], height[1], width[1]), node=node, frame=frame, map_mode="along", map_axis="x",
                     **parameters)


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

    plate = shape.lathe((1280, 0), profile(0, ["0.42 * s; 0", "0.5 * s; 0.06 * s", "0.5 * s; 0.12 * s"]), node=shape.part, segments=6)
    shape.link(sizes["around"], plate, "segments")
    core = shape.lathe((1280, 520), profile(520, ["0.3 * s; 0.1 * s", "0.4 * s; 0.85 * s"]), {"segments": sizes["around"]}, slot=1)

    with shape.for_each((1700, 1040), "Bars", "box", sizes["around"], total=("int", sizes["around"]), s=size) as each:
        bar = each.formulas(circle_point() + [
            "vec3 foot = 0.45 * s * cx; 0.1 * s; 0.45 * s * cz",
            "vec3 head = 0.53 * s * cx; 1.04 * s; 0.53 * s * cz",
            "vec3 along = head.x - foot.x; head.y - foot.y; head.z - foot.z",
            "length = sqrt(along.x ^ 2 + along.y ^ 2 + along.z ^ 2)",
            "high = 0.025 * s", "low = -0.025 * s",
        ])
        beam(shape, (1240, 340), bar["foot"], {"direction": bar["along"], "length": bar["length"]}, (bar["low"], bar["high"]), (bar["low"], bar["high"]),
             node=each.part)
    bars = each.node

    eaves = shape.lathe((1280, 1560), profile(1560, ["0.6 * s; 1.0 * s", "0.62 * s; 1.08 * s"]), {"segments": sizes["around"]})
    roof_ends = shape.formulas((900, 2340), {"s": size}, ["tip = 1.56 * s"], width=240)
    roof = shape.lathe((1280, 2080), profile(2080, ["0.57 * s; 1.06 * s", "0.2 * s; 1.38 * s", "0.11 * s; 1.47 * s"]),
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
    return circle_point() + ["arm = select(eq(arms, 0), 0, arm_length)", "vec3 at = arm * cx; anchor_y; arm * cz"]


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
    post = shape.lathe((1280, 0), post_rows, {"segments": sizes["around"]}, node=shape.part)

    with shape.for_each((1700, 640), "Finial", "lathe", sizes["finials"], m=sizes["unit"], top=sizes["shaft_top"], h=height,
                        around=("int", sizes["around"])) as each:
        rows = shape.formula_profile((900, 340), {"m": each.inputs["m"], "top": each.inputs["top"]},
                                     ["0.6 * m; top - 0.1 * m", "0.95 * m; top + 0.9 * m", "0.95 * m; top + 1.5 * m", "0.35 * m; top + 2.5 * m"])
        shape.part_node("lathe", (1240, 340), {"profile": rows, "segments": each.inputs["around"], "top y": each.inputs["h"]}, node=each.part, top="point")
    finial = each.node

    with shape.for_each((1700, 1100), "Arms", "box", sizes["arms"], total=("int", sizes["heads"]), arms=("int", sizes["arms"]), m=sizes["unit"],
                        arm_length=arm_length, arm_y=sizes["arm_y"]) as each:
        arm = each.formulas(circle_point() + [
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
        core = shape.lathe((1300, 1380), core_rows, {"frame": frame}, segments=4, phase="side", slot=1)
        parts = [plate, core]
        for k in range(4):
            parts.append(beam(shape, (1300, 1900 + 520 * k), bars[f"foot{k}"], {"direction": bars[f"along{k}"], "length": bars[f"length{k}"]},
                              (v["narrow"], v["wide"]), (v["narrow"], v["wide"])))
        parts.append(shape.box((1300, 3980), (v["eaves_near"], v["eaves_low"], v["eaves_near"]), (v["eaves"], v["eaves_high"], v["eaves"]), frame=frame))
        roof_rows = shape.formula_profile((900, 4500), {"m": each.inputs["m"]},
                                          ["1.5 * sqrt(2) * m; 3.2 * m", "0.42 * sqrt(2) * m; 4.02 * m", "0.24 * sqrt(2) * m; 4.22 * m"])
        parts.append(shape.lathe((1300, 4500), roof_rows, {"frame": frame, "top y": v["tip"]}, segments=4, phase="side", top="point"))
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
        shape.lathe((1300, 340), cup_rows, {"frame": frame, "segments": each.inputs["around"]}, node=each.part)
        globe_rows = shape.add_formulas("formula_profile", (900, 1100), {"radius": v["radius"], "center": v["center"]},
                                        rows=["radius * sin(pi * (i + 1) / 6); center - radius * cos(pi * (i + 1) / 6)"])
        count = shape.add("integer", (560, 1100), value=5)
        shape.link(count, globe_rows, "count")
        globe = shape.lathe((1300, 860), globe_rows, {"frame": frame, "bottom y": v["low"], "top y": v["high"]}, segments=8, slot=1,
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
        shape.lathe((1300, 340), cup_rows, {"frame": frame, "segments": each.inputs["around"]}, node=each.part)
        bulb_rows = shape.formula_profile((900, 1100), {"m": each.inputs["m"]},
                                          ["0.55 * m; 0.4 * m", "0.8 * m; 0.75 * m", "0.8 * m; 1.15 * m", "0.5 * m; 1.5 * m"])
        parts = [shape.lathe((1300, 860), bulb_rows, {"frame": frame, "segments": each.inputs["around"]}, slot=1)]
        for k in range(4):
            parts.append(beam(shape, (1300, 1380 + 520 * k), v[f"foot{k}"], {"direction": v[f"along{k}"], "length": v[f"length{k}"]},
                              (v["narrow"], v["wide"]), (v["narrow"], v["wide"])))
        hat_rows = shape.formula_profile((900, 3460), {"m": each.inputs["m"]}, ["2.6 * m; 2.2 * m", "2.7 * m; 2.36 * m", "0.5 * m; 3.3 * m"])
        parts.append(shape.lathe((1300, 3460), hat_rows, {"frame": frame, "segments": each.inputs["around"], "top y": v["tip"]}, top="point"))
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
        shade = shape.lathe((1300, 860), shade_rows, {"frame": frame, "segments": each.inputs["around"], "top y": v["tip"]}, top="point")
        disc_rows = shape.formula_profile((900, 1400), {"m": each.inputs["m"]}, ["1.5 * m; -0.25 * m", "1.75 * m; 0.05 * m"])
        disc = shape.lathe((1300, 1380), disc_rows, {"frame": frame, "segments": each.inputs["around"]}, slot=1)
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


def author_garland(editor):
    shape = Shape_author(editor, "Garland", part="sweep")
    shape.image_zoom = 0.35
    span = shape.length((0, 0), "span", "From end to end along X", 4.0, (1.0, 24.0), (3.0, 6.0, 0.5))
    sag = shape.input((0, 420), name="sag", type="float", default=0.1, description="How far the wire's middle hangs under its ends, in spans",
                      unit="ratio", min=0.05, max=0.15, derive={"min": 0.05, "max": 0.15, "step": 0.01, "by_default": True})
    count = shape.seeded_int((0, 840), "count", "Bulbs, flags or paper lanterns", 8, (3, 24), (6, 12))
    item = shape.choice((0, 1260), "item", "Bulbs, flags or paper lanterns", ("bulb", "flag", "paper_lantern"))
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"span": span, "sag_share": sag, "count_in": ("int", count), "item": ("int", item)}, [
        "int count = clamp(count_in, 3, 24)",
        "sag = sag_share * span",
        "pitch = span / (count + 1)",
        "wire = clamp(0.003 * span, 0.006, 0.012)",            # half the wire's thickness
        "minus_wire = -wire",
        # A bulb, as wide as its size, and a paper lantern, 1.6 sizes wide, are at most 0.9 of the pitch wide.
        "bulb = min(clamp(0.45 * pitch, 0.04, 0.1), 0.9 * pitch)",
        "lantern = min(clamp(0.45 * pitch, 0.05, 0.16), 0.9 * pitch / 1.6)",
        "size = select(eq(item, 0), bulb, select(eq(item, 1), min(0.42 * pitch, 0.3), lantern))",
        "depth = select(eq(item, 0), 1.5, select(eq(item, 1), 1.8, 1.6)) * size",   # how far an item hangs under the wire
        "lamp = 0.07",                                         # size of the lamp under a garland of flags
        "lamp_depth = depth + 0.04 + 1.5 * lamp",
        # The lowest point: the item nearest the middle, or the lamp under the flags.
        "nearest = select(eq(count % 2, 1), 0, 0.5 * pitch)",
        "low = sag * (2 * nearest / span) ^ 2 - depth",
        "bool flags = eq(item, 1)",
        "middle = -select(flags, min(low, -lamp_depth), low)",
        "int stations = count + 2",
        "half = span / 2",
        "end_y = middle + sag",
        "ribbon = min(min(0.35, 0.8 * sag + 0.1), 0.7 * (middle + sag))",
        "vec3 start = -half; end_y; 0",
        "vec3 end = half; end_y; 0",
        "vec3 light = 0; middle - select(flags, lamp_depth - 0.6 * lamp, 0.6 * depth); 0.22",
        "vec3 lamp_top = 0; middle - depth - 0.04; 0",
        "int with_lamp = flags"
    ], width=640)

    points = shape.formula_points((900, 0), {"span": span, **{name: sizes[name] for name in ("pitch", "middle", "sag")}}, [
        "x = pitch * i - span / 2",
        "x; middle + sag * (2 * x / span) ^ 2; 0"
    ], count=sizes["stations"], width=460)
    wire = shape.part_node("sweep", (1600, 0), {"centers": points, "side scale": sizes["wire"], "up scale": sizes["wire"]}, node=shape.part,
                           side=[0.0, 0.0, -1.0], up=[0.0, 1.0, 0.0], shading="smooth")

    with shape.for_each((1900, 600), "Items", "switch_part", sizes["count"], item=("int", item), span=span, **{name: sizes[name] for name in
                        ("pitch", "middle", "sag", "size", "depth", "wire")}) as each:
        v = each.inputs
        at = each.formulas([
            "x = pitch * (i + 1) - span / 2",
            "y = middle + sag * (2 * x / span) ^ 2",
            "vec3 at = x; y; 0",
            # A bulb's socket.
            "x0 = x - 0.3 * size", "x1 = x + 0.3 * size", "socket_low = y - 0.5 * size", "socket_back = -0.3 * size", "socket_front = 0.3 * size",
            # A pennant: its upper edge along the wire, its point down.
            "left = x - size", "right = x + size", "edge = y + 0.3 * wire", "tip = y - depth",
            # A paper lantern on a cord under a cap.
            "cord0 = x - 0.04 * size", "cord1 = x + 0.04 * size", "cord_low = y - 0.34 * size", "cord_back = -0.04 * size", "cord_front = 0.04 * size",
            "cap0 = x - 0.32 * size", "cap1 = x + 0.32 * size", "cap_low = y - 0.46 * size", "cap_high = y - 0.3 * size", "cap_back = -0.32 * size",
            "cap_front = 0.32 * size"
        ], width=420)
        socket = shape.box((1500, 340), (at["x0"], at["socket_low"], at["socket_back"]), (at["x1"], at["y"], at["socket_front"]))
        tips = shape.formulas((800, 1400), {"size": v["size"]}, ["tip = 1.5 * size"], width=240)

        def turned(position, rows, links=None, **parameters):
            x, y = position
            profile = shape.formula_profile((x - 700, y), {"s": v["size"]}, rows)
            down = shape.part_node("frame", (x - 700, y + 260), {}, form=5, direction=[0.0, -1.0, 0.0])
            lathe = shape.part_node("lathe", (x - 340, y), {"frame": down, "profile": profile, **(links or {})}, segments=6, slot=1, **parameters)
            place = shape.part_node("frame", (x - 340, y + 260), {"origin": at["at"]}, form=1, direction=[0.0, 0.0, 1.0])
            return shape.part_node("transform_part", position, {"in": lathe, "matrix": place})

        glass = turned((1500, 800), ["0.22 * s; 0.4 * s", "0.5 * s; 0.8 * s", "0.45 * s; 1.15 * s"], {"top y": tips["tip"]}, top="point")
        corners = {name: at[name] for name in ("left", "right", "x", "edge", "tip")}
        outline = shape.formula_profile((800, 1900), corners, ["left; edge", "x; tip", "right; edge"])
        flag = shape.part_node("extrusion", (1500, 1900), {"outline": outline}, axis="z", front=0.003, back=-0.003, slot=2)
        cord = shape.box((1500, 2400), (at["cord0"], at["cord_low"], at["cord_back"]), (at["cord1"], at["y"], at["cord_front"]),
                         map_mode="along", map_axis="y")
        cap = shape.box((1500, 2900), (at["cap0"], at["cap_low"], at["cap_back"]), (at["cap1"], at["cap_high"], at["cap_front"]))
        shade = turned((1500, 3400), ["0.36 * s; 0.42 * s", "0.8 * s; 0.76 * s", "0.8 * s; 1.26 * s", "0.36 * s; 1.6 * s"])
        shape.link(v["item"], each.part, "index")
        shape.join_option(each.part, 0, socket, glass)
        shape.join_option(each.part, 1, flag)
        shape.join_option(each.part, 2, cord, cap, shade)
        shape.placed[each.part] = (1900, 1400)
        shape.placed[each.output] = (2240, 1400)
    items = each.node

    # The lamp at mid span of a garland of flags, on a cord under them.
    lamp = shape.formulas((900, 1400), {name: sizes[name] for name in ("middle", "depth", "wire", "lamp")}, [
        "top = middle - depth - 0.04",
        "cord_low = top - 0.2 * lamp",
        "cord_high = middle - wire",
        "x0 = -0.3 * lamp", "x1 = 0.3 * lamp", "socket_low = top - 0.5 * lamp",
        "tip = 1.5 * lamp"
    ], width=340)
    cord = shape.box((1600, 1400), (-0.005, lamp["cord_low"], -0.005), (0.005, lamp["cord_high"], 0.005), map_mode="along", map_axis="y")
    socket = shape.box((1600, 1900), (lamp["x0"], lamp["socket_low"], lamp["x0"]), (lamp["x1"], lamp["top"], lamp["x1"]))
    profile = shape.formula_profile((900, 2400), {"s": sizes["lamp"]}, ["0.22 * s; 0.4 * s", "0.5 * s; 0.8 * s", "0.45 * s; 1.15 * s"])
    down = shape.part_node("frame", (900, 2660), {}, form=5, direction=[0.0, -1.0, 0.0])
    lathe = shape.part_node("lathe", (1260, 2400), {"frame": down, "profile": profile, "top y": lamp["tip"]}, segments=6, slot=1, top="point")
    place = shape.part_node("frame", (1260, 2660), {"origin": sizes["lamp_top"]}, form=1, direction=[0.0, 0.0, 1.0])
    glass = shape.part_node("transform_part", (1600, 2400), {"in": lathe, "matrix": place})
    lit = shape.part_node("switch_part", (1960, 1900), {"index": sizes["with_lamp"]})
    shape.join_option(lit, 1, cord, socket, glass)

    # Two ends of a ribbon hang from each end of the wire.
    ribbon_sizes = {name: sizes[name] for name in ("half", "end_y", "wire", "ribbon")}
    with shape.for_each((1900, 3400), "Ribbons", "box", shape.add("integer", (1600, 3800), value=4), **ribbon_sizes) as each:
        v = each.inputs
        at = each.formulas([
            "way = select(lt(i, 2), -1, 1)",
            "lean = select(eq(i % 2, 0), 0.12, 0.4)",
            "vec3 at = way * half - way * 0.03; end_y; 0",
            "lean_x = way * lean",
            "lean_z = 0.3 * (lean - 0.26)",
            "low = -ribbon * (1.2 - lean)",
            "high = 0.5 * wire"
        ])
        frame = shape.part_node("frame", (900, 340), {"origin": at["at"], "lean x": at["lean_x"], "lean z": at["lean_z"]}, form=2)
        shape.box((1300, 340), (-0.02, at["low"], -0.003), (0.02, at["high"], 0.003), node=each.part, frame=frame, map_mode="along", map_axis="y", slot=2)
    ribbons = each.node

    shape.shape_output(
        (3100, 0), (2750, 0), wire,
        id="light.garland", kit="light", display_name="Garland",
        description="Garland along X between its two ends: a wire sagging in a parabola with a bulb, a flag or a paper lantern "
                    "hanging at every point along it, and a ribbon (slot cloth) at each end. A garland of flags (slot cloth) "
                    "has a lamp on a cord at mid span. The origin is under mid span at the lowest point; the ends are the "
                    "connectors. It carries one point light at mid span.",
        tags=["decoration", "light", "garland", "size:4x0.5"], material_slots=["metal", "glow", "cloth"],
        default_shading="smooth", collision="triangle_mesh", mirror_planes=["x"]
    )
    shape.show_parts(items, lit, ribbons)
    shape.connector((2750, 500), "start", SIDES["-x"], at=("position", sizes["start"]))
    shape.connector((2750, 710), "end", SIDES["+x"], at=("position", sizes["end"]))
    shape.light_frame((2750, 1000), "light", at=(("position", sizes["light"]),), direction=[0.0, -1.0, 0.0])
    for side in ("+x", "-x"):
        shape.handle(span, side, at=(0.5, 0.95, 0.5))
    return shape


def author_fire(editor):
    shape = Shape_author(editor, "Fire", part="switch_part")
    shape.image_zoom = 0.38
    form = shape.choice((0, 0), "form", "Brazier, torch or campfire", ("brazier", "torch", "campfire"))
    size = shape.length((0, 260), "size", "A brazier's width and height, a torch's length, half a campfire's width", 0.6, (0.3, 2.0), (0.5, 0.8, 0.1), scale="meters")
    flame = shape.length((0, 680), "flame", "Height of the flame", 0.4, (0.1, 1.5), (0.3, 0.6, 0.05), scale="meters", by_default=True)
    seed = shape.seed((-300, 0))

    # The flame's foot, its half width, and what has three legs: a brazier, and a campfire under its tripod.
    sizes = shape.formulas((340, 0), {"form": ("int", form), "s": size, "flame": flame, "seed": ("int", seed)}, [
        "bool torch = eq(form, 1)",
        "bool campfire = eq(form, 2)",
        "vec3 root = 0; s * select(torch, 0.97, select(campfire, 0.1, 0.95)); s * select(torch, 0.32, 0)",
        "wide = s * select(torch, 0.11, select(campfire, 0.3, 0.24))",
        "vec3 light = 0; root.y + flame + 0.06; root.z",         # over the tip
        "vec3 back = 0; s * select(torch, 0.46, 0); -s * select(torch, 0.12, select(campfire, 0.95, 0.56))",
        "int stones = 7 * campfire",
        # The draws of the flame come after four for each stone. Its tip stands off the foot by up to half its width.
        "int first = 4 * stones",
        f"lean_x = {drawn('first + 6', -0.5, 0.5)} * wide / flame",
        f"lean_z = {drawn('first + 7', -0.5, 0.5)} * wide / flame",
        "leg = select(campfire, 1.5 * s + flame, 0.72 * s)",     # its length
        "apart = select(campfire, 1.05, 0.42) * s",              # of a leg's foot from the axis
        "foot = select(campfire, 0, 0.08) * s",
        "lean = select(campfire, 1.05 * s / (0.85 * leg), 0.3)",  # the rods of a tripod cross under their heads
        "half = select(campfire, 0.02, 0.03) * s"
    ], width=560)

    round_ = {"segments": 8}
    plinth = shape.turned((1800, 0), {"s": size}, ["0.56 * s; 0", "0.56 * s; 0.07 * s", "0.5 * s; 0.1 * s"], slot=2, **round_)
    three = shape.add("integer", (1080, 560), value=3)
    with shape.for_each((1800, 480), "Legs", "box", three, **sizes.take("apart", "foot", "lean", "half", "leg")) as each:
        leg = each.formulas([
            *circle_point(count="3"),
            "vec3 at = apart * cx; foot; apart * cz",
            "lean_x = -lean * cx", "lean_z = -lean * cz", "minus_half = -half"
        ])
        frame = shape.part_node("frame", (760, 340), {"origin": leg["at"], "lean x": leg["lean_x"], "lean z": leg["lean_z"]}, form=2)
        shape.box((1140, 340), (leg["minus_half"], 0.0, leg["minus_half"]), (each.inputs["half"], each.inputs["leg"], each.inputs["half"]), node=each.part, frame=frame,
                  map_mode="along", map_axis="y")
        shape.placed[each.output] = (1520, 340)
    legs = each.node
    bowl = shape.turned((1800, 1000), {"s": size}, ["0.16 * s; 0.7 * s", "0.45 * s; 0.85 * s", "0.5 * s; s", "0.44 * s; s", "0.38 * s; 0.9 * s"], **round_)
    embers = shape.turned((1800, 1480), {"s": size, "campfire": ("bool", sizes["campfire"])}, [
        "if not(campfire): 0.36 * s; 0.88 * s", "if not(campfire): 0.28 * s; 0.97 * s",
        "if campfire: 0.52 * s; 0", "if campfire: 0.4 * s; 0.08 * s", "if campfire: 0.16 * s; 0.14 * s"
    ], slot=1, **round_)

    # The torch: a stone on the wall, a shaft leaning out of a ring on an arm, a cup.
    torch = shape.formulas((1080, 1960), {"s": size}, [
        "x0 = -0.15 * s", "y0 = 0.22 * s", "z0 = -0.12 * s", "x1 = 0.15 * s", "y1 = 0.7 * s", "z1 = -0.05 * s",
        "thick = 0.035 * s", "minus_thick = -thick", "long = 0.9 * s",
        "arm_x = 0.03 * s", "minus_arm_x = -arm_x", "arm_y0 = 0.42 * s", "arm_y1 = 0.48 * s", "arm_z0 = -0.07 * s", "arm_z1 = 0.19 * s",
        "vec3 cup = 0; 0; 0.3 * s"
    ], width=300)
    stone = shape.box((1800, 1960), (torch["x0"], torch["y0"], torch["z0"]), (torch["x1"], torch["y1"], torch["z1"]), slot=2)
    leaning = shape.part_node("frame", (1420, 2480), {}, form=2, lean_z=0.34)
    shaft = shape.box((1800, 2480), (torch["minus_thick"], 0.0, torch["minus_thick"]), (torch["thick"], torch["long"], torch["thick"]), frame=leaning,
                      map_mode="along", map_axis="y")
    arm = shape.box((1800, 3000), (torch["minus_arm_x"], torch["arm_y0"], torch["arm_z0"]), (torch["arm_x"], torch["arm_y1"], torch["arm_z1"]),
                    map_mode="along", map_axis="z")
    over = shape.part_node("frame", (1420, 3520), {"origin": torch["cup"]}, form=0)
    cup = shape.turned((1800, 3520), {"s": size}, ["0.06 * s; 0.84 * s", "0.13 * s; 0.98 * s"], {"frame": over}, segments=6)

    # The campfire's stones, each across its radius.
    with shape.for_each((1800, 4000), "Stones", "box", sizes["stones"], seed=("int", seed), s=size) as each:
        stone_at = each.formulas([
            f"turn = {drawn('4 * i', -0.3, 0.3)}",
            f"long = s * {drawn('4 * i + 1', 0.14, 0.2)}",
            f"high = s * {drawn('4 * i + 2', 0.12, 0.2)}",
            f"deep = s * {drawn('4 * i + 3', 0.1, 0.14)}",
            "angle = 2 * pi * (i + turn / 2) / 7",
            "vec3 at = 0.75 * s * cos(angle); 0; -0.75 * s * sin(angle)",
            "vec3 across = -sin(angle); 0; -cos(angle)",
            "minus_long = -long", "minus_deep = -deep"
        ], width=440, seed=("int", each.inputs["seed"]))
        frame = shape.part_node("frame", (860, 340), {"origin": stone_at["at"], "direction": stone_at["across"]}, form=1)
        shape.box((1240, 340), (stone_at["minus_long"], 0.0, stone_at["minus_deep"]), (stone_at["long"], stone_at["high"], stone_at["deep"]), node=each.part,
                  frame=frame, slot=2)
        shape.placed[each.output] = (1620, 340)
    stones = each.node

    body = shape.part_node("switch_part", (2300, 0), {"index": form}, node=shape.part)
    for option, parts in enumerate(((plinth, legs, bowl, embers), (stone, shaft, arm, cup), (stones, embers, legs))):
        shape.join_option(body, option, *parts)

    # The flame: rings that wander with the seed, up to a point.
    scales = shape.formula_profile((1420, 4480), {"seed": ("int", seed), "first": ("int", sizes["first"])}, [f"{drawn('first + i', 0.75, 1.2)}; 0"], count=6)
    standing = shape.part_node("frame", (1420, 4900), {"origin": sizes["root"], "lean x": sizes["lean_x"], "lean z": sizes["lean_z"]}, form=2)
    burning = shape.turned((2300, 4480), {"wide": sizes["wide"], "flame": flame}, [
        "0.55 * wide; 0", "wide; 0.22 * flame", "0.78 * wide; 0.5 * flame", "0.4 * wide; 0.78 * flame"
    ], {"frame": standing, "top y": flame, "point scales": scales}, segments=6, top="point", slot=1)

    shape.shape_output(
        (3100, 0), (2700, 0), body,
        id="light.fire", kit="light", display_name="Fire",
        description="Open flame at its origin over glowing embers. Brazier: a bowl one size high on three legs on a plinth of "
                    "stone. Torch: a shaft leaning out of a ring on an arm from a stone on the wall behind it (-Z), under a "
                    "cup. Campfire: embers in a ring of seven stones 1.5 sizes wide under a tripod of three rods. The flame is "
                    "seeded; one point light stands over its tip.",
        tags=["decoration", "light", "fire", "size:0.6x1"], material_slots=["metal", "glow", "stone"],
        default_shading="smooth", collision="convex_hull"
    )
    shape.show_parts(burning)
    shape.connector((2700, 900), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((2700, 1110), "back", SIDES["-z"], at=("position", sizes["back"]))
    shape.light_frame((2700, 1320), "light", at=(("position", sizes["light"]),), direction=[0.0, -1.0, 0.0], color=[1.0, 0.62, 0.3])
    for label, height in (("brazier", 0.55), ("campfire", 0.04)):  # on the bowl's rim, at the poles' feet
        for side in ("+x", "-x"):
            shape.handle(size, side, "proportional", at=(0.5, height, 0.5), only_if=(form, [label]))
    shape.handle(size, "+y", "proportional", only_if=(form, ["torch"]))
    return shape


AUTHORS = {"light.lantern": author_lantern, "light.lamp_post": author_lamp_post, "light.garland": author_garland, "light.fire": author_fire}
