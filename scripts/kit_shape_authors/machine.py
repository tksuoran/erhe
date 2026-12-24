"""Kit machine."""

from .common import SIDES, Shape_author, circle_point


def author_gear(editor):
    shape = Shape_author(editor, "Gear", part="lathe")
    shape.image_zoom = 0.4
    teeth = shape.seeded_int((0, 0), "teeth", "Teeth", 16, (8, 40), (10, 24))
    module = shape.length((0, 420), "module", "Pitch diameter for each tooth", 0.03, (0.005, 0.2), (0.02, 0.04, 0.01), scale="meters")
    width = shape.length((0, 840), "face_width", "Thickness of the teeth along Y", 0.08, (0.01, 1.0), (0.06, 0.12, 0.02), scale="meters")
    bore = shape.length((0, 1260), "bore", "Diameter of the bore; at most 0.3 of the root circle", 0.08, (0.01, 1.0), (0.06, 0.1, 0.02), scale="meters")
    body = shape.choice((0, 1680), "body", "A solid body, a web, or spokes", ("solid", "web", "spokes"), default=1)
    spokes = shape.seeded_int((0, 2100), "spokes", "Spokes of a spoked body", 5, (3, 8), (4, 6))
    shape.seed((-300, 0))

    # Radii, and the heights of the rings.
    sizes = shape.formulas((340, 420), {"teeth": teeth, "module": module, "width": width, "bore": bore}, [
        "pitch = module * teeth / 2",
        "root = pitch - 1.25 * module",
        "hole = min(bore / 2, 0.3 * root)",
        "hub = min(max(1.6 * hole, hole + 0.4 * module), 0.55 * root)",
        "rim = max(root - 1.2 * module, 0.7 * root)",
        "top = 1.25 * width",                     # of the hub
        "half = min(hub / 2, module)",            # of a spoke
        "int segments = clamp(2 * teeth, 16, 48)"
    ])

    def turned(y, inputs, rows, node=None):
        return shape.turned((1280, y), inputs, rows, {"segments": sizes["segments"]}, node=node, bottom="loop", top="loop")

    solid = turned(0, {**sizes.take("hole", "root", "hub", "top"), "width": width}, ["hole; 0", "root; 0", "root; width", "hub; width", "hub; top", "hole; top"], node=shape.part)
    web = turned(560, {**sizes.take("hole", "root", "hub", "rim", "top"), "width": width}, [
        "hole; 0", "hub; 0", "hub; 0.33 * width", "rim; 0.33 * width", "rim; 0", "root; 0",
        "root; width", "rim; width", "rim; 0.67 * width", "hub; 0.67 * width", "hub; top", "hole; top"
    ])
    ring_rows = ["outside; 0", "outside; high", "inside; high", "inside; 0"]
    outer = turned(1240, {"inside": sizes["rim"],  "outside": sizes["root"], "high": width},        ring_rows)
    inner = turned(1720, {"inside": sizes["hole"], "outside": sizes["hub"],  "high": sizes["top"]}, ring_rows)
    with shape.for_each((1280, 2200), "Spokes", "box", spokes, root=("float", sizes["root"]), hub=("float", sizes["hub"]), rim=("float", sizes["rim"]),
                        half=("float", sizes["half"]), width=("float", width)) as each:
        reach = shape.formulas((340, 340), {"i": each.i, "n": each.n, "root": each.inputs["root"], "hub": each.inputs["hub"], "rim": each.inputs["rim"],
                                            "half": each.inputs["half"], "width": each.inputs["width"]}, [
            "turn = 2 * pi * i / n",
            "vec3 out = cos(turn); 0; -sin(turn)",
            "from = 0.9 * hub",
            "to = rim + 0.3 * (root - rim)",
            "left = -half",
            "low = width / 4",
            "high = 0.75 * width"
        ])
        place = shape.part_node("frame", (900, 340), {"direction": reach["out"]}, form=1)
        shape.part_node("box", (1240, 340), {"frame": place, "low x": reach["from"], "low y": reach["low"], "low z": reach["left"], "high x": reach["to"],
                                             "high y": reach["high"], "high z": each.inputs["half"]}, node=each.part, map_mode="along", map_axis="x")
        shape.placed[each.output] = (1600, 340)
    chosen = shape.part_node("switch_part", (1600, 560), {"index": body, "option 0": solid, "option 1": web, "option 2": outer})
    shape.link(inner, chosen, "option 2")
    shape.link(each.node, chosen, "option 2")

    # A tooth stands out along x of its frame on the pitch line: wide at the root, half a pitch wide there, narrow at the tip.
    with shape.for_each((1600, 0), "Teeth", "extrusion", teeth, module=("float", module), pitch=("float", sizes["pitch"]), width=("float", width)) as each:
        place = shape.formulas((340, 680), {"i": each.i, "n": each.n, "pitch": each.inputs["pitch"]}, [
            "turn = 2 * pi * (i - 0.25) / n",     # a quarter pitch before the mesh connector on +X
            "x = cos(turn)",
            "z = -sin(turn)",
            "vec3 out = x; 0; z",
            "vec3 at = pitch * x; 0; pitch * z"
        ])
        frame = shape.part_node("frame", (900, 680), {"origin": place["at"], "direction": place["out"]}, form=1)
        outline = shape.formula_profile((900, 100), {"module": each.inputs["module"]}, [
            "-1.4 * module; 1.05 * module", "0; pi * module / 4", "module; 0.4 * module",
            "module; -0.4 * module", "0; -pi * module / 4", "-1.4 * module; -1.05 * module"
        ])
        shape.part_node("extrusion", (1240, 340), {"frame": frame, "outline": outline, "front": each.inputs["width"]}, node=each.part, axis="y", back=0.0, map_space="piece")
        shape.placed[each.output] = (1600, 340)

    shape.shape_output(
        (2760, 0), (2400, 0), chosen,
        id="machine.gear", kit="machine", display_name="Gear",
        description="Spur gear lying flat, its axis along Y: teeth around a rim on a solid body, a web or spokes, with a bored "
                    "hub that stands over the face. Its pitch diameter is its teeth times the module. Two gears, or a gear and "
                    "a rack, of one module engage when joined by their mesh connectors: mesh on +X and mesh_2 - mesh_4 at the "
                    "teeth nearest the other quarter turns.",
        tags=["decoration", "obstacle", "machine", "gear", "size:0.5x0.1"], material_slots=["metal"],
        normal_style="smooth_with_hard_edges", hard_edge_angle=50.0, default_shading="smooth", collision="triangle_mesh"
    )
    shape.link(each.node, shape.output, "mesh")

    # mesh_2 to mesh_4 are at the teeth nearest the quarter turns.
    marks = shape.formulas((1600, 1240), {"teeth": teeth, "pitch": sizes["pitch"], "width": width}, [
        "middle = width / 2",
        "vec3 at_1 = pitch; middle; 0",
        *(row for q in (2, 3, 4) for row in (
            f"turn_{q} = 2 * pi * floor({q - 1} * teeth / 4) / teeth",
            f"vec3 out_{q} = cos(turn_{q}); 0; -sin(turn_{q})",
            f"vec3 at_{q} = pitch * cos(turn_{q}); middle; -pitch * sin(turn_{q})"
        ))
    ], width=420)
    shape.connector((2080, 420), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((2080, 630), "axis", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", sizes["top"]))
    shape.connector((2080, 840), "mesh", SIDES["+x"], at=("position", marks["at_1"]))
    for q in (2, 3, 4):
        connector = shape.connector((2080, 630 + 210 * q), f"mesh_{q}", SIDES["+x"], at=("position", marks[f"at_{q}"]))
        shape.link(marks[f"out_{q}"], connector, "outward")
    shape.from_base_handle(width, "+y", at=(0.84, 0.5, 0.5))
    return shape


def machine_shape_output(shape, part, position, members, **fields):
    """shape_output() with what every turned machine element states."""
    return shape.shape_output(position, members, part, kit="machine", normal_style="smooth_with_hard_edges", hard_edge_angle=50.0,
                              default_shading="smooth", **fields)


def ring_rows(inside, outside, low, high):
    """The rows of a ring as make_kit_ring_profile() has them, lathed with loop caps."""
    return [f"{outside}; {low}", f"{outside}; {high}", f"{inside}; {high}", f"{inside}; {low}"]


def author_rack(editor):
    shape = Shape_author(editor, "Gear rack")
    shape.image_zoom = 0.45
    teeth = shape.seeded_int((0, 0), "teeth", "Teeth", 12, (4, 40), (8, 20))
    module = shape.length((0, 420), "module", "Pitch over kit_pi: a meshing gear's module", 0.03, (0.005, 0.2), (0.02, 0.04, 0.01), scale="meters")
    width = shape.length((0, 840), "face_width", "Thickness along Y", 0.08, (0.01, 1.0), (0.06, 0.12, 0.02), scale="meters")
    height = shape.length((0, 1260), "height", "Size of the bar behind the teeth, along Z", 0.08, (0.01, 1.0), (0.06, 0.12, 0.02), scale="meters")
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"teeth": ("int", teeth), "module": module, "width": width, "height": height}, [
        "pitch = pi * module",
        "half_l = 0.5 * pitch * teeth",
        "left = -half_l",
        "back = -height",
        "pitch_z = 1.25 * module",                   # the root line lies on z = 0
        # The mesh connector is a quarter pitch after the tooth nearest the middle.
        "mesh_x = select(eq(teeth % 2, 0), -0.25 * pitch, 0.25 * pitch)",
        "vec3 mesh = mesh_x; width / 2; pitch_z"
    ], width=420)
    bar = shape.box((900, 0), (sizes["left"], 0.0, sizes["back"]), (sizes["half_l"], width, 0.0), node=shape.part, map_mode="along", map_axis="x")

    with shape.for_each((900, 460), "Teeth", "extrusion", teeth, module=("float", module), pitch=("float", sizes["pitch"]), half_l=("float", sizes["half_l"]),
                        pitch_z=("float", sizes["pitch_z"]), width=("float", width)) as each:
        place = shape.formulas((340, 680), {"i": each.i, "pitch": each.inputs["pitch"], "half_l": each.inputs["half_l"], "pitch_z": each.inputs["pitch_z"]}, [
            "vec3 out = 0; 0; 1",
            "vec3 at = -half_l + pitch * (i + 0.5); 0; pitch_z"
        ])
        frame = shape.part_node("frame", (900, 680), {"origin": place["at"], "direction": place["out"]}, form=1)
        outline = shape.formula_profile((900, 100), {"module": each.inputs["module"]}, [
            "-1.4 * module; 1.05 * module", "0; pi * module / 4", "module; 0.4 * module",
            "module; -0.4 * module", "0; -pi * module / 4", "-1.4 * module; -1.05 * module"
        ])
        shape.part_node("extrusion", (1240, 340), {"frame": frame, "outline": outline, "front": each.inputs["width"]}, node=each.part, axis="y", back=0.0, map_space="piece")
        shape.placed[each.output] = (1600, 340)

    machine_shape_output(
        shape, bar, (1600, 0), (1300, 0),
        id="machine.rack", display_name="Gear rack",
        description="Gear rack lying flat: a bar along X, its teeth times the pitch long (the pitch is kit_pi times the module), "
                    "with teeth toward +Z from the root line on z = 0. Racks chain end to start with their teeth in step, and "
                    "a gear of the same module engages at the mesh connector, a quarter pitch beside the middle.",
        tags=["decoration", "obstacle", "machine", "gear", "rack", "size:1.1x0.1"], material_slots=["metal"],
        collision="triangle_mesh", origin_rule="base_contains_origin", mirror_planes=["x"]
    )
    shape.show_parts(each.node)
    shape.connector((900, 1000), "start", SIDES["-x"], at=("x", sizes["left"]))
    shape.connector((900, 1210), "end", SIDES["+x"], at=("x", sizes["half_l"]))
    shape.connector((900, 1420), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((900, 1630), "mesh", SIDES["+z"], at=("position", sizes["mesh"]))
    shape.handle(width, "+y", "from_base")
    shape.from_base_handle(height, "-z", at=(0.25, 0.5, 0.5))
    return shape


def author_piston(editor):
    shape = Shape_author(editor, "Piston", part="lathe")
    shape.image_zoom = 0.45
    diameter = shape.length((0, 0), "diameter", "Diameter of the piston", 0.3, (0.05, 2.0), (0.2, 0.4, 0.05), scale="meters")
    height = shape.length((0, 420), "height", "Size along Y", 0.3, (0.05, 2.0), (0.25, 0.4, 0.05), scale="meters")
    rings = shape.seeded_int((0, 840), "rings", "Piston rings", 3, (1, 4), (2, 4))
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"diameter": diameter, "height": height}, [
        "r = diameter / 2",
        "zone = 0.27 * height",                      # the rings lie between 0.66 and 0.93 of the height
        "band = 0.45 * zone / 4",
        "pin = min(0.16 * r, 0.12 * height)",        # a rod's bore of a sixth of the diameter takes it
        "pin_low = -0.992 * r",
        "pin_high = 0.992 * r",
        "vec3 pin_at = 0; 0.42 * height; 0",
        "vec3 along = 0; 0; 1"
    ], width=340)

    # From the hollow's ceiling down its wall, around the skirt's foot, up the outside over the rings to the crown.
    skirt = shape.formula_profile((900, 0), {"r": sizes["r"], "height": height}, ["0.8 * r; 0.62 * height", "0.8 * r; 0", "r; 0"])
    grooves = shape.formula_profile((900, 260), {name: sizes[name] for name in ("r", "zone", "band")} | {"height": height}, [
        "r; 0.66 * height + zone * (i + 0.5) / n - band; 0",
        "1.008 * r; 0.66 * height + zone * (i + 0.5) / n - band; 1",    # inside the flats of a cylinder of the diameter
        "1.008 * r; 0.66 * height + zone * (i + 0.5) / n + band; 1",
        "r; 0.66 * height + zone * (i + 0.5) / n + band; 1"
    ], count=rings)
    shape.link(skirt, grooves, "before")
    crown = shape.formula_profile((900, 620), {"r": sizes["r"], "height": height}, ["r; 0.96 * height; 0", "0.94 * r; height; 0"])
    shape.link(grooves, crown, "before")
    body = shape.lathe((1280, 0), crown, node=shape.part, segments=16, phase="side")
    pins = shape.formula_profile((900, 900), {name: sizes[name] for name in ("pin", "pin_low", "pin_high")}, ["pin; pin_low", "pin; pin_high"])
    place = shape.part_node("frame", (900, 1160), {"origin": sizes["pin_at"], "direction": sizes["along"]}, form=5)
    wrist = shape.lathe((1280, 900), pins, {"frame": place}, slot=1, segments=8)

    machine_shape_output(
        shape, body, (2350, 0), (2000, 0),
        id="machine.piston", display_name="Piston",
        description="Piston standing on its skirt at the origin: a crown over piston rings (slot steel) in their grooves and a "
                    "skirt, hollow from below, with a wrist pin (slot steel) along Z whose ends show on the skirt. The pin "
                    "connector is at the pin's middle, facing down: a connecting rod's small end joins it.",
        tags=["decoration", "obstacle", "machine", "piston", "size:0.3x0.3"], material_slots=["metal", "steel"],
        collision="convex_hull", mirror_planes=["x", "z"]
    )
    shape.show_parts(wrist)
    shape.connector((1650, 500), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((1650, 710), "crown", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", height))
    shape.connector((1650, 920), "pin", SIDES["-y"], up=(0.0, 0.0, 1.0), at=("position", sizes["pin_at"]))
    for side in ("+x", "-x"):
        shape.handle(diameter, side, kind="line")
    shape.handle(height, "+y", "from_base")
    return shape


def author_connecting_rod(editor):
    shape = Shape_author(editor, "Connecting rod", part="lathe")
    shape.image_zoom = 0.4
    length = shape.length((0, 0), "length", "Between the two eyes' axes", 0.5, (0.1, 4.0), (0.4, 0.7, 0.1), scale="meters")
    small_bore = shape.length((0, 420), "small_bore", "Diameter of the small end's bore: a piston's wrist pin", 0.05, (0.01, 1.0), (0.04, 0.06, 0.01), scale="meters")
    big_bore = shape.length((0, 840), "big_bore", "Diameter of the big end's bore: a crank pin", 0.08, (0.02, 1.0), (0.08, 0.1, 0.01), scale="meters")
    thickness = shape.length((0, 1260), "thickness", "Thickness along Y", 0.06, (0.01, 1.0), (0.04, 0.08, 0.02), scale="meters")
    shape.seed((-300, 0))

    # The eyes stay apart on a short rod. A pin of the bore's diameter fits between the hole's flats.
    eyes = shape.formulas((340, 0), {"length": length, "small": small_bore, "big": big_bore, "t": thickness}, [
        "half = length / 2",
        # single(): whether the shank is within the big eye is a comparison.
        "small_bore = min(small / 2, single(0.1) * length)",
        "big_bore = min(big / 2, single(0.16) * length)",
        "small_hole = small_bore / cos(pi / 12)",    # the holes' corners
        "big_hole = big_bore / cos(pi / 16)",
        "small_outer = single(1.8) * small_bore",
        "big_outer = single(1.6) * big_bore",
        "vec3 small_at = -half; 0; 0",
        "vec3 big_at = half; 0; 0",
        "vec3 small_end = -half; t / 2; 0",
        "vec3 big_end = half; t / 2; 0"
    ], width=340)
    # Where the outlines of the eyes are at the flanges' outer sides, z = 0.75 of the small eye's radius: u of the big eye's
    # radius. An eye too small to reach it has its flanges start where the web does.
    shank = shape.formulas((340, 420), {"half": eyes["half"], "small_outer": eyes["small_outer"], "big_outer": eyes["big_outer"], "t": thickness}, [
        "z = 0.75 * small_outer",
        "x0 = -half + 0.9 * small_outer",
        "x1 = half - 0.9 * big_outer",
        # The 12 point ring at u = 0.75: the side from 30 to 60 degrees.
        "small_reach = cos(pi / 6) + (cos(pi / 3) - cos(pi / 6)) * (0.75 - sin(pi / 6)) / (sin(pi / 3) - sin(pi / 6))",
        "u = z / big_outer",
        # The 16 point ring: the least x of the lines of its four sides from +X to +Z.
        "side_1 = (cos(pi / 16) - sin(pi / 16) * u) / cos(pi / 16)",
        "side_2 = (cos(pi / 16) - sin(3 * pi / 16) * u) / cos(3 * pi / 16)",
        "side_3 = (cos(pi / 16) - sin(5 * pi / 16) * u) / cos(5 * pi / 16)",
        "side_4 = (cos(pi / 16) - sin(7 * pi / 16) * u) / cos(7 * pi / 16)",
        "reach = min(min(side_1, side_2), min(side_3, side_4))",
        "f0 = -half + small_outer * small_reach",
        "f1 = half - big_outer * select(lt(z, big_outer), max(reach, 0), 0.9)",
        "web_low = 0.3 * t",
        "web_high = 0.7 * t",
        "web_front = 0.8 * z",
        "web_back = -web_front",
        "flange_low = 0.1 * t",
        "flange_high = 0.9 * t",
        "inner = 0.75 * z",
        "front = -z",
        "back = -inner"
    ], width=520)
    bolts = shape.formulas((340, 1700), {"half": eyes["half"], "big_outer": eyes["big_outer"], "t": thickness}, [
        "x0 = half - 0.5 * big_outer",
        "x1 = half + 0.5 * big_outer",
        "y0 = 0.15 * t",
        "y1 = 0.85 * t",
        "at = 1.05 * big_outer",
        "reach = 0.22 * big_outer",
        "far_low = -at - reach",
        "far_high = -at + reach",
        "near_low = at - reach",
        "near_high = at + reach"
    ], width=340)

    ends = []
    for n, (name, segments, y) in enumerate((("small", 12, 0), ("big", 16, 520))):
        profile = shape.formula_profile((900, y), {"inside": eyes[f"{name}_hole"], "outside": eyes[f"{name}_outer"], "t": thickness},
                                        ring_rows("inside", "outside", "0", "t"))
        place = shape.part_node("frame", (900, y + 250), {"origin": eyes[f"{name}_at"]})
        ends.append(shape.ring((1280, y), profile, segments, node=shape.part if n == 0 else None, links={"frame": place}))
    web = shape.box((1280, 1040), (shank["x0"], shank["web_low"], shank["web_back"]), (shank["x1"], shank["web_high"], shank["web_front"]), map_mode="along", map_axis="x")
    flange_back = shape.box((1280, 1560), (shank["f0"], shank["flange_low"], shank["front"]), (shank["f1"], shank["flange_high"], shank["back"]), map_mode="along", map_axis="x")
    flange_front = shape.box((1280, 2080), (shank["f0"], shank["flange_low"], shank["inner"]), (shank["f1"], shank["flange_high"], shank["z"]), map_mode="along", map_axis="x")
    far = shape.box((1280, 2600), (bolts["x0"], bolts["y0"], bolts["far_low"]), (bolts["x1"], bolts["y1"], bolts["far_high"]), slot=1)
    near = shape.box((1280, 3120), (bolts["x0"], bolts["y0"], bolts["near_low"]), (bolts["x1"], bolts["y1"], bolts["near_high"]), slot=1)

    machine_shape_output(
        shape, ends[0], (2200, 0), (1850, 0),
        id="machine.connecting_rod", display_name="Connecting rod",
        description="Connecting rod lying flat, its eyes' axes along Y: the small end at -X, an I-section shank, and the big "
                    "end with its cap's two bolts (slot steel) at +X. The small end joins a piston's pin connector, the big "
                    "end a crankshaft's pin connector.",
        tags=["decoration", "machine", "piston", "rod", "size:0.7x0.06"], material_slots=["metal", "steel"],
        collision="triangle_mesh", origin_rule="base_contains_origin", mirror_planes=["z"]
    )
    shape.show_parts(ends[1], web, flange_back, flange_front, far, near)
    shape.connector((1600, 500), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((1600, 710), "small_end", SIDES["-x"], at=("position", eyes["small_end"]))
    shape.connector((1600, 920), "big_end", SIDES["+x"], at=("position", eyes["big_end"]))
    for side in ("+x", "-x"):
        shape.handle(length, side, kind="line", at=(0.5, 0.5, 0.3))
    shape.handle(thickness, "+y", "from_base", at=(0.03, 0.5, 0.5))  # on the ring of the small end
    return shape


def author_follower(editor):
    shape = Shape_author(editor, "Cam follower", part="lathe")
    shape.image_zoom = 0.4
    form = shape.choice((0, 0), "form", "Knife edge, roller or flat face", ("knife", "roller", "flat"), default=1)
    stem = shape.length((0, 420), "stem", "Length of the stem over the head", 0.4, (0.05, 4.0), (0.3, 0.5, 0.1), scale="meters")
    diameter = shape.length((0, 840), "diameter", "Diameter of the stem; the roller is twice as wide", 0.04, (0.01, 0.5), (0.03, 0.05, 0.01), scale="meters")
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"form": ("int", form), "stem": stem, "d": diameter}, [
        "head = select(eq(form, 1), 2.2 * d, select(eq(form, 2), 0.27 * d, 1.4 * d))",  # where the stem begins
        "top = head + stem",
        "vec3 axle_at = 0; d * cos(pi / 12); 0",     # a side of the roller's ring is on the ground
        "vec3 along = 0; 0; 1"
    ], width=520)

    d = {"d": diameter}
    place = shape.part_node("frame", (900, -340), {"origin": sizes["axle_at"], "direction": sizes["along"]}, form=5)
    roller = shape.turned((1700, 0), d, ["d; -0.4 * d", "d; 0.4 * d"], node=shape.part, segments=12, phase="side", links={"frame": place})
    axle = shape.turned((1700, 520), d, ["0.2 * d; -0.7 * d", "0.2 * d; 0.7 * d"], slot=1, segments=8, links={"frame": place})
    fork = shape.formulas((900, 1040), d, [
        "left = -0.35 * d",
        "right = 0.35 * d",
        "low = 0.7 * d",
        "high = 2.3 * d",
        "far_low = -0.7 * d",
        "far_high = -0.45 * d",
        "near_low = 0.45 * d",
        "near_high = 0.7 * d"
    ], width=300)
    plates = [shape.box((1700, 1040 + 520 * n), (fork["left"], fork["low"], fork[f"{end}_low"]), (fork["right"], fork["high"], fork[f"{end}_high"]), slot=1)
              for n, end in enumerate(("far", "near"))]
    flange = shape.turned((1700, 2080), {"d": diameter, "head": sizes["head"]}, ["0.85 * d; head", "0.85 * d; head + 0.3 * d"], segments=10, phase="side")
    flat = shape.turned((1700, 2600), d, ["1.5 * d; 0", "1.5 * d; 0.3 * d"], segments=12, phase="side")
    # A wedge whose edge, a narrow land around the origin, lies along Z on the ground; the land's first point is underneath.
    outline = shape.formula_profile((900, 3120), d, ["-0.05 * d; 0", "0.05 * d; 0", "0.6 * d; 1.5 * d", "-0.6 * d; 1.5 * d"])
    ends = shape.formulas((900, 3380), d, ["front = 0.6 * d", "back = -front"], width=240)
    knife = shape.part_node("extrusion", (1700, 3120), {"outline": outline, "front": ends["front"], "back": ends["back"]}, axis="z")

    head = shape.part_node("switch_part", (2100, 0), {"index": form, "option 0": knife, "option 1": roller, "option 2": flat})
    shape.join_option(head, 1, axle, *plates, flange)
    rod = shape.turned((1700, 3640), {"d": diameter, "head": sizes["head"], "top": sizes["top"]}, ["0.5 * d; head", "0.5 * d; top"], segments=10)
    # The sleeve's bore lies a little inside the stem, so the sleeve holds it.
    sleeve = shape.turned((1700, 4160), {"d": diameter, "head": sizes["head"], "stem": stem},
                         ring_rows("0.48 * d", "d", "head + 0.45 * stem", "head + 0.75 * stem"), slot=1, segments=10, bottom="loop", top="loop")

    machine_shape_output(
        shape, head, (2900, 0), (2550, 0),
        id="machine.follower", display_name="Cam follower",
        description="Cam follower standing on its contact at the origin: a knife edge along Z, a roller on an axle in a fork, its axis "
                    "lies along Z, or a flat face, under a stem in a guide sleeve (slot metal). The contact connector joins "
                    "a cam's follower connector: the stem then points away from the cam and the roller's axis lies along the "
                    "cam's.",
        tags=["decoration", "machine", "cam", "follower", "size:0.1x0.5"], material_slots=["steel", "metal"],
        collision="convex_hull", origin_rule="base_contains_origin", mirror_planes=["x", "z"]
    )
    shape.show_parts(rod, sleeve)
    shape.connector((2250, 500), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((2250, 710), "contact", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((2250, 920), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", sizes["top"]))
    shape.handle(stem, "+y", "proportional")
    for side in ("+x", "-x"):
        shape.handle(diameter, side, "proportional", at=(0.5, 0.67, 0.5))
    return shape


def author_pulley(editor):
    shape = Shape_author(editor, "Pulley", part="lathe")
    shape.image_zoom = 0.4
    form = shape.choice((0, 0), "form", "Belt pulley or chain sprocket", ("pulley", "sprocket"))
    diameter = shape.length((0, 420), "diameter", "Outside diameter of a pulley, pitch diameter of a sprocket", 0.3, (0.08, 4.0), (0.2, 0.4, 0.05), scale="meters")
    width = shape.length((0, 840), "width", "Size along Y", 0.06, (0.02, 1.0), (0.04, 0.1, 0.02), scale="meters")
    grooves = shape.seeded_int((0, 1260), "grooves", "Grooves of a pulley", 1, (1, 4), (1, 3))
    teeth = shape.seeded_int((0, 1680), "teeth", "Teeth of a sprocket", 16, (8, 32), (12, 24))
    bore = shape.length((0, 2100), "bore", "Diameter of the bore", 0.05, (0.01, 1.0), (0.04, 0.08, 0.01), scale="meters")
    shape.seed((-300, 0))

    belt = shape.formulas((340, 0), {"diameter": diameter, "width": width, "grooves": ("int", grooves), "across": bore}, [
        "radius = diameter / 2",
        "bore = min(across / 2, 0.4 * radius)",
        "cell = width / grooves",
        "depth = min(0.35 * cell, 0.4 * (radius - bore))"
    ], width=340)
    sprocket = shape.formulas((340, 1300), {"diameter": diameter, "width": width, "teeth": ("int", teeth), "across": bore, "form": ("int", form)}, [
        "radius = diameter / 2",                     # of the pitch circle
        "module = diameter / teeth",
        "root = radius - 1.25 * module",
        "bore = min(across / 2, 0.3 * root)",
        "hub = min(2 * bore, 0.6 * root)",
        "plate = 0.3 * width",
        "int segments = clamp(2 * teeth, 16, 48)",
        "int count = teeth * eq(form, 1)"
    ], width=340)

    inner = shape.formula_profile((900, 0), {name: belt[name] for name in ("bore", "radius")}, ["bore; 0", "radius; 0"])
    cut = shape.formula_profile((900, 250), {name: belt[name] for name in ("radius", "cell", "depth")}, [
        "radius; cell * i + 0.15 * cell",
        "radius - depth; cell * i + 0.5 * cell",
        "radius; cell * i + 0.85 * cell"
    ], count=grooves)
    shape.link(inner, cut, "before")
    outer = shape.formula_profile((900, 580), {"bore": belt["bore"], "radius": belt["radius"], "width": width}, ["radius; width", "bore; width"])
    shape.link(cut, outer, "before")
    pulley = shape.ring((1280, 0), outer, 24, node=shape.part)
    disc = shape.formula_profile((900, 1300), {**{name: sprocket[name] for name in ("bore", "root", "hub", "plate")}, "width": width},
                                 ["bore; 0", "root; 0", "root; plate", "hub; plate", "hub; width", "bore; width"])
    hub = shape.lathe((1280, 1300), disc, {"segments": sprocket["segments"]}, bottom="loop", top="loop")

    # The teeth stand on the pitch line, a quarter pitch before +X.
    with shape.for_each((1280, 1900), "Teeth", "extrusion", sprocket["count"], teeth=("int", teeth), module=("float", sprocket["module"]),
                        radius=("float", sprocket["radius"]), plate=("float", sprocket["plate"])) as each:
        place = shape.formulas((340, 680), {"i": each.i, "teeth": ("int", each.inputs["teeth"]), "radius": each.inputs["radius"]}, [
            "turn = 2 * pi * (i - 0.25) / teeth",
            "x = cos(turn)",
            "z = -sin(turn)",
            "vec3 out = x; 0; z",
            "vec3 at = radius * x; 0; radius * z"
        ])
        frame = shape.part_node("frame", (900, 680), {"origin": place["at"], "direction": place["out"]}, form=1)
        outline = shape.formula_profile((900, 100), {"module": each.inputs["module"]}, [
            "-1.4 * module; 1.05 * module", "0; pi * module / 4", "module; 0.4 * module",
            "module; -0.4 * module", "0; -pi * module / 4", "-1.4 * module; -1.05 * module"
        ])
        shape.part_node("extrusion", (1240, 340), {"frame": frame, "outline": outline, "front": each.inputs["plate"]}, node=each.part, axis="y", back=0.0, map_space="piece")
        shape.placed[each.output] = (1600, 340)
    chosen = shape.part_node("switch_part", (1650, 0), {"index": form, "option 0": pulley, "option 1": hub})
    shape.link(each.node, chosen, "option 1")

    machine_shape_output(
        shape, chosen, (2450, 0), (2100, 0),
        id="machine.pulley", display_name="Pulley",
        description="Belt pulley lying flat, its axis along Y, with V grooves around it; or a chain sprocket: a thin toothed "
                    "plate, its pitch circle the diameter, under a hub.",
        tags=["decoration", "machine", "pulley", "sprocket", "size:0.3x0.06"], material_slots=["metal"], collision="triangle_mesh"
    )
    shape.connector((1800, 500), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((1800, 710), "axis", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", width))
    shape.handle(width, "+y", "from_base", at=((0.3, diameter), 0.5, 0.5), only_if=(form, ["pulley"]))  # between the bore and the rim
    shape.from_base_handle(width, "+y", at=((0.0, None), 0.5, (0.0, None)), only_if=(form, ["sprocket"]))  # up the axis, in the hub
    for side in ("+x", "-x"):
        shape.handle(bore, side, "inside", kind="line")
    for side in ("+x", "-x"):
        shape.handle(diameter, side, at=(0.5, 0.1, 0.5), only_if=(form, ["pulley"]))  # on a flange, beside the groove
    for side in ("+x", "-x"):
        shape.handle(diameter, side, "proportional", at=(0.5, 0.15, 0.5), only_if=(form, ["sprocket"]))
    return shape


def author_cylinder(editor):
    shape = Shape_author(editor, "Cylinder", part="lathe")
    shape.image_zoom = 0.45
    bore = shape.length((0, 0), "bore", "Diameter of the piston it takes", 0.3, (0.05, 2.0), (0.2, 0.4, 0.05), scale="meters")
    height = shape.length((0, 420), "height", "Size along Y", 0.5, (0.1, 4.0), (0.4, 0.7, 0.1), scale="meters")
    fins = shape.seeded_int((0, 840), "fins", "Cooling fins", 6, (0, 10), (4, 8))
    wall = shape.length((0, 1260), "wall", "Thickness of the wall", 0.03, (0.01, 0.5), (0.02, 0.04, 0.01), scale="meters")
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"across": bore, "height": height, "wall": wall, "fins": ("int", fins)}, [
        "bore = 0.515 * across",                     # a piston of the bore's diameter slides in it
        "liner = bore + 0.6 * wall",
        "inner = bore + 0.4 * wall",
        "outer = bore + wall",
        "flange = outer + 1.5 * wall",
        "fin = outer + 1.2 * wall",
        "foot = 0.08 * height",
        "low = 0.14 * height",                       # of the zone of the fins
        "cell = 0.8 * height / max(fins, 1)",
        "half = min(0.25 * cell, 0.02 * height)",    # of a fin
        "top = 0.97 * height"
    ], width=340)

    liner = shape.formula_profile((900, 0), {"bore": sizes["bore"], "liner": sizes["liner"], "height": height}, ring_rows("bore", "liner", "0", "height"))
    sleeve = shape.ring((1280, 0), liner, 16, node=shape.part, slot=1)
    foot = shape.formula_profile((900, 320), {name: sizes[name] for name in ("inner", "outer", "flange", "foot")},
                                 ["inner; 0", "flange; 0", "flange; foot", "outer; foot"])
    rows = shape.formula_profile((900, 620), {name: sizes[name] for name in ("outer", "fin", "low", "cell", "half")}, [
        "outer; low + cell * (i + 0.5) - half",
        "fin; low + cell * (i + 0.5) - half",
        "fin; low + cell * (i + 0.5) + half",
        "outer; low + cell * (i + 0.5) + half"
    ], count=fins)
    shape.link(foot, rows, "before")
    rim = shape.formula_profile((900, 960), {name: sizes[name] for name in ("inner", "outer", "top")}, ["outer; top", "inner; top"])
    shape.link(rows, rim, "before")
    jacket = shape.ring((1280, 500), rim, 16)

    machine_shape_output(
        shape, sleeve, (2350, 0), (2000, 0),
        id="machine.cylinder", display_name="Cylinder",
        description="Cylinder sleeve standing on its foot flange: a liner (slot steel) inside a jacket with cooling fins "
                    "around it. A piston of the bore's diameter slides in it.",
        tags=["decoration", "obstacle", "machine", "piston", "cylinder", "size:0.45x0.5"], material_slots=["metal", "steel"],
        collision="triangle_mesh", mirror_planes=["x", "z"]
    )
    shape.show_parts(jacket)
    shape.base_and_top((1650, 500), height)
    for side in ("+x", "-x"):
        shape.handle(bore, side, kind="line")
    shape.handle(height, "+y", "from_base", at=((0.53, bore), 0.5, 0.5))  # on the wall beside the bore
    return shape


def author_pillow_block(editor):
    shape = Shape_author(editor, "Pillow block")
    shape.image_zoom = 0.45
    bore = shape.length((0, 0), "bore", "Diameter of the shaft; at most the height", 0.1, (0.02, 2.0), (0.08, 0.12, 0.02), scale="meters")
    height = shape.length((0, 420), "height", "Height of the axis", 0.15, (0.05, 2.0), (0.15, 0.2, 0.05), scale="meters")
    width = shape.length((0, 840), "width", "Length of the base along X", 0.4, (0.1, 4.0), (0.4, 0.5, 0.1), scale="meters")
    depth = shape.length((0, 1260), "depth", "Size along the shaft", 0.1, (0.03, 1.0), (0.08, 0.12, 0.02), scale="meters")
    bolts = shape.choice((0, 1680), "bolts", "Two bolts, or four", ["two", "four"])
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"bore": bore, "height": height, "width": width, "depth": depth, "bolts": ("int", bolts)}, [
        "half = min(0.5 * bore, 0.5 * height)",                         # the shaft's radius in the block
        "outer = half + 0.3 * height",
        "foot = 0.25 * height",
        "right = 0.5 * width", "left = -0.5 * width",
        "front = 0.5 * depth", "back = -0.5 * depth",
        "pedestal = 0.8 * outer", "pedestal_left = -0.8 * outer",
        "pedestal_low = 0.8 * foot", "pedestal_high = height - 1.1 * half",
        "pedestal_front = 0.4 * depth", "pedestal_back = -0.4 * depth",
        "ring_in = 1.1 * half", "ring_low = 0.05 * depth", "ring_high = 0.95 * depth",
        "bush_in = half / cos(pi / 12)", "bush_out = 1.15 * half",  # flats at the bore
        "head = min(0.05 * width, 0.2 * depth)",
        "head_low = 0.9 * foot", "head_high = foot + 0.7 * head",
        "int heads = 2 * select(eq(bolts, 1), 2, 1)",
        "int pairs = select(eq(bolts, 1), 2, 1)",
        "vec3 center = 0; height; -0.5 * depth",                        # of the housing's back face
        "vec3 axis = 0; height; 0.5 * depth",
        "vec3 along = -1; 0; 0",
        "vec3 forward = 0; 0; 1"
    ], width=340)

    base = shape.box((1700, 0), (sizes["left"], 0.0, sizes["back"]), (sizes["right"], sizes["foot"], sizes["front"]), node=shape.part)
    pedestal = shape.box((1700, 520), (sizes["pedestal_left"], sizes["pedestal_low"], sizes["pedestal_back"]),
                         (sizes["pedestal"], sizes["pedestal_high"], sizes["pedestal_front"]))
    # The rings are made with their axis along Y and stood onto Z. The frame they are made in places the texture seam, and the
    # two frames they are moved by together give x = +X, y = +Z, z = -Y exactly.
    turned_back = shape.part_node("frame", (900, 0), {"direction": sizes["along"]}, form=1)
    housing_rows = shape.formula_profile((900, 260), {name: sizes[name] for name in ("ring_in", "outer", "ring_low", "ring_high")},
                                         ring_rows("ring_in", "outer", "ring_low", "ring_high"))
    housing = shape.ring((1280, 260), housing_rows, 16, links={"frame": turned_back})
    bush_rows = shape.formula_profile((900, 700), {"bush_in": sizes["bush_in"], "bush_out": sizes["bush_out"], "depth": depth},
                                      ring_rows("bush_in", "bush_out", "0", "depth"))
    bush = shape.ring((1280, 700), bush_rows, 12, slot=1, links={"frame": turned_back})
    quarter = shape.part_node("frame", (1280, 1200), {"direction": sizes["forward"]}, form=1)
    stood_up = shape.part_node("frame", (1280, 1460), {"origin": sizes["center"], "direction": sizes["forward"]}, form=5)
    turning = shape.part_node("transform_part", (1700, 1040), {"in": housing, "matrix": quarter})
    shape.link(bush, turning, "in")
    stood = shape.part_node("transform_part", (1700, 1520), {"in": turning, "matrix": stood_up})

    with shape.for_each((2100, 1880), "Bolt heads", "lathe", sizes["heads"], pairs=("int", sizes["pairs"]), width=width, depth=depth,
                        head=sizes["head"], low=sizes["head_low"], high=sizes["head_high"]) as each:
        place = each.formulas([
            "side = select(ge(i, pairs), 1, -1)",
            "z = select(eq(pairs, 1), 0, select(eq(i % 2, 0), -0.25 * depth, 0.25 * depth))",
            "vec3 at = side * 0.4 * width; 0; z"
        ])
        frame = shape.part_node("frame", (900, 340), {"origin": place["at"]})
        rows = shape.formula_profile((900, 600), {name: each.inputs[name] for name in ("head", "low", "high")}, ["head; low", "head; high"])
        shape.part_node("lathe", (1240, 340), {"frame": frame, "profile": rows}, node=each.part, segments=6, slot=1)

    machine_shape_output(
        shape, base, (3000, 0), (2600, 0),
        id="machine.pillow_block", display_name="Pillow block",
        description="Pillow block: a housing with a bush (slot steel) around a shaft along Z, on a pedestal and a base along "
                    "X held by two or four bolts (slot steel). The height is the axis' over the ground.",
        tags=["decoration", "obstacle", "machine", "bearing", "size:0.4x0.25"], material_slots=["metal", "steel"],
        collision="triangle_mesh", mirror_planes=["x", "z"]
    )
    shape.show_parts(pedestal, stood, each.node)
    shape.connector((2250, 500), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((2250, 710), "axis", SIDES["+z"], at=("position", sizes["axis"]))
    for side in ("+x", "-x"):
        shape.handle(width, side, at=(0.5, (0.12, height), 0.5))
    for side in ("+z", "-z"):
        shape.handle(depth, side, at=((-0.3, width), (0.12, height), 0.5))
    shape.handle(height, "+y", "proportional")
    return shape


def author_bearing(editor):
    shape = Shape_author(editor, "Bearing", part="lathe")
    shape.image_zoom = 0.45
    form = shape.choice((0, 0), "form", "Balls, rollers or needles", ["ball", "roller", "needle"])
    bore = shape.length((0, 260), "bore", "Diameter of the bore; at most 0.8 of the diameter", 0.1, (0.01, 2.0), (0.08, 0.12, 0.02), scale="meters")
    diameter = shape.length((0, 680), "diameter", "Outside diameter", 0.3, (0.05, 4.0), (0.25, 0.4, 0.05), scale="meters")
    width = shape.length((0, 1100), "width", "Thickness along Y", 0.08, (0.01, 1.0), (0.06, 0.1, 0.02), scale="meters")
    elements = shape.seeded_int((0, 1520), "elements", "Rolling elements", 10, (6, 20), (8, 14))
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"form": ("int", form), "bore": bore, "diameter": diameter, "width": width, "elements": ("int", elements)}, [
        "outer = 0.5 * diameter",
        "inner = min(0.5 * bore, 0.8 * outer)",
        "int count = clamp(elements, 6, 20)",
        "space = outer - inner",
        "middle = 0.5 * (outer + inner)",
        "race_in = inner + 0.22 * space",
        "race_out = outer - 0.22 * space",
        "cage_in = middle - 0.07 * space", "cage_out = middle + 0.07 * space",
        "cage_low = 0.3 * width", "cage_high = 0.7 * width",
        "room = 0.92 * middle * sin(pi / count)",                       # no wider than the neighbours leave
        "ball = min(min(0.3 * space, 0.46 * width), room)",
        "roller = min(select(eq(form, 2), 0.14, 0.29) * space, room)",
        "int shape = min(form, 1)",                                     # a ball, or a cylinder
        "vec3 axis = 0; width; 0"
    ], width=340)

    races = []
    for n, (inside, outside, low, high, slot) in enumerate((("inner", "race_in", "0", "width", 0), ("race_out", "outer", "0", "width", 0),
                                                            ("cage_in", "cage_out", "cage_low", "cage_high", 1))):
        names = [name for name in (inside, outside, low, high) if name != "0"]
        rows = shape.formula_profile((900, 440 * n), {name: width if name == "width" else sizes[name] for name in names},
                                     ring_rows(inside, outside, low, high))
        races.append(shape.ring((1280, 440 * n), rows, 16, node=shape.part if n == 0 else None, slot=slot))

    # Balls or cylinders: two groups, of which one has no elements.
    counts = shape.formulas((900, 1400), {"shape": ("int", sizes["shape"]), "total": ("int", sizes["count"])}, [
        "int balls = select(eq(shape, 0), total, 0)",
        "int rollers = select(eq(shape, 0), 0, total)"
    ], width=340)
    groups = []
    for label, part_count, radius, y in (("Balls", counts["balls"], sizes["ball"], 1400), ("Rollers", counts["rollers"], sizes["roller"], 1900)):
        with shape.for_each((1700, y), label, "lathe", part_count, total=("int", sizes["count"]), middle=sizes["middle"], width=width,
                            radius=radius) as each:
            place = each.formulas([
                "angle = 2 * pi * i / total",
                "vec3 at = middle * cos(angle); 0.5 * width; -middle * sin(angle)"
            ])
            frame = shape.part_node("frame", (900, 340), {"origin": place["at"]})
            if label == "Balls":
                profile = shape.formula_profile((900, 600), {"r": each.inputs["radius"]}, ["0.71 * r; -0.71 * r", "r; 0", "0.71 * r; 0.71 * r"])
                ends = shape.formulas((340, 600), {"r": each.inputs["radius"]}, ["low = -r"], width=240)
                shape.part_node("lathe", (1240, 340), {"frame": frame, "profile": profile, "bottom y": ends["low"], "top y": each.inputs["radius"]},
                                node=each.part, segments=8, bottom="point", top="point")
            else:
                profile = shape.formula_profile((900, 600), {"r": each.inputs["radius"], "width": each.inputs["width"]},
                                                ["r; -0.4 * width", "r; 0.4 * width"])
                shape.part_node("lathe", (1240, 340), {"frame": frame, "profile": profile}, node=each.part, segments=8)
        groups.append(each.node)

    machine_shape_output(
        shape, races[0], (2600, 0), (2200, 0),
        id="machine.bearing", display_name="Bearing",
        description="Rolling bearing lying flat, its axis along Y: an inner race around the bore and an outer race, with balls, "
                    "rollers or needles between them in a cage (slot metal). The rolling elements take 0.6 of the space "
                    "between the bore and the outside, and the races share the rest.",
        tags=["decoration", "machine", "bearing", "size:0.3x0.08"], material_slots=["steel", "metal"],
        collision="convex_hull", mirror_planes=["z"]
    )
    shape.show_parts(races[1], races[2], *groups)
    shape.connector((1900, 500), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((1900, 710), "axis", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("position", sizes["axis"]))
    for side in ("+x", "-x"):
        shape.handle(diameter, side)
    shape.handle(width, "+y", "from_base", at=(0.95, 0.5, 0.5))
    for side in ("+x", "-x"):
        shape.handle(bore, side, "inside", kind="line")
    return shape


def author_crankshaft(editor):
    shape = Shape_author(editor, "Crankshaft")
    shape.image_zoom = 0.4
    throws = shape.seeded_int((0, 0), "throws", "Throws", 2, (1, 6), (1, 4))
    stroke = shape.length((0, 420), "stroke", "Twice the crank pins' distance from the axis", 0.2, (0.05, 2.0), (0.15, 0.3, 0.05), scale="meters")
    journal = shape.length((0, 840), "journal", "Diameter of the journals and the pins", 0.08, (0.02, 1.0), (0.08, 0.1, 0.01), scale="meters")
    web = shape.length((0, 1260), "web", "Thickness of a web", 0.04, (0.01, 0.5), (0.03, 0.05, 0.01), scale="meters")
    phase = shape.choice((0, 1680), "phase", "Throws half a turn apart, or a quarter turn", ("flat", "cross"))
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"throws": ("int", throws), "stroke": stroke, "journal": journal, "web": web, "phase": ("int", phase)}, [
        "int count = clamp(throws, 1, 6)",
        "int journals = count + 1",
        "r = 0.5 * stroke",
        "rj = 0.5 * journal",
        "main = 1.5 * journal",
        "pin = journal",
        "length = (count + 1) * main + count * (2 * web + pin)",
        "half = 0.5 * length",
        "start = -half",
        "axis_y = sqrt((r + 0.8 * journal) ^ 2 + (0.8 * journal) ^ 2) + 0.25 * journal",
        "quarter = select(eq(phase, 1), 90, 180)",   # degrees from a throw to the next
        "first = -half + main",
        "pace = main + 2 * web + pin",
        "vec3 at_start = start; axis_y; 0",
        "vec3 at_end = half; axis_y; 0",
        "vec3 at_pin = first + web + 0.5 * pin; axis_y + r; 0",
        "pin_length = pin + 0.2 * web",
        "arm_low = -(0.5 * r + 0.8 * journal)",
        "arm_high = r + 0.8 * journal",
        "side = 0.8 * journal",
        "mside = -side",
        "stand_at = 0.5 * (length - main)",
        "stand_half = 0.5 * (0.5 * main)",
        "stand_top = axis_y - 0.3 * rj",
        "stand_back = -1.6 * rj",
        "stand_front = 1.6 * rj"
    ], width=420)

    # A bar along X: a lathe made along the beam frame of +Y and turned a quarter about Y has x = +Y, y = +X, z = -Z.
    def bar_in_body(position, radius, long, place):
        x, y = position
        beam_frame = shape.part_node("frame", (x, y), {}, form=6, direction=[0.0, 1.0, 0.0])
        profile = shape.formula_profile((x, y + 240), {"r": radius, "long": long}, ["r; 0", "r; long"])
        lathe_ = shape.part_node("lathe", (x + 380, y), {"frame": beam_frame, "profile": profile}, segments=12, slot=1)
        turned = shape.part_node("frame", (x + 380, y + 520), {"origin": place}, form=1, direction=[0.0, 0.0, 1.0])
        return lathe_, turned

    with shape.for_each((1280, 0), "Journals", "transform_part", sizes["journals"], total=("int", sizes["count"]),
                        web=("float", web),
                        **{name: ("float", sizes[name]) for name in ("half", "main", "first", "pace", "axis_y", "rj")}) as each:
        place = shape.formulas((340, 340), {"i": each.i, **{name: each.inputs[name] for name in ("half", "main", "web", "first", "pace", "axis_y")}, "count": each.inputs["total"]}, [
            "x = first + i * pace",
            "x0 = select(eq(i, 0), -half, x - main - 0.1 * web)",
            "x1 = select(eq(i, count), half, x + 0.1 * web)",
            "long = x1 - x0",
            "vec3 at = x0; axis_y; 0"
        ], width=420)
        lathe_, turned = bar_in_body((880, 340), each.inputs["rj"], place["long"], place["at"])
        shape.part_node("transform_part", (1680, 340), {"in": lathe_, "matrix": turned}, node=each.part)
        shape.placed[each.output] = (2040, 340)
    journals = each.node

    names = ("quarter", "first", "pace", "web", "pin", "r", "axis_y", "rj", "pin_length", "arm_low", "arm_high", "side", "mside")
    with shape.for_each((1280, 560), "Throws", "transform_part", sizes["count"], **{name: ("float", sizes[name] if name != "web" else web) for name in names}) as each:
        place = shape.formulas((340, 340), {"i": each.i, **{name: each.inputs[name] for name in ("quarter", "first", "pace", "web", "pin", "r", "axis_y")}}, [
            "angle = quarter * i",
            "out_y = cos(rad(angle))",
            "out_z = sin(rad(angle))",
            "x = first + i * pace",
            "vec3 pin_at = x + 0.9 * web; axis_y + r * out_y; r * out_z",
            "vec3 turn = angle; 0; 0",
            "vec3 web_1 = x; axis_y; 0",
            "vec3 web_2 = x + web + pin; axis_y; 0"
        ], width=420)
        lathe_, turned = bar_in_body((880, 340), each.inputs["rj"], each.inputs["pin_length"], place["pin_at"])
        shape.part_node("transform_part", (1680, 340), {"in": lathe_, "matrix": turned}, node=each.part)
        for n, name in enumerate(("web_1", "web_2")):
            arm = shape.box((1300, 1500 + 560 * n), (0.0, each.inputs["arm_low"], each.inputs["mside"]),
                            (each.inputs["web"], each.inputs["arm_high"], each.inputs["side"]), map_mode="along", map_axis="y")
            moved = shape.part_node("transform_part", (1680, 1500 + 560 * n), {"in": arm, "translation": place[name], "rotation": place["turn"]})
            shape.link(moved, each.output, "part")
        shape.placed[each.output] = (2040, 340)
    cranks = each.node

    stands = []
    for n, factor in enumerate((-1, 1)):
        at = shape.formulas((900, 1200 + 420 * n), {"stand_at": sizes["stand_at"], "stand_half": sizes["stand_half"]}, [
            f"x = {factor} * stand_at", "low = x - stand_half", "high = x + stand_half"], width=300)
        stands.append(shape.box((1280, 1200 + 520 * n), (at["low"], 0.0, sizes["stand_back"]), (at["high"], sizes["stand_top"], sizes["stand_front"]),
                                node=shape.part if n == 0 else None))

    machine_shape_output(
        shape, journals, (2200, 0), (1850, 0),
        id="machine.crankshaft", display_name="Crankshaft",
        description="Crankshaft along X on two stands: main journals, and for each throw two webs with counterweights and a "
                    "crank pin half the stroke off the axis. The first throw's pin stands up; the next throws follow half a "
                    "turn apart (flat) or a quarter turn apart (cross). A connecting rod's big end joins the pin connector.",
        tags=["decoration", "obstacle", "machine", "piston", "crankshaft", "size:0.5x0.4"], material_slots=["metal", "steel"],
        collision="triangle_mesh", origin_rule="base_contains_origin"
    )
    shape.show_parts(cranks, *stands)
    shape.connector((1600, 500), "start", SIDES["-x"], at=("position", sizes["at_start"]))
    shape.connector((1600, 710), "end", SIDES["+x"], at=("position", sizes["at_end"]))
    shape.connector((1600, 920), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((1600, 1130), "pin", SIDES["+y"], up=(1.0, 0.0, 0.0), at=("position", sizes["at_pin"]))
    return shape


def author_washer(editor):
    shape = Shape_author(editor, "Washer", part="lathe")
    shape.image_zoom = 0.4
    form = shape.choice((0, 0), "form", "Flat, split lock, or toothed", ("flat", "lock", "toothed"))
    diameter = shape.length((0, 420), "diameter", "Diameter of the bolt it fits", 0.06, (0.01, 0.5), (0.04, 0.08, 0.01), scale="meters")
    thickness = shape.length((0, 840), "thickness", "Thickness of a flat washer", 0.01, (0.002, 0.1), (0.008, 0.012, 0.002), scale="meters")
    teeth = shape.seeded_int((0, 1260), "teeth", "Teeth of a toothed washer", 10, (6, 16), (8, 12))
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"form": ("int", form), "diameter": diameter, "thickness": thickness, "teeth_in": ("int", teeth)}, [
        "int teeth = clamp(teeth_in, 6, 16)",
        "int flat_ring = select(eq(form, 2), 1, 0)",         # the toothed form keeps the flat ring
        "int toothed = teeth * flat_ring",
        "inside = 0.55 * diameter",
        "outside = 1.1 * diameter",
        "half = 0.5 * (2.5 * thickness)",                    # of a lock washer's section
        "minus_half = -half",
        "center = max(0.75 * diameter, 0.55 * diameter + half)",  # the bore clears a bolt of the diameter
        "top = select(eq(form, 1), (1 + 0.6) * 2.5 * thickness, thickness)",
        "tooth_half = 0.3 * pi * 1.1 * diameter / teeth",
        "tooth_left = -tooth_half",
        "root = diameter",
        "tip = 1.4 * diameter",
        "low = 0.1 * thickness",
        "high = 0.9 * thickness"
    ], width=480)

    profile = shape.formula_profile((900, 0), {"inside": sizes["inside"], "outside": sizes["outside"], "thickness": thickness},
                                    ring_rows("inside", "outside", "0", "thickness"))
    flat = shape.ring((1280, 0), profile, 16, node=shape.part)

    # Twelve stretches of a wire around 340 degrees; the first seven lie on the ground.
    stations = {"center": sizes["center"], "half": sizes["half"]}
    turn = [
        "angle = rad(340) * i / 12",
        "out_x = cos(angle)",
        "out_z = -sin(angle)"
    ]
    centers = shape.formula_points((900, 460), stations, turn + [
        "rise = select(le(i, 7), 0, (i - 7) / 5)",
        "center * out_x; half + rise * 0.6 * 2 * half; center * out_z"
    ], count=13)
    sides = shape.formula_points((900, 900), {}, turn + ["out_x; 0; out_z"], count=13)
    lock = shape.part_node("sweep", (1500, 460), {"centers": centers, "sides": sides, "side scale": sizes["minus_half"], "up scale": sizes["half"]},
                           cell="diagonal_a", along="longest_cell", up=[0.0, 1.0, 0.0])

    with shape.for_each((900, 1340), "Teeth", "box", sizes["toothed"], teeth=("int", sizes["teeth"]),
                        **{name: sizes[name] for name in ("root", "tip", "low", "high", "tooth_left", "tooth_half")}) as each:
        place = shape.formulas((340, 340), {"i": each.i, "teeth": ("int", each.inputs["teeth"])}, [
            "angle = 2 * pi * (i + 0.25) / teeth",
            "vec3 out = cos(angle); 0; -sin(angle)"
        ])
        frame = shape.part_node("frame", (900, 340), {"direction": place["out"]}, form=1)
        shape.box((1240, 340), (each.inputs["root"], each.inputs["low"], each.inputs["tooth_left"]),
                  (each.inputs["tip"], each.inputs["high"], each.inputs["tooth_half"]), node=each.part, frame=frame)
        shape.placed[each.output] = (1600, 340)

    chosen = shape.part_node("switch_part", (1900, 0), {"index": form, "option 0": flat, "option 1": lock})
    shape.join_option(chosen, 2, flat, each.node)

    machine_shape_output(
        shape, chosen, (2600, 0), (2250, 0),
        id="machine.washer", display_name="Washer",
        description="Washer lying flat for a bolt of its diameter: a flat ring, a split lock washer whose wire rises around "
                    "its turn, or a ring with teeth around it.",
        tags=["decoration", "machine", "fastener", "washer", "size:0.13x0.01"], material_slots=["steel"],
        collision="convex_hull", origin_rule="base_contains_origin"
    )
    shape.connector((1900, 500), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((1900, 710), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", sizes["top"]))
    shape.handle(thickness, "+y", "from_base", at=(0.875, 0.5, 0.5), only_if=(form, ["flat", "toothed"]))
    shape.handle(thickness, "+y", "proportional", at=((0.75, diameter), 0.5, (1.5, thickness)), only_if=(form, ["lock"]))  # beside the split
    x, y = shape.member_place
    shape.member_place = (x, y + 60)
    for side in ("+x", "-x"):
        shape.handle(diameter, side, "proportional", only_if=(form, ["flat", "toothed"]))
    return shape


def author_nut(editor):
    shape = Shape_author(editor, "Nut", part="bored_plate")
    shape.image_zoom = 0.4
    form = shape.choice((0, 0), "form", "Hexagon, square, wing or cap nut", ("hex", "square", "wing", "cap"))
    diameter = shape.length((0, 420), "diameter", "Diameter of the bolt it fits", 0.06, (0.01, 0.5), (0.04, 0.08, 0.01), scale="meters")
    height = shape.length((0, 840), "height", "Thickness along Y", 0.05, (0.005, 0.5), (0.04, 0.06, 0.01), scale="meters")
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"form": ("int", form), "diameter": diameter, "height": height}, [
        "bore = 0.42 * diameter",
        "int sides = select(eq(form, 1), 4, 6)",
        "int points = 2 * sides",  # a corner and the middle of a side in turn
        "outer = select(eq(form, 1), 1.05, 0.92) * diameter",
        "wing_out = 0.8 * diameter",
        "hole = 0.98 * bore",  # of the blind hole, so that no point of the two parts meets
        "ceiling = max(1.15 * diameter, height + 0.15 * diameter)",
        "base = max(ceiling - 0.45 * diameter, height)",  # where the dome starts over the sleeve
        "dome_top = base + 0.76 * diameter",
        "top = select(eq(form, 2), 1.9 * height, select(eq(form, 3), dome_top, height))",
        "seat = select(eq(form, 3), 0, height)",
        "vec3 bolt = 0; seat; 0",
        "vec3 bolt_out = 0; select(eq(form, 3), -1, 1); 0"
    ], width=520)

    # A corner of the polygon and the middle of its side in turn.
    rows = ["int k = floor(i / 2)", *circle_point("k", "sides", "a", "a_x", "a_z"), *circle_point("(k + 1)", "sides", "b", "b_x", "b_z"),
            "bool corner = eq(i % 2, 0)", "outer * select(corner, a_x, (a_x + b_x) / 2); outer * select(corner, a_z, (a_z + b_z) / 2)"]
    outline = shape.formula_profile((900, 0), {"outer": sizes["outer"], "sides": ("int", sizes["sides"])}, rows, count=sizes["points"])
    shape.widths[outline] = 340
    plate = shape.part_node("bored_plate", (1280, 0), {"outline": outline, "bore": sizes["bore"], "high y": height}, node=shape.part, low_y=0.0)

    profile = shape.formula_profile((900, 500), {"inside": sizes["bore"], "outside": sizes["wing_out"], "height": height},
                                    ring_rows("inside", "outside", "0", "height"))
    hub = shape.ring((1280, 500), profile, 12)
    wings = []
    # A wing leans out of each side and reaches further outward.
    for n, (side, inner) in enumerate(((-1, -0.4), (1, -0.3))):
        v = shape.formulas((340, 1000 + 620 * n), {"diameter": diameter, "height": height}, [
            f"vec3 at = {side} * 0.72 * diameter; 0.15 * height; 0",
            f"lean = {side} * 0.55",
            f"low_x = {inner} * diameter",
            f"high_x = ({inner} + 0.7) * diameter",
            "high_y = 1.75 * height",
            "deep = 0.08 * diameter",
            "back = -deep"
        ], width=420)
        frame = shape.part_node("frame", (900, 1000 + 620 * n), {"origin": v["at"], "lean x": v["lean"]}, form=2)
        wings.append(shape.box((1280, 1000 + 620 * n), (v["low_x"], 0.0, v["back"]), (v["high_x"], v["high_y"], v["deep"]), frame=frame))

    # A sleeve and a dome around the blind hole, from the hole's ceiling down its wall, out and over.
    dome = shape.formula_profile((900, 2300), {**{name: sizes[name] for name in ("hole", "ceiling", "base")}, "diameter": diameter, "height": height}, [
        "hole; ceiling",
        "hole; height",
        "0.76 * diameter; 0.96 * height",
        "0.76 * diameter; base",
        "0.66 * diameter; base + 0.38 * diameter",
        "0.38 * diameter; base + 0.66 * diameter"
    ])
    cap = shape.lathe((1280, 2300), dome, {"bottom y": sizes["ceiling"], "top y": sizes["dome_top"]}, segments=12, bottom="point", top="point")

    chosen = shape.part_node("switch_part", (1800, 0), {"index": form, "option 0": plate, "option 1": plate})
    shape.join_option(chosen, 2, hub, *wings)
    shape.join_option(chosen, 3, plate, cap)

    machine_shape_output(
        shape, chosen, (2500, 0), (2150, 0),
        id="machine.nut", display_name="Nut",
        description="Nut lying flat at its origin, bored along Y for a bolt of its diameter: a hexagon, a square, a round nut "
                    "with two wings toward +X and -X, or a hexagon under a dome over a blind hole. Its bolt connector joins a "
                    "bolt's nut connector: on the top of its bored body, or on a cap nut's base, so that the dome covers the "
                    "bolt's tip; its top connector is on the whole nut's top.",
        tags=["decoration", "machine", "fastener", "nut", "size:0.1x0.05"], material_slots=["steel"],
        collision="convex_hull", mirror_planes=["x", "z"]
    )
    shape.connector((1800, 500), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((1800, 710), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", sizes["top"]))
    bolt = shape.connector((1800, 920), "bolt", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("position", sizes["bolt"]))
    shape.link(sizes["bolt_out"], bolt, "outward")
    for side in ("+x", "-x"):
        shape.handle(diameter, side, kind="line")
    shape.from_base_handle(height, "+y", at=(0.5, 0.5, 1.0))
    return shape


def pear_rows(angle_index, total):
    """get_kit_cam_pear_reach() at the point angle_index of total: the row "pear", over radius and lift."""
    return [
        "nose = 0.45 * radius",                              # the circle on +X that two lines join to the base circle
        "off = radius + lift - nose",
        f"theta = 2 * pi * min({angle_index}, {total} - {angle_index}) / {total}",
        "touch = acos((radius - nose) / off)",               # where the lines leave the base circle
        "onto = atan2(nose * sin(touch), off + nose * cos(touch))",
        "swing = off * sin(theta)",
        "tip = off * cos(theta) + sqrt(max(nose ^ 2 - swing ^ 2, 0))",
        "pear = select(ge(theta, touch), radius, select(ge(theta, onto), radius / cos(touch - theta), tip))"
    ]


def author_cam(editor):
    shape = Shape_author(editor, "Cam", part="bored_plate")
    shape.image_zoom = 0.45
    profile = shape.choice((0, 0), "profile", "Eccentric, pear, heart or snail", ("eccentric", "pear", "heart", "snail"), default=1)
    radius = shape.length((0, 420), "radius", "Radius of the base circle", 0.15, (0.03, 2.0), (0.1, 0.2, 0.05), scale="meters")
    lift = shape.length((0, 840), "lift", "How far the profile reaches beyond the base circle", 0.1, (0.01, 1.0), (0.06, 0.12, 0.02), scale="meters")
    thickness = shape.length((0, 1260), "thickness", "Thickness of the plate", 0.06, (0.01, 1.0), (0.04, 0.08, 0.02), scale="meters")
    bore = shape.length((0, 1680), "bore", "Diameter of the bore; at most the radius", 0.06, (0.01, 1.0), (0.04, 0.08, 0.02), scale="meters")
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"radius": radius, "lift": lift, "thickness": thickness, "across": bore}, [
        "bore = min(0.5 * across, 0.5 * radius)",
        "collar_in = 0.82 * bore",
        "collar_out = 1.7 * bore",
        "collar_low = 0.9 * thickness",
        "top = 1.6 * thickness",
        "half = 0.5 * thickness",
        "vec3 follower = radius + lift; half; 0"              # every profile reaches furthest at point 0
    ], width=420)

    outline = shape.formula_profile((900, 0), {"kind": ("int", profile), "radius": radius, "lift": lift}, [
        "off_e = 0.5 * lift",                                # a circle whose middle stands half the lift off the axis
        "side = off_e * sin(2 * pi * i / n)",
        "eccentric = off_e * cos(2 * pi * i / n) + sqrt((radius + off_e) ^ 2 - side ^ 2)",
        *pear_rows("i", "n"),
        "heart = radius + lift * (1 - 2 * min(i, n - i) / n)",   # an even fall and rise
        "snail = radius + lift * (1 - i / (n - 1))",             # an even fall around the turn and a step
        "reach = select(eq(kind, 0), eccentric, select(eq(kind, 1), pear, select(eq(kind, 2), heart, snail)))",
        "back = min(i, n - i)",                              # points mirrored about +X are equal
        "a = 2 * pi * back / n",
        "reach * cos(a); -reach * sin(a) * sign(n - 2 * i)"
    ], count=32)
    shape.widths[outline] = 480
    plate = shape.part_node("bored_plate", (1400, 0), {"outline": outline, "bore": sizes["bore"], "high y": thickness}, node=shape.part, low_y=0.0)
    ring_profile = shape.formula_profile((900, 800), {name: sizes[name] for name in ("collar_in", "collar_out", "collar_low", "top")},
                                         ring_rows("collar_in", "collar_out", "collar_low", "top"))
    collar = shape.ring((1400, 800), ring_profile, 16, slot=1)

    machine_shape_output(
        shape, plate, (2150, 0), (1800, 0),
        id="machine.cam", display_name="Cam",
        description="Plate cam lying flat, its axis along Y through the origin: a profile of 32 points around a bore, under a "
                    "collar (slot steel). Its reach is the radius of the base circle plus the lift toward +X. Eccentric: a "
                    "circle off its middle. Pear: a nose circle joined to the base circle by straight flanks. Heart: an even fall and rise. Snail: an even fall "
                    "around the turn and a step. A follower's contact joins the follower connector on +X.",
        tags=["decoration", "machine", "cam", "size:0.4x0.1"], material_slots=["metal", "steel"],
        collision="triangle_mesh", origin_rule="base_contains_origin"
    )
    shape.show_parts(collar)
    shape.connector((1800, 500), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((1800, 710), "axis", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", sizes["top"]))
    shape.connector((1800, 920), "follower", SIDES["+x"], at=("position", sizes["follower"]))
    shape.handle(lift, "+x", "from_base", kind="line", starts_at=radius)
    shape.from_base_handle(thickness, "+y", at=(0.375, 0.5, 0.9))
    shape.handle(radius, "-x", "proportional")
    return shape


def author_camshaft(editor):
    shape = Shape_author(editor, "Camshaft", part="box")
    shape.image_zoom = 0.4
    lobes = shape.seeded_int((0, 0), "lobes", "Lobes", 4, (1, 8), (2, 6))
    length = shape.length((0, 420), "length", "Length of the shaft", 1.0, (0.2, 8.0), (0.8, 1.6, 0.2), scale="meters")
    lift = shape.length((0, 840), "lift", "How far a lobe's nose reaches beyond its base circle", 0.04, (0.005, 0.5), (0.03, 0.05, 0.01), scale="meters")
    radius = shape.length((0, 1260), "radius", "Radius of the lobes' base circle", 0.06, (0.02, 1.0), (0.05, 0.08, 0.01), scale="meters")
    step = shape.input((0, 1680), name="step", type="float", default=90.0, description="Degrees between a lobe and the next", unit="degrees",
                       min=0.0, max=180.0)
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"lobes": ("int", lobes), "length": length, "lift": lift, "radius": radius, "degrees": step}, [
        "int count = clamp(lobes, 1, 8)",
        "shaft = 0.6 * radius",
        "axis_y = 1.3 * radius + lift",
        "pace = length / (count + 1)",
        "width = 0.4 * pace",
        "half = 0.5 * length",
        "start = -half",
        "vec3 bar_at = start; axis_y; 0",
        "vec3 end_at = half; axis_y; 0",
        "hole = 0.9 * shaft",
        "turn_step = rad(degrees)",
        "stand_half = 0.5 * (0.05 * length)",
        "stand_top = axis_y - 0.3 * shaft",
        "stand_front = 1.6 * shaft",
        "stand_back = -stand_front"
    ], width=420)

    # A frame with x = +Y and y = +X: the frame along +Y as a beam, turned a quarter about Y.
    beam = shape.part_node("frame", (340, 900), {}, form=6, direction=[0.0, 1.0, 0.0])
    place = shape.part_node("frame", (340, 1200), {"origin": sizes["bar_at"]}, form=1, direction=[0.0, 0.0, 1.0])
    bar = shape.part_node("prism", (900, 0), {"frame": beam, "radius": sizes["shaft"], "high y": length}, segments=12, low_y=0.0, slot=1)
    shaft = shape.part_node("transform_part", (1400, 0), {"in": bar, "matrix": place})

    with shape.for_each((1400, 500), "Lobes", "transform_part", sizes["count"],
                        **{name: ("float", sizes[name]) for name in ("start", "pace", "width", "axis_y", "hole", "turn_step")},
                        radius=("float", radius), lift=("float", lift)) as each:
        at = shape.formulas((340, 340), {"i": each.i, **{name: each.inputs[name] for name in ("start", "pace", "width", "axis_y", "turn_step")}}, [
            "vec3 at = start + pace * (i + 1) - 0.5 * width; axis_y; 0",
            "turn = turn_step * i"
        ], width=460)
        outline = shape.formula_profile((340, 700), {"radius": each.inputs["radius"], "lift": each.inputs["lift"], "turn": at["turn"]}, [
            *pear_rows("i", "n"),
            "a = turn + 2 * pi * i / n",
            "pear * cos(a); -pear * sin(a)"
        ], count=16)
        shape.widths[outline] = 500
        beam_in = shape.part_node("frame", (880, 340), {}, form=6, direction=[0.0, 1.0, 0.0])
        plate = shape.part_node("bored_plate", (1240, 700), {"frame": beam_in, "outline": outline, "bore": each.inputs["hole"],
                                                             "high y": each.inputs["width"]}, low_y=0.0, slot=1)
        move = shape.part_node("frame", (880, 1100), {"origin": at["at"]}, form=1, direction=[0.0, 0.0, 1.0])
        shape.part_node("transform_part", (1680, 340), {"in": plate, "matrix": move}, node=each.part)
        shape.placed[each.output] = (2040, 340)

    stands = []
    for n, factor in enumerate((-1, 1)):
        at = shape.formulas((900, 1100 + 460 * n), {"length": length, "stand_half": sizes["stand_half"]}, [
            f"x = {factor} * 0.44 * length", "low = x - stand_half", "high = x + stand_half"], width=320)
        stands.append(shape.box((1400, 1100 + 520 * n), (at["low"], 0.0, sizes["stand_back"]), (at["high"], sizes["stand_top"], sizes["stand_front"]),
                                node=shape.part if n == 0 else None))

    machine_shape_output(
        shape, shaft, (2600, 0), (2250, 0),
        id="machine.camshaft", display_name="Camshaft",
        description="Camshaft along X on two stands: a shaft with pear lobes spaced evenly along it, each turned by the step "
                    "from the one before; the first lobe's nose stands up.",
        tags=["decoration", "machine", "cam", "camshaft", "size:1x0.2"], material_slots=["metal", "steel"],
        collision="triangle_mesh", origin_rule="base_contains_origin"
    )
    shape.show_parts(each.node, *stands)
    shape.connector((1900, 500), "start", SIDES["-x"], at=("position", sizes["bar_at"]))
    shape.connector((1900, 710), "end", SIDES["+x"], at=("position", sizes["end_at"]))
    shape.connector((1900, 920), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    for side in ("+x", "-x"):
        shape.handle(length, side)
    return shape


def author_bevel_gear(editor):
    shape = Shape_author(editor, "Bevel gear", part="lathe")
    shape.image_zoom = 0.4
    teeth = shape.seeded_int((0, 0), "teeth", "Teeth", 16, (8, 32), (10, 24))
    module = shape.length((0, 420), "module", "Pitch diameter at the large end for each tooth", 0.03, (0.005, 0.2), (0.02, 0.04, 0.01), scale="meters")
    width = shape.length((0, 840), "face_width", "Length of the teeth along the cone", 0.08, (0.01, 1.0), (0.06, 0.12, 0.02), scale="meters")
    cone = shape.input((0, 1260), name="cone", type="float", default=45.0, description="Degrees between the axis and the pitch cone", unit="degrees",
                       min=30.0, max=60.0)
    bore = shape.length((0, 1680), "bore", "Diameter of the bore; at most half the small end", 0.08, (0.01, 1.0), (0.06, 0.1, 0.02), scale="meters")
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"teeth_in": ("int", teeth), "module": module, "width": width, "cone": cone, "across": bore}, [
        "int teeth = clamp(teeth_in, 8, 32)",
        "slant = rad(cone)",                                 # between the axis and the pitch cone
        "sine = sin(slant)",
        "cosine = cos(slant)",
        "pitch = 0.5 * module * teeth",                      # radius of the pitch circle at the large end
        "foot = 0.6 * module + 0.1 * width + 1.1 * module * sine",  # its height: the teeth's feet stand over the ground
        "share = clamp(1 - width * sine / pitch, 0.4, 0.95)",       # the small end's size in large ends
        "apex = foot + pitch / tan(slant)",
        "root_r = pitch - 1.25 * module * cosine",           # the root cone, with the same apex
        "root_y = foot - 1.25 * module * sine",
        "top = apex + share * (root_y - apex)",
        "bore = min(0.5 * across, 0.5 * share * root_r)",
        "small_r = share * root_r",
        "int segments = clamp(2 * teeth, 16, 48)",
        "vec3 mesh = pitch; foot; 0",
        "vec3 mesh_out = cosine; sine; 0",
        "vec3 mesh_up = -sine; cosine; 0"
    ], width=500)

    profile = shape.formula_profile((900, 0), {name: sizes[name] for name in ("bore", "root_r", "root_y", "small_r", "top")},
                                    ["bore; 0", "root_r; 0", "root_r; root_y", "small_r; top", "bore; top"])
    body = shape.lathe((1400, 0), profile, {"segments": sizes["segments"]}, node=shape.part, bottom="loop", top="loop")

    # A tooth narrows toward the cone's apex: a loft from its small end to its large end, a trapezoid across the cone.
    names = ("pitch", "foot", "sine", "cosine", "apex", "share")
    with shape.for_each((1400, 600), "Teeth", "loft", sizes["teeth"], teeth=("int", sizes["teeth"]), module=("float", module),
                        **{name: ("float", sizes[name]) for name in names}) as each:
        corner = [
            "angle = 2 * pi * (tooth - 0.25) / teeth",
            "out_x = cos(angle)",
            "out_z = -sin(angle)",
            "vec3 center = pitch * out_x; foot; pitch * out_z",
            "vec3 along = module * out_z; 0; -module * out_x",                      # a module along the pitch circle
            "vec3 across = module * cosine * out_x; module * sine; module * cosine * out_z",  # and across the cone
        ]
        # The corners of the large end, in modules along and across.
        for c, (a, b) in enumerate(((-1.05, -1.4), (1.05, -1.4), (0.4, 1.0), (-0.4, 1.0))):
            corner.append(f"vec3 c{c} = center.x + {a} * along.x + {b} * across.x; center.y + {b} * across.y; "
                          f"center.z + {a} * along.z + {b} * across.z")
        corner.append("s = select(eq(i, 0), share, 1)")          # ring 0 is the small end
        corner += [f"s * c{c}.x; apex + s * (c{c}.y - apex); s * c{c}.z" for c in range(4)]
        points = shape.formula_points((340, 340), {"tooth": ("int", each.i), "teeth": ("int", each.inputs["teeth"]), "module": each.inputs["module"],
                                                   **{name: each.inputs[name] for name in names}}, corner, count=2, width=620)
        shape.part_node("loft", (1300, 340), {"points": points}, node=each.part, ring_points=4, seam_point=0)
        shape.placed[each.output] = (1700, 340)

    machine_shape_output(
        shape, body, (2500, 0), (2150, 0),
        id="machine.bevel_gear", display_name="Bevel gear",
        description="Bevel gear lying flat, its axis along Y: teeth on a cone that narrows upward, each narrowing toward the "
                    "cone's apex. The cone is the angle between the axis and the pitch cone: two gears of 45 degrees joined "
                    "by their mesh connectors turn shafts at a right angle.",
        tags=["decoration", "obstacle", "machine", "gear", "bevel", "size:0.5x0.15"], material_slots=["metal"], collision="triangle_mesh"
    )
    shape.show_parts(each.node)
    marks = shape.formulas((1400, 1100), {"teeth": ("int", sizes["teeth"]), **{name: sizes[name] for name in ("pitch", "foot", "sine", "cosine")}}, [
        row for q in (2, 3, 4) for row in (
            f"turn_{q} = 2 * pi * floor({q - 1} * teeth / 4) / teeth",
            f"x_{q} = cos(turn_{q})",
            f"z_{q} = -sin(turn_{q})",
            f"vec3 at_{q} = pitch * x_{q}; foot; pitch * z_{q}",
            f"vec3 out_{q} = cosine * x_{q}; sine; cosine * z_{q}",
            f"vec3 up_{q} = -sine * x_{q}; cosine; -sine * z_{q}"
        )
    ], width=460)
    shape.connector((2000, 420), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((2000, 630), "axis", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", sizes["top"]))
    mesh = shape.connector((2000, 840), "mesh", SIDES["+x"], at=("position", sizes["mesh"]))
    shape.link(sizes["mesh_out"], mesh, "outward")
    shape.link(sizes["mesh_up"], mesh, "up")
    for q in (2, 3, 4):
        connector = shape.connector((2000, 630 + 210 * q), f"mesh_{q}", SIDES["+x"], at=("position", marks[f"at_{q}"]))
        shape.link(marks[f"out_{q}"], connector, "outward")
        shape.link(marks[f"up_{q}"], connector, "up")
    return shape

def author_spring(editor):
    shape = Shape_author(editor, "Spring", part="sweep")
    shape.image_zoom = 0.35
    form = shape.choice((0, 0), "form", "Compression, extension or torsion", ("compression", "extension", "torsion"))
    diameter = shape.length((0, 420), "diameter", "Diameter of the coil at the wire's middle", 0.2, (0.04, 2.0), (0.15, 0.3, 0.05), scale="meters")
    wire = shape.length((0, 840), "wire", "Thickness of the wire", 0.02, (0.004, 0.1), (0.015, 0.03, 0.005), scale="meters")
    coils = shape.seeded_int((0, 1260), "coils", "Coils, a compression spring's two end coils among them", 8, (3, 16), (5, 10))
    length = shape.length((0, 1680), "length", "Height of a compression spring; at least its closed height", 0.4, (0.05, 4.0), (0.3, 0.6, 0.05), scale="meters")
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"form": ("int", form), "diameter": diameter, "wire": wire, "coils_in": ("int", coils), "length": length}, [
        "bool compression = eq(form, 0)",
        "bool extension = eq(form, 1)",
        "bool torsion = eq(form, 2)",
        "int coils = clamp(coils_in, 3, 16)",
        "int total = 12 * coils",                            # stretches of the coil
        "r = diameter / 2",                                  # of the coil's middle
        "half = wire / 2",
        "minus_half = -half",
        "pitch = 1.08 * wire",                               # of a closed coil
        # A compression spring is its length high, at least its closed height; the others are wound tight.
        "high = select(compression, max(length, pitch * (coils + 1)), pitch * coils + wire)",
        "axis_y = (r + half) * cos(pi / 12)",                # a lying spring's lowest sides are on the ground
        "top = high - half",
        "second = half + pitch",
        "leg = 3 * r",
        "coil_half = pitch * coils / 2",                     # of an extension spring
        "reach = coil_half + r",                             # of its hooks' far points
        "int stations = total + 1 + 2 * torsion",
        "int hooked = total + 17",
        "vec3 start_at = select(extension, -reach, torsion * r); select(extension, axis_y, torsion * half); torsion * leg",
        "vec3 end_at = select(extension, reach, torsion * r); select(extension, axis_y, select(torsion, top, high)); -torsion * leg",
        "vec3 start_out = -extension; -compression; torsion",
        "vec3 end_out = extension; compression; -torsion",
        "vec3 up = 0; not(compression); compression"
    ], width=620)

    # About Y from +X toward -Z: a flat coil on the ground, then the coils up to the top; a torsion spring has a leg more at each end.
    station = [
        "k = i - torsion",
        "bool first = and(torsion, eq(i, 0))",
        "bool last = and(torsion, eq(k, total + 1))",
        "bool leg_end = or(first, last)",
        "angle = 2 * pi * k / 12"
    ]
    centers = shape.formula_points((1100, 0), sizes.take("r", "half", "second", "top", "pitch", "leg", total="int", torsion="bool", compression="bool"), station + [
        "opened = select(gt(k, total - 12), top, second + (top - pitch - second) * (k - 12) / max(total - 24, 1))",
        "tight = second + (top - second) * (k - 12) / (total - 12)",
        "y = select(lt(k, 12), half, select(compression, opened, tight))",
        "x = select(leg_end, r, r * cos(angle))",
        "z = select(leg_end, (first - last) * leg, -r * sin(angle))",
        "x; select(first, half, select(last, top, y)); z"
    ], count=sizes["stations"], width=620)
    sides = shape.formula_points((1100, 800), sizes.take(total="int", torsion="bool"), station + [
        "select(leg_end, 1, cos(angle)); 0; select(leg_end, 0, -sin(angle))"
    ], count=sizes["stations"])
    coil = shape.part_node("sweep", (1900, 0), {"centers": centers, "sides": sides, "side scale": sizes["minus_half"], "up scale": sizes["half"]},
                           node=shape.part, cell="diagonal_a", along="longest_cell", up=[0.0, 1.0, 0.0])

    # Along X: a hook of eight stretches, the coil, and a hook. No point of a coil lies straight under the axis.
    station = [
        "bool hook = or(lt(i, 8), gt(i, total + 8))",
        "end = select(lt(i, 8), -1, 1)",
        "hook_k = select(lt(i, 8), 8 - i, i - 8 - total)",   # stretches from the coil's end
        "hook_angle = pi * (hook_k / 8 - 0.5)",
        "turn = (i - 8) / 12",
        "angle = 2 * pi * (turn + 0.5 / 12)",
        "out_x = hook * end * cos(hook_angle)",
        "out_y = select(hook, sin(hook_angle) * cos(pi / 12), -cos(angle))",  # a hook stands toward the coil's end point, from the axis
        "out_z = select(hook, sin(hook_angle) * sin(pi / 12), -sin(angle))"
    ]
    centers = shape.formula_points((1100, 1500), sizes.take("r", "coil_half", "pitch", "axis_y", total="int"), station + [
        "x = select(hook, end * coil_half, pitch * turn - coil_half)",
        "x + r * out_x; axis_y + r * out_y; r * out_z"
    ], count=sizes["hooked"], width=620)
    sides = shape.formula_points((1100, 2200), sizes.take(total="int"), station + ["out_x; out_y; out_z"], count=sizes["hooked"], width=620)
    # The joints are mitred between the coil's frame and the hook's.
    ups = shape.formula_points((1100, 2800), sizes.take(total="int"), [
        "bool joint = or(eq(i, 8), eq(i, total + 8))",
        "bool hook = or(lt(i, 8), gt(i, total + 8))",
        "bool across = or(hook, joint)",
        "not(hook); -across * sin(pi / 12); across * cos(pi / 12)"
    ], count=sizes["hooked"], width=620)
    hooked = shape.part_node("sweep", (1900, 1500), {"centers": centers, "sides": sides, "ups": ups, "side scale": sizes["minus_half"],
                                                     "up scale": sizes["half"]}, cell="diagonal_a", along="longest_cell")
    chosen = shape.part_node("switch_part", (2250, 0), {"index": form, "option 0": coil, "option 1": hooked, "option 2": coil})

    machine_shape_output(
        shape, chosen, (2950, 0), (2600, 0),
        id="machine.spring", display_name="Spring",
        description="Coil spring, its wire along a helix of twelve stretches to a coil. Compression: standing on the origin, "
                    "its length high, its two end coils closed and flat. Extension: lying along X, wound tight, with a hook at "
                    "each end. Torsion: standing, wound tight, with a leg from each end, toward +Z on the ground and toward "
                    "-Z at the top. Start and end are its two ends.",
        tags=["decoration", "machine", "spring", "size:0.2x0.4"], material_slots=["steel"],
        collision="convex_hull", origin_rule="base_contains_origin"
    )
    for y, name, at, out in ((500, "start", "start_at", "start_out"), (710, "end", "end_at", "end_out")):
        connector = shape.connector((2250, y), name, SIDES["+x"], at=("position", sizes[at]))
        shape.link(sizes[out], connector, "outward")
        shape.link(sizes["up"], connector, "up")
    shape.handle(length, "+y", "from_base", at=(0.95, 0.5, 0.5), only_if=(form, ["compression"]))
    for side in ("+x", "-x"):
        shape.handle(diameter, side, "proportional", at=(0.5, 0.04, 0.5), only_if=(form, ["compression", "torsion"]))  # on the end coil
    for side in ("+z", "-z"):
        shape.handle(diameter, side, "proportional", only_if=(form, ["extension"]))
    return shape


def author_worm(editor):
    shape = Shape_author(editor, "Worm", part="lathe")
    shape.image_zoom = 0.35
    form = shape.choice((0, 0), "form", "The worm or its wheel", ("worm", "wheel"))
    module = shape.length((0, 420), "module", "Pitch over kit_pi: the wheel's pitch diameter for each tooth", 0.03, (0.005, 0.2), (0.02, 0.04, 0.01), scale="meters")
    diameter = shape.length((0, 840), "diameter", "Pitch diameter of the worm; at least three modules", 0.12, (0.02, 1.0), (0.1, 0.16, 0.02), scale="meters")
    starts = shape.seeded_int((0, 1260), "starts", "Threads of the worm", 1, (1, 3), (1, 2))
    turns = shape.seeded_int((0, 1680), "turns", "Turns of each thread", 4, (2, 6), (3, 5))
    teeth = shape.seeded_int((0, 2100), "teeth", "Teeth of the wheel", 24, (16, 40), (20, 30))
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"form": ("int", form), "module": module, "diameter": diameter, "starts_in": ("int", starts), "turns_in": ("int", turns)}, [
        "bool wheel = eq(form, 1)",
        "int starts = clamp(starts_in, 1, 3)",
        "int turns = clamp(turns_in, 2, 6)",
        "radius = max(diameter / 2, 1.5 * module)",          # of the pitch cylinder
        "lead = pi * module * starts",                       # the thread's advance in a turn
        # The thread reaches a module out of the pitch cylinder and 1.25 modules into it, like a rack's tooth.
        "half = module / 2",
        "minus_depth = -1.125 * module",
        "middle = radius - 0.125 * module",
        "shaft = (radius - 1.15 * module) * cos(pi / 12)",   # under a wheel's tooth tips
        "axis_y = (radius + module) * cos(pi / 12)",         # a lying worm rests on its thread
        # The thread crosses the top a quarter of the axial pitch from a gap's middle, where a joined wheel's tooth stands.
        "phase = 0.25 - starts * 11 / 24 + starts * turns / 2",
        "shift = pi * module * (phase - round(phase))",
        "first = shift - lead * turns / 2",
        "reach = lead * turns / 2 + 2 * shaft + abs(shift)",
        "long = 2 * reach",
        "int stations = 12 * turns + 1",
        "int threads = select(wheel, 0, starts)",
        "vec3 bar_at = -reach; axis_y; 0"
    ], width=460)
    wheel = shape.formulas((340, 1300), {"wheel": ("bool", sizes["wheel"]), "module": module, "teeth_in": ("int", teeth), "radius": sizes["radius"], "lead": sizes["lead"]}, [
        "int teeth = clamp(teeth_in, 16, 40)",
        "int cut = select(wheel, teeth, 0)",
        "int segments = clamp(2 * teeth, 16, 48)",
        "pitch = module * teeth / 2",
        "width = 1.2 * radius",
        "lean = lead / (2 * pi * radius)",                   # of the teeth: the thread's lead over the worm's pitch circumference
        "root = pitch - 1.25 * module",
        "bore = 0.15 * root",
        "bush_in = 0.7 * bore",
        "bush_out = 1.4 * bore",
        "bush_top = 1.25 * width"
    ], width=460)

    # A frame with x = +Y and y = +X: the frame along +Y as a beam, turned a quarter about Y.
    beam = shape.part_node("frame", (900, -420), {}, form=6, direction=[0.0, 1.0, 0.0])
    place = shape.part_node("frame", (900, -160), {"origin": sizes["bar_at"]}, form=1, direction=[0.0, 0.0, 1.0])
    bar = shape.part_node("prism", (1280, -420), {"frame": beam, "radius": sizes["shaft"], "high y": sizes["long"]}, segments=12, low_y=0.0, slot=1)
    shaft = shape.part_node("transform_part", (1640, -420), {"in": bar, "matrix": place})

    with shape.for_each((1280, 160), "Threads", "sweep", sizes["threads"], starts=("int", sizes["starts"]), stations=("int", sizes["stations"]),
                        **{name: sizes[name] for name in ("first", "lead", "middle", "axis_y", "half", "minus_depth")}) as each:
        stations = (each.inputs["stations"], 0)
        turn = [
            "turn = i / 12",
            "angle = 2 * pi * (turn + 0.5 / 12 + start / starts)"   # no point of a turn lies straight under the axis
        ]
        threads = {"start": ("int", each.i), "starts": ("int", each.inputs["starts"])}
        centers = shape.formula_points((340, 340), {**threads, **{name: each.inputs[name] for name in ("first", "lead", "middle", "axis_y")}}, turn + [
            "first + lead * turn; axis_y - middle * cos(angle); -middle * sin(angle)"
        ], count=stations, width=520)
        sides = shape.formula_points((340, 860), threads, turn + ["0; -cos(angle); -sin(angle)"], count=stations, width=520)
        shape.part_node("sweep", (980, 340), {"centers": centers, "sides": sides, "side scale": each.inputs["minus_depth"], "up scale": each.inputs["half"]},
                        node=each.part, cell="diagonal_a", along="longest_cell", up=[1.0, 0.0, 0.0])
        shape.placed[each.output] = (1360, 340)
    threads = each.node

    body = shape.formula_profile((900, 1300), {name: wheel[name] for name in ("bore", "root", "width")}, ring_rows("bore", "root", "0", "width"))
    rim = shape.lathe((1280, 1300), body, {"segments": wheel["segments"]}, node=shape.part, bottom="loop", top="loop")
    bush = shape.formula_profile((900, 1700), {name: wheel[name] for name in ("bush_in", "bush_out", "bush_top")}, ring_rows("bush_in", "bush_out", "0", "bush_top"))
    bush = shape.ring((1280, 1700), bush, 12, slot=1)
    with shape.for_each((1280, 2100), "Teeth", "loft", wheel["cut"], module=module, **{name: wheel[name] for name in ("pitch", "width", "lean")}) as each:
        # Ring 0 is the foot. Its corners stand out along (x, z) and lean along (z, -x), centered halfway up.
        points = shape.formula_points((340, 340), {"tooth": ("int", each.i), "teeth": ("int", each.n), **{name: each.inputs[name] for name in ("module", "pitch", "width", "lean")}}, [
            "angle = 2 * pi * (tooth - 0.25) / teeth",       # a quarter pitch before the mesh connector on +X
            "x = cos(angle)",
            "z = -sin(angle)",
            "shift = (i - 0.5) * width * lean",
            *(row for c, (out, along) in enumerate(((-1.4, "-1.05"), (0, "-pi / 4"), (1, "-0.4"), (1, "0.4"), (0, "pi / 4"), (-1.4, "1.05"))) for row in (
                f"out_{c} = pitch + {out} * module",
                f"along_{c} = {along} * module + shift"
            )),
            *(f"out_{c} * x + along_{c} * z; i * width; out_{c} * z - along_{c} * x" for c in range(6))
        ], count=2, width=520)
        shape.part_node("loft", (980, 340), {"points": points}, node=each.part, ring_points=6, seam_point=0)
        shape.placed[each.output] = (1360, 340)

    chosen = shape.part_node("switch_part", (2000, 0), {"index": form})
    shape.join_option(chosen, 0, shaft, threads)
    shape.join_option(chosen, 1, rim, bush, each.node)

    machine_shape_output(
        shape, chosen, (2750, 0), (2400, 0),
        id="machine.worm", display_name="Worm",
        description="Worm: a shaft (slot steel) along X with a helical thread of twelve stretches to a turn, lying on its"
                    " thread; its lead is kit_pi times the module for each start. Or the worm wheel it drives, lying flat"
                    " with a bush (slot steel) in its bore: its pitch diameter is its teeth times the module.",
        tags=["decoration", "machine", "gear", "worm", "size:0.5x0.15"], material_slots=["metal", "steel"],
        collision="triangle_mesh", origin_rule="base_contains_origin"
    )

    # The worm's axis lies along X and its mesh connector is on top; the wheel lies flat and has four, at the teeth nearest the quarter turns.
    marks = shape.formulas((1640, 700), {"wheel": ("bool", sizes["wheel"]), **{name: sizes[name] for name in ("reach", "axis_y", "radius")},
                                         "teeth": ("int", wheel["teeth"]), **{name: wheel[name] for name in ("pitch", "width", "bush_top")}}, [
        "vec3 axis = select(wheel, 0, reach); select(wheel, bush_top, axis_y); 0",
        "vec3 axis_out = not(wheel); wheel; 0",
        "vec3 axis_up = 0; not(wheel); wheel",
        "vec3 mesh = wheel * pitch; select(wheel, width / 2, axis_y + radius); 0",
        "vec3 mesh_out = wheel; not(wheel); 0",
        "vec3 mesh_up = 0; wheel; not(wheel)",
        *(row for q in (2, 3, 4) for row in (
            f"turn_{q} = 2 * pi * floor({q - 1} * teeth / 4) / teeth",
            f"vec3 out_{q} = cos(turn_{q}); 0; -sin(turn_{q})",
            f"vec3 at_{q} = pitch * out_{q}.x; width / 2; pitch * out_{q}.z"
        ))
    ], width=460)
    shape.connector((2240, 420), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    for y, name in ((630, "axis"), (840, "mesh")):
        connector = shape.connector((2240, y), name, SIDES["+x"], at=("position", marks[name]))
        shape.link(marks[f"{name}_out"], connector, "outward")
        shape.link(marks[f"{name}_up"], connector, "up")
    for q in (2, 3, 4):
        connector = shape.connector((2240, 630 + 210 * q), f"mesh_{q}", SIDES["+x"], at=("position", marks[f"at_{q}"]), only_if=sizes["wheel"])
        shape.link(marks[f"out_{q}"], connector, "outward")
    return shape


def author_bolt(editor):
    shape = Shape_author(editor, "Bolt", part="switch_part")
    shape.image_zoom = 0.3
    head = shape.choice((0, 0), "head", "Hexagon, socket, round, countersunk, or none", ("hex", "socket", "round", "countersunk", "none"))
    diameter = shape.length((0, 420), "diameter", "Diameter of the shank", 0.06, (0.01, 0.5), (0.04, 0.08, 0.01), scale="meters")
    length = shape.length((0, 840), "length", "From the tip to under the head", 0.3, (0.05, 4.0), (0.2, 0.5, 0.05), scale="meters")
    share = shape.input((0, 1260), name="thread", type="float", default=0.6, description="Share of the length that is threaded", unit="ratio", min=0.2, max=1.0,
                        derive={"min": 0.4, "max": 1.0, "step": 0.1})
    turns = shape.seeded_int((0, 1680), "turns", "Ridges of the thread", 10, (4, 40), (8, 16))
    style = shape.choice((0, 2100), "thread_style", "A helical thread, or rings", ("helix", "rings"))
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"head": ("int", head), "d": diameter, "length": length, "share": share, "turns": ("int", turns),
                                      "style": ("int", style)}, [
        "r = d / 2",
        "minor = 0.84 * r",
        "thread = 0.88 * share * length",
        "turn = thread / turns",
        # Points to a turn of the helix: fewer where the turns would pass the triangle ceiling.
        "int per = clamp(floor(1880 / (4 * (turns + 1))), 10, 16)",
        "int steps = (turns - 1) * per",             # the ridge's stretches
        "int root_points = steps + per + 1",
        "int ridge_points = steps + 1",
        "int seam = floor((per + 1) / 4)",           # the point around that faces -Z
        "circle = 2 * pi * r",                       # the texture around the shank
        "int helix = eq(style, 0)",
        "int surface = helix * steps",               # no facets for a ringed thread
        "int ends = helix * per",
        "half_turn = 0.5 * turn",
        "ridge_height = r - minor",
        "first_root = sqrt((minor - 0.7 * r) * (minor - 0.7 * r) + 0.0225 * turn * turn)",  # the profile's length from the tip to a root
        "flank = sqrt(half_turn * half_turn + ridge_height * ridge_height)",                # and from a root up to a full ridge
        "neck_arc = first_root + 2 * flank * steps / per + 2 * half_turn + sqrt(0.1225 * turn * turn + ridge_height * ridge_height)",
        "top_arc = neck_arc + (length - (thread + half_turn))",
        "neck_y = thread + half_turn",
        "int heads = select(eq(head, 4), 0, select(eq(head, 2), 2, 1))",
        "int head_segments = select(eq(head, 0), 6, 12)",
        "nut_y = min(d, length)",
        "vec3 seat = 0; length; 0",
        "vec3 nut = 0; nut_y; 0"
    ], width=620)

    # The helix's points: the roots along it, the ridges, then around the shank the tip, the neck where the plain shank starts and
    # the top. Its texture coordinates continue across the turns: s around, t the profile's length from the top.
    shared = sizes.take("r", "minor", "turn", "ridge_height", per="int", steps="int")

    def helix_points(position, count, extra, rows, before=None):
        return shape.formula_points(position, {**shared, **extra}, ["angle = 2 * pi * (i % per) / per"] + rows, count=count, width=560, before=before)

    roots = helix_points((1100, 0), sizes["root_points"], {}, ["minor * cos(angle); turn * i / per + 0.15 * turn; -minor * sin(angle)"])
    ridges = helix_points((1100, 500), sizes["ridge_points"], {}, [
        "out = clamp((i - (steps - per)) / per, 0, 1)",  # the last turn runs out
        "radius = r - ridge_height * out",
        "radius * cos(angle); turn * i / per + 0.65 * turn; -radius * sin(angle)"
    ], before=roots)
    ends_points = helix_points((1100, 1000), sizes["per"], {"length": length, "neck_y": sizes["neck_y"]}, [
        "0.7 * r * cos(angle); 0; -0.7 * r * sin(angle)",
        "r * cos(angle); neck_y; -r * sin(angle)",
        "r * cos(angle); length; -r * sin(angle)"
    ], before=ridges)

    arcs = sizes.take("first_root", "flank", "half_turn", "ridge_height", "top_arc", "circle", per="int", steps="int", seam="int")

    def helix_texture(position, count, extra, rows, before=None):
        return shape.formula_points(position, {**arcs, **extra}, ["s = circle * ((i % per + per - seam) % per) / per"] + rows, count=count,
                                    width=620, before=before)

    # A root's length from the tip: along the first turn even shares of two whole flanks, then two flanks from the root a turn below.
    arc_rows = [
        "low = ridge_height * (1 - clamp((i - steps) / per, 0, 1))",  # the height of the ridge a turn below
        "arc = first_root + 2 * select(lt(i, per), flank * i / per, flank * (i - per) / per + sqrt(half_turn * half_turn + low * low))"
    ]
    root_coords = helix_texture((1900, 0), sizes["root_points"], {}, arc_rows + ["s; top_arc - arc; 0"])
    ridge_coords = helix_texture((1900, 500), sizes["ridge_points"], {}, arc_rows + [
        "own = ridge_height * (1 - clamp((i - (steps - per)) / per, 0, 1))",
        "s; top_arc - arc - sqrt(half_turn * half_turn + own * own); 0"
    ], before=root_coords)
    coords = helix_texture((1900, 1000), sizes["per"], {"neck_arc": sizes["neck_arc"]}, ["s; top_arc; 0", "s; top_arc - neck_arc; 0", "s; 0; 0"],
                           before=ridge_coords)

    # Point s is a root, root_points + s a ridge, and ends + 3 k the tip, the neck and the top at k around. Quads that are not flat
    # are two triangles.
    numbers = sizes.take(root_points="int", ridge_points="int", per="int", steps="int")
    given = {"map": "given", "edges": "named", "links": {"texture points": coords, "s period": sizes["circle"]}}
    turns_faces = shape.faces((2700, 0), ends_points, numbers, [
        # Up from a root to the ridge, and from the ridge to the root of the next turn; roots and ridge are sharp.
        "int ridge = root_points + i",
        "int above = i + per",
        "i; i + 1; ridge + 1",
        "i; ridge + 1; ridge",
        "ridge; ridge + 1; above + 1",
        "ridge; above + 1; above",
        "hard i; i + 1",
        "hard above; above + 1",
        "hard ridge; ridge + 1"
    ], count=sizes["surface"], width=520, **given)
    ends_faces = shape.faces((2700, 700), ends_points, numbers, [
        # From the tip up to the first roots, from the last roots up to the neck, and the plain shank.
        "int k = (i + 1) % per",
        "int ends = root_points + ridge_points",
        "int tip = ends + 3 * i",
        "int next_tip = ends + 3 * k",
        "int neck = tip + 1",
        "int next_neck = next_tip + 1",
        "int last = steps + i",
        "tip; next_tip; i + 1",
        "tip; i + 1; i",
        "last; last + 1; next_neck",
        "last; next_neck; neck",
        "neck; next_neck; next_neck + 1; neck + 1",
        "hard tip; next_tip"
    ], count=sizes["ends"], width=520, **given)
    # The thread's start and end faces in the plane of +X, the tip and the top; the last two have a row for each count of points.
    flat_rows = [
        "int tip = root_points + ridge_points",
        "int neck = tip + 1",
        "int last_root = steps + per",
        "int last_ridge = root_points + steps",
        "tip; 0; root_points; per",
        "neck; last_root; last_ridge",
        "neck; last_ridge; steps",
        "hard tip; 0; root_points; per; tip",
        "hard neck; last_root; last_ridge; steps; neck"
    ]
    for count in range(10, 17):
        flat_rows.append(f"if eq(per, {count}): " + "; ".join(f"tip + {3 * k}" for k in reversed(range(count))))
        flat_rows.append(f"if eq(per, {count}): " + "; ".join(f"tip + {3 * k + 2}" for k in range(count)))
    flats = shape.faces((2700, 1400), ends_points, numbers, flat_rows, count=sizes["helix"], width=900, map="planar", edges="named")
    helix = shape.weld((3800, 0), turns_faces, ends_faces, flats, edges="named")

    # The shank in rings from its tip: a ridge to a turn, then plain up to the head. The roots, the crests and the neck are sharp.
    profile = shape.formula_profile((2300, 2400), {**sizes.take("r", "minor", "turn", "thread", "neck_y"), "turns": ("int", turns), "length": length}, [
        "bool first = eq(i, 0)",
        "bool last = eq(i, turns - 1)",
        "if first: 0.7 * r; 0",
        "minor; turn * i + 0.15 * turn",
        "r; turn * i + 0.65 * turn",
        "if last: minor; thread + 0.15 * turn",
        "if last: r; neck_y",
        "if last: r; length"
    ], count=turns)
    rings = shape.formula_points((2700, 2400), {}, [
        "angle = 2 * pi * j / m",
        "p.x * cos(angle); p.y; -p.x * sin(angle)"
    ], over=profile, around=10, width=420)
    ringed = shape.part_node("loft", (3200, 2400), {"points": rings, "profile": profile, "around length": sizes["circle"]},
                             ring_points=10, map="around", along="profile", hard_rings="and(gt(i, 0), lt(i, n - 1))", seam_point=2)
    shank = shape.part_node("switch_part", (4200, 0), {"index": style, "option 0": helix, "option 1": ringed}, node=shape.part)

    # The head: hexagon, socket and countersunk are turned with flat caps, the round head ends in a point.
    head_inputs = {"head": ("int", head), "d": diameter, "length": length}
    capped = shape.formula_profile((2700, 3400), head_inputs, [
        "bool hex = eq(head, 0)",
        "bool socket = eq(head, 1)",
        "bool sunk = not(hex + socket)",
        "depth = min(0.45 * d, 0.4 * length)",
        "if hex: 0.9 * d; length",
        "if hex: 0.9 * d; length + 0.55 * d",
        "if hex: 0.76 * d; length + 0.65 * d",
        "if socket: 0.75 * d; length",                        # a round head with a socket in its top
        "if socket: 0.75 * d; length + 0.94 * d",
        "if socket: 0.7 * d; length + d",
        "if socket: 0.42 * d; length + d",
        "if socket: 0.42 * d; length + 0.45 * d",
        "if sunk: 0.52 * d; length - depth",                  # a cone that widens up to a flat top
        "if sunk: 0.92 * d; length",
        "if sunk: 0.92 * d; length + 0.04 * d"
    ])
    capped = shape.lathe((3200, 3400), capped, {"segments": sizes["head_segments"]})
    dome = shape.formula_profile((2700, 3900), {"d": diameter, "length": length},
                                 ["0.88 * d; length", "0.82 * d; length + 0.25 * d", "0.5 * d; length + 0.45 * d"])
    dome_top = shape.formulas((2700, 4300), {"d": diameter, "length": length}, ["y = length + 0.52 * d"], width=300)
    dome = shape.lathe((3200, 3900), dome, {"top y": dome_top["y"]}, segments=12, top="point")
    chosen = shape.part_node("switch_part", (4200, 600), {"index": sizes["heads"], "option 1": capped, "option 2": dome})

    machine_shape_output(
        shape, shank, (5000, 0), (4650, 0),
        id="machine.bolt", display_name="Bolt",
        description="Bolt standing on its tip at the origin, its head up: a shank threaded from the tip along a helix or in "
                    "rings, a ridge to a turn, under a hexagon head, a socket head, a round head or a countersunk head; without a head it is a "
                    "stud. The seat connector is under the head, and a nut's bolt connector joins the nut connector, a "
                    "diameter over the tip.",
        tags=["decoration", "machine", "fastener", "bolt", "size:0.1x0.3"], material_slots=["steel"]
    )
    shape.show_parts(chosen)
    shape.connector((4650, 700), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    for y, name in ((910, "seat"), (1120, "nut")):
        shape.connector((4650, y), name, SIDES["-y"], up=(0.0, 0.0, 1.0), at=("position", sizes[name]))
    shape.from_base_handle(length, "+y")
    for side in ("+x", "-x"):
        shape.handle(diameter, side, kind="line", at=(0.5, 0.3, 0.5))
    return shape


AUTHORS = {"machine.bolt": author_bolt, "machine.crankshaft": author_crankshaft, "machine.pillow_block": author_pillow_block, "machine.bearing": author_bearing,
    "machine.gear": author_gear, "machine.rack": author_rack, "machine.piston": author_piston, "machine.connecting_rod": author_connecting_rod,
    "machine.follower": author_follower, "machine.washer": author_washer, "machine.nut": author_nut,
    "machine.cam": author_cam, "machine.camshaft": author_camshaft, "machine.bevel_gear": author_bevel_gear,
    "machine.pulley": author_pulley, "machine.cylinder": author_cylinder, "machine.spring": author_spring, "machine.worm": author_worm
}
