"""Kit machine."""

from .common import SIDES, Shape_author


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
        return shape.part_node("lathe", (1280, y), {"profile": shape.formula_profile((900, y), inputs, rows), "segments": sizes["segments"]}, node=node,
                               bottom="loop", top="loop")

    def take(*names):
        return {name: width if name == "width" else sizes[name] for name in names}

    solid = turned(0, take("hole", "root", "hub", "top", "width"), ["hole; 0", "root; 0", "root; width", "hub; width", "hub; top", "hole; top"], node=shape.part)
    web = turned(560, take("hole", "root", "hub", "rim", "top", "width"), [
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


def turned(shape, position, links, node=None, slot=0, **parameters):
    return shape.part_node("lathe", position, links, node=node, slot=slot, **parameters)


def ring(shape, position, profile, segments, node=None, slot=0, **links):
    return turned(shape, position, {"profile": profile, **links}, node=node, slot=slot, segments=segments, bottom="loop", top="loop")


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
    body = turned(shape, (1280, 0), {"profile": crown}, node=shape.part, segments=16, phase="side")
    pins = shape.formula_profile((900, 900), {name: sizes[name] for name in ("pin", "pin_low", "pin_high")}, ["pin; pin_low", "pin; pin_high"])
    place = shape.part_node("frame", (900, 1160), {"origin": sizes["pin_at"], "direction": sizes["along"]}, form=5)
    wrist = turned(shape, (1280, 900), {"frame": place, "profile": pins}, slot=1, segments=8)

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
        "small_bore = min(small / 2, 0.1 * length)",
        "big_bore = min(big / 2, 0.16 * length)",
        "small_hole = small_bore / cos(pi / 12)",    # the holes' corners
        "big_hole = big_bore / cos(pi / 16)",
        "small_outer = 1.8 * small_bore",
        "big_outer = 1.6 * big_bore",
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
        "f1 = half - big_outer * select(gt(reach, 0), reach, 0.9)",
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
        ends.append(ring(shape, (1280, y), profile, segments, node=shape.part if n == 0 else None, frame=place))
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

    def turned_part(position, inputs, rows, node=None, slot=0, **parameters):
        profile = shape.formula_profile((position[0] - 380, position[1]), inputs, rows)
        return turned(shape, position, {"profile": profile, **parameters.pop("links", {})}, node=node, slot=slot, **parameters)

    d = {"d": diameter}
    place = shape.part_node("frame", (900, -340), {"origin": sizes["axle_at"], "direction": sizes["along"]}, form=5)
    roller = turned_part((1700, 0), d, ["d; -0.4 * d", "d; 0.4 * d"], node=shape.part, segments=12, phase="side", links={"frame": place})
    axle = turned_part((1700, 520), d, ["0.2 * d; -0.7 * d", "0.2 * d; 0.7 * d"], slot=1, segments=8, links={"frame": place})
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
    flange = turned_part((1700, 2080), {"d": diameter, "head": sizes["head"]}, ["0.85 * d; head", "0.85 * d; head + 0.3 * d"], segments=10, phase="side")
    flat = turned_part((1700, 2600), d, ["1.5 * d; 0", "1.5 * d; 0.3 * d"], segments=12, phase="side")
    # A wedge whose edge, a narrow land around the origin, lies along Z on the ground; the land's first point is underneath.
    outline = shape.formula_profile((900, 3120), d, ["-0.05 * d; 0", "0.05 * d; 0", "0.6 * d; 1.5 * d", "-0.6 * d; 1.5 * d"])
    ends = shape.formulas((900, 3380), d, ["front = 0.6 * d", "back = -front"], width=240)
    knife = shape.part_node("extrusion", (1700, 3120), {"outline": outline, "front": ends["front"], "back": ends["back"]}, axis="z")

    head = shape.part_node("switch_part", (2100, 0), {"index": form, "option 0": knife, "option 1": roller, "option 2": flat})
    shape.join_option(head, 1, axle, *plates, flange)
    rod = turned_part((1700, 3640), {"d": diameter, "head": sizes["head"], "top": sizes["top"]}, ["0.5 * d; head", "0.5 * d; top"], segments=10)
    # The sleeve's bore lies a little inside the stem, so the sleeve holds it.
    sleeve = turned_part((1700, 4160), {"d": diameter, "head": sizes["head"], "stem": stem},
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
    pulley = ring(shape, (1280, 0), outer, 24, node=shape.part)
    disc = shape.formula_profile((900, 1300), {**{name: sprocket[name] for name in ("bore", "root", "hub", "plate")}, "width": width},
                                 ["bore; 0", "root; 0", "root; plate", "hub; plate", "hub; width", "bore; width"])
    hub = turned(shape, (1280, 1300), {"profile": disc, "segments": sprocket["segments"]}, bottom="loop", top="loop")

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
    sleeve = ring(shape, (1280, 0), liner, 16, node=shape.part, slot=1)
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
    jacket = ring(shape, (1280, 500), rim, 16)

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
    housing = ring(shape, (1280, 260), housing_rows, 16, frame=turned_back)
    bush_rows = shape.formula_profile((900, 700), {"bush_in": sizes["bush_in"], "bush_out": sizes["bush_out"], "depth": depth},
                                      ring_rows("bush_in", "bush_out", "0", "depth"))
    bush = ring(shape, (1280, 700), bush_rows, 12, slot=1, frame=turned_back)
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
        races.append(ring(shape, (1280, 440 * n), rows, 16, node=shape.part if n == 0 else None, slot=slot))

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

AUTHORS = {"machine.crankshaft": author_crankshaft, "machine.pillow_block": author_pillow_block, "machine.bearing": author_bearing, 
    "machine.gear": author_gear, "machine.rack": author_rack, "machine.piston": author_piston, "machine.connecting_rod": author_connecting_rod,
    "machine.follower": author_follower, "machine.pulley": author_pulley, "machine.cylinder": author_cylinder
}
