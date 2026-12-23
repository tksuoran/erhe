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
    shape.link(chosen, shape.mesh, "part")
    shape.link(each.node, shape.mesh, "part")
    shape.unlink(solid, shape.mesh, "part")
    shape.set(shape.mesh, hard_edge_angle=50.0)
    shape.set(shape.mesh_output, name="mesh")
    shape.placed.update({shape.mesh: (2760, 700), shape.mesh_output: (3080, 700)})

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


AUTHORS = {"machine.gear": author_gear}
