"""Kit industrial."""

from .common import SIDES, Shape_author


def author_tank(editor):
    shape = Shape_author(editor, "Tank", part="lathe")
    shape.image_zoom = 0.3
    radius = shape.length((0, 0), "radius", "Radius of the drum", 1.0, (0.3, 8.0), (0.75, 1.5, 0.25))
    height = shape.length((0, 420), "height", "An upright tank's height with its legs, a lying one's length", 1.0, (1.0, 32.0), (0.75, 1.5, 0.25), scale="wall_heights")
    pose = shape.choice((0, 840), "pose", "Upright on legs, or lying along X on saddles", ("upright", "lying"))
    ends = shape.choice((0, 1260), "ends", "Flat, domed or pointed ends", ("flat", "dome", "cone"), default=1)
    bands = shape.seeded_int((0, 1680), "bands", "Bands around the drum", 2, (0, 4), (0, 4))
    shape.seed((-300, 0))
    segments = shape.seeded_int((0, 2100), "segments", "Points around the drum", 12, (8, 24))

    sizes = shape.formulas((340, 0), {"radius": radius, "height": height, "lying": ("int", pose), "ends": ("int", ends), "segments": ("int", segments)}, [
        "clear = clamp(0.25 * radius, 0.12, 0.6)",   # from the ground to the tank
        "stand = min(0.03 * radius, 0.04)",          # how far a band stands out
        "side = cos(pi / segments)",                 # the lathe's side that faces down when it lies
        "axis_y = clear + (radius + stand) * side",
        "long = select(lying, height, height - clear)",  # of the tank along its axis
        "end = min(select(eq(ends, 1), 0.35 * radius, select(eq(ends, 2), 0.55 * radius, 0)), 0.33 * long)",
        "drum = long - 2 * end",
        "half = min(0.04 * radius, 0.3 * drum / 5)",  # of a band
        "int dome = eq(ends, 1)",
        "int cone = eq(ends, 2)",
        "int which = 2 * lying + cone",              # the lathe that makes the drum
        "top = select(lying, axis_y + radius * side, height)",
        "vec3 lie_at = -long / 2; axis_y; 0",
        "vec3 stand_at = 0; clear; 0",
        "vec3 along = 1; 0; 0"
    ])

    def profile(position, inputs, rows, count=None, before=None):
        node = shape.formula_profile(position, inputs, rows, count=count)
        if before is not None:
            shape.link(before, node, "before")
        return node

    def take(*names):
        return {"radius": radius, **{name: sizes[name] for name in names}}

    low_dome = profile((900, 0), take("end"), ["0.45 * radius; 0", "0.85 * radius; 0.4 * end"], count=sizes["dome"])
    low = profile((900, 300), take("end"), ["radius; end"], before=low_dome)
    ring = profile((900, 560), take("end", "drum", "half", "stand"), [
        "radius; end + drum * (i + 1) / (n + 1) - half; 0",
        "radius + stand; end + drum * (i + 1) / (n + 1) - half; 1",
        "radius + stand; end + drum * (i + 1) / (n + 1) + half; 1",
        "radius; end + drum * (i + 1) / (n + 1) + half; 1"
    ], count=bands, before=low)
    high = profile((900, 900), take("end", "long"), ["radius; long - end; 0"], before=ring)
    outline = profile((900, 1160), take("end", "long"), ["0.85 * radius; long - 0.4 * end", "0.45 * radius; long"], count=sizes["dome"], before=high)

    place_upright = shape.part_node("frame", (900, 1500), {"origin": sizes["stand_at"]})
    place_lying = shape.part_node("frame", (900, 1800), {"origin": sizes["lie_at"], "direction": sizes["along"]}, form=5)
    lathes = []
    for n, (frame, caps, phase) in enumerate(((place_upright, "polygon", "point"), (place_upright, "point", "point"),
                                               (place_lying, "polygon", "side"), (place_lying, "point", "side"))):
        links = {"frame": frame, "profile": outline, "segments": segments, "top y": sizes["long"]}
        lathes.append(shape.part_node("lathe", (1280, 520 * n), links, node=shape.part if n == 0 else None, bottom=caps, top=caps, phase=phase, bottom_y=0.0))
    drum = shape.part_node("switch_part", (1600, 0), {"index": sizes["which"], **{f"option {n}": lathe for n, lathe in enumerate(lathes)}})

    # Four legs into the drum's foot.
    legs_size = shape.formulas((900, 2100), {"radius": radius, "clear": sizes["clear"], "end": sizes["end"], "drum": sizes["drum"]}, [
        "at = 0.58 * radius",
        "half = 0.06 * radius",
        "high = clear + end + 0.15 * drum"
    ], width=300)
    with shape.for_each((1600, 500), "Legs", "box", shape.add("integer", (1280, 2200), value=4), at=("float", legs_size["at"]), half=("float", legs_size["half"]),
                        high=("float", legs_size["high"])) as each:
        place = each.formulas([
            "x = (2 * floor(i / 2) - 1) * at",
            "z = (2 * (i % 2) - 1) * at",
            "low_x = x - half",
            "low_z = z - half",
            "high_x = x + half",
            "high_z = z + half"
        ])
        each.boxes(((place["low_x"], 0.0, place["low_z"]), (place["high_x"], each.inputs["high"], place["high_z"]), {"map_mode": "along", "map_axis": "y", "slot": 1}))
    legs = each.node
    # Two saddles under the drum.
    saddle = shape.formulas((900, 2500), {"radius": radius, "drum": sizes["drum"], "axis_y": sizes["axis_y"]}, [
        "x = 0.3 * drum",
        "half = 0.1 * radius",
        "left_low = -x - half",
        "left_high = -x + half",
        "right_low = x - half",
        "right_high = x + half",
        "high = axis_y - 0.5 * radius",
        "front = 0.85 * radius",
        "back = -front"
    ], width=300)
    first = shape.box((1280, 2500), (saddle["left_low"], 0.0, saddle["back"]), (saddle["left_high"], saddle["high"], saddle["front"]), slot=1)
    second = shape.box((1280, 3020), (saddle["right_low"], 0.0, saddle["back"]), (saddle["right_high"], saddle["high"], saddle["front"]), slot=1)
    stands = shape.part_node("switch_part", (1950, 500), {"index": pose, "option 0": legs, "option 1": first})
    shape.link(second, stands, "option 1")

    shape.shape_output(
        (2400, 0), (2050, 0), drum,
        id="industrial.tank", kit="industrial", display_name="Tank",
        description="Tank at its origin: a drum with flat, domed or pointed ends and bands (slot trim) around it. Upright it "
                    "stands on four legs, the height high; lying it lies along X on two saddles, the height long.",
        tags=["obstacle", "decoration", "industrial", "tank", "size:2x3"], material_slots=["metal", "trim"],
        default_shading="smooth", collision="convex_hull", mirror_planes=["z"]
    )
    shape.show_parts(stands)
    shape.base_and_top((1700, 1300), sizes["top"])
    shape.detail_count(segments)
    shape.handle(height, "+y", "from_base", only_if=(pose, ["upright"]))
    for side in ("+x", "-x"):
        shape.handle(height, side, only_if=(pose, ["lying"]))
    for side in ("+x", "-x"):
        shape.handle(radius, side, "proportional", only_if=(pose, ["upright"]))
    for side in ("+z", "-z"):
        shape.handle(radius, side, "proportional", only_if=(pose, ["lying"]))
    return shape


def author_container(editor):
    shape = Shape_author(editor, "Container")
    shape.image_zoom = 0.35
    length = shape.choice((0, 0), "length", "3, 6 or 12 m long", ("short", "standard", "long"), default=1)
    ribs = shape.seeded_int((0, 420), "ribs", "Ribs on a side to every 3 m of length", 4, (2, 6), (2, 6))
    door = shape.choice((0, 840), "door", "Closed, one leaf ajar, or both open", ("closed", "ajar", "open"))
    angle = shape.input((0, 1260), name="door_angle", type="float", default=25.0, description="How far an ajar leaf stands open, and an open one beyond a quarter turn",
                        unit="degrees", min=5.0, max=60.0, derive={"min": 5.0, "max": 60.0, "step": 5.0, "by_default": True})
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"length": ("int", length), "ribs": ribs, "door": ("int", door), "angle": angle}, [
        "int units = select(eq(length, 0), 1, select(eq(length, 2), 4, 2))",
        "int count = clamp(ribs, 2, 6) * units",
        "hl = 1.5 * units",                          # half the length
        "hw = 1.2",                                  # half the width
        "h = 2.6",
        "f = 0.12",                                  # width of the frame's members
        "inner_l = hl - 0.5 * f",
        "inner_w = hw - 0.5 * f",
        "low_y = 0.5 * f",                           # of the sides
        "high_y = h - 0.5 * f",
        "swing = rad(angle)",
        "int collision = select(eq(door, 0), 3, 1)",  # closed doors leave no way in
        "int posts = 4",
        "int two = 2"
    ], width=380)

    with shape.for_each((1280, 0), "Posts", "box", sizes["posts"], hl=sizes["hl"], hw=sizes["hw"], h=sizes["h"], f=sizes["f"]) as each:
        place = each.formulas([
            "side_x = 2 * floor(i / 2) - 1",
            "side_z = 2 * (i % 2) - 1",
            "x0 = side_x * (hl - f)",
            "x1 = side_x * hl",
            "z0 = side_z * (hw - f)",
            "z1 = side_z * hw",
            "low_x = min(x0, x1)",
            "low_z = min(z0, z1)",
            "high_x = max(x0, x1)",
            "high_z = max(z0, z1)"
        ])
        each.boxes(((place["low_x"], 0.0, place["low_z"]), (place["high_x"], each.inputs["h"], place["high_z"]), {"map_mode": "along", "map_axis": "y", "slot": 1}))
    posts = each.node

    # At the foot and at the top, on each side a rail along X and one across.
    with shape.for_each((1280, 520), "Rails", "box", sizes["posts"], hl=sizes["hl"], hw=sizes["hw"], h=sizes["h"], f=sizes["f"]) as each:
        place = each.formulas([
            "y = select(ge(i, 2), h - f, 0)",
            "side = 2 * (i % 2) - 1",
            "low = y + 0.01 * f",
            "high = y + 0.99 * f",
            "z0 = side * (hw - 0.9 * f)",
            "z1 = side * (hw - 0.1 * f)",
            "x_low_z = min(z0, z1)",
            "x_high_z = max(z0, z1)",
            "x_high_x = hl - 0.5 * f",
            "x_low_x = -x_high_x",
            "x0 = side * (hl - 0.9 * f)",
            "x1 = side * (hl - 0.1 * f)",
            "z_low_x = min(x0, x1)",
            "z_high_x = max(x0, x1)",
            "z_low_y = low + 0.02 * f",
            "z_high_y = high - 0.02 * f",
            "z_high_z = hw - 0.5 * f",
            "z_low_z = -z_high_z"
        ])
        each.boxes(
            ((place["x_low_x"], place["low"], place["x_low_z"]), (place["x_high_x"], place["high"], place["x_high_z"]), {"map_mode": "along", "map_axis": "x", "slot": 1}),
            ((place["z_low_x"], place["z_low_y"], place["z_low_z"]), (place["z_high_x"], place["z_high_y"], place["z_high_z"]), {"map_mode": "along", "map_axis": "z", "slot": 1})
        )
    rails = each.node

    # Two sides, the roof, the floor and the back.
    with shape.for_each((1280, 1040), "Sides", "box", sizes["two"], inner_l=sizes["inner_l"], hw=sizes["hw"], low_y=sizes["low_y"], high_y=sizes["high_y"]) as each:
        place = each.formulas([
            "side = 2 * i - 1",
            "z0 = side * (hw - 0.07)",
            "z1 = side * (hw - 0.04)",
            "left = -inner_l",
            "low_z = min(z0, z1)",
            "high_z = max(z0, z1)"
        ])
        each.boxes(((place["left"], each.inputs["low_y"], place["low_z"]), (each.inputs["inner_l"], each.inputs["high_y"], place["high_z"]), {}))
    sides = each.node
    panel = shape.formulas((900, 1700), {name: sizes[name] for name in ("hl", "h", "f", "inner_l", "inner_w")}, [
        "left = -inner_l + 0.01",
        "right = inner_l - 0.01",
        "back = -inner_w",
        "roof_low = h - 0.07",
        "roof_high = h - 0.03",
        "end_low = -hl + 0.03",
        "end_high = -hl + 0.06",
        "end_bottom = 0.6 * f",
        "end_top = h - 0.6 * f",
        "end_back = -inner_w + 0.01",
        "end_front = inner_w - 0.01"
    ], width=340)
    roof = shape.box((1280, 1560), (panel["left"], panel["roof_low"], panel["back"]), (panel["right"], panel["roof_high"], sizes["inner_w"]), node=shape.part)
    floor = shape.box((1280, 2080), (panel["left"], 0.04, panel["back"]), (panel["right"], 0.1, sizes["inner_w"]))
    back = shape.box((1280, 2600), (panel["end_low"], panel["end_bottom"], panel["end_back"]), (panel["end_high"], panel["end_top"], panel["end_front"]))

    # The ribs stand out of the sides between the posts.
    with shape.for_each((1280, 3120), "Ribs", "box", sizes["count"], ribs=("int", sizes["count"]), hl=sizes["hl"], hw=sizes["hw"], h=sizes["h"],
                        f=sizes["f"]) as each:
        place = each.formulas([
            "pitch = 2 * (hl - f) / max(ribs, 1)",
            "x = -(hl - f) + pitch * (i + 0.5)",
            "low_x = x - 0.25 * pitch",
            "high_x = x + 0.25 * pitch",
            "low_y = 1.2 * f",
            "high_y = h - 1.2 * f",
            "back_low = -(hw - 0.005)",
            "back_high = -(hw - 0.045)",
            "front_low = hw - 0.045",
            "front_high = hw - 0.005"
        ])
        each.boxes(*(((place["low_x"], place["low_y"], place[f"{end}_low"]), (place["high_x"], place["high_y"], place[f"{end}_high"]), {"map_mode": "along", "map_axis": "y"})
                     for end in ("back", "front")))
    rib_parts = each.node

    # The door leaves hang on the posts at the +X end, each under two locking bars. A leaf's frame runs from its hinge along the leaf.
    with shape.for_each((1280, 3640), "Doors", "box", sizes["two"], door=("int", door), swing=sizes["swing"], hl=sizes["hl"], hw=sizes["hw"], h=sizes["h"], f=sizes["f"]) as each:
        leaf = shape.formulas((340, 340), {"i": each.i, "door": ("int", each.inputs["door"]), **{name: each.inputs[name] for name in ("swing", "hl", "hw", "h", "f")}}, [
            "side = 2 * i - 1",
            "angle = select(eq(door, 2), pi / 2 + swing, select(and(eq(door, 1), gt(side, 0)), swing, 0))",
            "vec3 along = sin(angle); 0; -side * cos(angle)",
            "vec3 hinge = hl - 0.03; 0; side * (hw - f)",
            "wide = hw - f - 0.01",                      # of the leaf
            "low_y = 1.1 * f",
            "high_y = h - 1.1 * f",
            "behind = -side * 0.04",                     # from the outer face at 0
            "bar_low_y = 1.6 * f",
            "bar_high_y = h - 1.6 * f",
            "out = side * 0.03",                         # a bar before the face, and into it
            "in = -side * 0.01",
            "near_u0 = 0.3 * wide - 0.02",
            "near_u1 = 0.3 * wide + 0.02",
            "far_u0 = 0.7 * wide - 0.02",
            "far_u1 = 0.7 * wide + 0.02"
        ], width=420)
        frame = shape.part_node("frame", (900, 0), {"origin": leaf["hinge"], "direction": leaf["along"]}, form=1)
        bar = {"frame": frame, "map_mode": "along", "map_axis": "y", "slot": 1}
        each.boxes(
            ((0.0, leaf["low_y"], 0.0), (leaf["wide"], leaf["high_y"], leaf["behind"]), {"frame": frame}),
            ((leaf["near_u0"], leaf["bar_low_y"], leaf["out"]), (leaf["near_u1"], leaf["bar_high_y"], leaf["in"]), bar),
            ((leaf["far_u0"], leaf["bar_low_y"], leaf["out"]), (leaf["far_u1"], leaf["bar_high_y"], leaf["in"]), bar)
        )
    doors = each.node

    output = shape.shape_output(
        (2400, 0), (2050, 0), posts,
        id="industrial.container", kit="industrial", display_name="Container",
        description="Shipping container along X, 2.4 m wide and 2.6 m high, 3, 6 or 12 m long: a frame (slot trim) around "
                    "ribbed sides, a roof, a floor and a back, hollow inside. Two door leaves hang at its +X end under "
                    "locking bars: closed, one ajar by the door angle, or both open a quarter turn and the door angle. "
                    "Containers stack base on top and stand side by side.",
        tags=["obstacle", "decoration", "industrial", "container", "stack", "size:6x2.4x2.6"], material_slots=["metal", "trim"],
        collision="triangle_mesh"
    )
    shape.show_parts(rails, sides, roof, floor, back, rib_parts, doors)
    shape.link(sizes["collision"], output, "collision")
    shape.connector((1700, 500), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.set(shape.connector((1700, 710), "top", SIDES["+y"], up=(0.0, 0.0, 1.0)), position=[0.0, 2.6, 0.0])
    shape.set(shape.connector((1700, 920), "front", SIDES["+z"]), position=[0.0, 0.0, 1.2])
    shape.set(shape.connector((1700, 1130), "back", SIDES["-z"]), position=[0.0, 0.0, -1.2])
    return shape


AUTHORS = {"industrial.tank": author_tank, "industrial.container": author_container}
