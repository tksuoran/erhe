"""Kit industrial."""

from .common import SIDES, TURN, Shape_author, circle_point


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

    low_dome = shape.formula_profile((900, 0), {"radius": radius, **sizes.take("end")}, ["0.45 * radius; 0", "0.85 * radius; 0.4 * end"], count=sizes["dome"])
    low = shape.formula_profile((900, 300), {"radius": radius, **sizes.take("end")}, ["radius; end"], before=low_dome)
    ring = shape.formula_profile((900, 560), {"radius": radius, **sizes.take("end", "drum", "half", "stand")}, [
        "radius; end + drum * (i + 1) / (n + 1) - half; 0",
        "radius + stand; end + drum * (i + 1) / (n + 1) - half; 1",
        "radius + stand; end + drum * (i + 1) / (n + 1) + half; 1",
        "radius; end + drum * (i + 1) / (n + 1) + half; 1"
    ], count=bands, before=low)
    high = shape.formula_profile((900, 900), {"radius": radius, **sizes.take("end", "long")}, ["radius; long - end; 0"], before=ring)
    outline = shape.formula_profile((900, 1160), {"radius": radius, **sizes.take("end", "long")}, ["0.85 * radius; long - 0.4 * end", "0.45 * radius; long"], count=sizes["dome"], before=high)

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


def author_pipe(editor):
    shape = Shape_author(editor, "Pipe", part="loft")
    shape.image_zoom = 0.4
    form = shape.choice((0, 0), "form", "Straight, an elbow or a tee", ("straight", "elbow", "tee"))
    diameter = shape.length((0, 420), "diameter", "Outer diameter of the pipe", 0.4, (0.1, 0.5), (0.3, 0.5, 0.1), scale="meters")
    length = shape.length((0, 840), "length", "From start to end along the pipe's legs; a tee's branch is half of it", 2.0, (1.0, 16.0), (2.0, 4.0, 1.0))
    angle = shape.input((0, 1260), name="bend_angle", type="float", default=90.0, description="How far an elbow turns", unit="degrees",
                        min=15.0, max=90.0, derive={"min": 45.0, "max": 90.0, "step": 45.0})
    flanges = shape.choice((0, 1680), "flanges", "A flange at every end", ("none", "ends"), default=1)
    shape.seed((-300, 0))
    segments = shape.seeded_int((0, 2100), "segments", "Points around the pipe", 10, (6, 16))

    sizes = shape.formulas((340, 0), {"form": ("int", form), "diameter": diameter, "length": length, "bend_angle": angle, "flanged": ("int", flanges),
                                      "segments": ("int", segments)}, [
        "radius = 0.5 * diameter",
        "hl = 0.5 * length",
        "flange = 1.35 * radius",                            # its radius
        "lip = 0.2 * radius * flanged",                      # its width along the pipe
        "bore = 0.8 * radius",
        "deep = 0.9 * radius",                               # of the bore, from the mouth
        "widest = select(flanged, flange, radius)",
        "girth = 2 * pi * widest",
        "axis_y = widest * cos(pi / segments)",              # the widest ring rests on a side
        "int elbow = eq(form, 1)",
        "int bends = 7 * elbow",                             # rings of the bend, both ends included
        "turn = select(elbow, rad(bend_angle), 0)",
        "bend = max(min(3 * radius, 0.7 * hl / max(tan(turn / 2), 0.05)), 1.5 * radius)",  # radius of the bend's axis
        "inset = bend * tan(turn / 2)",                      # from the corner to where the bend begins
        "outer = 2 * (bend + radius) * sin(turn / 12)",      # a band of the bend along its outer side
        "tail = select(elbow, 6 * outer + hl - 2 * inset, hl)",  # the end, along the pipe unrolled at the bend's outer side
        "int first = 3 + 2 * flanged",                       # rings before the bend
        "vec3 start_at = -hl; axis_y; 0",
        "vec3 end_out = cos(turn); 0; -sin(turn)",
        "vec3 end_at = hl * end_out.x; axis_y; hl * end_out.z",
        "vec3 side_out = select(elbow, sin(turn / 2), 0); 0; select(elbow, cos(turn / 2), -1)",
        "vec3 side_at = select(elbow, bend * sin(turn / 2) - inset + radius * side_out.x, 0); axis_y; "
        "select(elbow, bend * (cos(turn / 2) - 1) + radius * side_out.z, select(eq(form, 2), -hl, -radius))"
    ], width=620)

    # The rings from end to end: (radius, the place along the pipe). Its length is that of the texture too.
    start = shape.formula_profile((1040, 0), sizes.take("radius", "hl", "flange", "lip", "bore", "deep"), [
        "bore; deep - hl", "bore; -hl",
        "if lip: flange; -hl", "if lip: flange; lip - hl",
        "radius; lip - hl"
    ])
    bent = shape.formula_profile((1040, 460), sizes.take("radius", "inset", "outer"), ["radius; i * outer - inset"], count=sizes["bends"], before=start)
    end_rows = [
        "radius; {0} - lip",
        "if lip: flange; {0} - lip", "if lip: flange; {0}",
        "bore; {0}", "bore; {0} - deep"
    ]
    run = shape.formula_profile((1040, 780), sizes.take("radius", "tail", "flange", "lip", "bore", "deep"), [row.format("tail") for row in end_rows], before=bent)
    rings = shape.formula_points((1420, 0), sizes.take("hl", "axis_y", "turn", "bend", "inset", "tail", "first", "elbow"), [
        "k = i - first",                                     # the ring of the bend
        "at = turn * clamp(k / 6, 0, 1)",
        "int part = select(lt(k, 0), 0, select(and(elbow, le(k, 6)), 1, 2))",  # before the bend, in it, after it
        "along = p.y + hl - tail",                           # after the bend, from the corner
        "x = select(eq(part, 0), p.y, select(eq(part, 1), bend * sin(at) - inset, along * cos(turn)))",
        "z = select(eq(part, 0), 0, select(eq(part, 1), bend * (cos(at) - 1), -along * sin(turn)))",
        "a = pi * (2 * j + 1) / m",                          # a side faces down
        "out = -p.x * sin(a)",
        "x + out * sin(at); axis_y - p.x * cos(a); z + out * cos(at)"
    ], over=run, around=segments)
    pipe = shape.part_node("loft", (1960, 0), {"points": rings, "ring points": segments, "profile": run, "around length": sizes["girth"]}, node=shape.part,
                           along="profile", seam_point=0)

    # A tee's branch from inside the run toward -Z, in a collar when it is flanged.
    branch = shape.formula_profile((1040, 1320), sizes.take("radius", "hl", "flange", "lip", "bore", "deep"), [
        "if lip: 1.15 * radius; 0.3 * radius", "if lip: 1.15 * radius; 1.25 * radius",
        "radius; select(lip, 1.25, 0.3) * radius",
        *(row.format("hl") for row in end_rows)
    ])
    branch_rings = shape.formula_points((1420, 1320), sizes.take("axis_y"), [
        "a = pi * (2 * j + 1) / m",
        "-p.x * sin(a); axis_y - p.x * cos(a); -p.y"
    ], over=branch, around=segments, width=400)
    side = shape.part_node("loft", (1960, 1320), {"points": branch_rings, "ring points": segments, "profile": branch, "around length": sizes["girth"]},
                           along="profile", seam_point=0)
    tee = shape.part_node("switch_part", (2320, 1320), {"index": form, "option 2": side})

    shape.shape_output(
        (2900, 0), (2600, 0), pipe,
        id="industrial.pipe", kit="industrial", display_name="Pipe",
        description="Pipe piece lying on the ground from its start at -X, with open ends: straight along X, an elbow that "
                    "turns at the origin toward -Z by the bend angle, or a tee with a branch from its middle toward -Z. "
                    "With flanges a flange stands at every end and the pipe rests on them. Pieces chain end to start.",
        tags=["obstacle", "decoration", "industrial", "pipe", "size:2x0.4"], material_slots=["metal"],
        default_shading="smooth", collision="triangle_mesh", origin_rule="base_contains_origin"
    )
    shape.show_parts(tee)
    shape.connector((2320, 0), "start", SIDES["-x"], at=("position", sizes["start_at"]))
    for y, name, at, out in ((210, "end", "end_at", "end_out"), (420, "branch", "side_at", "side_out")):
        shape.link(sizes[out], shape.connector((2320, y), name, SIDES["+x"], at=("position", sizes[at])), "outward")
    shape.detail_count(segments)
    over_bore = (0.5, 0.9, (0.0, None))
    for side_name in ("+x", "-x"):
        shape.handle(length, side_name, at=over_bore, only_if=(form, ["straight", "tee"]))
    shape.handle(length, "-x", "proportional", at=over_bore, only_if=(form, ["elbow"]))
    for side_name, labels in (("+z", ["straight"]), ("-z", ["straight"]), ("+z", ["elbow", "tee"])):
        shape.handle(diameter, side_name, kind="line", at=(0.3, 0.5, 0.5), only_if=(form, labels))
    return shape


def author_truss(editor):
    shape = Shape_author(editor, "Truss")
    shape.image_zoom = 0.35
    length = shape.length((0, 0), "length", "Size along X", 4.0, (1.0, 32.0), (3.0, 8.0, 1.0))
    width = shape.length((0, 420), "width", "Size along Z", 0.5, (0.2, 4.0), (0.5, 1.0, 0.25))
    height = shape.length((0, 840), "height", "Size along Y", 0.5, (0.2, 4.0), (0.5, 1.0, 0.25))
    bays = shape.seeded_int((0, 1260), "bays", "Bays along the truss", 6, (2, 16), (4, 8))
    pattern = shape.choice((0, 1520), "pattern", "Warren, Pratt or crossed diagonals", ["warren", "pratt", "cross"])
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"length": length, "width": width, "height": height, "bays_in": ("int", bays), "pattern": ("int", pattern)}, [
        "int bays = clamp(bays_in, 2, 16)",
        "int nodes = bays + 1",
        "hl = 0.5 * length",
        "hw = 0.5 * width",
        "m = clamp(0.16 * min(2 * hw, height), 0.02, 0.12)",       # width of a chord
        "bay = length / bays",
        "face = hw - 0.5 * m",                                     # z of a face's middle
        "rise = (height - m) / bay",
        "int posts = select(eq(pattern, 1), 1, 0)",
        "int crossed = select(eq(pattern, 2), 1, 0)",
        "right_in = hw - m", "left_in = -(hw - m)",
        "left = -hw", "back = -hl",
        "top_low = height - m",
        "vec3 start_at = -hl; 0; 0", "vec3 end_at = hl; 0; 0",
    ], width=360)

    chords = []
    for n, (z0, z1) in enumerate((("left", "left_in"), ("right_in", "hw"))):
        for k, (y0, y1) in enumerate(((0.0, sizes["m"]), (sizes["top_low"], height))):
            node = shape.part if (n, k) == (0, 0) else None
            chords.append(shape.box((1300, 1240 * n + 620 * k), (sizes["back"], y0, sizes[z0]), (sizes["hl"], y1, sizes[z1]), node=node,
                                    map_mode="along", map_axis="x"))

    with shape.for_each((1700, 2600), "Nodes", "box", sizes["nodes"], posts=("int", sizes["posts"]), bay=sizes["bay"], hl=sizes["hl"], m=sizes["m"],
                        height=height, hw=sizes["hw"], face=sizes["face"]) as each:
        v = each.formulas([
            "x = clamp(-hl + bay * i, -hl + 0.3 * m, hl - 0.3 * m)",
            "x0 = x - 0.3 * m", "x1 = x + 0.3 * m",
            "z0 = -(hw - m)", "z1 = hw - m",
            "low0 = 0.15 * m", "low1 = 0.85 * m", "high0 = height - 0.85 * m", "high1 = height - 0.15 * m",
            "post_low = 0.5 * m", "post_high = height - 0.5 * m",
            "back0 = -face - 0.3 * m", "back1 = -face + 0.3 * m", "front0 = face - 0.3 * m", "front1 = face + 0.3 * m",
        ])
        along_z = {"map_mode": "along", "map_axis": "z"}
        each.boxes(
            ((v["x0"], v["low0"], v["z0"]), (v["x1"], v["low1"], v["z1"]), along_z),
            ((v["x0"], v["high0"], v["z0"]), (v["x1"], v["high1"], v["z1"]), along_z),
        )
        posts = [shape.box((900, 1400 + 520 * n), (v["x0"], v["post_low"], v[f"{side}0"]), (v["x1"], v["post_high"], v[f"{side}1"]),
                           map_mode="along", map_axis="y") for n, side in enumerate(("back", "front"))]
        chosen = shape.part_node("switch_part", (1300, 1400), {"index": each.inputs["posts"]})
        shape.join_option(chosen, 1, *posts)
        shape.link(chosen, each.output, "part")
        shape.placed[each.output] = (1700, 340)
    nodes = each.node

    with shape.for_each((1700, 3200), "Bays", "box", sizes["bays"], pattern=("int", pattern), crossed=("int", sizes["crossed"]),
                        total=("int", sizes["bays"]), bay=sizes["bay"], hl=sizes["hl"], m=sizes["m"], height=height, face=sizes["face"],
                        rise=sizes["rise"]) as each:
        v = each.formulas([
            "x = -hl + bay * (i + 0.5)",
            "toward = select(gt(total, 2 * i), -1, 1)",            # a Pratt truss's diagonals lean toward the middle
            "turn = select(eq(i % 2, 0), 1, -1)",
            "way = select(eq(pattern, 1), toward, turn)",
            "up = way * rise", "down = -way * rise",
            "vec3 back = x; 0.5 * height; -face", "vec3 front = x; 0.5 * height; face",
            "vec3 back_in = x; 0.5 * height; -(face - 0.1 * m)", "vec3 front_in = x; 0.5 * height; face - 0.1 * m",
            "x0 = -0.49 * bay", "x1 = 0.49 * bay",
            "y0 = -0.35 * m", "y1 = 0.35 * m", "z0 = -0.25 * m", "z1 = 0.25 * m",
            "cy0 = -0.3 * m", "cy1 = 0.3 * m", "cz0 = -0.2 * m", "cz1 = 0.2 * m",
        ], width=360)
        for n, side in enumerate(("back", "front")):
            y = 340 + 1040 * n
            frame = shape.part_node("frame", (900, y), {"origin": v[side], "rise": v["up"]}, form=4)
            box = shape.box((1300, y), (v["x0"], v["y0"], v["z0"]), (v["x1"], v["y1"], v["z1"]), node=each.part if n == 0 else None, frame=frame,
                            map_mode="along", map_axis="x")
            cross_frame = shape.part_node("frame", (900, y + 520), {"origin": v[f"{side}_in"], "rise": v["down"]}, form=4)
            cross = shape.box((1300, y + 520), (v["x0"], v["cy0"], v["cz0"]), (v["x1"], v["cy1"], v["cz1"]), frame=cross_frame,
                              map_mode="along", map_axis="x")
            chosen = shape.part_node("switch_part", (1700, y + 520), {"index": each.inputs["crossed"], "option 1": cross})
            if n > 0:
                shape.link(box, each.output, "part")
            shape.link(chosen, each.output, "part")
        shape.placed[each.output] = (2100, 340)
    diagonals = each.node

    shape.shape_output(
        (2500, 0), (2100, 0), chords[0],
        id="industrial.truss", kit="industrial", display_name="Truss",
        description="Lattice beam along X: four chords tied by struts across at every node, with a lattice in its faces toward "
                    "+Z and -Z. Warren: a diagonal to a bay, each the other way from the last. Pratt: posts at the nodes and "
                    "diagonals toward the middle. Cross: two diagonals to a bay. Trusses chain end to start; turned upright "
                    "one is a mast.",
        tags=["obstacle", "industrial", "truss", "beam", "tiles", "size:4x0.5"], material_slots=["metal"], collision="triangle_mesh",
        mirror_planes=["z"]
    )
    shape.show_parts(*chords[1:], nodes, diagonals)
    for n, (name, side, at) in enumerate((("start", "-x", "start_at"), ("end", "+x", "end_at"))):
        shape.connector((2100, 660 + 210 * n), name, SIDES[side], at=("position", sizes[at]))
    shape.base_and_top((2100, 1080), height)
    for side in ("+x", "-x"):
        shape.handle(length, side, at=(0.5, 0.05, 0.05))
    for side in ("+z", "-z"):
        shape.handle(width, side, at=(0.5, 0.05, 0.5))
    shape.handle(height, "+y", "from_base", at=(0.5, 0.5, 0.9))
    return shape


def author_vent(editor):
    shape = Shape_author(editor, "Vent")
    shape.image_zoom = 0.25
    form = shape.choice((0, 0), "form", "Louvre box, fan, stack or duct elbow", ["louvre_box", "fan", "stack", "duct_elbow"])
    width = shape.length((0, 260), "width", "Size along X", 1.0, (0.3, 4.0), (0.5, 1.5, 0.25), by_default=True)
    height = shape.length((0, 680), "height", "Size along Y", 1.0, (0.3, 4.0), (0.5, 1.5, 0.25), by_default=True)
    slats = shape.seeded_int((0, 1100), "slats", "Louvres, blades or struts", 5, (3, 8), (3, 8))
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"form": ("int", form), "width": width, "height": height, "slats_in": ("int", slats)}, [
        "int slats = clamp(slats_in, 3, 8)",
        "hw = 0.5 * width", "h = height",
        "int collision = select(eq(form, 0), 3, 0)",                # a louvre box is a box
    ], width=300)

    bounds = {"hw": sizes["hw"], "h": height}

    def point(position, factor):
        return shape.formulas(position, {"h": height}, [f"tip = {factor} * h"], width=240)["tip"]

    def box_rows(y, rows):
        return shape.formulas((900, y), bounds, rows, width=340)

    # Slats across X on the face at z, from y0 up to y1, leaning out and down toward `out` (+1 or -1 along Z).
    def add_slats(y_at, label, half_x, y0, y1, z, out, reach):
        face = shape.formulas((900, y_at), {**bounds, "slats": ("int", sizes["slats"])}, [
            f"half = {half_x} * hw", f"low = {y0} * h", f"high = {y1} * h", f"z = {z} * hw", f"out = {out}", f"reach = {reach} * hw",
            "pitch = (high - low) / slats",
        ], width=300)
        with shape.for_each((1400, y_at), label, "box", sizes["slats"], **{name: face[name] for name in ("half", "low", "z", "out", "reach", "pitch")}) as each:
            v = each.formulas([
                "vec3 at = 0; low + pitch * (i + 0.7); z",
                "slope = -out * 0.8",
                "stands = min(reach, 0.6 * pitch)",                 # a slat stands out by what keeps it over the one below
                "z0 = min(0, out * stands)", "z1 = max(0, out * stands)",
                "left = -half", "down = -0.12 * pitch", "up = 0.12 * pitch",
            ])
            frame = shape.part_node("frame", (900, 340), {"origin": v["at"], "slope": v["slope"]}, form=3)
            shape.box((1240, 340), (v["left"], v["down"], v["z0"]), (each.inputs["half"], v["up"], v["z1"]), node=each.part, frame=frame,
                      map_mode="along", map_axis="x")
        return each.node

    # Louvre box: a box on a curb under a cap, with slats toward +Z and -Z.
    louvre = box_rows(0, [
        "neg = -hw", "curb_high = 0.08 * h", "curb_z = 0.8 * hw", "curb_back = -0.8 * hw",
        "body = 0.92 * hw", "body_neg = -0.92 * hw", "body_low = 0.05 * h", "body_high = 0.9 * h", "body_z = 0.7 * hw", "body_back = -0.7 * hw",
        "cap = 0.99 * hw", "cap_neg = -0.99 * hw", "cap_low = 0.88 * h", "cap_z = 0.78 * hw", "cap_back = -0.78 * hw",
    ])
    louvre_boxes = [
        shape.box((1400, 0), (louvre["neg"], 0.0, louvre["curb_back"]), (sizes["hw"], louvre["curb_high"], louvre["curb_z"]), node=shape.part),
        shape.box((1400, 520), (louvre["body_neg"], louvre["body_low"], louvre["body_back"]), (louvre["body"], louvre["body_high"], louvre["body_z"])),
        shape.box((1400, 1040), (louvre["cap_neg"], louvre["cap_low"], louvre["cap_back"]), (louvre["cap"], height, louvre["cap_z"])),
    ]
    front = add_slats(1600, "Front slats", 0.82, 0.14, 0.84, 0.7, 1, 0.1)
    rear = add_slats(2100, "Rear slats", 0.82, 0.14, 0.84, -0.7, -1, 0.1)

    # Fan: a drum on a curb, blades across its mouth and a hub.
    curb = box_rows(2700, ["neg = -hw", "high = 0.14 * h"])
    fan_curb = shape.box((1400, 2700), (curb["neg"], 0.0, curb["neg"]), (sizes["hw"], curb["high"], sizes["hw"]))
    drum = shape.turned((1400, 3220), bounds, ["0.86 * hw; 0.1 * h", "0.86 * hw; 0.8 * h", "0.92 * hw; 0.8 * h", "0.92 * hw; 0.86 * h"], segments=10)
    with shape.for_each((1400, 3740), "Blades", "box", sizes["slats"], total=("int", sizes["slats"]), hw=sizes["hw"], h=height) as each:
        v = each.formulas([
            "angle = pi * i / total",
            "vec3 out = cos(angle); 0; -sin(angle)",
            "vec3 at = 0; 0.87 * h; 0",
            "x1 = 0.9 * hw", "x0 = -0.9 * hw", "y1 = (0.03 + 0.004 * i) * h", "z0 = -0.03 * hw", "z1 = 0.03 * hw",
        ])
        frame = shape.part_node("frame", (900, 340), {"origin": v["at"], "direction": v["out"]}, form=1)
        shape.box((1240, 340), (v["x0"], 0.0, v["z0"]), (v["x1"], v["y1"], v["z1"]), node=each.part, frame=frame, map_mode="along", map_axis="x")
    blades = each.node
    hub_tip = point((1020, 4260), 1)
    hub_rows = shape.formula_profile((1020, 4400), bounds, ["0.22 * hw; 0.86 * h", "0.16 * hw; 0.97 * h"])
    hub = shape.lathe((1400, 4260), hub_rows, {"top y": hub_tip}, segments=10, top="point")

    # Stack: a pipe on a flange under a rain cap on struts.
    flange_rows = box_rows(4800, ["far = 0.7 * hw", "neg = -0.7 * hw", "high = 0.05 * h"])
    flange = shape.box((1400, 4800), (flange_rows["neg"], 0.0, flange_rows["neg"]), (flange_rows["far"], flange_rows["high"], flange_rows["far"]))
    pipe = shape.turned((1400, 5320), bounds, ["0.45 * hw; 0.03 * h", "0.45 * hw; 0.8 * h"], segments=10)
    with shape.for_each((1400, 5840), "Struts", "box", sizes["slats"], total=("int", sizes["slats"]), hw=sizes["hw"], h=height) as each:
        v = each.formulas(circle_point() + [
            "px = 0.45 * hw * cx", "pz = 0.45 * hw * cz",
            "x0 = px - 0.03 * hw", "x1 = px + 0.03 * hw", "z0 = pz - 0.03 * hw", "z1 = pz + 0.03 * hw",
            "low = 0.74 * h", "high = 0.9 * h",
        ])
        shape.box((900, 340), (v["x0"], v["low"], v["z0"]), (v["x1"], v["high"], v["z1"]), node=each.part, map_mode="along", map_axis="y")
    struts = each.node
    cap_tip = point((1020, 6360), 1)
    cap_rows = shape.formula_profile((1020, 6500), bounds, ["hw; 0.87 * h", "0.97 * hw; 0.9 * h"])
    cap = shape.lathe((1400, 6360), cap_rows, {"top y": cap_tip}, segments=10, top="point")

    # Duct elbow: a duct up from a curb, turning toward +Z to a mouth of slats; the duct is one solid of an L section.
    duct_rows = box_rows(6900, ["neg = -hw", "high = 0.08 * h", "curb_z = 0.1 * hw", "x = 0.8 * hw", "neg_x = -0.8 * hw"])
    duct_curb = shape.box((1400, 6900), (duct_rows["neg"], 0.0, duct_rows["neg"]), (sizes["hw"], duct_rows["high"], duct_rows["curb_z"]))
    outline = shape.formula_profile((1020, 7420), bounds, [
        "-0.05 * hw; 0.05 * h", "-0.9 * hw; 0.05 * h", "-0.9 * hw; 0.5 * h", "-0.9 * hw; h",
        "-0.05 * hw; h", "0.84 * hw; h", "0.84 * hw; 0.5 * h", "-0.05 * hw; 0.5 * h",
    ])
    duct = shape.part_node("extrusion", (1400, 7420), {"outline": outline, "front": duct_rows["x"], "back": duct_rows["neg_x"]}, axis="x",
                           map="along", pieces=[["0", "1", "2", "7"], ["7", "2", "3", "4"], ["6", "7", "4", "5"]])
    mouth = add_slats(7950, "Mouth slats", 0.74, 0.54, 0.96, 0.84, 1, 0.16)

    chosen = shape.part_node("switch_part", (2100, 0), {"index": form})
    shape.join_option(chosen, 0, *louvre_boxes, front, rear)
    shape.join_option(chosen, 1, fan_curb, drum, blades, hub)
    shape.join_option(chosen, 2, flange, pipe, struts, cap)
    shape.join_option(chosen, 3, duct_curb, duct, mouth)

    output = shape.shape_output(
        (2900, 0), (2500, 0), chosen,
        id="industrial.vent", kit="industrial", display_name="Vent",
        description="Rooftop unit at its origin, within its width and height. Louvre box: a box on a curb under a cap, with "
                    "slats on its faces toward +Z and -Z. Fan: a drum on a curb with blades across its mouth around a hub. "
                    "Stack: a pipe on a flange under a rain cap on struts. Duct elbow: a duct up from a curb, turning toward "
                    "+Z to a mouth of slats. The slats are the louvres, the blades or the struts.",
        tags=["obstacle", "decoration", "industrial", "vent", "roof", "size:1x1"], material_slots=["metal"], collision="convex_hull",
        origin_rule="base_contains_origin"
    )
    shape.link(sizes["collision"], output, "collision")
    shape.connector((2500, 660), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    for labels, at in ((["louvre_box", "fan", "duct_elbow"], (0.5, 0.06, 0.3)), (["stack"], (0.5, 0.88, 0.5))):
        for side in ("+x", "-x"):
            shape.handle(width, side, at=at, only_if=(form, labels))
    shape.handle(height, "+y", "from_base")
    return shape


def author_antenna(editor):
    shape = Shape_author(editor, "Antenna")
    shape.image_zoom = 0.5
    form = shape.choice((0, 0), "form", "Dishes, whips or bars", ("dish", "whip", "array"))
    height = shape.length((0, 260), "height", "Size along Y", 1.0, (1.0, 20.0), (0.75, 1.5, 0.25), scale="wall_heights")
    elements = shape.seeded_int((0, 680), "elements", "Dishes, whips or bars", 2, (1, 5), (1, 5), by_default=True)
    tilt = shape.input((0, 1100), name="tilt", type="float", default=15.0, description="How far a dish looks up, a whip leans out, a bar rolls", unit="degrees",
                       min=0.0, max=40.0, derive={"min": 0.0, "max": 40.0, "step": 5.0, "by_default": True})
    seed = shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"form": ("int", form), "height": height, "elements": ("int", elements)}, [
        "u = clamp(0.03 * height, 0.04, 0.15)",       # width of the mast
        "mast = height * select(eq(form, 1), 0.55, 1)",
        # The radius of a dish of size 1. One reaches at most 1.06 radii over its middle and 1 under it, so two stay apart.
        "dish = min(clamp(0.1 * height, 0.15, 0.7), select(gt(elements, 1), (0.15 * height - 0.01) / 2.06, 1))",
        "half_bar = clamp(0.3 * height, 0.4, 2) / 2",
        "foot = 2.5 * u", "minus_foot = -foot", "plate = 0.4 * u"
    ], width=600)
    plate = shape.box((1360, 0), (sizes["minus_foot"], 0.0, sizes["minus_foot"]), (sizes["foot"], sizes["plate"], sizes["foot"]), node=shape.part)
    mast = shape.turned((1700, 560), sizes.take("u", "mast"), ["0.55 * u; 0.2 * u", "0.45 * u; mast"], segments=6)

    with shape.for_each((1700, 1080), "Elements", "switch_part", elements, seed=("int", seed), form=("int", form), height=height, tilt=tilt,
                        **sizes.take("u", "dish", "half_bar")) as each:
        number = shape.formulas((340, 0), {"i": each.i}, ["int heading = 2 * i", "int size = heading + 1"], width=240)
        draws = {"heading": shape.draw((640, 0), each.inputs["seed"], number["heading"], 0.0, TURN),
                 "size": shape.draw((640, 320), each.inputs["seed"], number["size"], 0.6, 1.0)}
        way = each.formulas([
            "x = cos(heading)", "z = -sin(heading)",
            "level = cos(rad(tilt))", "up = sin(rad(tilt))",
            "vec3 tilted = level * x; up; level * z",
            # A dish on the mast's side, its axis tilted up from the heading.
            "r = dish * size",
            "vec3 dish_at = 0.3 * u * x; height * (0.86 - 0.15 * i); 0.3 * u * z",
            "arm = 0.03 * r", "minus_arm = -arm", "arm_low = 0.1 * r", "arm_high = 0.6 * r",
            # A rod from the mast's head, leaning out along the heading; the first reaches the height.
            "vec3 rod_at = 0.5 * u * x; 0.5 * height; 0.5 * u * z",
            "rod_x = tan(rad(tilt)) * x", "rod_z = tan(rad(tilt)) * z",
            "rod = 0.12 * u", "minus_rod = -rod", "rod_high = 0.5 * height * select(i, size, 1)",
            # A bar across the mast, level along the heading and rolled by the tilt.
            "vec3 bar_at = -0.6 * u * z; height * (0.92 - 0.12 * i); 0.6 * u * x",
            "bar = half_bar * size", "minus_bar = -bar", "thick = 0.15 * u", "minus_thick = -thick"
        ], position=(940, 0), width=480, **draws)
        # The dish lies along its axis, its first point to the side.
        aside = shape.part_node("frame", (1500, 0), {}, form=1, direction=[0.0, 0.0, -1.0])
        along = shape.part_node("frame", (1900, 700), {"origin": way["dish_at"], "direction": way["tilted"]}, form=5)
        bowl = shape.turned((1900, 0), {"r": way["r"]}, ["0.14 * r; 0", "0.6 * r; 0.12 * r", "r; 0.34 * r", "0.94 * r; 0.34 * r", "0.5 * r; 0.14 * r"],
                            {"frame": aside}, segments=8)
        feed = shape.box((1900, 1100), (way["minus_arm"], way["arm_low"], way["minus_arm"]), (way["arm"], way["arm_high"], way["arm"]), frame=aside,
                         map_mode="along", map_axis="y")
        dish = shape.part_node("transform_part", (2300, 0), {"in": bowl, "matrix": along})
        shape.link(feed, dish, "in")
        leaning = shape.part_node("frame", (1500, 1700), {"origin": way["rod_at"], "lean x": way["rod_x"], "lean z": way["rod_z"]}, form=2)
        rod = shape.box((1900, 1700), (way["minus_rod"], 0.0, way["minus_rod"]), (way["rod"], way["rod_high"], way["rod"]), frame=leaning, map_mode="along", map_axis="y")
        rolled = shape.part_node("frame", (1500, 2260), {"origin": way["bar_at"], "direction": way["tilted"]}, form=6)
        bar = shape.box((1900, 2260), (way["minus_bar"], way["minus_thick"], way["minus_thick"]), (way["bar"], way["thick"], way["thick"]), frame=rolled,
                        map_mode="along", map_axis="x")
        shape.part_node("switch_part", (2700, 0), {"index": each.inputs["form"], "option 0": dish, "option 1": rod, "option 2": bar}, node=each.part)
        shape.placed[each.output] = (3060, 0)

    shape.shape_output(
        (2500, 0), (2100, 0), plate,
        id="industrial.antenna", kit="industrial", display_name="Antenna",
        description="Antenna mast on a plate at its origin with one to five elements at seeded headings. Dish: dishes down "
                    "the mast's side, their axes tilted up. Whip: rods over a short mast, leaning out by the tilt, the first "
                    "up to the height. Array: bars across the mast, one under the other, rolled by the tilt.",
        tags=["decoration", "obstacle", "industrial", "antenna", "roof", "size:1x3"], material_slots=["metal"], default_shading="smooth",
        collision="triangle_mesh"
    )
    shape.show_parts(mast, each.node)
    shape.connector((2100, 500), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.from_base_handle(height, "+y", at=((0.0, None), 0.5, (0.0, None)))  # up the mast
    return shape


AUTHORS = {"industrial.antenna": author_antenna, "industrial.pipe": author_pipe, "industrial.truss": author_truss, "industrial.vent": author_vent, "industrial.tank": author_tank, "industrial.container": author_container}
