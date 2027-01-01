"""Kit prop."""

from .common import SIDES, Shape_author, drawn


def author_crate(editor):
    shape = Shape_author(editor, "Crate")
    shape.image_zoom = 0.38
    width, height, depth = (
        shape.length((0, y), name, text, 0.75, (0.3, 4.0), (0.5, 1.25, 0.25), by_default=True)
        for name, text, y in (("width", "Size along X", 0), ("height", "Size along Y; an open lid stands over it", 420), ("depth", "Size along Z", 840))
    )
    slats = shape.seeded_int((0, 1260), "slats", "Slats on a side and planks in the lid", 3, (2, 5), (2, 5))
    lid = shape.choice((0, 1680), "lid", "The lid lies on the crate, stands open, or is left out", ("closed", "open", "none"))
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"width": width, "height": height, "depth": depth, "slats": slats, "lid": ("int", lid)}, [
        "hw = width / 2",
        "hd = depth / 2",
        "least = min(min(width, depth), height)",
        "post = clamp(0.1 * least, 0.03, 0.09)",  # a corner post's width and depth
        "plank = clamp(0.03 * least, 0.012, 0.03)",
        "lip = 0.3 * post",  # how far the posts stand out of the slats
        "skid = clamp(0.07 * height, 0.02, 0.07)",
        "rim = select(eq(lid, 2), height, height - 2 * plank)",
        "top = select(eq(lid, 1), rim, height)",  # where another piece stands
        "skid_x = 0.55 * hw",
        "inset = lip + 0.5 * plank",
        "low = skid + plank",                     # of the slats
        "pitch = (rim - 0.5 * plank - low) / slats",
        "gap = clamp(0.12 * pitch, 0.006, 0.025)",
        "end_x = hw - 0.5 * post",
        "end_z = hd - 0.5 * post",
        "z_out = hd - lip",
        "z_in = z_out - plank",
        "x_out = hw - lip",
        "x_in = x_out - plank",
        "int collision = select(eq(lid, 1), 0, 3)",  # an open lid stands over the box
        "int planks = slats * (1 - eq(lid, 2))",
        "int battens = 2 * (1 - eq(lid, 2))",
        "lid_turn = -70 * eq(lid, 1)",            # degrees about X
        "vec3 lid_at = 0; rim; 2 * plank * eq(lid, 1) - hd",
        "vec3 turn = lid_turn; 0; 0"
    ])

    skids = shape.formulas((900, 560), {name: sizes[name] for name in ("skid_x", "post", "z_out", "hw", "hd", "inset", "skid", "plank")}, [
        "right_low = skid_x - post / 2",
        "right_high = skid_x + post / 2",
        "left_low = -right_high",
        "left_high = -right_low",
        "back = -z_out",
        "floor_x = hw - inset",
        "floor_z = hd - inset",
        "floor_left = -floor_x",
        "floor_back = -floor_z",
        "floor_low = skid - 0.1 * plank",
        "floor_high = skid + plank"
    ], width=340)
    shape.part_node("box", (1280, 0), {"low x": skids["left_low"], "low z": skids["back"], "high x": skids["left_high"], "high y": sizes["skid"], "high z": sizes["z_out"]},
                    node=shape.part, map_mode="along", map_axis="z")
    right_skid = shape.box((1280, 460), (skids["right_low"], 0.0, skids["back"]), (skids["right_high"], sizes["skid"], sizes["z_out"]), map_mode="along", map_axis="z")
    floor = shape.box((1280, 920), (skids["floor_left"], skids["floor_low"], skids["floor_back"]), (skids["floor_x"], skids["floor_high"], skids["floor_z"]))

    with shape.for_each((1280, 1380), "Posts", "box", shape.add("integer", (900, 1380), value=4), hw=("float", sizes["hw"]), hd=("float", sizes["hd"]), post=("float", sizes["post"]),
                        skid=("float", sizes["skid"]), rim=("float", sizes["rim"])) as each:
        place = shape.formulas((340, 340), {"i": each.i, "hw": each.inputs["hw"], "hd": each.inputs["hd"], "post": each.inputs["post"], "skid": each.inputs["skid"]}, [
            "side_x = 2 * floor(i / 2) - 1",
            "side_z = 2 * (i % 2) - 1",
            "x0 = side_x * (hw - post)",
            "x1 = side_x * hw",
            "z0 = side_z * (hd - post)",
            "z1 = side_z * hd",
            "low_x = min(x0, x1)",
            "low_y = skid / 2",
            "low_z = min(z0, z1)",
            "high_x = max(x0, x1)",
            "high_z = max(z0, z1)"
        ])
        shape.part_node("box", (900, 340), {"low x": place["low_x"], "low y": place["low_y"], "low z": place["low_z"], "high x": place["high_x"],
                                            "high y": each.inputs["rim"], "high z": place["high_z"]}, node=each.part, map_mode="along", map_axis="y")
        shape.placed[each.output] = (1240, 340)
    posts = each.node

    names = ("low", "pitch", "gap", "end_x", "end_z", "z_in", "z_out", "x_in", "x_out")
    with shape.for_each((1280, 1840), "Slats", "box", slats, **{name: ("float", sizes[name]) for name in names}) as each:
        row = shape.formulas((340, 0), {"i": each.i, **{name: each.inputs[name] for name in names}}, [
            "y0 = low + pitch * i + gap / 2",
            "y1 = low + pitch * (i + 1) - gap / 2",
            "left = -end_x",
            "back = -end_z",
            "far_low = -z_out",
            "far_high = -z_in",
            "left_low = -x_out",
            "left_high = -x_in"
        ], width=340)
        boxes = (  # the two of -Z and -X, then those of +Z and +X
            (row["left"], row["far_low"], each.inputs["end_x"], row["far_high"], "x"),
            (row["left_low"], row["back"], row["left_high"], each.inputs["end_z"], "z"),
            (row["left"], each.inputs["z_in"], each.inputs["end_x"], each.inputs["z_out"], "x"),
            (each.inputs["x_in"], row["back"], each.inputs["x_out"], each.inputs["end_z"], "z")
        )
        for n, (low_x, low_z, high_x, high_z, axis) in enumerate(boxes):
            box = shape.part_node("box", (900, 460 * n), {"low x": low_x, "low y": row["y0"], "low z": low_z, "high x": high_x, "high y": row["y1"], "high z": high_z},
                                  node=each.part if n == 0 else None, map_mode="along", map_axis=axis)
            if n > 0:
                shape.link(box, each.output, "part")
        shape.placed[each.output] = (1240, 690)
    side_slats = each.node

    with shape.for_each((900, 2300), "Lid planks", "box", sizes["planks"], slats=("int", slats), **{name: ("float", sizes[name]) for name in ("hw", "hd", "plank", "lip")}) as each:
        row = shape.formulas((340, 340), {"i": each.i, "slats": ("int", each.inputs["slats"]), "hw": each.inputs["hw"], "hd": each.inputs["hd"], "lip": each.inputs["lip"]}, [
            "pitch = 2 * hd / max(slats, 1)",
            "gap = clamp(0.1 * pitch, 0.006, 0.02)",
            "half = hw - 0.25 * lip",
            "left = -half",
            "z0 = pitch * i + gap / 2",
            "z1 = pitch * (i + 1) - gap / 2"
        ], width=340)
        shape.part_node("box", (900, 340), {"low x": row["left"], "low z": row["z0"], "high x": row["half"], "high y": each.inputs["plank"], "high z": row["z1"]},
                        node=each.part, map_mode="along", map_axis="x")
        shape.placed[each.output] = (1240, 340)
    planks = each.node
    with shape.for_each((900, 2760), "Lid battens", "box", sizes["battens"], **{name: ("float", sizes[name]) for name in ("skid_x", "post", "plank", "lip", "hd")}) as each:
        row = shape.formulas((340, 340), {"i": each.i, **{name: each.inputs[name] for name in ("skid_x", "post", "plank", "lip", "hd")}}, [
            "x = (2 * i - 1) * skid_x",
            "low_x = x - post / 2",
            "high_x = x + post / 2",
            "low_y = 0.8 * plank",
            "high_y = 2 * plank",
            "high_z = 2 * hd - lip"
        ], width=340)
        shape.part_node("box", (900, 340), {"low x": row["low_x"], "low y": row["low_y"], "low z": each.inputs["lip"], "high x": row["high_x"],
                                            "high y": row["high_y"], "high z": row["high_z"]}, node=each.part, map_mode="along", map_axis="z")
        shape.placed[each.output] = (1240, 340)
    lid_part = shape.part_node("transform_part", (1600, 2300), {"in": planks, "translation": sizes["lid_at"], "rotation": sizes["turn"]})
    shape.link(each.node, lid_part, "in")

    output = shape.shape_output(
        (2280, 0), (1940, 0), shape.part,
        id="prop.crate", kit="prop", display_name="Crate",
        description="Slatted wooden crate at its origin: slats on the four sides between corner posts that stand out of them, a "
                    "floor on two skids, and a lid of planks along X under two battens. The lid lies on the crate, stands open "
                    "on its back edge (-Z), or is left out. Crates stack base on top.",
        tags=["obstacle", "decoration", "prop", "crate", "stack", "size:0.75x0.75"], material_slots=["wood"],
        collision="convex_hull", mirror_planes=["x"]
    )
    shape.show_parts(right_skid, floor, posts, side_slats, lid_part)
    shape.link(sizes["collision"], output, "collision")
    shape.base_and_top((1600, 0), sizes["top"])
    on_box = (0.5, (0.5, height), 0.5)  # an open lid stands over the box
    for parameter, side in ((width, "+x"), (width, "-x"), (depth, "+z"), (depth, "-z")):
        shape.handle(parameter, side, at=on_box)
    shape.from_base_handle(height, "+y", at=(1.0, 0.5, 1.0))
    return shape


# The profile of each form of the pot, from its foot over its rim down into its hollow: (radius in half widths, height in heights);
# m is the rim's radius of a jar, an amphora and an urn.
POT_FORMS = (
    ("jar", [("0.5", "0"), ("0.8", "0.12"), ("1", "0.42"), ("0.96", "0.62"), ("0.9 * m", "0.86"), ("0.9 * m", "0.93"), ("m", "0.96"), ("m", "1"),
             ("m - 0.1", "1"), ("m - 0.1", "0.6")]),
    ("amphora", [("0.26", "0"), ("0.26", "0.03"), ("0.2", "0.07"), ("0.72", "0.3"), ("1", "0.52"), ("0.86", "0.68"), ("0.6 * m", "0.8"),
                 ("0.6 * m", "0.92"), ("m", "0.96"), ("m", "1"), ("0.6 * m - 0.07", "1"), ("0.6 * m - 0.07", "0.72")]),
    ("urn", [("0.5", "0"), ("0.5", "0.05"), ("0.24", "0.1"), ("0.24", "0.18"), ("0.72", "0.32"), ("1", "0.52"), ("1", "0.62"),
             ("0.9 * m", "0.84"), ("0.9 * m", "0.93"), ("m", "0.95"), ("m", "1"), ("m - 0.1", "1"), ("m - 0.1", "0.62")]),
    ("bowl", [("0.35", "0"), ("0.4", "0.06"), ("0.8", "0.3"), ("0.98", "0.65"), ("1", "1"), ("0.9", "1"), ("0.86", "0.65"), ("0.66", "0.32"),
              ("0.3", "0.14")]),
    ("planter", [("0.7", "0"), ("0.9", "0.78"), ("1", "0.78"), ("1", "1"), ("0.86", "1"), ("0.84", "0.86")])
)


def author_pot(editor):
    shape = Shape_author(editor, "Pot", part="lathe")
    shape.image_zoom = 0.45
    form = shape.choice((0, 0), "form", "Jar, amphora, urn, bowl or planter", [name for name, _ in POT_FORMS])
    height = shape.length((0, 420), "height", "Size along Y", 0.6, (0.15, 3.0), (0.3, 1.2, 0.1), scale="meters", by_default=True)
    width = shape.length((0, 840), "width", "The widest diameter", 0.5, (0.15, 3.0), (0.3, 0.8, 0.1), scale="meters", by_default=True)
    neck = shape.input((0, 1260), name="neck", type="float", default=0.6, description="The mouth's width in widths, of a jar, an amphora and an urn",
                       unit="ratio", min=0.3, max=0.9, derive={"min": 0.3, "max": 0.9, "step": 0.1})
    shape.seed((-300, 0))
    segments = shape.seeded_int((0, 1680), "segments", "Points around the vessel", 12, (8, 20))

    sizes = shape.formulas((340, 420), {"form": ("int", form), "height": height, "width": width, "m": neck, "segments": ("int", segments)}, [
        "hw = width / 2",
        "int around = max(segments, 6)",
        "int handles = 2 * eq(form, 1)",  # of an amphora
        "thick = single(0.12) * hw"       # of a handle
    ], width=340)

    profiles, y = [], 0
    for _, rows in POT_FORMS:
        profiles.append(shape.formula_profile((900, y), {"m": neck, "hw": sizes["hw"], "height": height},
                                              [f"({radius}) * hw; {level} * height" for radius, level in rows]))
        y += 260 + 23 * len(rows)  # the height of the node
    chosen = shape.add("switch_profile", (1280, 420))
    shape.link(form, chosen, "index")
    for n, profile in enumerate(profiles):
        shape.link(profile, chosen, f"option {n}")
    shape.part_node("lathe", (1600, 0), {"profile": chosen, "segments": sizes["around"]}, node=shape.part)

    # The handles of an amphora, from the neck to the shoulder toward -X and +X: two beams each.
    with shape.for_each((1600, 700), "Handles", "box", sizes["handles"], m=("float", neck), hw=("float", sizes["hw"]), height=("float", height),
                        thick=("float", sizes["thick"])) as each:
        ends = shape.formulas((340, 340), {"i": each.i, "m": each.inputs["m"], "hw": each.inputs["hw"], "height": each.inputs["height"],
                                           "thick": each.inputs["thick"]}, [
            "side = 2 * i - 1",
            # single(): a beam turns over where it is nearly upright.
            "vec3 neck = side * single(0.5 * m) * hw; single(0.89) * height; 0",
            "vec3 elbow = side * single(0.84) * hw; single(0.87) * height; 0",
            "vec3 low = elbow.x; elbow.y + single(single(0.3) * thick); 0",   # where the second beam leaves the elbow
            "vec3 shoulder = side * single(0.8) * hw; single(0.62) * height; 0",
            "vec3 first = elbow.x - neck.x; elbow.y - neck.y; 0",
            "vec3 second = shoulder.x - low.x; shoulder.y - low.y; 0",
            "first_length = sqrt(first.x * first.x + first.y * first.y)",
            "second_length = sqrt(second.x * second.x + second.y * second.y)",
            "high_y = 0.4 * thick",
            "low_y = -high_y",
            "high_z = thick / 2",
            "low_z = -high_z"
        ])
        for n, (start, direction, length) in enumerate((("neck", "first", "first_length"), ("low", "second", "second_length"))):
            place = shape.part_node("frame", (900, 340 + 700 * n), {"origin": ends[start], "direction": ends[direction]}, form=6)
            box = shape.part_node("box", (1240, 340 + 700 * n), {"frame": place, "low y": ends["low_y"], "low z": ends["low_z"], "high x": ends[length],
                                                                 "high y": ends["high_y"], "high z": ends["high_z"]},
                                  node=each.part if n == 0 else None, lo=[0.0, 0.0, 0.0], map_mode="along", map_axis="x")
            if n > 0:
                shape.link(box, each.output, "part")
        shape.placed[each.output] = (1600, 690)

    shape.shape_output(
        (2560, 0), (2240, 0), shape.part,
        id="prop.pot", kit="prop", display_name="Pot",
        description="Vessel at its origin, hollow at its mouth. Jar: a belly under a short neck. Amphora: a belly on a small "
                    "foot under a long neck with two handles toward +X and -X. Urn: a belly on a pedestal foot under a rim. "
                    "Bowl: wide and open. Planter: a tapered tub with a rim band, filled to under the rim. The neck is the "
                    "mouth's width in widths for a jar, an amphora and an urn.",
        tags=["obstacle", "decoration", "prop", "pot", "size:0.5x0.6"], material_slots=["stone"], default_shading="smooth", mirror_planes=["z"]
    )
    shape.show_parts(each.node)
    shape.base_and_top((1920, 0), height)
    shape.detail_count(segments)
    shape.handle(height, "+y", "from_base", at=(0.2, 0.5, 0.5))  # near the rim
    for side in ("+x", "-x"):
        shape.handle(width, side)
    return shape


def author_table(editor):
    shape = Shape_author(editor, "Table")
    shape.image_zoom = 0.28
    form = shape.choice((0, 0), "form", "Table, bench, stool or shelf", ("table", "bench", "stool", "shelf"))
    width = shape.length((0, 420), "width", "Size along X", 1.4, (0.3, 4.0), (1.0, 1.8, 0.2), scale="meters")
    depth = shape.length((0, 840), "depth", "Size along Z", 0.8, (0.3, 2.0), (0.6, 0.9, 0.1), scale="meters")
    height = shape.length((0, 1260), "height", "Size along Y", 0.75, (0.3, 3.0), (0.7, 0.8, 0.05), scale="meters")
    legs = shape.choice((0, 1680), "legs", "Posts, or trestles (boards under a stool and beside a shelf)", ("posts", "trestles"))
    shape.seed((-300, 0))
    two, four = shape.add("integer", (900, -340), value=2), shape.add("integer", (1180, -340), value=4)

    # One operation in each row, so that the splayed and turned members get the lengths of the C++ floats to the bit.
    sizes = shape.formulas((340, 420), {"form": ("int", form), "width": width, "depth": depth, "height": height, "trestles": ("int", legs)}, [
        "hw = width / 2",
        "hd = depth / 2",
        "least = min(min(width, depth), height)",
        "board = clamp(0.05 * least, 0.015, 0.045)",  # thickness of a board
        "leg = clamp(0.08 * least, 0.025, 0.07)",     # width of a leg
        "half = leg / 2",
        "bench = eq(form, 1)",
        "seat = select(bench, 0.55 * height, height)",  # the top of the board on the legs
        "back = 2 * leg",
        "gap = min(0.012, 0.05 * hd)",
        "mid = leg",
        "under_top = height - board",
        "top_y = seat",                           # of the legs of a table and a bench
        "half_d = select(bench, hd - leg, hd)",
        "center_z = select(bench, leg, 0)",
        "under = top_y - board",
        "int collision = 1"
    ])
    form_switch = shape.part_node("switch_part", (3200, 0), {"index": form})

    def switch(y):
        return shape.part_node("switch_part", (2400, y), {"index": legs})

    top = shape.box((1900, -340), (shape.formulas((1500, -340), {"hw": sizes["hw"]}, ["x = -hw"], width=240)["x"], sizes["under_top"],
                                   shape.formulas((1500, -180), {"hd": sizes["hd"]}, ["z = -hd"], width=240)["z"]), (sizes["hw"], height, sizes["hd"]), node=shape.part)

    # A table and a bench: four posts under aprons.
    posts = shape.formulas((900, 0), {name: sizes[name] for name in ("hw", "half_d", "center_z", "leg", "board", "under", "half")}, [
        "inset = 1.6 * leg",
        "x = hw - inset",
        "z = half_d - inset",
        "apron = min(2 * leg, 0.3 * under)",
        "thin = 0.3 * leg",
        "lift = 0.3 * board",
        "rise = under + lift",                    # the height of a leg
        "cover = 0.2 * board",
        "apron_low = under - apron",
        "apron_high = under + cover",
        "left = -x",
        "back = -z",
        "near_low = center_z + back",
        "near_high = center_z + z"
    ], width=340)
    with shape.for_each((1900, 0), "Legs", "box", four, x=posts["x"], z=posts["z"], center_z=sizes["center_z"], half=sizes["half"], rise=posts["rise"]) as each:
        place = each.formulas([
            "side_x = 2 * floor(i / 2) - 1",
            "side_z = 2 * (i % 2) - 1",
            "along_z = side_z * z",
            "vec3 foot = side_x * x; 0; center_z + along_z",
            "low = -half"
        ])
        frame = shape.part_node("frame", (700, 340), {"origin": place["foot"]})
        each.boxes(((place["low"], 0.0, place["low"]), (each.inputs["half"], each.inputs["rise"], each.inputs["half"]), {"frame": frame, "map_mode": "along", "map_axis": "y"}))
    leg_posts = each.node
    apron_names = ("x", "z", "thin", "center_z", "apron_low", "apron_high", "left", "near_low", "near_high")
    sources = {**{name: posts[name] for name in apron_names if name != "center_z"}, "center_z": sizes["center_z"]}
    with shape.for_each((1900, 460), "Aprons", "box", two, **sources) as each:
        place = each.formulas([
            "side = 2 * i - 1",
            "at_z = side * z",
            "at_x = side * x",
            "z0 = at_z - thin",
            "z1 = at_z + thin",
            "low_z = center_z + z0",
            "high_z = center_z + z1",
            "low_x = at_x - thin",
            "high_x = at_x + thin"
        ])
        v = each.inputs
        each.boxes(
            ((v["left"], v["apron_low"], place["low_z"]), (v["x"], v["apron_high"], place["high_z"]), {"map_mode": "along", "map_axis": "x"}),
            ((place["low_x"], v["apron_low"], v["near_low"]), (place["high_x"], v["apron_high"], v["near_high"]), {"map_mode": "along", "map_axis": "z"})
        )
    aprons = each.node

    # Or two trestles of splayed legs under a tie each, joined by a stretcher.
    splay = shape.formulas((900, 1000), {name: sizes[name] for name in ("hw", "half_d", "center_z", "leg", "board", "under", "half")}, [
        "x = 0.7 * hw",
        "lift = 0.3 * board",
        "rise = under + lift",
        "foot_z = half_d - half",
        "head_z = 0.3 * half_d",
        "tie = 0.7 * half",
        "tie_low = under - leg",
        "cover = 0.2 * board",
        "tie_high = under + cover",
        "reach = 0.5 * half_d",
        "tie_back = center_z - reach",
        "tie_front = center_z + reach",
        "left = -x",
        "low = 0.45 * under",
        "high = low + leg",
        "thick = 0.6 * half",
        "stretcher_back = center_z - thick",
        "stretcher_front = center_z + thick"
    ], width=340)
    names = ("x", "rise", "foot_z", "head_z", "tie", "tie_low", "tie_high", "tie_back", "tie_front")
    with shape.for_each((1900, 920), "Trestles", "box", two, center_z=sizes["center_z"], half=sizes["half"], **{name: splay[name] for name in names}) as each:
        place = each.formulas([
            "side = 2 * i - 1",
            "at = side * x",
            "low = -half",
            "back_foot = center_z - foot_z",
            "back_head = center_z - head_z",
            "back_run = back_head - back_foot",
            "back_lean = back_run / rise",
            "front_foot = center_z + foot_z",
            "front_head = center_z + head_z",
            "front_run = front_head - front_foot",
            "front_lean = front_run / rise",
            "vec3 back_at = at; 0; back_foot",
            "vec3 front_at = at; 0; front_foot",
            "tie_left = at - tie",
            "tie_right = at + tie"
        ])
        v = each.inputs
        frames = [shape.part_node("frame", (600, 340 + 520 * n), {"origin": place[f"{end}_at"], "lean z": place[f"{end}_lean"]}, form=2)
                  for n, end in enumerate(("back", "front"))]
        leg_box = [((place["low"], 0.0, place["low"]), (v["half"], v["rise"], v["half"]), {"frame": frame, "map_mode": "along", "map_axis": "y"}) for frame in frames]
        each.boxes(*leg_box, ((place["tie_left"], v["tie_low"], v["tie_back"]), (place["tie_right"], v["tie_high"], v["tie_front"]), {"map_mode": "along", "map_axis": "z"}))
    trestles = each.node
    stretcher = shape.box((1900, 1380), (splay["left"], splay["low"], splay["stretcher_back"]), (splay["x"], splay["high"], splay["stretcher_front"]),
                          map_mode="along", map_axis="x")
    legs_switch = switch(400)
    shape.join_option(legs_switch, 0, leg_posts, aprons)
    shape.join_option(legs_switch, 1, trestles, stretcher)

    # A bench: two planks of a seat, two uprights and two slats of a back.
    bench = shape.formulas((900, 1900), {name: sizes[name] for name in ("hw", "hd", "leg", "half", "board", "seat", "back", "gap", "mid")} | {"height": height}, [
        "left = -hw",
        "plank_low = seat - board",
        "rear = -hd",
        "first_back = rear + back",
        "first_front = mid - gap",
        "second_back = mid + gap",
        "inset = 1.6 * leg",
        "x = hw - inset",
        "quarter = 0.25 * back",
        "three = 0.75 * back",
        "up_back = rear + quarter",
        "up_front = rear + three",
        "rise = height - seat",
        "tall = 0.14 * rise",
        "slat = 0.3 * back",
        "slat_front = rear + slat"
    ], width=340)
    first = shape.box((1900, 1900), (bench["left"], bench["plank_low"], bench["first_back"]), (sizes["hw"], sizes["seat"], bench["first_front"]), map_mode="along", map_axis="x")
    second = shape.box((1900, 2460), (bench["left"], bench["plank_low"], bench["second_back"]), (sizes["hw"], sizes["seat"], sizes["hd"]), map_mode="along", map_axis="x")
    with shape.for_each((1900, 3040), "Uprights", "box", two, x=bench["x"], half=sizes["half"], height=height, up_back=bench["up_back"], up_front=bench["up_front"]) as each:
        place = each.formulas(["side = 2 * i - 1", "at = side * x", "low_x = at - half", "high_x = at + half"])
        each.boxes(((place["low_x"], 0.0, each.inputs["up_back"]), (place["high_x"], each.inputs["height"], each.inputs["up_front"]), {"map_mode": "along", "map_axis": "y"}))
    uprights = each.node
    with shape.for_each((1900, 3520), "Slats", "box", two, seat=sizes["seat"], rise=bench["rise"], tall=bench["tall"], left=bench["left"], hw=sizes["hw"],
                        rear=bench["rear"], front=bench["slat_front"]) as each:
        place = each.formulas([
            "share = select(i, 0.82, 0.45)",
            "lift = share * rise",
            "y = seat + lift",
            "low = y - tall",
            "high = y + tall"
        ])
        v = each.inputs
        each.boxes(((v["left"], place["low"], v["rear"]), (v["hw"], place["high"], v["front"]), {"map_mode": "along", "map_axis": "x"}))
    slats = each.node

    # A stool: two boards and a stretcher, or four splayed legs with a rung between each two.
    stool = shape.formulas((900, 4100), {"under": sizes["under_top"]} | {name: sizes[name] for name in ("hw", "hd", "leg", "half", "board")}, [
        "board_x = 0.78 * hw",
        "reach = 0.85 * hd",
        "back = -reach",
        "cover = 0.2 * board",
        "board_top = under + cover",
        "left = -board_x",
        "low = 0.4 * under",
        "high = low + leg",
        "near = -half",
        "foot_x = hw - half",
        "foot_z = hd - half",
        "head_x = 0.62 * hw",
        "head_z = 0.62 * hd",
        "lift = 0.3 * board",
        "rise = under + lift",
        "y = 0.35 * under",
        "x = 0.86 * foot_x",
        "z = 0.86 * foot_z",
        "thin = 0.3 * leg",
        "rung_low = y - thin",
        "rung_high = y + thin",
        "up = 2.5 * thin",
        "upper = 4.5 * thin",
        "side_low = y + up",
        "side_high = y + upper",
        "rung_left = -x",
        "rung_back = -z"
    ], width=340)
    with shape.for_each((1900, 4100), "Stool boards", "box", two, x=stool["board_x"], board=sizes["board"], top=stool["board_top"], back=stool["back"],
                        reach=stool["reach"]) as each:
        place = each.formulas(["side = 2 * i - 1", "at = side * x", "low_x = at - board / 2", "high_x = at + board / 2"])
        v = each.inputs
        each.boxes(((place["low_x"], 0.0, v["back"]), (place["high_x"], v["top"], v["reach"]), {}))
    boards = each.node
    tie = shape.box((1900, 4560), (stool["left"], stool["low"], stool["near"]), (stool["board_x"], stool["high"], sizes["half"]), map_mode="along", map_axis="x")
    with shape.for_each((1900, 5120), "Stool legs", "box", four, half=sizes["half"], **{name: stool[name] for name in ("foot_x", "foot_z", "head_x", "head_z", "rise")}) as each:
        place = each.formulas([
            "side_x = 2 * floor(i / 2) - 1",
            "side_z = 2 * (i % 2) - 1",
            "at_x = side_x * foot_x",
            "at_z = side_z * foot_z",
            "to_x = side_x * head_x",
            "to_z = side_z * head_z",
            "run_x = to_x - at_x",
            "run_z = to_z - at_z",
            "lean_x = run_x / rise",
            "lean_z = run_z / rise",
            "vec3 foot = at_x; 0; at_z",
            "low = -half"
        ])
        frame = shape.part_node("frame", (700, 340), {"origin": place["foot"], "lean x": place["lean_x"], "lean z": place["lean_z"]}, form=2)
        v = each.inputs
        each.boxes(((place["low"], 0.0, place["low"]), (v["half"], v["rise"], v["half"]), {"frame": frame, "map_mode": "along", "map_axis": "y"}))
    stool_legs = each.node
    names = ("x", "z", "thin", "rung_low", "rung_high", "side_low", "side_high", "rung_left", "rung_back")
    with shape.for_each((1900, 5580), "Rungs", "box", two, **{name: stool[name] for name in names}) as each:
        place = each.formulas([
            "side = 2 * i - 1",
            "at_z = side * z",
            "at_x = side * x",
            "low_z = at_z - thin",
            "high_z = at_z + thin",
            "low_x = at_x - thin",
            "high_x = at_x + thin"
        ])
        v = each.inputs
        each.boxes(
            ((v["rung_left"], v["rung_low"], place["low_z"]), (v["x"], v["rung_high"], place["high_z"]), {"map_mode": "along", "map_axis": "x"}),
            ((place["low_x"], v["side_low"], v["rung_back"]), (place["high_x"], v["side_high"], v["z"]), {"map_mode": "along", "map_axis": "z"})
        )
    rungs = each.node
    stool_switch = switch(4300)
    shape.join_option(stool_switch, 0, stool_legs, rungs)
    shape.join_option(stool_switch, 1, boards, tie)

    # A shelf: four shelves, between two side boards before a back board or between four posts.
    shelf = shape.formulas((900, 6100), {"height": height, "trestles": ("int", legs)} | {name: sizes[name] for name in ("hw", "hd", "leg", "board")}, [
        "inset = select(trestles, board, 0.5 * leg)",
        "edge = 0.5 * inset",
        "right = hw - edge",
        "left = -right",
        "gap = 0.3 * board",
        "front = hd - gap",
        "rear = -front",
        "first = 0.08 * height",
        "bottom = first + board",
        "most = 0.92 * height",
        "span = most - board",
        "cap = height - 0.5 * board",
        "back_edge = 0.4 * board",
        "back_right = hw - back_edge",
        "back_left = -back_right",
        "back_low = 0.04 * height",
        "nudge = 0.1 * board",
        "drop = 0.2 * board",
        "deep = 0.6 * board",
        "minus = -hd",
        "back_back = minus + nudge",
        "back_front = minus + deep",
        "back_top = cap - drop"
    ], width=340)
    with shape.for_each((1900, 6100), "Shelves", "box", four, height=height, board=sizes["board"],
                        **{name: shelf[name] for name in ("bottom", "span", "left", "right", "rear", "front")}) as each:
        place = each.formulas([
            "reach = span * i",
            "part = reach / 3",
            "top = select(eq(i, 3), height, bottom + part)",
            "low = top - board"
        ])
        v = each.inputs
        each.boxes(((v["left"], place["low"], v["rear"]), (v["right"], place["top"], v["front"]), {}))
    shelves = each.node
    with shape.for_each((1900, 6560), "Side boards", "box", two, hw=sizes["hw"], hd=sizes["hd"], board=sizes["board"], cap=shelf["cap"]) as each:
        place = each.formulas([
            "side = 2 * i - 1",
            "inner = hw - board",
            "x0 = side * inner",
            "x1 = side * hw",
            "low_x = min(x0, x1)",
            "high_x = max(x0, x1)",
            "back = -hd"
        ])
        v = each.inputs
        each.boxes(((place["low_x"], 0.0, place["back"]), (place["high_x"], v["cap"], v["hd"]), {}))
    sides = each.node
    back_board = shape.box((1900, 7020), (shelf["back_left"], shelf["back_low"], shelf["back_back"]), (shelf["back_right"], shelf["back_top"], shelf["back_front"]))
    with shape.for_each((1900, 7580), "Posts", "box", four, hw=sizes["hw"], hd=sizes["hd"], leg=sizes["leg"], cap=shelf["cap"]) as each:
        place = each.formulas([
            "side_x = 2 * floor(i / 2) - 1",
            "side_z = 2 * (i % 2) - 1",
            "inner_x = hw - leg",
            "inner_z = hd - leg",
            "x0 = side_x * inner_x",
            "x1 = side_x * hw",
            "z0 = side_z * inner_z",
            "z1 = side_z * hd",
            "low_x = min(x0, x1)",
            "low_z = min(z0, z1)",
            "high_x = max(x0, x1)",
            "high_z = max(z0, z1)"
        ])
        each.boxes(((place["low_x"], 0.0, place["low_z"]), (place["high_x"], each.inputs["cap"], place["high_z"]), {"map_mode": "along", "map_axis": "y"}))
    shelf_posts = each.node
    shelf_switch = switch(6500)
    shape.join_option(shelf_switch, 0, shelf_posts)
    shape.join_option(shelf_switch, 1, sides, back_board)

    shape.join_option(form_switch, 0, top, legs_switch)
    shape.join_option(form_switch, 1, first, second, legs_switch, uprights, slats)
    shape.join_option(form_switch, 2, top, stool_switch)
    shape.join_option(form_switch, 3, shelves, shelf_switch)

    output = shape.shape_output(
        (4240, 0), (3900, 0), form_switch,
        id="prop.table", kit="prop", display_name="Table",
        description="Wooden furniture at its origin, within its width, depth and height. Table: a top on legs. Bench: a seat "
                    "of two planks at 0.55 of the height before a back of two uprights and two slats at -Z. Stool: a seat on "
                    "splayed legs with rungs, or on two boards. Shelf: four shelves between four posts, or between two side "
                    "boards before a back board. Legs: four posts under aprons, or two trestles joined by a stretcher.",
        tags=["obstacle", "decoration", "prop", "furniture", "table", "size:1.4x0.8x0.75"], material_slots=["wood"],
        collision="triangle_mesh", origin_rule="base_contains_origin", mirror_planes=["x"]
    )
    shape.base_and_top((3580, 0), height)
    others = (form, ("table", "stool", "shelf"))
    on_bench = (form, ("bench",))
    for side in ("+x", "-x"):
        shape.handle(width, side, at=(0.5, 0.95, 0.5), only_if=others)  # on the top board
    for side in ("+x", "-x"):
        shape.handle(width, side, at=(0.5, 0.53, 0.7), only_if=on_bench)  # on the seat
    for side in ("+z", "-z"):
        shape.handle(depth, side, at=(0.5, 0.95, 0.5), only_if=others)
    shape.handle(depth, "+z", at=(0.5, 0.53, 0.5), only_if=on_bench)
    shape.handle(depth, "-z", at=(0.5, 0.75, 0.5), only_if=on_bench)  # on the back rest
    shape.handle(height, "+y", "from_base", only_if=others)
    shape.handle(height, "+y", "from_base", at=(0.5, 0.5, 0.04), only_if=on_bench)  # on the back rest
    return shape


def author_market_stall(editor):
    shape = Shape_author(editor, "Market stall", part="extrusion")
    shape.image_zoom = 0.32
    width = shape.length((0, 0), "width", "Size along X", 2.0, (1.2, 8.0), (2.0, 3.0, 0.5))
    depth = shape.length((0, 420), "depth", "Size along Z between the posts", 1.0, (0.6, 4.0), (1.0, 1.5, 0.25))
    height = shape.length((0, 840), "height", "Size along Y", 0.8, (1.8, 6.0), (0.75, 0.9, 0.05), scale="wall_heights")
    awning = shape.choice((0, 1260), "awning", "Level, falling toward the front, or from a ridge", ("flat", "sloped", "peaked"), default=1)
    overhang = shape.length((0, 1680), "overhang", "How far the awning reaches beyond the posts at the front and the back", 0.3,
                            (0.0, 0.8), (0.2, 0.5, 0.1), scale="meters", by_default=True)
    shape.seed((-300, 0))
    two = shape.add("integer", (900, -340), value=2)

    # One operation in each row, as the C++ floats compute: the cloth's slanted faces are long and thin.
    sizes = shape.formulas((340, 420), {"form": ("int", awning), "width": width, "depth": depth, "height": height, "overhang": overhang}, [
        "hw = width / 2",
        "hd = depth / 2",
        "post = clamp(0.05 * width, 0.06, 0.1)",
        "cloth = 0.03",
        "counter = min(0.9, 0.45 * height)",
        "reach = hd + overhang",
        "sloped = eq(form, 1)",
        "int peaked = eq(form, 2)",
        "fall = select(eq(form, 0), 0, select(sloped, 0.2, 0.18) * height)",
        "width_reach = 2 * reach",
        "left = -hw"
    ])
    heights = {name: sizes[name] for name in ("sloped", "peaked", "fall", "reach", "width_reach", "cloth")} | {"height": height}

    def cloth_top(name, z):
        """The rows of the cloth's upper face over z."""
        return [
            f"{name}_way = select(peaked, abs({z}), {z} + reach)",
            f"{name}_fell = fall * {name}_way",
            f"{name}_part = {name}_fell / select(peaked, reach, width_reach)",
            f"{name}_top = select(or(sloped, peaked), height - {name}_part, height)"
        ]

    # The posts reach into the cloth; a rail joins the front two and the back two under it.
    with shape.for_each((1900, 0), "Posts and rails", "box", two, **{**heights, "hw": sizes["hw"], "hd": sizes["hd"], "post": sizes["post"]}) as each:
        place = each.formulas([
            "side = 2 * i - 1",
            "inner = hd - post",
            "z0 = side * inner",
            "z1 = side * hd",
            *cloth_top("a", "z0"),
            *cloth_top("b", "z1"),
            "top = min(a_top, b_top) - cloth / 2",
            "x_in = hw - post",
            "low_z = min(z0, z1)",
            "high_z = max(z0, z1)",
            "half = post / 2",
            "rail_reach = hd - half",
            "rail_z = side * rail_reach",
            "right = hw - half",
            "left = -right",
            "thick = 0.3 * post",
            "deep = 1.6 * post",
            "shallow = 0.6 * post",
            "rail_low = top - deep",
            "rail_high = top - shallow",
            "rail_back = rail_z - thick",
            "rail_front = rail_z + thick",
            "minus_hw = -hw",
            "minus_x_in = -x_in"
        ])
        upright = {"map_mode": "along", "map_axis": "y"}
        each.boxes(
            ((place["minus_hw"], 0.0, place["low_z"]), (place["minus_x_in"], place["top"], place["high_z"]), upright),
            ((place["x_in"], 0.0, place["low_z"]), (each.inputs["hw"], place["top"], place["high_z"]), upright),
            ((place["left"], place["rail_low"], place["rail_back"]), (place["right"], place["rail_high"], place["rail_front"]), {"map_mode": "along", "map_axis": "x"})
        )
    posts = each.node

    # The counter: a top on a front and two sides of boards.
    counter = shape.formulas((900, 640), {name: sizes[name] for name in ("hw", "hd", "post", "counter")} | {"overhang": overhang}, [
        "deep = min(0.55, 0.9 * hd)",
        "board = 0.03",
        "trim = 0.4 * post",
        "right = hw - trim",
        "left = -right",
        "top_low = counter - 0.05",
        "top_back = hd - deep",
        "lip = min(0.08, overhang / 2)",
        "top_front = hd + lip",
        "set_x = 0.6 * post",
        "front_right = hw - set_x",
        "front_left = -front_right",
        "set_z = 0.7 * post",
        "front_back = hd - set_z",
        "front_front = front_back + board",
        "under = counter - 0.04",
        "side_x = hw - set_z",
        "side_inner = side_x - board",
        "run = 0.92 * deep",
        "side_back = hd - run",
        "set_side = 0.8 * post",
        "side_front = hd - set_side"
    ], width=340)
    top = shape.box((1900, 640), (counter["left"], counter["top_low"], counter["top_back"]), (counter["right"], sizes["counter"], counter["top_front"]))
    front = shape.box((1900, 1160), (counter["front_left"], 0.08, counter["front_back"]), (counter["front_right"], counter["under"], counter["front_front"]))
    with shape.for_each((1900, 1680), "Counter sides", "box", two,
                        **{name: counter[name] for name in ("side_x", "side_inner", "under", "side_back", "side_front")}) as each:
        place = each.formulas([
            "side = 2 * i - 1",
            "x0 = side * side_x",
            "x1 = side * side_inner",
            "low_x = min(x0, x1)",
            "high_x = max(x0, x1)"
        ])
        v = each.inputs
        each.boxes(((place["low_x"], 0.08, v["side_back"]), (place["high_x"], v["under"], v["side_front"]), {}))
    counter_sides = each.node

    # The cloth and the valance hanging flush from its front edge: one prism along X.
    cloth = shape.formulas((900, 2200), heights, [
        "int peaked_on = peaked",
        "hem = 0.016",
        "inner = reach - hem",
        "drop = min(0.22, 0.1 * height)",
        "back = -reach",
        *cloth_top("edge", "reach"),
        *cloth_top("inner", "inner"),
        *cloth_top("back", "back"),
        "valance = edge_top - drop",
        "inner_under = inner_top - cloth",
        "back_under = back_top - cloth",
        "ridge_under = height - cloth"
    ], width=420)
    shown = {"reach": sizes["reach"], "inner": cloth["inner"], "back": cloth["back"], "valance": cloth["valance"], "inner_top": cloth["inner_under"]}
    hem_rows = ["reach; valance", "inner; valance", "inner; inner_top"]
    slab = shape.formula_profile((1400, 2200), shown | {"back_under": cloth["back_under"], "back_over": cloth["back_top"], "front": cloth["edge_top"]},
                                 hem_rows + ["back; back_under", "back; back_over", "reach; front"])
    ridge = shape.formula_profile((1400, 2720), shown | {"back_under": cloth["back_under"], "back_over": cloth["back_top"], "front": cloth["edge_top"],
                                                         "ridge": height, "ridge_under": cloth["ridge_under"]},
                                  hem_rows + ["0; ridge_under", "back; back_under", "back; back_over", "0; ridge", "reach; front"])
    along = {"front": sizes["hw"], "back": sizes["left"]}
    level = shape.part_node("extrusion", (1900, 2200), {"outline": slab, **along}, node=shape.part, axis="x", map="along",
                            pieces=[[0, 1, 2, 5], [2, 3, 4, 5]], slot=1)
    gabled = shape.part_node("extrusion", (1900, 2720), {"outline": ridge, **along}, axis="x", map="along",
                             pieces=[[0, 1, 2, 7], [2, 3, 6, 7], [3, 4, 5, 6]], slot=1)
    cloth_switch = shape.part_node("switch_part", (2400, 2200), {"index": cloth["peaked_on"], "option 0": level, "option 1": gabled})

    output = shape.shape_output(
        (3200, 0), (2860, 0), posts,
        id="prop.market_stall", kit="prop", display_name="Market stall",
        description="Market stall at its origin, its counter toward +Z: four posts joined by rails, a counter top on boards, "
                    "and an awning of cloth with a valance at its front: level, falling toward the front, or falling both ways "
                    "from a ridge along X. The awning reaches the overhang beyond the posts at the front and the back; stalls "
                    "join side to side by start and end.",
        tags=["obstacle", "decoration", "prop", "market", "stall", "size:2x1x2.4"], material_slots=["wood", "cloth"],
        collision="triangle_mesh", mirror_planes=["x"]
    )
    for part in (top, front, counter_sides, cloth_switch):
        shape.link(part, output, "mesh")
    shape.connector((2520, 0), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((2520, 210), "start", SIDES["-x"], at=("x", sizes["left"]))
    shape.connector((2520, 420), "end", SIDES["+x"], at=("x", sizes["hw"]))
    for side in ("+x", "-x"):
        shape.handle(width, side, at=(0.5, 0.93, 0.25))  # on the awning
    shape.handle(height, "+y", "from_base", only_if=(awning, ("flat", "peaked")))
    shape.handle(height, "+y", "from_base", at=(0.5, 0.5, 0.05), only_if=(awning, ("sloped",)))  # on the high edge
    for side in ("+z", "-z"):
        shape.handle(depth, side, kind="line", at=(0.0, 0.25, 0.5))
    return shape


def author_cart(editor):
    shape = Shape_author(editor, "Cart")
    shape.image_zoom = 0.3
    length = shape.length((0, 0), "length", "From the bed's back to the handles' ends", 1.5, (0.8, 4.0), (1.5, 2.0, 0.25))
    width = shape.length((0, 420), "width", "Size along X over the wheels", 1.0, (0.5, 2.5), (1.0, 1.25, 0.25))
    wheel = shape.length((0, 840), "wheel_radius", "Radius of the wheels", 0.4, (0.2, 0.8), (0.3, 0.5, 0.05), scale="meters")
    tilt = shape.input((0, 1260), name="tilt", type="float", default=8.0, description="How far the bed tilts toward the handles; at most what keeps their ends over the ground",
                       unit="degrees", min=0.0, max=15.0, derive={"min": 0.0, "max": 15.0, "step": 1.0, "by_default": True})
    sides = shape.choice((0, 1680), "sides", "An open bed, rails or boards", ("open", "rails", "boards"), default=1)
    shape.seed((-300, 0))
    segments = shape.seeded_int((0, 2100), "segments", "Points around a wheel", 12, (8, 16))
    two = shape.add("integer", (900, -340), value=2)

    # The bed and what is on it are turned by the tilt.
    sizes = shape.formulas((340, 420), {"length": length, "width": width, "wheel": wheel, "tilt_degrees": tilt, "segments": ("int", segments)}, [
        "int around = max(segments, 6)",
        "hw = width / 2",
        "thick = clamp(0.12 * wheel, 0.04, 0.08)",  # of a wheel
        "turn = 2 * pi",
        "angle = turn / (2 * around)",
        "level = cos(angle)",
        "axle_y = wheel * level",
        "inner = hw - thick",
        "bed = inner - 0.04",  # half the bed's width
        "back_reach = 0.3 * length",
        "back = -back_reach",                     # the bed's ends and the handles' along the shafts, from the axle
        "front = 0.3 * length",
        "tips = 0.7 * length",
        "lift = 0.8 * axle_y",
        "slope = lift / tips",
        "most = asin(min(slope, 1))",  # the handles' ends stay over the ground
        "per_degree = pi / 180",
        "asked = tilt_degrees * per_degree",
        "tilt = min(asked, most)",
        "int held = lt(most, asked)",
        "degrees = select(held, most / per_degree, tilt_degrees)",
        "c = cos(tilt)",
        "s = sin(tilt)",
        "shaft = clamp(0.05 * length, 0.03, 0.06)",
        "deck = 0.6 * shaft",
        "top = shaft + deck",
        "vec3 axle_at = 0; axle_y; 0",
        "vec3 turned = degrees; 0; 0",
        "int collision = 1"
    ], width=420)

    bed = shape.formulas((900, 0), {name: sizes[name] for name in ("bed", "shaft", "back", "deck")}, [
        "drop = 0.7 * shaft",
        "at = bed - drop",
        "half = shaft / 2",
        "left_x = -at",
        "left_low = left_x - half",
        "left_high = left_x + half",
        "right_low = at - half",
        "right_high = at + half",
        "plank_left = -bed",
        "plank_low = 0.9 * shaft",
        "plank_back = back + 0.01"
    ], width=340)
    along_z = {"map_mode": "along", "map_axis": "z"}
    left_shaft = shape.box((1900, 0), (bed["left_low"], 0.0, sizes["back"]), (bed["left_high"], sizes["shaft"], sizes["tips"]), node=shape.part, **along_z)
    right_shaft = shape.box((1900, 520), (bed["right_low"], 0.0, sizes["back"]), (bed["right_high"], sizes["shaft"], sizes["tips"]), **along_z)
    plank = shape.box((1900, 1040), (bed["plank_left"], bed["plank_low"], bed["plank_back"]), (sizes["bed"], sizes["top"], sizes["front"]))
    tilted = shape.part_node("transform_part", (2400, 520), {"in": left_shaft, "translation": sizes["axle_at"], "rotation": sizes["turned"]})
    for part in (right_shaft, plank):
        shape.link(part, tilted, "in")

    # Two legs from the ground up into the deck's middle under the bed's front.
    legs = shape.formulas((900, 1640), {name: sizes[name] for name in ("bed", "shaft", "deck", "front", "axle_y", "c", "s")}, [
        "thin = 0.1 * shaft",
        "slab = thin + deck",
        "middle = slab / 2",
        "over = 0.9 * shaft",
        "py = over + middle",
        "pz = 0.85 * front",
        "cy = c * py",
        "sz = s * pz",
        "raised = axle_y + cy",
        "into_y = raised - sz",
        "sy = s * py",
        "cz = c * pz",
        "into_z = sy + cz",
        "half = shaft / 2",
        "apart = 2.2 * shaft",
        "at = max(bed - apart, 0.6 * shaft)",  # apart under a narrow bed too
        "back = into_z - half",
        "front_z = into_z + half"
    ], width=340)
    with shape.for_each((1900, 1640), "Cart legs", "box", two, **{name: legs[name] for name in ("at", "half", "into_y", "back", "front_z")}) as each:
        place = each.formulas(["side = 2 * i - 1", "x = side * at", "low_x = x - half", "high_x = x + half"])
        v = each.inputs
        each.boxes(((place["low_x"], 0.0, v["back"]), (place["high_x"], v["into_y"], v["front_z"]), {"map_mode": "along", "map_axis": "y"}))
    props = each.node

    # Two posts and a rail on each side.
    rails = shape.formulas((900, 2500), {"length": length} | {name: sizes[name] for name in ("bed", "shaft", "deck", "top", "back", "front")}, [
        "high = min(0.35, 0.3 * length)",
        "half = shaft / 2",
        "at = bed - half",
        "post = 0.4 * shaft",
        "rail = 0.3 * shaft",
        "sink = 0.2 * deck",
        "low = top - sink",
        "head = top + high",
        "under = 0.2 * shaft",
        "rail_low = head - under",
        "rail_high = head + half",
        "back_z = back + shaft",
        "front_z = front - shaft",
        "rail_back = back + 0.02",
        "rail_front = front - 0.02"
    ], width=340)
    names = ("at", "post", "rail", "low", "head", "rail_low", "rail_high", "back_z", "front_z", "rail_back", "rail_front")
    with shape.for_each((1900, 2500), "Rails", "box", two, **{name: rails[name] for name in names}) as each:
        place = each.formulas([
            "side = 2 * i - 1",
            "x = side * at",
            "low_x = x - post",
            "high_x = x + post",
            "back_low = back_z - post",
            "back_high = back_z + post",
            "front_low = front_z - post",
            "front_high = front_z + post",
            "rail_left = x - rail",
            "rail_right = x + rail"
        ])
        v = each.inputs
        upright = {"map_mode": "along", "map_axis": "y"}
        each.boxes(
            ((place["low_x"], v["low"], place["back_low"]), (place["high_x"], v["head"], place["back_high"]), upright),
            ((place["low_x"], v["low"], place["front_low"]), (place["high_x"], v["head"], place["front_high"]), upright),
            ((place["rail_left"], v["rail_low"], v["rail_back"]), (place["rail_right"], v["rail_high"], v["rail_front"]), along_z)
        )
    railed = each.node

    # Or a board on each side and across both ends.
    boards = shape.formulas((900, 3300), {"length": length} | {name: sizes[name] for name in ("bed", "shaft", "deck", "top", "back", "front")}, [
        "high = min(0.3, 0.25 * length)",
        "board = shaft / 2",
        "inner = bed - board",
        "sink = 0.2 * deck",
        "low = top - sink",
        "head = top + high",
        "side_back = back + 0.02",
        "side_front = front - 0.01",
        "half = board / 2",
        "end_right = bed - half",
        "end_left = -end_right",
        "dip = 0.1 * deck",
        "end_low = top - dip",
        "most = 0.95 * high",
        "end_head = top + most",
        "rear = back + 0.03",
        "inset = front - 0.02",
        "ahead = inset - board"
    ], width=340)
    names = ("inner", "low", "head", "side_back", "side_front", "end_right", "end_left", "end_low", "end_head", "rear", "ahead")
    with shape.for_each((1900, 3300), "Boards", "box", two, bed=sizes["bed"], board=boards["board"], **{name: boards[name] for name in names}) as each:
        place = each.formulas([
            "side = 2 * i - 1",
            "x0 = side * inner",
            "x1 = side * bed",
            "low_x = min(x0, x1)",
            "high_x = max(x0, x1)",
            "z0 = select(i, ahead, rear)",
            "z1 = z0 + board"
        ])
        v = each.inputs
        each.boxes(
            ((place["low_x"], v["low"], v["side_back"]), (place["high_x"], v["head"], v["side_front"]), along_z),
            ((v["end_left"], v["end_low"], place["z0"]), (v["end_right"], v["end_head"], place["z1"]), {"map_mode": "along", "map_axis": "x"})
        )
    boarded = each.node
    chosen = shape.part_node("switch_part", (2400, 2900), {"index": sides, "option 1": railed, "option 2": boarded})
    tilted_sides = shape.part_node("transform_part", (2800, 2900), {"in": chosen, "translation": sizes["axle_at"], "rotation": sizes["turned"]})

    # The axle and the wheels: a disc of wood between a hub and an iron tyre.
    axle = shape.formulas((900, 4100), {"wheel": wheel} | {name: sizes[name] for name in ("hw", "thick", "shaft", "axle_y")}, [
        "half = thick / 2",
        "right = hw - half",
        "left = -right",
        "r = 0.4 * shaft",
        "low = -r",
        "a = 0.42 * thick",
        "b = thick / 2",
        "hub = 0.2 * wheel",
        "tread = min(0.03, 0.08 * wheel)",
        "tyre = wheel - tread",
        "at = hw - b"
    ], width=340)
    frame = shape.part_node("frame", (1500, 4100), {"origin": sizes["axle_at"]})
    spindle = shape.box((1900, 4100), (axle["left"], axle["low"], axle["low"]), (axle["right"], axle["r"], axle["r"]), frame=frame,
                        map_mode="along", map_axis="x", slot=1)
    with shape.for_each((1900, 4700), "Wheels", "lathe", two, wheel=wheel, axle_y=sizes["axle_y"], around=("int", sizes["around"]),
                        **{name: axle[name] for name in ("hub", "a", "b", "tyre", "at")}) as each:
        place = each.formulas(["side = 2 * i - 1", "vec3 origin = side * at; axle_y; 0", "vec3 out = 1; 0; 0"])
        turned = shape.part_node("frame", (700, 340), {"origin": place["origin"], "direction": place["out"]}, form=5)
        profile = shape.formula_profile((900, 900), {name: each.inputs[name] for name in ("hub", "a", "b", "tyre", "wheel")}, [
            "hub; -b", "hub; -a; 1", "tyre; -a; 0", "wheel; -a; 1", "wheel; a; 1", "tyre; a; 1", "hub; a; 0", "hub; b; 1"
        ])
        shape.part_node("lathe", (1240, 340), {"frame": turned, "profile": profile, "segments": each.inputs["around"]}, node=each.part, phase="side", slot=1)
        shape.placed[each.output] = (1600, 340)
    wheels = each.node

    output = shape.shape_output(
        (3600, 0), (3260, 0), tilted,
        id="prop.cart", kit="prop", display_name="Cart",
        description="Two-wheel hand cart along Z, its axle over the origin: a bed on two shafts that reach forward (+Z) as "
                    "handles, tilted toward them and standing on two legs under its front. The wheels are discs of wood "
                    "between an iron hub and an iron tyre (slot metal) on an iron axle. The bed is open, has two posts and a "
                    "rail on each side, or boards around it.",
        tags=["obstacle", "decoration", "prop", "cart", "size:1x1.5"], material_slots=["wood", "metal"], default_shading="smooth",
        collision="triangle_mesh", origin_rule="base_contains_origin", mirror_planes=["x"]
    )
    for part in (props, tilted_sides, spindle, wheels):
        shape.link(part, output, "mesh")
    shape.connector((2920, 0), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.detail_count(segments)
    for side in ("+x", "-x"):
        shape.handle(width, side, at=(0.5, (1.0, wheel), (0.0, None)))  # on the hubs
    shape.from_base_handle(wheel, "+y", at=(1.0, 0.5, (0.4, wheel)))  # beside the hub, which has the width's grip
    shape.handle(length, "+z", "proportional", at=(0.1, 0.3, 0.5))  # on a shaft
    return shape


def author_well(editor):
    shape = Shape_author(editor, "Well", part="lathe")
    shape.image_zoom = 0.35
    radius = shape.length((0, 0), "radius", "Radius of the wall's outer face", 0.75, (0.4, 3.0), (0.6, 1.0, 0.05))
    wall = shape.length((0, 420), "wall_height", "Height of the ring wall", 0.9, (0.4, 1.5), (0.7, 1.0, 0.1), scale="meters")
    roof = shape.choice((0, 840), "roof", "The wall alone, a crossbar or a gable roof", ("none", "crossbar", "gable"), default=1)
    shape.seed((-300, 0))
    segments = shape.seeded_int((0, 1260), "segments", "Points around the wall", 12, (8, 20))
    two, round_ = shape.add("integer", (900, -340), value=2), shape.add("integer", (1180, -340), value=8)  # points around the bucket and the windlass

    # One operation in each row, as the C++ floats compute.
    sizes = shape.formulas((340, 420), {"r": radius, "wall": wall, "segments": ("int", segments)}, [
        "int around = max(segments, 6)",
        "thick = clamp(0.24 * r, 0.1, 0.35)",  # of the wall
        "lip = min(0.04, 0.2 * thick)",        # how far the coping stands out
        "p = clamp(0.14 * r, 0.07, 0.14)",     # of a post
        "out = r + lip",
        "aside = 0.6 * p",
        "post_x = out + aside",
        "lift = clamp(1.4 * r, 0.9, 2.2)",
        "beam_y = wall + lift",                                        # the top of the posts' beam
        "coping = min(0.1, 0.2 * wall)",
        "under = wall - coping",
        "inner = r - thick",
        "inner_lip = inner - lip",
        "water = 0.15 * wall",
        "int collision = 1"
    ], width=380)
    ring = shape.formula_profile((900, 0), {name: sizes[name] for name in ("under", "out", "inner_lip", "inner", "water")} | {"r": radius, "wall": wall}, [
        "r; 0", "r; under", "out; under", "out; wall", "inner_lip; wall", "inner; under", "inner; water"
    ])
    well_wall = shape.part_node("lathe", (1900, 0), {"profile": ring, "segments": sizes["around"]}, node=shape.part)

    # The bucket stands on the coping toward +Z.
    bucket = shape.formulas((900, 500), {"wall": wall, "r": radius, "thick": sizes["thick"]}, [
        "turn = 0.35",
        "half = thick / 2",
        "at = r - half",
        "vec3 place = at * sin(turn); wall; at * cos(turn)",
        "b = min(0.14, 0.6 * thick)",
        "high = 2.2 * b",
        "foot = 0.78 * b",
        "lip = 0.84 * b",
        "bed_r = 0.7 * b",
        "low = 0.68 * b",
        "half_high = high / 2",
        "deep = 0.2 * high"
    ], width=340)
    pail = shape.formula_profile((1400, 500), {name: bucket[name] for name in ("foot", "b", "high", "lip", "bed_r", "half_high", "low", "deep")}, [
        "foot; 0", "b; high", "lip; high", "bed_r; half_high", "low; deep"
    ])
    stands = shape.part_node("frame", (1400, 940), {"origin": bucket["place"]})
    pail_part = shape.part_node("lathe", (1900, 500), {"frame": stands, "profile": pail, "segments": round_}, slot=1)

    # Two posts beside the wall carry a beam over a windlass with a crank beyond the post at +X.
    head = shape.formulas((900, 1300), {"wall": wall, "r": radius} | {name: sizes[name] for name in ("p", "post_x", "beam_y")}, [
        "half = p / 2",
        "post_back = -half",
        "post_top = beam_y - half",
        "wide = post_x + p",
        "left = -wide",
        "beam_low = beam_y - p",
        "beam_z = 0.4 * p",
        "beam_back = -beam_z",
        "rise = beam_y - wall",
        "share = 0.55 * rise",
        "axle_y = wall + share",
        "vec3 axle_at = 0; axle_y; 0",
        "vec3 along = 1; 0; 0",
        "drum = 0.6 * p",
        "shaft = 0.4 * drum",
        "minus = -wide",
        "drum_high = 0.6 * r",
        "drum_low = -drum_high"
    ], width=340)
    crank = shape.formulas((900, 2800), {name: head[name] for name in ("wide", "axle_y")} | {"p": sizes["p"]}, [
        "stem = 0.3 * p",
        "stem_left = wide - stem",
        "quarter = 0.25 * p",
        "stem_low = axle_y - quarter",
        "stem_back = -quarter",
        "far = 2.2 * p",
        "stem_high = axle_y + far",
        "tenth = 0.1 * p",
        "grip_left = wide - tenth",
        "from = 1.8 * p",
        "grip_low = axle_y + from",
        "to = 2.15 * p",
        "grip_high = axle_y + to",
        "out_reach = 1.4 * p",
        "grip_right = wide + out_reach",
        "grip_z = 0.2 * p",
        "grip_back = -grip_z"
    ], width=340)
    upright, level = {"map_mode": "along", "map_axis": "y", "slot": 1}, {"map_mode": "along", "map_axis": "x", "slot": 1}
    with shape.for_each((1900, 1300), "Well posts", "box", two, post_x=sizes["post_x"], half=head["half"], back=head["post_back"], top=head["post_top"]) as each:
        place = each.formulas(["side = 2 * i - 1", "x = side * post_x", "low_x = x - half", "high_x = x + half"])
        v = each.inputs
        each.boxes(((place["low_x"], 0.0, v["back"]), (place["high_x"], v["top"], v["half"]), upright))
    posts = each.node
    beam = shape.box((1900, 1760), (head["left"], head["beam_low"], head["beam_back"]), (head["wide"], sizes["beam_y"], head["beam_z"]), **level)
    spindle = shape.formula_profile((1400, 2280), {name: head[name] for name in ("shaft", "minus", "drum_low", "drum", "drum_high", "wide")}, [
        "shaft; minus", "shaft; drum_low", "drum; drum_low", "drum; drum_high", "shaft; drum_high", "shaft; wide"
    ])
    lying = shape.part_node("frame", (1400, 2720), {"origin": head["axle_at"], "direction": head["along"]}, form=5)
    drum = shape.part_node("lathe", (1900, 2280), {"frame": lying, "profile": spindle, "segments": round_}, phase="side", slot=1)
    stem = shape.box((1900, 2800), (crank["stem_left"], crank["stem_low"], crank["stem_back"]), (head["wide"], crank["stem_high"], crank["quarter"]), **upright)
    grip = shape.box((1900, 3320), (crank["grip_left"], crank["grip_low"], crank["grip_back"]), (crank["grip_right"], crank["grip_high"], crank["grip_z"]), **level)

    # Two slopes sharing a ridge along X, one solid, and a king post on the beam under the ridge at each end.
    gable = shape.formulas((900, 3900), {"r": radius} | {name: sizes[name] for name in ("p", "post_x", "beam_y")}, [
        "pair = 2 * p",
        "across = r + pair",
        "rise = across / 2",
        "span = r + p",
        "run = 1.15 * span",
        "slab = 0.35 * p",
        "half = post_x + pair",
        "raised = beam_y + rise",
        "ridge = raised - slab",
        "back = -run",
        "eave = ridge - rise",
        "eave_top = eave + slab",
        "ridge_top = ridge + slab",
        "left = -half",
        "king = 0.35 * p",
        "king_back = -king",
        "sink = 0.2 * p",
        "low = beam_y - sink",
        "nudge = 0.2 * slab",
        "high = ridge + nudge"
    ], width=340)
    slopes = shape.formula_profile((1400, 3900), {name: gable[name] for name in ("run", "eave", "ridge", "back", "eave_top", "ridge_top")}, [
        "run; eave", "0; ridge", "back; eave", "back; eave_top", "0; ridge_top", "run; eave_top"
    ])
    cover = shape.part_node("extrusion", (1900, 3900), {"outline": slopes, "front": gable["half"], "back": gable["left"]}, axis="x", map="along",
                            pieces=[[0, 1, 4, 5], [1, 2, 3, 4]], slot=1)
    with shape.for_each((1900, 4500), "King posts", "box", two, post_x=sizes["post_x"], **{name: gable[name] for name in ("king", "king_back", "low", "high")}) as each:
        place = each.formulas(["side = 2 * i - 1", "x = side * post_x", "low_x = x - king", "high_x = x + king"])
        v = each.inputs
        each.boxes(((place["low_x"], v["low"], v["king_back"]), (place["high_x"], v["high"], v["king"]), upright))
    kings = each.node

    chosen = shape.part_node("switch_part", (2400, 1700), {"index": roof})
    windlass = (posts, beam, drum, stem, grip)
    shape.join_option(chosen, 1, *windlass)
    shape.join_option(chosen, 2, *windlass, cover, kings)

    output = shape.shape_output(
        (3200, 0), (2860, 0), well_wall,
        id="prop.well", kit="prop", display_name="Well",
        description="Well at its origin: a ring wall of stone under a coping around a shaft, with a wooden bucket on its rim "
                    "toward +Z. With a crossbar two posts at +X and -X carry a beam over a windlass with a crank; with a gable "
                    "a roof of two slabs stands on them, its ridge along X.",
        tags=["obstacle", "decoration", "prop", "well", "size:1.5x2"], material_slots=["stone", "wood"], default_shading="smooth",
        collision="triangle_mesh", origin_rule="base_contains_origin"
    )
    shape.show_parts(pail_part, chosen)
    shape.connector((2520, 0), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.detail_count(segments)
    shape.from_base_handle(radius, "+x", at=(0.5, 0.25, 0.5))
    shape.from_base_handle(wall, "+y", at=((0.0, None), 0.5, (0.9, radius)))
    return shape



def author_barrel(editor):
    shape = Shape_author(editor, "Barrel", part="lathe")
    shape.image_zoom = 0.4
    height = shape.length((0, 0), "height", "From head to head", 0.9, (0.4, 2.0), (0.7, 1.2, 0.05), scale="meters", by_default=True)
    radius = shape.length((0, 420), "radius", "Radius of the staves at the middle", 0.3, (0.15, 1.0), (0.25, 0.4, 0.05), scale="meters", by_default=True)
    bulge = shape.input((0, 840), name="bulge", type="float", default=0.12, description="How much narrower the ends are than the middle", unit="ratio",
                        min=0.0, max=0.2, derive={"min": 0.06, "max": 0.18, "step": 0.02})
    hoops = shape.seeded_int((0, 1260), "hoops", "Iron hoops", 4, (2, 4), (2, 4))
    pose = shape.choice((0, 1680), "pose", "Standing, or lying along X between two chocks", ("upright", "lying"))
    shape.seed((-300, 0))
    segments = shape.seeded_int((0, 2100), "segments", "Staves around the barrel", 12, (8, 24))

    sizes = shape.formulas((340, 0), {"height": height, "radius": radius, "bulge": bulge, "hoops_in": ("int", hoops), "segments_in": ("int", segments),
                                      "pose": ("int", pose)}, [
        "int hoops = clamp(hoops_in, 2, 4)",
        "int sides = max(segments_in, 6)",
        "int parts = hoops + 1",                              # runs of staves, with a hoop between two
        "half = 0.5 * height",
        "minus_half = -half",
        "end_radius = radius * (1 - bulge)",
        "stave = clamp(0.08 * radius, 0.008, 0.04)",          # thickness of the staves at the chime
        "recess = min(0.04 * height, 0.05)",                  # how far a head lies inside the chime
        "hoop = clamp(0.03 * radius, 0.003, 0.012)",          # how far a hoop stands out
        "inner = end_radius - stave",
        # The widest ring: the staves' middle, or a hoop on a barrel that hardly bulges.
        "nearest = select(eq(hoops, 2), 0.78, select(eq(hoops, 3), 0, 0.48)) - 0.07",
        "widest = max(radius, radius * (1 - bulge * nearest ^ 2) + hoop)",
        "axis_h = widest * cos(pi / sides)",                  # a lying barrel rests on a side of its widest ring
        "lowest = select(eq(sides % 2, 0), -cos(pi / sides), -1)",
        "top = select(eq(pose, 1), axis_h - widest * lowest, height)",
        "vec3 stands = 0; half; 0",
        "vec3 lies = 0; axis_h; 0",
        "half_x = 0.18 * height",                             # of a chock
        "near_z = 0.3 * widest",
        "far_z = 0.74 * widest",
        "chock_high = 0.3 * widest"
    ], width=520)

    # From the lower head to the upper: stations a quarter apart, but where a hoop lies.
    start = shape.formula_profile((900, 0), sizes.take("inner", "end_radius", "half", "recess"),
                                  ["inner; recess - half; 0", "inner; -half; 0", "end_radius; -half; 0"])
    staves = []
    for g in range(-3, 4):
        t = 0.25 * g
        staves.append(f"if and(gt({t}, low_end + 0.04), lt({t}, limit - 0.04)): radius * (1 - bulge * {t * t}); half * {t}; 0")

    def center(index):
        two = f"select(eq({index}, 0), -0.78, 0.78)"
        three = f"select(eq({index}, 0), -0.78, select(eq({index}, 1), 0, 0.78))"
        four = f"select(eq({index}, 0), -0.84, select(eq({index}, 1), -0.48, select(eq({index}, 2), 0.48, 0.84)))"
        return f"select(eq(hoops, 2), {two}, select(eq(hoops, 3), {three}, {four}))"

    body = shape.formula_profile((900, 320), {"hoops": ("int", sizes["hoops"]), "radius": radius, **sizes.take("half", "hoop"), "bulge": bulge}, [
        "int banded = lt(i, hoops)",                          # a hoop ends this run of staves
        f"before_c = {center('i - 1')}",
        f"here_c = {center('i')}",
        "low_end = select(eq(i, 0), -1, before_c + 0.07)",
        "limit = select(banded, here_c - 0.07, 1)",
        "high = here_c + 0.07",
        *staves,
        "radius * (1 - bulge * limit ^ 2); half * limit; 0",
        "if banded: radius * (1 - bulge * limit ^ 2) + hoop; half * limit; 1",
        "if banded: radius * (1 - bulge * high ^ 2) + hoop; half * high; 1",
        "if banded: radius * (1 - bulge * high ^ 2); half * high; 1"
    ], count=sizes["parts"])
    shape.link(start, body, "before")
    shape.widths[body] = 500
    profile = shape.formula_profile((900, 1150), sizes.take("inner", "half", "recess"), ["inner; half; 0", "inner; half - recess; 0"])
    shape.link(body, profile, "before")

    standing = shape.part_node("frame", (900, 1450), {"origin": sizes["stands"]}, form=0)
    lying = shape.part_node("frame", (900, 1800), {"origin": sizes["lies"]}, form=5, direction=[1.0, 0.0, 0.0])
    upright = shape.part_node("lathe", (1500, 0), {"frame": standing, "profile": profile, "segments": sizes["sides"]}, node=shape.part, phase="side")
    rolled = shape.part_node("lathe", (1500, 500), {"frame": lying, "profile": profile, "segments": sizes["sides"]}, phase="side")

    # A chock on each side, its slope toward the barrel: a loft along +X.
    chocks = []
    for n, rows in enumerate((
        ["x; 0; near_z", "x; chock_high; far_z", "x; 0; far_z"],
        ["x; 0; -near_z", "x; 0; -far_z", "x; chock_high; -far_z"]
    )):
        points = shape.formula_points((900, 2200 + 420 * n), sizes.take("half_x", "near_z", "far_z", "chock_high"),
                                      ["x = select(eq(i, 0), -half_x, half_x)", *rows], count=2)
        chocks.append(shape.part_node("loft", (1500, 2200 + 700 * n), {"points": points}, ring_points=3, seam_point=0, map="along"))

    chosen = shape.part_node("switch_part", (2000, 0), {"index": pose, "option 0": upright})
    shape.join_option(chosen, 1, rolled, *chocks)

    shape.shape_output(
        (2700, 0), (2350, 0), chosen,
        id="prop.barrel", kit="prop", display_name="Barrel",
        description="Wooden barrel at its origin: staves bulging between two heads that lie inside the chime, bound by iron "
                    "hoops (slot metal). It stands upright, or lies along X on a side of its widest ring between two chocks.",
        tags=["obstacle", "decoration", "prop", "barrel", "size:0.6x0.9"], material_slots=["wood", "metal"],
        default_shading="smooth", collision="convex_hull", mirror_planes=["z"]
    )
    shape.connector((2000, 500), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((2000, 710), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", sizes["top"]))
    shape.detail_count(segments)
    shape.handle(height, "+y", "from_base", only_if=(pose, ["upright"]))
    for side in ("+x", "-x"):
        shape.handle(height, side, only_if=(pose, ["lying"]))
    for side in ("+x", "-x"):
        shape.handle(radius, side, "proportional", only_if=(pose, ["upright"]))
    for side in ("+z", "-z"):
        shape.handle(radius, side, "proportional", only_if=(pose, ["lying"]))
    return shape

def author_signpost(editor):
    shape = Shape_author(editor, "Signpost")
    shape.image_zoom = 0.5
    height = shape.length((0, 0), "height", "Size along Y", 0.8, (1.0, 6.0), (0.7, 0.9, 0.05), scale="wall_heights")
    arms = shape.seeded_int((0, 420), "arms", "Arrow boards", 2, (1, 4), (1, 4), by_default=True)
    length = shape.length((0, 840), "arm_length", "Length of a board", 0.6, (0.3, 1.5), (0.5, 0.8, 0.1), scale="meters")
    lean = shape.input((0, 1260), name="lean", type="float", default=2.0, description="How far the post leans from upright", unit="degrees",
                       min=0.0, max=6.0, derive={"min": 0.0, "max": 6.0, "step": 1.0, "by_default": True})
    seed = shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"height": height, "length": length, "lean": lean, "seed": ("int", seed)}, [
        f"heading = {drawn(0, 0, '2 * pi')}",
        "slope = tan(rad(lean))",
        "lean_x = slope * cos(heading)",
        "lean_z = -slope * sin(heading)",
        "half = clamp(0.022 * height, 0.035, 0.07)",  # of the post
        "foot = 2.2 * half", "minus_foot = -foot", "foot_high = 1.2 * half",
        "board = clamp(0.28 * length, 0.1, 0.26)",    # height of a board
        "thick = min(0.03, 0.25 * board)",
        "first = height - 3 * half - 0.6 * board",
        "pitch = min(1.25 * board, (first - 0.35 * height) / 4)"
    ], width=360)
    foot = shape.box((1500, 0), (sizes["minus_foot"], 0.0, sizes["minus_foot"]), (sizes["foot"], sizes["foot_high"], sizes["foot"]), node=shape.part)
    leaning = shape.part_node("frame", (1100, 900), {"lean x": sizes["lean_x"], "lean z": sizes["lean_z"]}, form=2)
    # A square post under a point.
    post = shape.turned((1500, 560), {"half": sizes["half"], "height": height}, ["half * sqrt(2); 0.4 * half", "half * sqrt(2); height - 2 * half"],
                        {"frame": leaning, "top y": height}, segments=4, phase="side", top="point")

    with shape.for_each((1500, 1080), "Boards", "extrusion", arms, seed=("int", seed), length=length,
                        **sizes.take("lean_x", "lean_z", "half", "board", "thick", "first", "pitch")) as each:
        # The board lies against the post's side, off its corners, its point ahead.
        place = each.formulas([
            f"turn = {drawn('2 * i + 1', 0, '2 * pi')}",
            f"y = first - pitch * (i + {drawn('2 * i + 2', -0.1, 0.1)})",
            "vec3 ahead = cos(turn); 0; -sin(turn)",
            "off = half * (abs(ahead.x) + abs(ahead.z)) + thick + 0.004",
            "vec3 at = lean_x * y - off * ahead.z; y; lean_z * y + off * ahead.x",
            "back = -thick"
        ], width=480, seed=("int", each.inputs["seed"]))
        frame = shape.part_node("frame", (1460, 0), {"origin": place["at"], "direction": place["ahead"]}, form=1)
        arrow = shape.formula_profile((1460, 420), {name: each.inputs[name] for name in ("length", "board")}, [
            "neck = 0.78 * length - 0.8 * board",
            "-0.22 * length; -board / 2", "neck; -board / 2", "0.78 * length; 0", "neck; board / 2", "-0.22 * length; board / 2"
        ])
        shape.part_node("extrusion", (1860, 0), {"frame": frame, "outline": arrow, "back": place["back"]}, node=each.part, axis="z", front=0.0, map_space="piece")
        shape.placed[each.output] = (2220, 0)

    shape.shape_output(
        (2300, 0), (1900, 0), foot,
        id="prop.signpost", kit="prop", display_name="Signpost",
        description="Signpost at its origin: a square post under a point, on a foot block, leaning in a seeded direction, "
                    "with one to four arrow boards against its sides at seeded headings, one under the other.",
        tags=["decoration", "obstacle", "prop", "sign", "size:0.6x2.4"], material_slots=["wood"], collision="triangle_mesh"
    )
    shape.show_parts(post, each.node)
    shape.connector((1900, 500), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.from_base_handle(height, "+y", at=((0.0, None), 0.5, (0.0, None)))
    return shape


def bevelled_region_solid(shape, position, solid, rims, width, **edges):
    """The part of a region solid with the rims of its faces `rims`, a selection, bevelled. The solid becomes a mesh for the bevel and
    a part again. An end of a region solid is made of convex faces, and the bevel moves their corners, which can leave a corner
    straight or turned inward: so these faces go through a triangulate node, apart from the others, and a weld makes one skin of
    both."""
    x, y = position
    mesh = shape.part_node("part_to_geometry", (x, y), {"part": solid})
    # No slide: it would follow the edges inside a flat end, which no one sees, and leave the bevel uneven.
    bevelled = shape.part_node("bevel_edges", (x + 340, y), {"geometry": mesh, "selection": rims, "width": width}, loop_slide=False)
    others = shape.part_node("select_combine", (x + 340, y + 560), {"a": rims}, operation="not")
    parts = []
    for row, (dropped, triangles) in enumerate(((rims, False), (others, True))):
        at = y + 420 * row
        kept = shape.part_node("delete_faces", (x + 680, at), {"geometry": bevelled, "selection": dropped})
        if triangles:
            kept = shape.part_node("triangulate", (x + 1020, at), {"in": kept})
        mapped = shape.part_node("kit_map", (x + 1360, at), {"in": kept})
        parts.append(shape.part_node("geometry_part", (x + 1700, at), {"geometry": mapped}, mesh_kind="surface", **edges))
    return shape.weld((x + 2040, y), *parts)


def author_cog_wheel(editor):
    shape = Shape_author(editor, "Cog wheel", part="extrude_region")
    shape.image_zoom = 0.4
    diameter = shape.length((0, 0), "diameter", "Size over the teeth", 0.8, (0.3, 4.0), (0.6, 1.2, 0.1), scale="meters")
    teeth = shape.seeded_int((0, 260), "teeth", "Teeth", 16, (8, 24), (10, 20))
    thickness = shape.length((0, 520), "thickness", "Size along Y", 0.08, (0.03, 0.5), (0.06, 0.12, 0.02), scale="meters")
    bore = shape.length((0, 780), "bore", "Diameter of the bore; at most a quarter of the wheel inside its teeth", 0.1, (0.02, 1.0), (0.08, 0.14, 0.02), scale="meters")
    spokes = shape.seeded_int((0, 1040), "spokes", "Spokes between the hub and the rim", 5, (3, 6), (4, 6))
    bevel = shape.length((0, 1300), "bevel", "Width of the bevel of the upper rims; at most what the teeth, the spokes and the thickness have room for", 0.01,
                         (0.002, 0.05), (0.005, 0.015, 0.005), scale="meters")
    shape.seed((-300, 0))
    arc = shape.add("detail", (0, 1560), own=4, least=2, most=8)  # edges of the round of a root; a window's corner has half of them

    # Every size is a share of the wheel, so every value in range gives a wheel. A tooth is a flat top between two flanks; the flanks
    # of two teeth meet in a V, which the fillet rounds: the root. The rim and the hub are polygons with three sides to a spoke,
    # so a window between two spokes has straight edges, which its corners need for their fillets.
    sizes = shape.formulas((340, 0), {"diameter": diameter, "teeth": ("int", teeth), "thickness": thickness, "bore": bore, "spokes": ("int", spokes),
                                      "bevel": bevel, "arc": ("int", (arc, "count"))}, [
        "tip = diameter / 2",
        "angle = 2 * pi / teeth",
        "tooth = min(tip * sin(angle / 2), 0.22 * tip)",        # height of a tooth: half the pitch, less where teeth are few
        "land = 0.15 * angle",                                  # half the angle of the top of a tooth
        "crest = tip / cos(land)",                             # its corners: the middle of the top is at the diameter
        "valley = tip - tooth",                                # where two flanks meet
        "fx = crest * cos(angle / 2 - land) - valley",          # a flank, from the V
        "fy = crest * sin(angle / 2 - land)",
        "half = atan2(fy, fx)",                                # half the angle of the V
        "fillet = 0.45 * sqrt(fx * fx + fy * fy) * fy / fx",    # the fillet takes 0.45 of a flank
        "fillet_chord = 1.05 * fillet * (1 - cos((pi - 2 * half) / (2 * arc)))",
        "seat = valley + fillet / sin(half) - fillet",           # the root circle
        "hole = min(bore / 2, 0.25 * seat)",
        "hole_chord = 1.05 * hole * (1 - cos(pi / (4 * arc)))",
        "int sides = 3 * spokes",
        "rim = 0.86 * seat",                                   # the corners of the rim's inside
        "hub = max(1.5 * hole + 0.06 * seat, 0.22 * seat) / cos(pi / sides)",
        "side = 2 * hub * sin(pi / sides)",                    # a side of the hub
        "arm = min(0.14 * seat, 0.9 * side)",                  # width of a spoke
        "half_arm = arm / 2",
        "notch = half_arm / sin(pi / spokes)",                 # where two spokes meet, inside the hub
        "corner = 0.3 * side",                                 # of a window
        "corner_chord = 1.05 * corner * (1 - cos(pi / (1.6 * arc)))",        # half the edges of a root: a corner turns by 110 degrees at most
        "chamfer = min(min(bevel, 0.3 * thickness), min(0.5 * crest * sin(land), 0.3 * arm))",
        "top = thickness",
        "vec3 axis = 0; thickness; 0",
    ], width=600)

    # The outline of the teeth, counter-clockwise from the tooth on +x: its two corners, then the V to the next tooth.
    outline = shape.formula_profile((1060, 0), sizes.take("crest", "land", "valley"), [
        "turn = 2 * pi * i / n",
        "crest * cos(turn - land); crest * sin(turn - land)",
        "crest * cos(turn + land); crest * sin(turn + land)",
        "valley * cos(turn + pi / n); valley * sin(turn + pi / n)",
    ], count=teeth)
    shape.widths[outline] = 520
    toothed = shape.part_node("region_from_profile", (1640, 0), {"profile": outline})
    rooted = shape.part_node("region_fillet", (1980, 0), {"region": toothed, "radius": sizes["fillet"], "chord error": sizes["fillet_chord"]}, corners="concave")

    # The windows: the ring between the hub and the rim, less a star of spokes, its corners rounded.
    inside = shape.part_node("region_polygon", (1060, 560), {"sides": sizes["sides"], "circumradius": sizes["rim"]})
    hub = shape.part_node("region_polygon", (1060, 980), {"sides": sizes["sides"], "circumradius": sizes["hub"]})
    star = shape.formula_profile((1060, 1400), sizes.take("seat", "half_arm", "notch"), [
        "turn = 2 * pi * i / n",
        "c = cos(turn)",
        "s = sin(turn)",
        "seat * c + half_arm * s; seat * s - half_arm * c",
        "seat * c - half_arm * s; seat * s + half_arm * c",
        "notch * cos(turn + pi / n); notch * sin(turn + pi / n)",
    ], count=spokes)
    shape.widths[star] = 520
    spoked = shape.part_node("region_from_profile", (1640, 1400), {"profile": star})
    windows = shape.add("region_boolean", (1640, 700), operation="difference")
    shape.link(inside, windows, "a")
    for source in (hub, spoked):
        shape.link(source, windows, "b")
    # The sides of the rim and of the hub turn by 40 degrees at most where they meet: those corners stay.
    rounded = shape.part_node("region_fillet", (1980, 700), {"region": windows, "radius": sizes["corner"], "chord error": sizes["corner_chord"]}, least_turn=45.0)
    bored = shape.part_node("region_circle", (1640, 1820), {"radius": sizes["hole"], "chord error": sizes["hole_chord"]})
    wheel = shape.add("region_boolean", (2320, 0), operation="difference")
    shape.link(rooted, wheel, "a")
    for source in (rounded, bored):
        shape.link(source, wheel, "b")

    # It lies: the region is (x, z) about the axis y, and the upper end has the tag top. As edges the faces of the top are
    # their rims: of the teeth, of the windows and of the bore.
    solid = shape.part_node("extrude_region", (2660, 0), {"region": wheel, "front": thickness}, node=shape.part, axis="y", back=0.0)
    rims = shape.add("select_tag", (2660, 560), tag="top")
    part = bevelled_region_solid(shape, (3000, 0), solid, rims, sizes["chamfer"], edges="hard")

    shape.shape_output(
        (5720, 0), (5380, 0), part,
        id="prop.cog_wheel", kit="prop", display_name="Cog wheel",
        description="Cast cog wheel lying flat, its axis along Y: teeth with round roots around a rim that spokes join to a bored hub, "
                    "made as one 2D region and extruded, with the upper rims bevelled. It is a piece of old machinery to lay down, "
                    "lean or hang; the gear of the machine kit is the one that meshes.",
        tags=["decoration", "obstacle", "prop", "gear", "size:0.8x0.1"], material_slots=["metal"],
        hard_edge_angle=40.0, default_shading="smooth", collision="triangle_mesh", require_closed=True
    )
    shape.connector((5040, 860), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((5040, 1070), "axis", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("position", sizes["axis"]))
    # The tooth on +x has its top at the diameter; on -x an odd count has a root.
    shape.handle(diameter, "+x", kind="line")
    shape.handle(thickness, "+y", "from_base", at=((0.35, diameter), 0.5, 0.5))
    return shape



def author_bracket(editor):
    shape = Shape_author(editor, "Angle bracket", part="extrude_region")
    shape.image_zoom = 0.4
    width = shape.length((0, 0), "width", "Size along X", 0.2, (0.08, 1.0), (0.15, 0.3, 0.05), scale="meters")
    height = shape.length((0, 260), "height", "Height of the leg that stands", 0.25, (0.1, 1.0), (0.2, 0.35, 0.05), scale="meters")
    depth = shape.length((0, 520), "depth", "Size along Z: the foot, with the leg at its back", 0.25, (0.1, 1.0), (0.2, 0.35, 0.05), scale="meters")
    thickness = shape.length((0, 780), "thickness", "Thickness of the foot and the leg; at most a quarter of the depth and of the height", 0.02, (0.008, 0.08),
                             (0.015, 0.03, 0.005), scale="meters")
    holes = shape.seeded_int((0, 1040), "holes", "Bolt holes in the leg and slots in the foot, side by side", 2, (1, 3), (1, 3))
    bolt = shape.length((0, 1300), "bolt", "Diameter of a bolt hole and width of a slot; at most what the width and the flats have room for", 0.016,
                        (0.004, 0.05), (0.012, 0.02, 0.004), scale="meters")
    bevel = shape.length((0, 1560), "bevel", "Width of the bevel of the long outer edges; at most 0.3 of the thickness", 0.004, (0.001, 0.02),
                         (0.002, 0.006, 0.002), scale="meters")
    shape.seed((-300, 0))
    arc = shape.add("detail", (0, 1820), own=4, least=2, most=8)  # edges of a quarter turn: of the fillet, a hole and the end of a slot

    # Every size that has no handle is a share of those that have one, so every value in range gives a bracket with its holes.
    sizes = shape.formulas((340, 0), {"width": width, "height": height, "depth": depth, "thickness": thickness, "holes": ("int", holes), "bolt": bolt,
                                      "bevel": bevel, "arc": ("int", (arc, "count"))}, [
        "wall = min(thickness, 0.25 * min(depth, height))",
        "back = -depth / 2",
        "right = width / 2",
        "left = -right",
        "leg_at = back + wall / 2",                              # the middle of the leg, along z
        "leg_middle = height / 2",
        "foot_middle = wall / 2",
        "fillet = 0.8 * wall",                                   # of the corner between the foot and the leg
        "quarter_chord = 1.05 * (1 - cos(pi / (4 * arc)))",      # the chord error of a quarter turn of the radius 1 with `arc` edges
        "fillet_chord = fillet * quarter_chord",
        "free_z = depth - wall - fillet",                        # the flat of the foot, and of the leg
        "free_y = height - wall - fillet",
        "hole = min(min(bolt, 0.4 * width / holes), 0.3 * min(free_z, free_y))",
        "hole_radius = hole / 2",
        "hole_chord = hole_radius * quarter_chord",
        "slot = min(0.6 * free_z, 3 * hole)",                    # its length, the round ends included
        "slot_z = back + wall + fillet + free_z / 2",
        "hole_y = wall + fillet + free_y / 2",
        "cut_low = -wall",                                       # the cutters reach through the foot and through the leg
        "cut_high = 2 * wall",
        "cut_back = back - wall",
        "cut_front = back + 2 * wall",
        "chamfer = min(bevel, 0.3 * wall)",
        "front = depth / 2",
    ], width=600)

    # The section, seen along x: region x is z and region y is up. Each source names its edges, and the sides have the names.
    foot = shape.part_node("region_rectangle", (1060, 0), {"size x": depth, "size y": sizes["wall"]}, edge_name="foot")
    foot_at = shape.part_node("region_transform", (1400, 0), {"region": foot, "y": sizes["foot_middle"]})
    leg = shape.part_node("region_rectangle", (1060, 420), {"size x": sizes["wall"], "size y": height}, edge_name="leg")
    leg_at = shape.part_node("region_transform", (1400, 420), {"region": leg, "x": sizes["leg_at"], "y": sizes["leg_middle"]})
    angle = shape.part_node("region_boolean", (1740, 0), {"a": foot_at, "b": leg_at}, operation="union")
    # The union keeps a point where an edge of one rectangle ends in the middle of an edge of the other; the L has six corners.
    plain = shape.part_node("region_simplify", (2080, 0), {"region": angle}, tolerance=0.00001)
    section = shape.part_node("region_fillet", (2420, 0), {"region": plain, "radius": sizes["fillet"], "chord error": sizes["fillet_chord"]}, corners="concave")
    solid = shape.part_node("extrude_region", (2760, 0), {"region": section, "front": sizes["right"], "back": sizes["left"]}, node=shape.part, axis="x")
    mesh = shape.part_node("part_to_geometry", (3100, 0), {"part": solid})

    # The long outer edges: where two sides meet at a corner. The edges of the fillet turn by less, and the ends have the tag cap.
    sides = shape.add("select_tag", (2760, 620), tag="side")
    meet = shape.part_node("select_between", (3100, 620), {"a": sides, "b": sides})
    corners = shape.part_node("select_sharp", (3100, 860), {}, angle=60.0)
    edges = shape.part_node("select_combine", (3440, 620), {"a": meet, "b": corners}, operation="and")
    bevelled = shape.part_node("bevel_edges", (3440, 0), {"geometry": mesh, "selection": edges, "width": sizes["chamfer"]}, loop_slide=False)

    # The cutters: for each hole a slot through the foot and a round hole through the leg, made of regions as the bracket is.
    with shape.for_each((2760, 1300), "Holes", "extrude_region", holes, **sizes.take("hole", "hole_radius", "hole_chord", "slot", "slot_z", "hole_y", "cut_low",
                                                                                   "cut_high", "cut_back", "cut_front"), width=width) as each:
        place = each.formulas(["x = width * ((i + 0.5) / n - 0.5)"], width=420, n=each.n)
        slot = shape.part_node("region_slot", (900, 340), {"length": each.inputs["slot"], "width": each.inputs["hole"], "chord error": each.inputs["hole_chord"]})
        # The slot runs along z: for the axis y region x is x and region y is z.
        slot_at = shape.part_node("region_transform", (1240, 340), {"region": slot, "x": place["x"], "y": each.inputs["slot_z"]}, rotation=90.0)
        shape.part_node("extrude_region", (1580, 340), {"region": slot_at, "front": each.inputs["cut_high"], "back": each.inputs["cut_low"]}, node=each.part, axis="y")
        round_hole = shape.part_node("region_circle", (900, 860), {"radius": each.inputs["hole_radius"], "chord error": each.inputs["hole_chord"]})
        round_at = shape.part_node("region_transform", (1240, 860), {"region": round_hole, "x": place["x"], "y": each.inputs["hole_y"]})
        drill = shape.part_node("extrude_region", (1580, 860), {"region": round_at, "front": each.inputs["cut_front"], "back": each.inputs["cut_back"]}, axis="z")
        shape.link(drill, each.output, "part")
        shape.placed[each.output] = (1920, 340)
    cutters = shape.part_node("part_to_geometry", (3100, 1300), {"part": each.node})
    cut = shape.part_node("mesh_boolean", (3780, 0), {"A": bevelled, "B": cutters}, operation=2)  # difference
    mapped = shape.part_node("kit_map", (4120, 0), {"in": cut})
    part = shape.part_node("geometry_part", (4460, 0), {"geometry": mapped}, edges="hard")

    shape.shape_output(
        (5480, 0), (5140, 0), part,
        id="prop.bracket", kit="prop", display_name="Angle bracket",
        description="Steel angle bracket standing on its foot, the leg at the back: an L section with a filleted corner, made as a 2D "
                    "region and extruded along X, its long outer edges bevelled, with slots through the foot and bolt holes "
                    "through the leg. It holds a post, a beam or a machine to the floor; turned over it carries a shelf.",
        tags=["decoration", "obstacle", "prop", "bracket", "size:0.2x0.25"], material_slots=["metal"],
        hard_edge_angle=40.0, default_shading="smooth", collision="triangle_mesh", require_closed=True,
        origin_rule="base_contains_origin", mirror_planes=["x"]
    )
    shape.connector((4800, 620), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    back = shape.connector((4800, 830), "back", SIDES["-z"], at=("z", sizes["back"]))
    shape.link(sizes["leg_middle"], back, "y")
    # The ends and the foot reach the ground, where their grips stand; the leg is at the back.
    for side in ("+x", "-x", "+z", "-z"):
        shape.handle(width if side.endswith("x") else depth, side, at=(0.5, (0.0, None), 0.5))
    shape.handle(height, "+y", "from_base", at=(0.5, 0.5, (-0.5, depth)))
    return shape


def author_crate_open(editor):
    shape = Shape_author(editor, "Open crate", part="extrude_region")
    shape.image_zoom = 0.4
    width = shape.length((0, 0), "width", "Size along X, over the corner posts", 0.8, (0.3, 3.0), (0.6, 1.2, 0.1), scale="meters")
    height = shape.length((0, 260), "height", "Size along Y, to the tops of the corner posts", 0.5, (0.2, 2.0), (0.4, 0.8, 0.1), scale="meters")
    depth = shape.length((0, 520), "depth", "Size along Z, over the corner posts", 0.6, (0.3, 3.0), (0.5, 0.9, 0.1), scale="meters")
    wall = shape.length((0, 780), "wall", "Thickness of the boards of the sides and the floor", 0.03, (0.01, 0.1), (0.02, 0.04, 0.01), scale="meters")
    frame = shape.length((0, 1040), "frame", "Width of the flat frame around the sunk panel of a side; at most what leaves a panel", 0.06, (0.02, 0.3),
                         (0.04, 0.08, 0.02), scale="meters")
    shape.seed((-300, 0))

    # Every size without a handle is a share of those that have one, so every value in range gives a crate. The box stands between
    # the posts: they reach under it as feet and over its rim, and stand out of its sides.
    sizes = shape.formulas((340, 0), {"width": width, "height": height, "depth": depth, "wall": wall, "frame": frame}, [
        "least = min(min(width, depth), height)",
        "post = clamp(0.1 * least, 0.03, 0.09)",               # a corner post's width and depth
        "lip = 0.25 * post",                                   # how far the posts stand out of the sides
        "foot = 0.5 * post",                                   # the floor over the ground
        "rim = height - 0.2 * post",                           # the upper edge of the sides
        "box_x = width - 2 * lip",
        "box_z = depth - 2 * lip",
        "cover = post - lip",                                  # what a post covers of each end of a side
        "room = 0.35 * min(min(box_x, box_z), rim - foot) - cover",
        "rail = min(frame, room)",                             # the frame beside a post
        "margin = cover + rail",                               # the first inset: from the edge of a side to its panel
        "slope = min(0.4 * wall, 0.5 * rail)",                 # the second one: how deep the panel is sunk, and its slope as wide
        "sunk = -slope",
        "vec3 post_at = width / 2 - post / 2; height / 2; depth / 2 - post / 2",
        "vec3 across = 0; 0; 1",
        "vec3 top_at = 0; height; 0",
    ], width=600)

    # The box: a rectangle extruded along y, whose sides have the tag side and whose upper end has the tag top.
    outline = shape.part_node("region_rectangle", (1060, 0), {"size x": sizes["box_x"], "size y": sizes["box_z"]})
    solid = shape.part_node("extrude_region", (1400, 0), {"region": outline, "front": sizes["rim"], "back": sizes["foot"]}, node=shape.part, axis="y")
    mesh = shape.part_node("part_to_geometry", (1740, 0), {"part": solid})
    top = shape.add("select_tag", (1740, 420), tag="top")
    opened = shape.part_node("delete_faces", (2080, 0), {"geometry": mesh, "selection": top})
    boards = shape.part_node("shell", (2420, 0), {"geometry": opened, "thickness": wall})

    # The outer sides: the shell gives its inner surface the tag inner. One inset leaves a flat frame around each, whose faces get
    # the tag rim; a second one sinks what is no rim, and that panel gets the second material.
    side = shape.add("select_tag", (2080, 620), tag="side")
    inner = shape.add("select_tag", (2080, 780), tag="inner")
    outer = shape.part_node("select_combine", (2420, 620), {"a": side, "b": inner}, operation="without")
    framed = shape.part_node("inset_faces", (2760, 0), {"geometry": boards, "selection": outer, "thickness": sizes["margin"]}, mode="individual")
    rim = shape.add("select_tag", (2420, 860), tag="rim")
    panels = shape.part_node("select_combine", (2760, 620), {"a": outer, "b": rim}, operation="without")
    sunk = shape.part_node("inset_faces", (3100, 0), {"geometry": framed, "selection": panels, "thickness": sizes["slope"], "depth": sizes["sunk"]}, mode="individual")
    panelled = shape.part_node("set_material", (3440, 0), {"geometry": sunk, "selection": panels}, slot=1)
    mapped = shape.part_node("kit_map", (3780, 0), {"in": panelled})
    part = shape.part_node("geometry_part", (4120, 0), {"geometry": mapped}, edges="hard", slots="of_facets")

    # The posts: one at the corner of +x and +z, mirrored over the plane of x and then over that of z.
    post = shape.part_node("mesh_box", (1060, 1300), {"x size": sizes["post"], "y size": height, "z size": sizes["post"]}, subdivisions=[0, 0, 0])
    post_at = shape.part_node("transform", (1400, 1300), {"in": post, "translation": sizes["post_at"]})
    pair = shape.part_node("mirror", (1740, 1300), {"geometry": post_at})
    four = shape.part_node("mirror", (2080, 1300), {"geometry": pair, "normal": sizes["across"]})
    posts_mapped = shape.part_node("kit_map", (2420, 1300), {"in": four})
    posts = shape.part_node("geometry_part", (2760, 1300), {"geometry": posts_mapped}, edges="hard")

    shape.shape_output(
        (5140, 0), (4800, 0), part,
        id="prop.crate_open", kit="prop", display_name="Open crate",
        description="Open box of boards between four corner posts, which are its feet and stand over its rim: a box whose top a "
                    "selection deletes, shelled to the thickness of the boards, with a sunk panel in a flat frame on each outer "
                    "side. It holds goods, earth or tools, and the posts carry the next one.",
        tags=["obstacle", "decoration", "prop", "crate", "container", "stack", "size:0.8x0.5"], material_slots=["wood", "trim"],
        collision="triangle_mesh", hard_edge_angle=40.0, default_shading="smooth", require_closed=True, mirror_planes=["x", "z"]
    )
    shape.show_parts(posts)
    shape.connector((4460, 620), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((4460, 830), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("position", sizes["top_at"]))
    # Each grip is on the outer edge of a post of its own, as the sides stand back from the bounds.
    for parameter, side_name, along in ((width, "+x", (0.5, 0.5, 1.0)), (width, "-x", (0.5, 0.5, 0.0)), (depth, "+z", (0.0, 0.5, 0.5)), (depth, "-z", (1.0, 0.5, 0.5))):
        shape.handle(parameter, side_name, at=along)
    shape.from_base_handle(height, "+y", at=(1.0, 0.5, 1.0))
    return shape


AUTHORS = {"prop.signpost": author_signpost, "prop.crate": author_crate, "prop.pot": author_pot, "prop.table": author_table, "prop.market_stall": author_market_stall, "prop.cart": author_cart, "prop.well": author_well, "prop.barrel": author_barrel, "prop.cog_wheel": author_cog_wheel, "prop.bracket": author_bracket, "prop.crate_open": author_crate_open}
