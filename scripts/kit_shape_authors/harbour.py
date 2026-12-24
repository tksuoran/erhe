"""Kit harbour."""

from .common import CLEAR_WIDTH, SIDES, Shape_author
from .light import beam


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

    around = {"segments": segments}
    tower = shape.turned((1280, 0), {"foot": radius, "head": sizes["head"], "shaft": sizes["shaft"]},
                         ["foot + (head - foot) * i / (n - 1); shaft * i / (n - 1); 1 - i % 2"], around, node=shape.part, count=sizes["rings"])
    floor = shape.turned((1280, 520), {"head": sizes["head"], "shaft": sizes["shaft"], "height": height, "edge": sizes["edge"], "deck": sizes["deck"]},
                         ["0.98 * head; shaft - 0.02 * height", "edge; shaft - 0.003 * height", "edge; deck"], around, slot=1)
    room = shape.turned((1280, 1040), {"room": sizes["room"], "deck": sizes["deck"], "glass": sizes["glass"], "height": height},
                        ["room; deck - 0.004 * height", "room; glass"], around, slot=2)
    roof = shape.turned((1280, 1560), {"head": sizes["head"], "glass": sizes["glass"], "height": height},
                        ["0.8 * head; glass - 0.004 * height", "0.74 * head; glass + 0.012 * height", "0.2 * head; 0.97 * height"], around, slot=1, top="point")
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
    ring = shape.turned((1280, 3140), {"at": rail["at"], "half": rail["half"], "top": rail["top"]},
                        ["at + 1.5 * half; top - 2 * half", "at + 1.5 * half; top + half", "at - 1.5 * half; top + half", "at - 1.5 * half; top - 2 * half"], around,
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
    shape.base_and_top((1600, 0), height)
    shape.light_frame((1600, 520), "light", at=(("x", sizes["light_x"]), ("y", sizes["light_y"])), type="spot", direction=[1.0, 0.0, 0.0],
                      intensity=4000.0, range=100.0, inner_spot_angle=0.15, outer_spot_angle=0.3)
    shape.detail_count(segments)
    shape.handle(height, "+y", "from_base")
    shape.from_base_handle(radius, "-x", at=(0.5, 0.1, 0.5))
    return shape


def author_crane(editor):
    shape = Shape_author(editor, "Crane")
    shape.image_zoom = 0.28
    form = shape.choice((0, 0), "form", "A derrick or a lattice tower", ("derrick", "tower"))
    height = shape.length((0, 260), "height", "Height of the mast or the tower's head", 1.5, (2.0, 40.0), (1.5, 2.5, 0.25), scale="wall_heights")
    jib = shape.length((0, 680), "jib_length", "Length of the jib", 4.0, (1.0, 20.0), (3.0, 6.0, 0.5), scale="meters")
    heading = shape.input((0, 1100), name="jib_heading", type="float", default=0.0, description="Where the jib points, from +X toward -Z", unit="degrees",
                          min=0.0, max=360.0, derive={"min": 0.0, "max": 345.0, "step": 15.0, "by_default": True})
    rise = shape.input((0, 1520), name="jib_angle", type="float", default=30.0, description="How far the jib rises from level", unit="degrees",
                       min=10.0, max=60.0, derive={"min": 10.0, "max": 60.0, "step": 5.0})
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"form": ("int", form), "height": height, "jib": jib, "heading": heading, "angle": rise}, [
        "int which = form",
        "turn = rad(heading)",
        "lift = rad(angle)",
        "ahead_x = cos(turn)",
        "ahead_z = -sin(turn)",
        "level = cos(lift)",
        "up = sin(lift)",
        "post = clamp(0.035 * height, 0.1, 0.4)",
        "chord = clamp(0.012 * height, 0.05, 0.15)",
        "half = clamp(0.06 * height, 0.35, 1.2)",
        "deck = 0.8 * height",
        "out = select(eq(form, 1), half, 0.7 * post)",
        "pivot_x = out * ahead_x",
        "pivot_y = select(eq(form, 1), deck + 3 * chord, 0.12 * height)",
        "pivot_z = out * ahead_z",
        "tip_x = pivot_x + jib * level * ahead_x",
        "tip_y = pivot_y + jib * up",
        "tip_z = pivot_z + jib * level * ahead_z",
        "tip_reach = sqrt(tip_x * tip_x + tip_z * tip_z)",
        "deck_reach = 1.2 * half * sqrt(2)",
        "least = deck_reach + 1.2 * chord + 0.01",
        "reach_shown = select(eq(form, 1), tip_reach, 1)",
        "least_shown = select(eq(form, 1), least, 0)",
        "vec3 ahead = ahead_x; 0; ahead_z",
        "vec3 pivot = pivot_x; pivot_y; pivot_z",
        "vec3 tip = tip_x; tip_y; tip_z"
    ], width=620)

    def span(position, inputs, start, end, extra=()):
        """A beam's start, direction and length from the rows of its ends, "x; y; z" each."""
        rows = [f"vec3 a = {start}", f"vec3 b = {end}", "vec3 along = b.x - a.x; b.y - a.y; b.z - a.z",
                "length = sqrt(along.x ^ 2 + along.y ^ 2 + along.z ^ 2)", *extra]
        return shape.formulas(position, inputs, rows, width=380)

    def thickness(position, value, factor):
        return shape.formulas(position, {"v": value}, [f"high = {factor} * v / 2", "low = -high"], width=240)

    def beam_of(position, run, size):
        return beam(shape, position, run["a"], {"direction": run["along"], "length": run["length"]}, (size["low"], size["high"]), (size["low"], size["high"]))

    ends = {name: sizes[name] for name in ("tip_x", "tip_y", "tip_z", "pivot_x", "pivot_y", "pivot_z")}

    def hook(position, factor, part):
        x, y = position
        h = shape.formulas((x - 560, y), {"tip_x": sizes["tip_x"], "tip_y": sizes["tip_y"], "tip_z": sizes["tip_z"], "part": part}, [
            f"t = {factor} * part",
            "hook = 0.5 * tip_y",
            "line_x0 = tip_x - 0.2 * t", "line_x1 = tip_x + 0.2 * t",
            "line_z0 = tip_z - 0.2 * t", "line_z1 = tip_z + 0.2 * t",
            "line_top = tip_y - 0.1 * t",
            "x0 = tip_x - 0.6 * t", "x1 = tip_x + 0.6 * t",
            "y0 = hook - 1.6 * t", "y1 = hook + 0.1 * t",
            "z0 = tip_z - 0.35 * t", "z1 = tip_z + 0.35 * t"
        ], width=340)
        line = shape.box((x, y), (h["line_x0"], h["hook"], h["line_z0"]), (h["line_x1"], h["line_top"], h["line_z1"]), map_mode="along", map_axis="y")
        block = shape.box((x, y + 520), (h["x0"], h["y0"], h["z0"]), (h["x1"], h["y1"], h["z1"]))
        return line, block

    # The derrick.
    d = shape.formulas((1100, 0), {"height": height, "post": sizes["post"]}, [
        "p = post",
        "foot = clamp(0.2 * height, 0.6, 3)",
        "mfoot = -foot",
        "a = -0.5 * p", "b = 0.5 * p",
        "ma = -0.45 * p", "mb = 0.45 * p",
        "cross_top = 0.9 * p",
        "mast_top = height - 0.3 * p",
        "c0 = -0.6 * p", "c1 = 0.6 * p",
        "cap_low = height - 0.6 * p",
        "top = height"
    ], width=340)
    sill_x = shape.box((2250, 0), (d["mfoot"], 0.0, d["a"]), (d["foot"], d["p"], d["b"]), node=shape.part, map_mode="along", map_axis="x", slot=1)
    sill_z = shape.box((2250, 520), (d["ma"], 0.0, d["mfoot"]), (d["mb"], d["cross_top"], d["foot"]), map_mode="along", map_axis="z", slot=1)
    mast = shape.box((2250, 1040), (d["a"], d["b"], d["a"]), (d["b"], d["mast_top"], d["b"]), map_mode="along", map_axis="y", slot=1)
    jib_run = span((1100, 1560), ends, "pivot_x; pivot_y; pivot_z", "tip_x; tip_y; tip_z")
    jib_beam = beam_of((2250, 1560), jib_run, thickness((1560, 1560), sizes["post"], "0.7"))
    shape.set(jib_beam, slot=1)
    mast_cap = shape.box((2250, 2080), (d["c0"], d["cap_low"], d["c0"]), (d["c1"], d["top"], d["c1"]))
    line_run = span((1100, 2600), {"mast_top": d["mast_top"], **{name: ends[name] for name in ("tip_x", "tip_y", "tip_z")}}, "0; mast_top; 0", "tip_x; tip_y; tip_z")
    topping = beam_of((2250, 2600), line_run, thickness((1560, 2600), sizes["post"], "0.12"))
    derrick_line, derrick_hook = hook((2250, 3120), "0.5", sizes["post"])

    # The tower.
    integer_4, integer_8 = shape.add("integer", (1900, 4200), value=4), shape.add("integer", (1900, 4720), value=8)
    half, chord, deck = sizes["half"], sizes["chord"], sizes["deck"]
    with shape.for_each((2250, 4200), "Posts", "box", integer_4, a=half, c=chord, deck=deck) as each:
        place = each.formulas([
            "x = (2 * floor(i / 2) - 1) * a", "z = (2 * (i % 2) - 1) * a",
            "x0 = x - 0.5 * c", "x1 = x + 0.5 * c", "z0 = z - 0.5 * c", "z1 = z + 0.5 * c"
        ])
        each.boxes(((place["x0"], 0.0, place["z0"]), (place["x1"], each.inputs["deck"], place["z1"]), {"map_mode": "along", "map_axis": "y"}))
    posts = each.node

    with shape.for_each((2250, 4720), "Bays", "box", integer_8, a=half, c=chord, deck=deck) as each:
        place = each.formulas([
            "k = floor(i / 2)",
            "side = 2 * (i % 2) - 1",
            "bay = deck / 4",
            "low = bay * k",
            "top = low + bay",
            "way = select(eq(k % 2, 0), 1, -1)",
            "slope = way * 0.8 * bay / (2 * a)",
            "ma = -a",
            "x_y0 = top - 1.2 * c", "x_y1 = top - 0.4 * c",
            "x_z0 = side * a - 0.3 * c", "x_z1 = side * a + 0.3 * c",
            "z_y0 = top - 2.1 * c", "z_y1 = top - 1.3 * c",
            "vec3 rising = 0; low + 0.45 * bay; side * a",
            "vec3 sloping = side * a; low + 0.45 * bay; 0",
            "n3 = -0.3 * c", "p3 = 0.3 * c",
            "n2 = -0.2 * c", "p2 = 0.2 * c"
        ], width=420, position=(340, 340))
        rising = shape.part_node("frame", (340, 1500), {"origin": place["rising"], "rise": place["slope"]}, form=4)
        sloping = shape.part_node("frame", (340, 1900), {"origin": place["sloping"], "slope": place["slope"]}, form=3)
        a = each.inputs["a"]
        each.boxes(
            ((place["ma"], place["x_y0"], place["x_z0"]), (a, place["x_y1"], place["x_z1"]), {"map_mode": "along", "map_axis": "x"}),
            ((place["x_z0"], place["z_y0"], place["ma"]), (place["x_z1"], place["z_y1"], a), {"map_mode": "along", "map_axis": "z"}),
            ((place["ma"], place["n3"], place["n2"]), (a, place["p3"], place["p2"]), {"map_mode": "along", "map_axis": "x"}),
            ((place["n2"], place["n3"], place["ma"]), (place["p2"], place["p3"], a), {"map_mode": "along", "map_axis": "z"})
        )
        boxes = [node["id"] for node in shape.nodes() if node["type"] == "box"]
        shape.link(rising, boxes[2], "frame")
        shape.link(sloping, boxes[3], "frame")
    bays = each.node

    t = shape.formulas((1100, 4200), {"height": height, "jib": jib, "a": half, "c": chord, "deck": deck}, [
        "d0 = -1.2 * a", "d1 = 1.2 * a",
        "deck_low = deck - 0.2 * c", "deck_high = deck + 2 * c",
        "mc = -c", "cc = c",
        "head_low = deck + c",
        "top = height",
        "wx0 = -0.1 * jib", "wx1 = 0.02 * jib",
        "wy0 = -4 * c", "wy1 = -0.8 * c",
        "wz0 = -0.7 * a", "wz1 = 0.7 * a",
        "cx0 = 0.35 * jib - 0.2 * a", "cx1 = 0.35 * jib + a",
        "cy0 = -1.2 * c", "cy1 = 0.1 * height",
        "cz0 = 0.5 * a", "cz1 = 1.5 * a"
    ], width=340)
    slew = shape.box((2250, 5240), (t["d0"], t["deck_low"], t["d0"]), (t["d1"], t["deck_high"], t["d1"]))
    head = shape.box((2250, 5760), (t["mc"], t["head_low"], t["mc"]), (t["cc"], t["top"], t["cc"]), map_mode="along", map_axis="y")
    boom_run = span((1100, 5240), ends, "pivot_x; pivot_y; pivot_z", "tip_x; tip_y; tip_z")
    boom = beam_of((2250, 6280), boom_run, thickness((1560, 5240), chord, "2.2"))
    back = {"deck": deck, "c": chord, "jib": jib, "x": sizes["ahead_x"], "z": sizes["ahead_z"]}
    behind = "-(0.35 * jib) * x; deck + 3 * c; -(0.35 * jib) * z"
    counter_run = span((1100, 6000), back, "0.5 * c * x; deck + 3 * c; 0.5 * c * z", behind)
    counter = beam_of((2250, 6800), counter_run, thickness((1560, 6000), chord, "2"))
    turned = shape.part_node("frame", (1870, 7320), {"origin": counter_run["b"], "direction": sizes["ahead"]}, form=1)
    weight = shape.box((2250, 7320), (t["wx0"], t["wy0"], t["wz0"]), (t["wx1"], t["wy1"], t["wz1"]), frame=turned)
    front_run = span((1100, 6800), {"height": height, "c": chord, **{name: ends[name] for name in ("tip_x", "tip_y", "tip_z")}},
                     "0; height - 0.5 * c; 0", "tip_x; tip_y; tip_z")
    pendant = thickness((1560, 6800), chord, "0.3")
    front_pendant = beam_of((2250, 7840), front_run, pendant)
    rear_run = span((1100, 7600), {"height": height, **back}, "0; height - 0.8 * c; 0", "-(0.35 * jib) * x; deck + 3 * c + 0.5 * c; -(0.35 * jib) * z")
    rear_pendant = beam_of((2250, 8360), rear_run, pendant)
    cab = shape.box((2250, 8880), (t["cx0"], t["cy0"], t["cz0"]), (t["cx1"], t["cy1"], t["cz1"]), frame=turned, slot=1)
    tower_line, tower_hook = hook((2250, 9400), "2", chord)

    chosen = shape.add("switch_part", (2750, 1400))
    shape.link(sizes["which"], chosen, "index")
    shape.join_option(chosen, 0, sill_x, sill_z, mast, jib_beam, mast_cap, topping, derrick_line, derrick_hook)
    shape.join_option(chosen, 1, posts, bays, slew, head, boom, counter, weight, front_pendant, rear_pendant, cab, tower_line, tower_hook)

    shape.shape_output(
        (3450, 0), (3100, 0), chosen,
        id="harbour.crane", kit="harbour", display_name="Crane",
        description="Quay crane at its origin. Derrick: a timber mast on two crossed sills with a timber jib from its foot, held "
                    "by a line from the mast's head. Tower: a lattice tower of four bays under a slewing deck with a head, a "
                    "jib, a counter jib with its weight and a timber cab. The jib points at the heading (from +X toward -Z) and "
                    "rises by the angle; a hook hangs from its end on a line.",
        tags=["obstacle", "decoration", "harbour", "crane", "size:4x4.5"], material_slots=["metal", "wood"],
        default_shading="faceted", collision="triangle_mesh"
    )
    shape.check((3450, 700), "combination", "less",
                "the jib's end reaches {a} m from the tower's axis, inside the slewing deck's {b} m; lengthen the jib or lower its angle",
                sizes["reach_shown"], sizes["least_shown"])
    shape.connector((3100, 700), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.from_base_handle(height, "+y", at=((0.0, None), 0.5, (0.0, None)))
    return shape

def author_boat(editor):
    shape = Shape_author(editor, "Boat", part="weld")
    shape.image_zoom = 0.4
    form = shape.choice((0, 0), "form", "Rowboat, skiff or barge", ("rowboat", "skiff", "barge"))
    length = shape.length((0, 420), "length", "Size along X", 4.0, (2.0, 12.0), (3.0, 8.0, 0.5), scale="meters", by_default=True)
    beam = shape.length((0, 840), "beam", "Width amidships", 1.4, (0.8, 4.0), (1.2, 1.8, 0.1), scale="meters")
    sheer = shape.input((0, 1260), name="sheer", type="float", default=0.15, description="How far the gunwale rises toward the ends", unit="ratio",
                        min=0.0, max=0.3, derive={"min": 0.0, "max": 0.3, "step": 0.05})
    thwarts = shape.seeded_int((0, 1680), "thwarts", "Thwarts across the hull", 2, (0, 4), (0, 4))
    heel = shape.input((0, 2100), name="heel", type="float", default=0.0, description="How far the boat lies over toward +Z", unit="degrees",
                       min=0.0, max=25.0, derive={"min": 0.0, "max": 25.0, "step": 5.0, "by_default": True})
    # Pieces saved before this parameter keep their sleepers.
    sleepers = shape.input((0, 2520), name="sleepers", type="int", default=1, labels=["none", "pair"], derive={}, text="unless_default",
                           description="The two sleepers under the hull, or the hull on the ground")
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"form": ("int", form), "length": length, "beam": beam, "sheer": sheer, "sleepers": ("int", sleepers)}, [
        "bool rowboat = eq(form, 0)",
        "bool skiff = eq(form, 1)",
        "bool stem = not(eq(form, 2))",                          # the sides meet at the bow; a barge has a second square end
        "half_beam = beam / 2",
        "depth = select(stem, 0.36, 0.3) * beam",                # of the hull amidships
        "skin = clamp(0.03 * beam, 0.015, 0.05)",                # its thickness
        "lift = 0.25 * sheer * length",
        "chine = select(skiff, 0.82, 0.94)",                     # where a flat bottom ends, in half widths
        "int sleeper_count = 2 * sleepers",
        "sleeper = sleepers * clamp(0.05 * beam, 0.04, 0.1)",    # its height
        "board = 1.5 * skin"
    ], width=560)
    lines = sizes.take("half_beam", "depth", "lift", "chine", rowboat="bool", skiff="bool")

    # The hull's lines: a section at the station u, from 0 at the stern to 1 at the bow, is its keel's and its gunwale's height
    # and its half width at the gunwale.
    station = [
        "ahead = max(2 * u - 1, 0)",
        "astern = max(1 - 2 * u, 0)",
        "keel = depth * select(rowboat, 0.7 * ahead ^ 3 + 0.2 * astern ^ 3, select(skiff, 0.55 * ahead ^ 2, 0.6 * clamp((ahead + astern - 0.7) / 0.3, 0, 1)))",
        "rail = depth + lift * (1.4 * ahead ^ 2 + 0.8 * astern ^ 2)",
        "wide = half_beam * select(rowboat, max(sin(pi * (0.22 + 0.78 * u)), 0) ^ 0.75, select(skiff, max(sin(pi * (0.3 + 0.7 * u)), 0) ^ 0.6, min(1, 0.82 + 2.2 * min(u, 1 - u))))"
    ]

    def across(t, end=""):
        """A point of a section at t, from -1 at the gunwale at -Z over 0 at the keel to 1: its share of the height and of the half width."""
        return [
            f"t{end} = {t}",
            f"up{end} = select(rowboat, abs(t{end}) ^ 2.2, max(2 * abs(t{end}) - 1, 0))",
            f"out{end} = sign(t{end}) * select(rowboat, sin(pi / 2 * abs(t{end})), min(2 * chine * abs(t{end}), chine + (1 - chine) * (2 * abs(t{end}) - 1)))"
        ]

    def inner(wide):
        """The inner skin's half width: less by the skin."""
        return f"{wide} * max(1 - skin / max({wide}, 0.000001), 0.35)"

    # Point q of the 9 of a section, at one of 11 stations.
    grid = ["int st = floor(i / 9)", "int q = i % 9", "u = st / 10"] + station + across("q / 4 - 1")
    outer_point = ["y = keel + (rail - keel) * up", "z = wide * out"]
    ends = "end = skin * (eq(st, 0) - eq(st, 10))"               # the inner skin starts and ends inside the outer one

    # Five points at each: the outer and the inner skin's; the same two for the rim on the gunwale, and the inner one for the rim
    # across an end, which have texture coordinates of their own. The weld makes them two.
    points = shape.formula_points((1300, 0), {"length": length, "skin": sizes["skin"], **lines}, grid + outer_point + [
        ends,
        "x = length * (u - 0.5)",
        "vec3 inside = x + end; y + skin * (1 - up); out * " + inner("wide"),
        "x; y; z", "inside.x; inside.y; inside.z", "x; y; z", "inside.x; inside.y; inside.z", "inside.x; inside.y; inside.z"
    ], count=99, width=900)

    # The texture's length along the keel, outer and inner skin: a band between two stations is as long as its longest strake,
    # measured at right angles to the section. An index has a point q of the station before the one it computes.
    def skin_length(name, lift, wide, next_wide, band):
        """The length of a skin whose keel lies `lift` over the outer one's, with its half width at the two stations and what a band
        measures along X."""
        return [
            f"high0{name} = rail0 - keel0 - {lift}",
            f"high1{name} = rail - keel - {lift}",
            f"wide0{name} = {wide}",
            f"wide1{name} = {next_wide}",
            # Across: how far the point lies from the gunwale at -Z along either section.
            f"far0{name} = select(first, 0, far0{name}) + sqrt((high0{name} * (up - up_l)) ^ 2 + (wide0{name} * (out - out_l)) ^ 2)",
            f"far1{name} = select(first, 0, far1{name}) + sqrt((high1{name} * (up - up_l)) ^ 2 + (wide1{name} * (out - out_l)) ^ 2)",
            # The step to the next station without its part along the section, whose direction is that between the neighbors.
            f"side_y{name} = high0{name} * (up_r - up_l)",
            f"side_z{name} = wide0{name} * (out_r - out_l)",
            f"slip{name} = (far1{name} - far0{name}) / max(sqrt(side_y{name} ^ 2 + side_z{name} ^ 2), 0.000001)",
            f"step_y{name} = keel - keel0 + (high1{name} - high0{name}) * up - slip{name} * side_y{name}",
            f"step_z{name} = (wide1{name} - wide0{name}) * out - slip{name} * side_z{name}",
            f"along{name} = select(first, select(gt(st, 1), along{name} + most{name}, 0), along{name})",
            f"most{name} = max(select(first, 0, most{name}), sqrt(({band}) ^ 2 + step_y{name} ^ 2 + step_z{name} ^ 2))"
        ]
    lengths = shape.formula_profile((1300, 1100), {"length": length, "skin": sizes["skin"], **lines}, [
        "int st = floor(i / 9)",
        "int q = i % 9",
        "bool first = eq(q, 0)",
        "u = st / 10",
        "keel0 = select(first, keel, keel0)",                    # of the station before: keel is a row below
        "rail0 = select(first, rail, rail0)",
        "wide0 = select(first, wide, wide0)"
    ] + station + across("q / 4 - 1") + across("max(q - 1, 0) / 4 - 1", "_l") + across("min(q + 1, 8) / 4 - 1", "_r")
    + skin_length("_o", "0", "wide0", "wide", "length / 10")
    + skin_length("_i", "skin", inner("wide0"), inner("wide"), "length / 10 - skin * (eq(st, 1) + eq(st, 10))") + [
        "if gt(st, 0): along_o; along_i"
    ], count=108)
    shape.widths[lengths] = 900
    last = shape.formula_points((2300, 1700), {}, ["if eq(i, n - 1): p.x; p.y; 0"], over=lengths, width=300)
    bow = shape.part_node("point_at", (2700, 1700), {"points": last}, index=-1)

    # Those of the five points. The outer skin's run toward the stern, so that they are not mirrored. The rim is one strip around
    # the bow, whose sides differ by a whole tile at the stem.
    texture = shape.formula_points((3000, 1100), {"skin": sizes["skin"], "bow": (bow, "x"), **lines}, grid + [
        ends,
        "wide_in = " + inner("wide"),
        "bool first = eq(q, 0)",
        "far_out = select(first, 0, far_out + sqrt(((rail - keel) * (up - last_up)) ^ 2 + (wide * (out - last_out)) ^ 2))",
        "far_in = select(first, 0, far_in + sqrt(((rail - keel - skin) * (up - last_up)) ^ 2 + (wide_in * (out - last_out)) ^ 2))",
        "last_up = up",
        "last_out = out",
        "thick = sqrt(end ^ 2 + (skin * (1 - up)) ^ 2 + ((wide - wide_in) * out) ^ 2)",
        "around = select(first, -p.x, p.x - 2 * bow + 1)",
        "-p.x; far_out; 0",
        "p.y; far_in; 0",
        "around; 0; 0",
        "around; -thick; 0",
        "select(eq(st, 0), thick, -thick) - p.x; far_out; 0"
    ], over=lengths, width=900)

    # The two skins, 8 strakes in 10 bands with the outer one's top strakes as trim, then the rim between them.
    skin = shape.faces((4000, 0), points, sizes.take(skiff="bool", stem="bool"), [
        "bool hull = lt(i, 80)",
        "bool gunwale = and(ge(i, 80), lt(i, 90))",
        "bool stern = ge(i, 90)",
        "bool bow = and(stern, not(stem))",
        "int st = select(hull, floor(i / 8), i - 80)",
        "int q = select(hull, i % 8, i - 90)",
        "bool edge = or(eq(q, 0), eq(q, 7))",
        "bool closed = and(and(skiff, eq(st, 9)), and(gt(q, 1), lt(q, 6)))",   # a flat bottom is one point at the stem
        "int a = 5 * (9 * st + q)",                              # the strake's points at the station, and b, c0 at the next
        "int d = a + 5",
        "int b = a + 45",
        "int c0 = a + 50",
        "if and(hull, not(closed)): slot edge: a; b; c0",
        "if hull: slot edge: a; c0; d",
        "if and(hull, not(closed)): a + 1; c0 + 1; b + 1",
        "if hull: a + 1; d + 1; c0 + 1",
        "int g = 45 * st + 2",                                   # the gunwale at -Z, and h at +Z
        "int h = g + 40",
        "if gunwale: slot 1: g + 45; g; g + 1",
        "if gunwale: slot 1: g + 45; g + 1; g + 46",
        "if gunwale: slot 1: h; h + 45; h + 46",
        "if gunwale: slot 1: h; h + 46; h + 1",
        "int k = 5 * q",                                         # the stern's points, and f the bow's
        "int f = 450 + k",
        "if bow: slot 1: f + 5; f; f + 4",
        "if bow: slot 1: f + 5; f + 4; f + 9",
        "if stern: slot 1: k; k + 5; k + 9",
        "if stern: slot 1: k; k + 9; k + 4",
        "if gunwale: hard g; g + 45",
        "if gunwale: hard g + 1; g + 46",
        "if gunwale: hard h; h + 45",
        "if gunwale: hard h + 1; h + 46",
        "if stern: hard k; k + 5",
        "if stern: hard k + 4; k + 9",
        "if bow: hard f; f + 5",
        "if bow: hard f + 4; f + 9"
    ], count=98, width=560, map="given", edges="named", links={"texture points": texture})
    hull = shape.weld((4700, 0), skin, node=shape.part)

    # A board closes each end inside the hull: nine points of a round section, four of a flat one.
    def end_board(y, u, turned, back):
        at = "n - 1 - i" if turned else "i"
        outline = shape.formula_profile((3000, y), lines, [
            f"u = {u}", *station, f"int k = {at}", *across("select(rowboat, k / 4 - 1, select(lt(k, 2), k / 2 - 1, k / 2 - 0.5))"), "wide * out; keel + (rail - keel) * up"
        ], count=corners["points"])
        shape.widths[outline] = 900
        place = shape.formulas((4000, y), {"length": length, "board": sizes["board"]}, [f"front = length * ({u} - 0.5)", f"back = front {back} board"], width=300)
        return shape.part_node("extrusion", (4400, y), {"outline": outline, "front": place["front"], "back": place["back"]}, axis="x", map_space="piece")

    corners = shape.formulas((2700, 2300), sizes.take(rowboat="bool"), ["int points = select(rowboat, 9, 4)"], width=260)
    transom = end_board(2300, 0.012, False, "+")
    bow_board = end_board(3000, 0.988, True, "-")

    with shape.for_each((4400, 3700), "Thwarts", "box", thwarts, length=length, skin=sizes["skin"], total=("int", thwarts),
                        **lines) as each:
        at = each.formulas(["u = 0.22 + 0.56 * (i + 0.5) / total"] + station + [
            "half = 0.035 * length",
            "left = length * (u - 0.5) - half",
            "right = left + 2 * half",
            "seat = keel + 0.62 * (rail - keel)",
            "under = seat - 0.6 * skin",
            # Into the inner skin at the board's lower face, on the line between the section's points beside it.
            "share = clamp((under - keel - skin) / (rail - keel - skin), 0, 1)",
            "int k = clamp(ceil(4 * share ^ (1 / 2.2)), 1, 4)",
            "between = (share - ((k - 1) / 4) ^ 2.2) / ((k / 4) ^ 2.2 - ((k - 1) / 4) ^ 2.2)",
            "out = select(rowboat, lerp(sin(pi / 8 * (k - 1)), sin(pi / 8 * k), between), chine + (1 - chine) * share)",
            "reach = out * " + inner("wide") + " + 0.4 * skin",
            "far_side = -reach"
        ], width=900)
        shape.box((1500, 340), (at["left"], at["under"], at["far_side"]), (at["right"], at["seat"], at["reach"]), node=each.part, map_mode="along", map_axis="z")
        shape.placed[each.output] = (1840, 340)
    benches = each.node

    # Heeled about the keel line, then lifted until the lowest point lies on the sleepers or the ground.
    low = shape.formula_points((1300, 4400), {"heel": heel, **lines}, grid + outer_point + [
        "height = y * cos(rad(heel)) - z * sin(rad(heel))",
        "lowest = min(lowest, height)",
        "aft = select(eq(st, 3), min(select(eq(q, 0), height, aft), height), aft)",       # over the sleepers' stations
        "fore = select(eq(st, 7), min(select(eq(q, 0), height, fore), height), fore)",
        "if eq(i, n - 1): lowest; aft; fore"
    ], count=99, width=900)
    lows = shape.part_node("point_at", (2300, 4400), {"points": low}, index=-1)
    stand = shape.formulas((2700, 4400), {"heel": heel, "sleeper": sizes["sleeper"], "lowest": (lows, "x"), "aft": (lows, "y"), "fore": (lows, "z")}, [
        "lift = sleeper - lowest",
        "vec3 at = 0; lift; 0",
        "vec3 turn = heel; 0; 0",
        "aft_top = lift + aft",
        "fore_top = lift + fore"
    ], width=320)
    lying = shape.part_node("transform_part", (5100, 0), {"in": hull, "translation": stand["at"], "rotation": stand["turn"]})
    for part in (transom, bow_board, benches):
        shape.link(part, lying, "in")

    with shape.for_each((4400, 4400), "Sleepers", "box", sizes["sleeper_count"], length=length, beam=beam, **stand.take("aft_top", "fore_top")) as each:
        at = each.formulas([
            "x = length * (0.4 * i - 0.2)",
            "left = x - 0.02 * length",
            "right = x + 0.02 * length",
            "top = select(i, fore_top, aft_top)",
            "half = 0.42 * beam",
            "far_side = -half"
        ])
        shape.box((900, 340), (at["left"], 0.0, at["far_side"]), (at["right"], at["top"], at["half"]), node=each.part, map_mode="along", map_axis="z")
        shape.placed[each.output] = (1240, 340)

    shape.shape_output(
        (5900, 0), (5500, 0), lying,
        id="harbour.boat", kit="harbour", display_name="Boat",
        description="Open boat along X, its bow toward +X, on two sleepers or on the ground: a hull of two skins under a gunwale and a top "
                    "strake of slot trim, with thwarts across it. Rowboat: a round hull with a transom and a pointed bow. "
                    "Skiff: a flat bottom under flared sides. Barge: a flat bottom with raked square ends. The sheer lifts the "
                    "ends, and the heel lays the boat over toward +Z.",
        tags=["obstacle", "decoration", "harbour", "boat", "size:4x1.4"], material_slots=["wood", "trim"], default_shading="smooth",
        collision="triangle_mesh", origin_rule="bounds_contain_origin"
    )
    shape.show_parts(each.node)
    shape.connector((5500, 700), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    for side in ("+x", "-x"):
        shape.handle(length, side)
    for side in ("+z", "-z"):
        shape.handle(beam, side, "proportional", at=(0.7, 0.6, 0.5))
    return shape


AUTHORS = {"harbour.boat": author_boat, "harbour.crane": author_crane, "harbour.quay_wall": author_quay_wall, "harbour.lighthouse": author_lighthouse}
