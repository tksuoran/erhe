"""Kit harbour."""

from .common import CLEAR_WIDTH, SIDES, Shape_author


def author_quay_wall(editor):
    shape = Shape_author(editor, "Quay wall", part="extrusion")
    shape.image_zoom = 0.38
    length = shape.length((0, 0), "length", "Size along X", 2.0, (1.0, 32.0), (2.0, 6.0, 1.0))
    height = shape.length((0, 420), "height", "Height of the walking surface", 1.0, (0.5, 16.0), (0.5, 1.25, 0.25), scale="wall_heights")
    thickness = shape.length((0, 840), "thickness", "Size of the top along Z; the agent fixes the least", 1.0, (1.0, 8.0), (1.0, 2.0, 0.5))
    batter = shape.input((0, 1260), name="batter", type="float", default=5.0, description="How far the water face leans from upright", unit="degrees",
                         min=0.0, max=10.0, derive={"min": 0.0, "max": 10.0, "step": 2.5})
    fenders = shape.input((0, 1680), name="fenders", type="int", default=2, description="Timber fenders on the water face", unit="count",
                          min=0, max=4, derive={"min": 1, "max": 3})
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"length": length, "height": height, "thickness": thickness, "batter": batter, "fenders": fenders}, [
        "left = -length / 2",
        "right = length / 2",
        "half_top = thickness / 2",
        "slope = tan(rad(batter))",
        "coping = min(0.15, 0.2 * height)",
        "plinth = clamp(0.1 * height, 0.08, 0.3)",
        "kerb = min(0.15, 0.24 * half_top)",
        "foot = half_top + height * slope",       # z of the water face at the base
        "int collision = select(or(batter, fenders), 1, 3)"  # an upright face without fenders is a box, else a triangle mesh
    ])
    # The wall and the coping seen from +X, as (z, y): along the base to the land face, up it, over the coping's overhang and back
    # under it to the water face.
    outline = shape.formula_profile(
        (900, 0), {"half_top": sizes["half_top"], "height": height, "coping": sizes["coping"], "slope": sizes["slope"], "foot": sizes["foot"]},
        ["foot; 0", "-half_top; 0", "-half_top; height - coping", "-half_top; height", "half_top + coping * slope; height",
         "half_top + 0.06; height", "half_top + 0.06; height - coping", "half_top + coping * slope; height - coping"]
    )
    wall = shape.part_node("extrusion", (1280, 0), {"outline": outline, "front": sizes["right"], "back": sizes["left"]}, node=shape.part,
                           axis="x", map="along", pieces=[[0, 1, 2, 7], [7, 2, 3, 4], [6, 7, 4, 5]])

    edges = shape.formulas((900, 560), {"height": height, "half_top": sizes["half_top"], "kerb": sizes["kerb"], "foot": sizes["foot"]}, [
        "plinth_back = half_top - 0.05",
        "plinth_front = foot + 0.06",
        "kerb_low = height - 0.01",
        "kerb_high = height + min(0.12, 0.8 * kerb)",
        "kerb_back = half_top - kerb",
        "kerb_front = half_top + 0.03",
        "clear = 2 * half_top - kerb"             # between the land face and the kerb
    ], width=340)
    footing = shape.box((1280, 560), (sizes["left"], 0.0, edges["plinth_back"]), (sizes["right"], sizes["plinth"], edges["plinth_front"]))
    timber = shape.box((1280, 1120), (sizes["left"], edges["kerb_low"], edges["kerb_back"]), (sizes["right"], edges["kerb_high"], edges["kerb_front"]),
                       map_mode="along", map_axis="x", slot=1)

    # The fenders lean with the water face, from over the plinth to under the coping, in the middles of equal shares of the length.
    fender_sizes = shape.formulas(
        (340, 1680),
        {"length": length, "height": height, "fenders": fenders, "slope": sizes["slope"], "coping": sizes["coping"], "plinth": sizes["plinth"], "foot": sizes["foot"]}, [
            "share = length / max(fenders, 1)",
            "middle = (share - length) / 2",      # of the first one
            "half = min(0.08, 0.05 * length)",
            "low_x = middle - half",
            "high_x = middle + half",
            "low_y = 0.6 * plinth",
            "high_y = height - 1.3 * coping",
            "lean = -slope",
            "vec3 foot_line = 0; 0; foot",
            "vec3 spacing = share; 0; 0"
        ]
    )
    leaning = shape.part_node("frame", (900, 1980), {"origin": fender_sizes["foot_line"], "lean z": fender_sizes["lean"]}, form=2)
    step = shape.part_node("frame", (900, 2420), {"origin": fender_sizes["spacing"]})
    fender = shape.box((1280, 1680), (fender_sizes["low_x"], fender_sizes["low_y"], -0.02), (fender_sizes["high_x"], fender_sizes["high_y"], 0.13),
                       map_mode="along", map_axis="y", map_space="piece", slot=1)
    shape.link(leaning, fender, "frame")
    shape.link(leaning, fender, "texture frame")
    row = shape.part_node("repeat_part", (1600, 1680), {"in": fender, "count": fenders, "step": step})

    output = shape.shape_output(
        (2240, 0), (1920, 0), wall,
        id="harbour.quay_wall", kit="harbour", display_name="Quay wall",
        description="Quay segment along X, walkable on top: a stone wall upright toward the land (-Z) and battered toward the "
                    "water (+Z), where its foot stands out by the batter, on a plinth under a coping. A timber kerb runs along "
                    "the water's edge and timber fenders lean on the water face. The origin is under the middle of the top.",
        tags=["walkable", "quay", "harbour", "wall", "tiles", "size:2x1x3"], material_slots=["stone", "wood"],
        collision="triangle_mesh", origin_rule="base_contains_origin", mirror_planes=["x"]
    )
    shape.show_parts(footing, timber, row)
    shape.link(sizes["collision"], output, "collision")

    shape.placed.update({shape.mesh: (2240, 700), shape.mesh_output: (2560, 700)})
    for i, (name, side, reach) in enumerate((("start", "-x", sizes["left"]), ("end", "+x", sizes["right"]), ("base", "-y", None), ("top", "+y", None))):
        connector = shape.connector((1600, 210 * i), name, SIDES[side], up=(0.0, 0.0, 1.0) if side[1] == "y" else (0.0, 1.0, 0.0))
        if reach is not None:
            shape.link(reach, connector, "x")
        if name != "base":
            shape.link(height, connector, "y")
    shape.handle(length, "+x")
    shape.handle(length, "-x")
    shape.handle(height, "+y", "from_base", kind="line", at=(0.5, 0.5, (0.0, None)))
    shape.handle(thickness, "+z", kind="line", at=(0.5, 0.95, 0.5))
    shape.handle(thickness, "-z", kind="line", at=(0.5, 0.95, 0.5))
    shape.check((1920, 700), "walkability", "less", "the top's clear width {a} m is narrower than the agent's {b} m", edges["clear"], (shape.add("agent", (1600, 1120)), CLEAR_WIDTH))
    return shape


def author_lighthouse(editor):
    shape = Shape_author(editor, "Lighthouse", part="lathe")
    shape.image_zoom = 0.4
    height = shape.length((0, 0), "height", "Size along Y", 4.0, (6.0, 60.0), (3.0, 5.0, 0.5), scale="wall_heights")
    radius = shape.length((0, 420), "base_radius", "Radius of the tower's foot", 2.0, (1.0, 10.0), (1.5, 2.5, 0.25))
    taper = shape.input((0, 840), name="taper", type="float", default=0.7, description="The radius under the gallery in base radii", unit="ratio",
                        min=0.5, max=0.9, derive={"min": 0.5, "max": 0.9, "step": 0.05})
    bands = shape.seeded_int((0, 1260), "bands", "Bands of trim around the tower", 3, (1, 6), (1, 6))
    gallery = shape.choice((0, 1680), "gallery", "The gallery alone, or with a rail", ("none", "rail"), default=1)
    shape.seed((-300, 0))
    segments = shape.seeded_int((0, 2100), "segments", "Points around the tower", 12, (8, 24))

    sizes = shape.formulas((340, 0), {"height": height, "foot": radius, "taper": taper, "bands": bands}, [
        "head = taper * foot",                    # the radius under the gallery
        "shaft = 0.76 * height",                  # the height there
        "int rings = 2 * bands + 2",              # a stripe of wall and a band of trim in turn, and a stripe
        "deck = 0.772 * height",
        "edge = 1.35 * head",
        "room = 0.62 * head",                     # the radius of the lantern room
        "glass = 0.9 * height",                   # its top
        "light_x = room + max(0.15, 0.12 * head)",
        "light_y = (deck + glass) / 2",
        "door_back = 0.8 * foot",
        "door_front = foot + 0.06",
        "door_top = min(2.2, 0.12 * height)"
    ])

    def turned(y, inputs, rows, node=None, count=None, **parameters):
        profile = shape.formula_profile((900, y), inputs, rows, count=count)
        return shape.part_node("lathe", (1280, y), {"profile": profile, "segments": segments}, node=node, **parameters)

    tower = turned(0, {"foot": radius, "head": sizes["head"], "shaft": sizes["shaft"]},
                   ["foot + (head - foot) * i / (n - 1); shaft * i / (n - 1); 1 - i % 2"], node=shape.part, count=sizes["rings"])
    floor = turned(520, {"head": sizes["head"], "shaft": sizes["shaft"], "height": height, "edge": sizes["edge"], "deck": sizes["deck"]},
                   ["0.98 * head; shaft - 0.02 * height", "edge; shaft - 0.003 * height", "edge; deck"], slot=1)
    room = turned(1040, {"room": sizes["room"], "deck": sizes["deck"], "glass": sizes["glass"], "height": height},
                  ["room; deck - 0.004 * height", "room; glass"], slot=2)
    roof = turned(1560, {"head": sizes["head"], "glass": sizes["glass"], "height": height},
                  ["0.8 * head; glass - 0.004 * height", "0.74 * head; glass + 0.012 * height", "0.2 * head; 0.97 * height"], slot=1, top="point")
    shape.link(height, roof, "top y")
    door = shape.box((1280, 2120), (sizes["door_back"], 0.02, -0.5), (sizes["door_front"], sizes["door_top"], 0.5), slot=1)

    # A post at every point of the gallery under a rail.
    rail = shape.formulas((340, 1260), {"height": height, "head": sizes["head"], "edge": sizes["edge"], "deck": sizes["deck"]}, [
        "at = edge - 0.06 * head",
        "half = clamp(0.03 * head, 0.02, 0.06)",  # of a post
        "foot = deck - 0.002 * height",
        "top = deck + clamp(0.04 * height, 0.7, 1.2)"
    ])
    with shape.for_each((1280, 2680), "Posts", "box", segments, at=("float", rail["at"]), half=("float", rail["half"]), foot=("float", rail["foot"]), top=("float", rail["top"])) as each:
        place = shape.formulas((340, 340), {"i": each.i, "n": each.n, "at": each.inputs["at"], "half": each.inputs["half"]}, [
            "turn = 2 * pi * i / n",
            "x = at * cos(turn)",
            "z = -at * sin(turn)",
            "low_x = x - half",
            "low_z = z - half",
            "high_x = x + half",
            "high_z = z + half"
        ])
        shape.part_node("box", (900, 340), {"low x": place["low_x"], "low y": each.inputs["foot"], "low z": place["low_z"], "high x": place["high_x"],
                                            "high y": each.inputs["top"], "high z": place["high_z"]}, node=each.part, map_mode="along", map_axis="y", slot=1)
        shape.placed[each.output] = (1240, 340)
    ring = turned(3140, {"at": rail["at"], "half": rail["half"], "top": rail["top"]},
                  ["at + 1.5 * half; top - 2 * half", "at + 1.5 * half; top + half", "at - 1.5 * half; top + half", "at - 1.5 * half; top - 2 * half"],
                  slot=1, bottom="loop", top="loop")
    railing = shape.part_node("switch_part", (1600, 2680), {"index": gallery, "option 1": each.node})
    shape.link(ring, railing, "option 1")

    shape.shape_output(
        (2280, 0), (1940, 0), tower,
        id="harbour.lighthouse", kit="harbour", display_name="Lighthouse",
        description="Lighthouse at its origin: a tapering tower in stripes of wall and bands of trim, with a door toward +X, "
                    "under a gallery (with or without a rail) around a glowing lantern room (slot glow) under a pointed roof. "
                    "It carries one spot light beside the lantern room, shining level toward +X.",
        tags=["obstacle", "landmark", "harbour", "lighthouse", "light", "size:4x12"], material_slots=["wall", "trim", "glow"],
        default_shading="smooth", collision="triangle_mesh", mirror_planes=["z"]
    )
    shape.show_parts(floor, railing, room, roof, door)
    shape.placed.update({shape.mesh: (2280, 760), shape.mesh_output: (2600, 760)})
    shape.base_and_top((1600, 0), height)
    shape.light_frame((1600, 520), "light", at=(("x", sizes["light_x"]), ("y", sizes["light_y"])), type="spot", direction=[1.0, 0.0, 0.0],
                      intensity=4000.0, range=100.0, inner_spot_angle=0.15, outer_spot_angle=0.3)
    shape.detail_count(segments)
    shape.handle(height, "+y", "from_base")
    shape.from_base_handle(radius, "-x", at=(0.5, 0.1, 0.5))
    return shape


AUTHORS = {"harbour.quay_wall": author_quay_wall, "harbour.lighthouse": author_lighthouse}
