"""Kit nature: the plants whose leaves are on a leaf_arc, and the palms."""

from .common import Shape_author, Stream, float_rows, pick, rounded_rows

GOLDEN = 2.39996323  # radians from one leaf of a spiral to the next
# The c4 share by the taper, erhe::scene::c_wind_c4_share_taper_*.
WIND_TAPER = {0.05: 0.772647, 0.1: 0.545333, 0.2: 0.256802, 0.3: 0.063116}
SWAY = Stream("wind")  # the phases of the branches, in their order
ARC_ROWS = ("base", "azimuth", "length", "elevation", "end_elevation", "power", "roll", "twist", "lowest", "at")


def wind(flexibility, taper, branch_flexibility, branch_taper, leaves):
    """The field wind of a shape whose leaves are on branches."""
    return {"flexibility": flexibility, "c4_share": WIND_TAPER[taper], "level1_flexibility": branch_flexibility, "level1_c4_share": WIND_TAPER[branch_taper],
            "leaf_amplitude": leaves, "data": "branches"}


def radians(degrees):
    return f"({degrees}) * 0.017453292519943295"


def around(angle, reach, x="0", z="0"):
    """The x and the z so far from x and z, in the direction of the angle around +Y."""
    return f"{x} + ({reach}) * cos({angle})", f"{z} - ({reach}) * sin({angle})"


def station_rows(tables, slot="-1", form=None):
    """The rows of the stations of a ribbon: a table has (at, half width, lift, depth) for each. With two tables the flag form picks the first."""
    def column(n):
        texts = [pick("i", [station[n] for station in table]) for table in tables]
        return texts[0] if len(texts) == 1 else f"select({form}, {texts[0]}, {texts[1]})"

    return [f"{column(0)}; {column(1)}; {column(2)}", f"{column(3)}; {slot}; 0"]


def add_arc(shape, position, rows, names=None, **constants):
    """A leaf_arc whose pins take the rows of their names, or those that names gives: {pin: source}."""
    links = {name.replace("_", " "): rows[name] for name in ARC_ROWS if name in rows}
    return shape.part_node("leaf_arc", position, {**links, **(names or {})}, **constants)


def on_branch(shape, position, arc, phase, part, node=None, weight=None, **parameters):
    """The part on the wind branch from the root to the tip of an arc; weight is the source of the one weight of its points."""
    links = {"part": part, "root": (arc, "root"), "tip": (arc, "tip"), "phase": phase}
    if weight is not None:
        links["weight"] = weight
        parameters["weights"] = "one"
    return shape.part_node("wind_branch", position, links, node=node, **parameters)


def fluttering(shape, position, part, attachment, inner=None, node=None, **parameters):
    """The part as a leaf that is held at the attachment."""
    return shape.part_node("leaf_coordinate", position, {"part": part, "attachment": attachment, **({} if inner is None else {"inner": inner})}, node=node, **parameters)


def low_stem(shape, position, rows, inputs, sides, count, links, **parameters):
    """A stem without draws: a loft of rings on the ground, at (height share, radius share) `level` and `wide` of the rows, up to a point."""
    rings = shape.formula_points((position[0] - 560, position[1]), inputs, [
        *rows,
        *rounded_rows("angle = 2 * pi * j / m", "lean_x * level * level + radius * wide * cos(angle); level * height; lean_z * level * level - radius * wide * sin(angle)")
    ], count=count, around=sides)
    return shape.part_node("loft", position, {"points": rings, "ring points": sides, **links}, first_end="point", last_end="point", cells="1", **parameters)


GRASS_FORMS = ["grass", "reed", "pampas"]
GRASS_BLADE = [(0.0, 0.60, 0.20, 0.40), (0.25, 1.0, 0.25, 0.35), (0.50, 0.90, 0.22, 0.30), (0.74, 0.62, 0.16, 0.22), (0.92, 0.26, 0.08, 0.12)]
REED_CANE = [(0.0, 1.0, 0, 1.0), (0.50, 0.85, 0, 0.85), (0.96, 0.55, 0, 0.55)]
GRASS_EAR = [(0.0, 1.0, 0, 1.0), (0.70, 0.80, 0, 0.80), (0.75, 2.80, 0, 2.80), (0.87, 3.0, 0, 3.0), (0.96, 1.30, 0, 1.30)]
PAMPAS_PLUME = [(0.0, 1.0, 0, 1.0), (0.56, 0.80, 0, 0.80), (0.66, 5.0, 0, 4.0), (0.80, 4.40, 0, 3.40), (0.93, 2.20, 0, 1.80)]
REED_PANICLE = [(0.0, 0.60, 0, 0.60), (0.25, 2.60, 0, 2.20), (0.62, 2.0, 0, 1.60), (0.90, 0.80, 0, 0.70)]


def reed_cane(draws, index, canes):
    """The rows of the arc of a reed's cane."""
    x, z = around("azimuth", f"reach * sqrt(({index} + 0.5) / {canes})")
    return [
        f"int first = 1 + 4 * {index}",
        *rounded_rows(
            f"azimuth = turn + {GOLDEN} * {index} + 0.3 * {draws.signed('first')}",
            f"lean = {radians(f'2 + 12 * spread * {draws.unit('first + 1')}')}",
            f"vec3 base = {x}; 0.02 * height; {z}",
            f"length = height * {draws.between('first + 2', 0.72, 0.86)}",
            "elevation = 0.5 * pi - 0.5 * lean",
            "end_elevation = 0.5 * pi - 1.5 * lean"
        ),
        f"phase = {SWAY.unit(index)}"
    ]


def author_grass_tuft(editor):
    draws = Stream("grass tuft")
    shape = Shape_author(editor, "Grass Tuft", part="loft")
    shape.image_zoom = 0.5
    form = shape.choice((0, 0), "form", "Grass, reed or pampas", GRASS_FORMS)
    height = shape.length((0, 420), "height", "Height of the tallest stalk", 0.6, (0.1, 3.0), (0.2, 2.0, 0.05), scale="meters", by_default=True)
    blades = shape.seeded_int((0, 840), "blades", "Blades; a reed has a cane for every three", 16, (4, 40), (8, 24), by_default=True)
    spread = shape.input((0, 1260), name="spread", type="float", default=0.5, description="How far the blades lean and arch out", unit="ratio", min=0.0, max=1.0,
                         derive={"min": 0.2, "max": 0.8, "step": 0.05})
    seed = shape.seed((-300, 0))
    detail = shape.add("detail", (0, 1680), own=6, least=4, most=12)
    factor = (detail, "factor")

    # The draws: 0 the turn; six for each blade and then five for each stalk; of a reed four for each cane and then three for each leaf.
    sizes = shape.formulas((400, 0), {"seed": ("int", seed), "form": ("int", form), "height": height, "blades": ("int", blades), "spread": spread}, [
        "bool reed = eq(form, 1)",
        "bool pampas = eq(form, 2)",
        "int tufts = select(reed, 0, blades)",
        "int stalks = select(reed, 0, select(pampas, 2 + floor(blades / 6), 1 + floor(blades / 10)))",
        "int stands = max(2, floor(blades / 3))",
        "int canes = select(reed, stands, 0)",
        "int leaves = select(reed, blades, 0)",
        *rounded_rows(
            f"turn = {draws.turn(0)}",
            "reach = select(reed, 0.16 * height * (0.4 + spread), select(pampas, 0.07, 0.09) * height * (0.6 + 0.8 * spread))",
            "radius = select(reed, 0.035 * height, 1.3 * reach)",
            "mound = select(reed, 0.02, select(pampas, 0.07, 0.05)) * height",
            "vec3 mound_top = 0; select(reed, 0.025, select(pampas, 0.09, 0.065)) * height; 0",
            "around = 2 * pi * radius"
        )
    ], width=620)
    common = {"height": height, "spread": spread, "seed": ("int", seed), "detail": factor, **sizes.take("reach", "turn")}

    tussock = low_stem(shape, (1500, -520), ["level = 0.55 * i", "wide = 1 - 0.2 * i"], {"lean_x": 0.0, "lean_z": 0.0, "radius": sizes["radius"], "height": sizes["mound"]}, (detail, "count"), 2,
                       {"last point": sizes["mound_top"], "around length": sizes["around"]}, node=shape.part)

    blade_stations = shape.formula_points((800, 700), {}, station_rows([GRASS_BLADE]), count=len(GRASS_BLADE))
    with shape.for_each((1500, 0), "Blades", "leaf_coordinate", sizes["tufts"], **common, stations=("points", blade_stations), **sizes.take(pampas="bool")) as each:
        read = each.inputs
        x, z = around("about", "reach * sqrt(share)")
        blade = each.formulas([
            "int first = 1 + 6 * i",
            *rounded_rows(
                "share = (i + 0.5) / n",
                f"about = turn + {GOLDEN} * i + 0.3 * {draws.signed('first')}",
                f"lean = {radians('6 + 58 * spread * share')} * {draws.between('first + 1', 0.8, 1.15)}",
                f"droop = {radians('select(pampas, 125, 40 + 80 * spread)')}",
                f"bend = droop * (0.35 + 0.65 * share) * {draws.between('first + 2', 0.75, 1.1)}",
                f"grow = {draws.between('first + 3', 0.82, 1.0)}",
                f"roll = 0.5 * {draws.signed('first + 4')}",
                f"azimuth = about + 0.35 * {draws.signed('first + 5')}",
                f"vec3 base = {x}; 0.02 * height; {z}",
                "long = select(pampas, 0.8, 0.9) * height",
                "length = long * (1.05 - 0.35 * share) * grow",
                "elevation = 0.5 * pi - lean",
                "end_elevation = elevation - bend",
                "lowest = 0.02 * height",
                "scale = 0.022 * long",
                "inner = scale * 0.6"
            ),
            f"phase = {SWAY.unit('i')}"
        ], width=640, n=("int", each.n), i=("int", each.i))
        arc = add_arc(shape, (1080, 0), blade, power=1.5, steps=10, fall="over_lowest")
        ribbon = shape.part_node("ribbon", (1440, 0), {"arc": arc, "stations": read["stations"], "scale": blade["scale"], "detail": read["detail"]}, foot="on_ground", weight="along")
        branch = on_branch(shape, (1800, 0), arc, blade["phase"], ribbon)
        fluttering(shape, (2160, 0), branch, (arc, "root"), blade["inner"], node=each.part)
        shape.placed[each.output] = (2520, 0)
    tuft = each.node

    stalk_stations = shape.formula_points((800, 1200), sizes.take(pampas="bool"), station_rows([PAMPAS_PLUME, GRASS_EAR], slot="gt(i, 0)", form="pampas"), count=len(GRASS_EAR))
    with shape.for_each((1500, 500), "Stalks", "wind_branch", sizes["stalks"], **common, stations=("points", stalk_stations), blades=("int", blades), **sizes.take(pampas="bool")) as each:
        read = each.inputs
        x, z = around("azimuth", "reach * away")
        stalk = each.formulas([
            "int first = 1 + 6 * blades + 5 * i",
            "int sway = blades + i",
            *rounded_rows(
                f"azimuth = turn + 1 + {GOLDEN} * i + 0.3 * {draws.signed('first')}",
                f"lean = {radians(f'3 + 14 * spread * {draws.unit('first + 1')}')}",
                f"length = height * {draws.between('first + 2', 0.84, 1.0)}",
                f"roll = pi * {draws.unit('first + 3')}",
                f"away = 0.3 + 0.5 * {draws.unit('first + 4')}",
                f"vec3 base = {x}; 0.02 * height; {z}",
                "elevation = 0.5 * pi - 0.5 * lean",
                "end_elevation = 0.5 * pi - select(pampas, 3.5, 1.6) * lean",
                "scale = select(pampas, 0.0065, 0.005) * height"
            ),
            f"phase = {SWAY.unit('sway')}"
        ], width=640, i=("int", each.i))
        arc = add_arc(shape, (1080, 0), stalk, power=2.0, steps=10)
        ribbon = shape.part_node("ribbon", (1440, 0), {"arc": arc, "stations": read["stations"], "scale": stalk["scale"], "detail": read["detail"]}, least_stations=5, section="ridged",
                                 foot="on_ground", weight="along")
        on_branch(shape, (1800, 0), arc, stalk["phase"], ribbon, node=each.part)
        shape.placed[each.output] = (2160, 0)
    stalks = each.node

    cane_stations = shape.formula_points((800, 1700), {}, station_rows([REED_CANE]), count=len(REED_CANE))
    panicle_stations = shape.formula_points((800, 2100), {}, station_rows([REED_PANICLE]), count=len(REED_PANICLE))
    with shape.for_each((1500, 1000), "Canes", "wind_branch", sizes["canes"], **common, stations=("points", cane_stations), panicle=("points", panicle_stations)) as each:
        read = each.inputs
        cane = each.formulas([
            *reed_cane(draws, "i", "n"),
            *rounded_rows(
                "scale = 0.0075 * height",
                f"droop = {draws.turn('first + 3')}",
                "panicle_length = 0.17 * height",
                "panicle_scale = 0.011 * height",
                "inner = panicle_scale * 0.6"
            )
        ], width=640, n=("int", each.n), i=("int", each.i))
        arc = add_arc(shape, (1080, 0), cane, steps=10, at=0.95)
        ribbon = shape.part_node("ribbon", (1440, 0), {"arc": arc, "stations": read["stations"], "scale": cane["scale"], "detail": read["detail"]}, section="ridged", foot="on_ground", weight="along")
        on_branch(shape, (2520, 0), arc, cane["phase"], ribbon, node=each.part)
        # The panicle follows the cane where it stands.
        head = add_arc(shape, (1440, 560), {}, {"base": (arc, "place"), "azimuth": cane["droop"], "length": cane["panicle_length"]}, elevation=1.3613568, end_elevation=0.2617994, steps=10)
        plume = shape.part_node("ribbon", (1800, 560), {"arc": head, "stations": read["panicle"], "scale": cane["panicle_scale"], "detail": read["detail"]}, slot=1, least_stations=4, section="ridged")
        leaf = fluttering(shape, (2160, 560), plume, (arc, "place"), cane["inner"])
        shape.link(on_branch(shape, (2520, 560), arc, cane["phase"], leaf, weight=(arc, "weight")), each.output, "part")
        shape.placed[each.output] = (2880, 0)
    canes = each.node

    with shape.for_each((1500, 1500), "Leaves", "wind_branch", sizes["leaves"], **common, stations=("points", blade_stations), canes=("int", sizes["stands"])) as each:
        read = each.inputs
        leaf = each.formulas([
            "int cane = i % canes",
            *reed_cane(draws, "cane", "canes"),
            "int own = 1 + 4 * canes + 3 * i",
            "int tier = floor(i / canes)",
            "int tiers = floor((n + canes - 1) / canes)",
            *rounded_rows(
                f"at = 0.2 + 0.6 * ((tier + 0.5 + 0.3 * {draws.signed('own')}) / tiers)",
                f"leaf_azimuth = {GOLDEN} * i + 0.4 * {draws.signed('own + 1')}",
                f"leaf_length = 0.36 * height * {draws.between('own + 2', 0.8, 1.0)}",
                f"leaf_end = {radians('66 - (40 + 60 * spread)')}",
                "scale = 0.02 * height",
                "lowest = 0.03 * height",
                "inner = scale * 0.6"
            )
        ], width=640, n=("int", each.n), i=("int", each.i))
        arc = shape.part_node("leaf_arc", (1080, 0), {name.replace("_", " "): leaf[name] for name in ("base", "azimuth", "length", "elevation", "end_elevation", "at")}, steps=10)
        own = add_arc(shape, (1440, 0), {}, {"base": (arc, "place"), "azimuth": leaf["leaf_azimuth"], "length": leaf["leaf_length"], "end elevation": leaf["leaf_end"], "lowest": leaf["lowest"]},
                      elevation=1.1519173, power=1.5, steps=10, fall="over_lowest")
        ribbon = shape.part_node("ribbon", (1800, 0), {"arc": own, "stations": read["stations"], "scale": leaf["scale"], "detail": read["detail"]})
        blade = fluttering(shape, (2160, 0), ribbon, (own, "root"), leaf["inner"])
        on_branch(shape, (2520, 0), arc, leaf["phase"], blade, node=each.part, weight=(arc, "weight"))
        shape.placed[each.output] = (2880, 0)

    shape.shape_output(
        (2300, 0), (1900, 0), tussock,
        id="nature.grass_tuft", kit="nature", display_name="Grass tuft",
        description="Tuft of blades on a tussock at its origin: grass (arching blades and a few ears on stalks), reed (upright "
                    "canes with leaves standing off them, each ending in a drooping panicle) or pampas (a fountain of long blades "
                    "under tall plumes). Ears, panicles and plumes are slot plume. No body, a walker passes through it.",
        tags=["decoration", "grass", "size:1x1x1"], material_slots=["blade", "plume"], normal_style="smooth", default_shading="smooth", collision="none",
        foliage_radius=0.15, wind=wind(0.30, 0.05, 0.8, 0.05, 0.15)
    )
    shape.show_parts(tuft, stalks, canes, each.node)
    shape.handle(height, "+y", "proportional", at=(0.6, 0.5, (0.0, None)))
    return shape


SUCCULENT_FORMS = ["agave", "aloe", "yucca"]
AGAVE_LEAF = [(0.0, 0.60, 0.28, 0.50), (0.18, 0.86, 0.36, 0.48), (0.42, 1.0, 0.36, 0.36), (0.72, 0.60, 0.28, 0.24), (0.92, 0.13, 0.06, 0.12)]
ALOE_LEAF = [(0.0, 0.92, 0.16, 0.62), (0.22, 1.0, 0.22, 0.60), (0.52, 0.76, 0.22, 0.46), (0.78, 0.44, 0.16, 0.28), (0.91, 0.20, 0.08, 0.14)]
YUCCA_SWORD = [(0.0, 0.55, 0.30, 0.50), (0.30, 1.0, 0.40, 0.42), (0.68, 0.80, 0.32, 0.30), (0.93, 0.22, 0.10, 0.12)]


def succulent_draws(draws, index):
    """The rows of what each leaf draws: its direction, its length, and how it leans and rolls."""
    return [
        f"int k = {index}",
        *rounded_rows(
            f"azimuth = turn + {GOLDEN} * k + 0.15 * {draws.signed('3 + 4 * k')}",
            f"grow = 1 + 0.08 * {draws.signed('4 + 4 * k')}",
            f"lean = {radians('5')} * {draws.signed('5 + 4 * k')}",
            f"roll = 0.12 * {draws.signed('6 + 4 * k')}"
        )
    ]


def author_succulent(editor):
    draws = Stream("succulent")
    shape = Shape_author(editor, "Succulent", part="loft")
    shape.image_zoom = 0.5
    form = shape.choice((0, 0), "form", "Agave, aloe or yucca", SUCCULENT_FORMS)
    size = shape.length((0, 420), "size", "Twice the longest leaf: a rosette's width, a yucca's height", 1.0, (0.2, 4.0), (0.4, 2.5, 0.1), scale="meters", by_default=True)
    leaves = shape.seeded_int((0, 840), "leaves", "Leaves", 16, (6, 32), (8, 24), by_default=True)
    spread = shape.input((0, 1260), name="spread", type="float", default=65.0, description="Angle of the outermost leaves from the upright", unit="degrees", min=10.0, max=85.0,
                         derive={"min": 20.0, "max": 80.0, "step": 5.0})
    seed = shape.seed((-300, 0))
    detail = shape.add("detail", (0, 1680), own=7, least=4, most=14)
    bud_detail = shape.add("detail", (0, 1900), own=5, least=4, most=10)

    # The draws: 0 the turn, 1 and 2 the lean of a yucca's trunk, then four for each leaf. A yucca has two swords for each leaf; its
    # oldest hang dead down its trunk.
    sizes = shape.formulas((400, 0), {"seed": ("int", seed), "form": ("int", form), "size": size, "leaves": ("int", leaves), "spread": spread}, [
        "bool agave = eq(form, 0)",
        "bool yucca = eq(form, 2)",
        "int rosette = select(yucca, 0, leaves)",
        "int blades = select(yucca, 2, 1) * leaves",
        "int dead = select(yucca, floor(blades / 4), 0)",
        "int swords = select(yucca, blades - dead, 0)",
        "int first_young = blades - max(2, floor(blades / 5))",
        "int rings = select(yucca, 5, 3)",
        *rounded_rows(
            f"turn = {draws.turn(0)}",
            f"lean_angle = {draws.turn(1)}",
            f"lean = select(yucca, {draws.between(2, 0.02, 0.10)} * size, 0)",
            "lean_x = lean * cos(lean_angle)",
            "lean_z = -lean * sin(lean_angle)",
            "height = select(yucca, 0.5, select(agave, 0.07, 0.09)) * size",
            "core = select(yucca, 0.06, 0.05) * size",
            "vec3 top = lean_x; select(yucca, height + 0.6 * core, 1.15 * height); lean_z",
            "around = 2 * pi * core * select(yucca, 1.45, 1.1)",
            f"from_top = {radians('spread')}",
            "bud = select(yucca, 0.55, 0.42) * core",
            "bud_height = select(yucca, 0.30, select(agave, 0.30, 0.22)) * size",
            "bud_around = 2 * pi * bud",
            "vec3 bud_foot = lean_x; height - 0.32 * height; lean_z",
            "vec3 bud_top = lean_x; height + bud_height; lean_z"
        )
    ], width=640)
    flags = sizes.take(agave="bool", yucca="bool")
    common = {"size": size, "seed": ("int", seed), "detail": (detail, "factor"), **sizes.take("turn", "core", "from_top", first_young="int")}

    # A low core at the ground, or a yucca's trunk that carries the head.
    core_slots = shape.formula_profile((940, -900), flags, ["0; 0; yucca"], count=sizes["rings"])
    core = low_stem(shape, (1500, -520), [
        f"level = select(yucca, {pick('i', (0, 0.07, 0.5, 0.93, 1))}, {pick('i', (0, 0.6, 1))})",
        f"wide = select(yucca, {pick('i', (1.45, 1.1, 0.92, 1, 0.8))}, {pick('i', (1, 1.1, 0.6))})"
    ], {**sizes.take("lean_x", "lean_z", "height"), "radius": sizes["core"], **flags},
        (detail, "count"), sizes["rings"], {"last point": sizes["top"], "around length": sizes["around"], "profile": core_slots}, node=shape.part)

    # Broad channelled leaves ending in a dark spine, or thick tapering ones that curve up, their ends dry.
    with shape.for_each((1500, 0), "Rosette", "wind_branch", sizes["rosette"], **common, **sizes.take(agave="bool")) as each:
        read = each.inputs
        x, z = around("azimuth", "core * (0.8 - 0.6 * rank)")
        leaf = each.formulas([
            *succulent_draws(draws, "i"),
            "int slot = select(ge(k, first_young), 2, 0)",
            *rounded_rows(
                "rank = i / (n - 1)",
                "outer = (1 - rank) ^ 0.8",
                f"about = {radians('7')}",
                "elevation = 0.5 * pi - (about + max(from_top - about, 0) * outer) + lean",
                f"vec3 base = {x}; size * (0.05 + 0.035 * rank); {z}",
                "length = 0.5 * size * select(agave, 1 - 0.32 * rank, 0.78 + 0.22 * sin(pi * rank)) * grow",
                f"end_elevation = select(agave, elevation - {radians('6 + 16 * outer')}, min(elevation + {radians('16 + 22 * outer')}, {radians('86')}))",
                "power = select(agave, 1.6, 1.3)",
                "scale = select(agave, 0.14, 0.105) * length",
                "lowest = 0.012 * size + 0.6 * scale",
                "inner = scale * select(agave, 0.60, 0.92)"
            ),
            f"phase = {SWAY.unit('i')}"
        ], width=640, n=("int", each.n), i=("int", each.i))
        stations = shape.formula_points((1080, 560), {"agave": ("bool", read["agave"]), "slot": ("int", leaf["slot"])},
                                        station_rows([AGAVE_LEAF, ALOE_LEAF], slot="select(eq(i, 4), 1, slot)", form="agave"), count=len(ALOE_LEAF))
        arc = add_arc(shape, (1080, 0), leaf, steps=10, fall="over_lowest")
        ribbon = shape.part_node("ribbon", (1640, 0), {"arc": arc, "stations": stations, "scale": leaf["scale"], "detail": read["detail"]}, section="ridged", weight="along")
        blade = fluttering(shape, (2000, 0), ribbon, (arc, "root"), leaf["inner"], flutter=0.25)
        on_branch(shape, (2360, 0), arc, leaf["phase"], blade, node=each.part, flexibility=0.5)
        shape.placed[each.output] = (2720, 0)
    rosette = each.node

    # Straight swords about the crown of a yucca, and those that point down its trunk.
    crown = sizes.take("lean_x", "lean_z", "height")
    x, z = around("azimuth", "0.7 * core * cos(elevation)", "lean_x", "lean_z")
    sword_rows = rounded_rows(
        f"vec3 base = {x}; height + 0.7 * core * sin(elevation); {z}",
        "scale = 0.055 * length",
        "lowest = 0.012 * size + 0.6 * scale"
    )
    dead_stations = shape.formula_points((800, 1000), {}, station_rows([YUCCA_SWORD]), count=len(YUCCA_SWORD))
    with shape.for_each((1500, 500), "Dead Swords", "ribbon", sizes["dead"], **common, **crown, stations=("points", dead_stations)) as each:
        read = each.inputs
        sword = each.formulas([
            *succulent_draws(draws, "i"),
            *rounded_rows(
                "length = 0.36 * size * grow",
                f"elevation = {radians('-56 - 9 * (i % 3)')} + lean",
                f"end_elevation = elevation - {radians('10')}"
            ),
            *sword_rows
        ], width=640)
        arc = add_arc(shape, (1080, 0), sword, steps=10, fall="over_lowest")
        shape.part_node("ribbon", (1440, 0), {"arc": arc, "stations": read["stations"], "scale": sword["scale"], "detail": read["detail"]}, node=each.part, slot=1)
        shape.placed[each.output] = (1800, 0)
    dead = each.node

    with shape.for_each((1500, 1000), "Swords", "wind_branch", sizes["swords"], **common, **crown, dead=("int", sizes["dead"])) as each:
        read = each.inputs
        sword = each.formulas([
            *succulent_draws(draws, "dead + i"),
            "int slot = select(ge(k, first_young), 2, 0)",
            *rounded_rows(
                "live = i / (n - 1)",
                "length = 0.44 * size * grow",
                f"elevation = 0.5 * pi - ({radians('6')} + (from_top + {radians('40')}) * (max(1 - live, 0)) ^ 0.8) + lean",
                f"end_elevation = elevation - {radians('6')}"
            ),
            *sword_rows,
            *rounded_rows("inner = scale * 0.55"),
            f"phase = {SWAY.unit('i')}"
        ], width=640, n=("int", each.n), i=("int", each.i))
        stations = shape.formula_points((1080, 560), {"slot": ("int", sword["slot"])}, station_rows([YUCCA_SWORD], slot="select(eq(i, 3), 1, slot)"), count=len(YUCCA_SWORD))
        arc = add_arc(shape, (1080, 0), sword, steps=10, fall="over_lowest")
        ribbon = shape.part_node("ribbon", (1640, 0), {"arc": arc, "stations": stations, "scale": sword["scale"], "detail": read["detail"]}, weight="along")
        blade = fluttering(shape, (2000, 0), ribbon, (arc, "root"), sword["inner"], flutter=0.25)
        on_branch(shape, (2360, 0), arc, sword["phase"], blade, node=each.part, flexibility=0.8)
        shape.placed[each.output] = (2720, 0)
    swords = each.node

    # The bud of unopened leaves at the middle.
    bud_rings = shape.formula_points((1140, 1500), sizes.take("lean_x", "lean_z", "height", "bud", "bud_height"), rounded_rows(
        "angle = 2 * pi * j / m",
        "reach = select(i, 0.8 * bud, bud)",
        "lean_x + reach * cos(angle); height + select(i, 0.35 * bud_height, -0.3 * height); lean_z - reach * sin(angle)"
    ), count=2, around=(bud_detail, "count"))
    bud = shape.part_node("loft", (1700, 1500), {"points": bud_rings, "ring points": (bud_detail, "count"), "first point": sizes["bud_foot"], "last point": sizes["bud_top"],
                                                 "around length": sizes["bud_around"]}, first_end="point", last_end="point", cells="1", slot=2)

    shape.shape_output(
        (2300, 0), (1900, 0), core,
        id="nature.succulent", kit="nature", display_name="Succulent",
        description="Rosette of thick pointed leaves in a spiral at its origin, the old leaves low and wide, the young ones upright "
                    "about a bud: agave (broad channelled leaves ending in a dark spine), aloe (tapering leaves curving up, their "
                    "ends dry) or yucca (a head of straight swords on a trunk over a skirt of dead leaves). The youngest leaves "
                    "are slot shoot; the leaves' points, a yucca's trunk and its dead leaves slot bark.",
        tags=["obstacle", "decoration", "tropical", "size:1x1x1"], material_slots=["foliage", "bark", "shoot"], normal_style="smooth", default_shading="smooth", collision="convex_hull",
        foliage_radius=0.4, wind=wind(0.03, 0.3, 0.15, 0.3, 0.10)
    )
    shape.show_parts(rosette, dead, swords, bud)
    for side in ("+x", "-x"):
        shape.handle(size, side, "proportional")
    shape.handle(size, "+y", "proportional", at=(0.25, 0.5, 0.45))
    return shape


STALK = [(0.0, 1.0), (0.5, 0.8), (0.97, 0.6)]


def stem_rows(tables):
    """The rows of the stations of a stem: each table has (height share, radius share, flare) for each. The int form picks one."""
    def column(n):
        texts = [pick("i", [station[n] for station in table]) for table in tables]
        return pick("form", texts)

    return [f"level = {column(0)}", f"wide = {column(1)}", f"flare = {column(2)}", "level; wide; flare"]


def stalk_stations(shape, position, inputs=None):
    """The stations of a stalk as wide as thick that thins to 0.6, for a ribbon at the scale of half its width."""
    count = shape.add("detail", (position[0] - 300, position[1]), own=3, least=2, most=6)
    return shape.formula_points(position, inputs or {}, [
        f"at = select(eq(n, 3), {pick('i', [at for at, _ in STALK])}, 0.97 * i / (n - 1))",
        f"at; select(eq(n, 3), {pick('i', [wide for _, wide in STALK])}, 1 - 0.4 * at / 0.97); 0",
        "1; -1; 0"
    ], count=(count, "count"))


def blade_stations(shape, position, own, least, most, depth, stalk=0.0, stalk_width=0.15, stalks=None, widest=(0.3, 0.7), fold=(0.3, -0.1), inputs=None, size="1"):
    """The stations of a blade that widens from a stalk, in half widths: widest between two shares of its length, folded up at its base by
    the first fold and by the second at its tip. depth is a formula, of the inputs; size is that of a half width, for a ribbon of the scale 1. stalks is (own, least, most) of the stations of the stalk."""
    x, y = position
    links = {"blades": ("int", (shape.add("detail", (x - 300, y), own=own, least=least, most=most), "count"))}
    if stalks is not None:
        links["stalks"] = ("int", (shape.add("detail", (x - 300, y + 220), own=stalks[0], least=stalks[1], most=stalks[2]), "count"))
    count = shape.expression((x - 300, y + 440), "a + b", links["blades"][1], links["stalks"][1]) if stalks else links["blades"][1]
    if stalks:
        count = shape.part_node("integer", (x - 300, y + 560), {"value": count})
    first = "stalks" if stalks else "0"
    return shape.formula_points((x, y), {**links, **(inputs or {})}, [
        f"bool held = lt(i, {first})",
        *rounded_rows(
            f"x = max(0.94 * (i - {first}) / (blades - 1), 0)",
            f"swell = sin(0.5 * pi * min(1, x / {widest[0]}))",
            f"past = max(x - {widest[1]}, 0) / (1 - {widest[1]})",
            f"wide = {size} * select(held, {stalk_width}, ({stalk_width} + (1 - {stalk_width}) * swell) * sqrt(1 - past * past))",
            f"lift = select(held, 0, wide * ({fold[0]} + ({fold[1]} - {fold[0]}) * x))",
            f"select(held, {stalk} * i / max({first}, 1), {stalk} + (1 - {stalk}) * x); wide; lift"
        ),
        f"{depth}; -1; 0"
    ], count=count, width=520)


def fan_points(shape, position, rows, names, fingers, notch, pleat):
    """The hub and the rim of a palmate leaf in the frame of the end of its stalk, which it hangs from by the angle tilt: fingers between
    clefts. rows gives the sources of radius, half_angle, droop, tilt and lift; names is of those that are numbers."""
    inputs = {name: rows[name] for name in ("radius", "half_angle", "droop", "tilt", "lift") if name not in names}
    values = {name: str(names.get(name, name)) for name in ("radius", "half_angle", "droop", "tilt", "lift")}
    return shape.formula_points(position, inputs, [
        "if eq(i, 0): 0; %s; 0" % values["lift"],
        f"u = (i - {fingers}) / {fingers}",
        "bool finger = eq(i % 2, 1)",
        f"reach = {values['radius']} * select(finger, 1 - 0.22 * u * u, {notch})",
        f"drop = {values['radius']} * select(finger, {values['droop']} * (0.3 + 0.7 * u * u), {pleat})",
        f"ahead = reach * cos({values['half_angle']} * u)",
        f"side = reach * sin({values['half_angle']} * u)",
        f"turn_x = cos({values['tilt']})",
        f"turn_y = sin({values['tilt']})",
        f"ahead * turn_x - drop * turn_y; {values['lift']} - ahead * turn_y - drop * turn_x; -side"
    ], count=2 * fingers + 1, width=520)


def fan_directions(tilt):
    """The rows of the direction of a fan and of its upper side in that frame."""
    return [f"vec3 direction = cos({tilt}); -sin({tilt}); 0", f"vec3 normal = sin({tilt}); cos({tilt}); 0"]


def frond_leaflets(shape, position, inputs, count, first, share, sweep, width=440):
    """The pairs of leaflets from the share first of the arc to its end, as long as the share of their place x says."""
    return shape.formula_points(position, inputs, [
        "x = (i + 0.5) / n",
        f"{first} + (0.96 - {first}) * x; leaflet * {share}; {sweep} + 0.4 * x"
    ], count=count, width=width)


FEATHER = "(0.42 + 0.58 * sin(pi * (0.1 + 0.86 * x)))"
FERN = "((1 - 0.9 * x) * (0.5 + 0.5 * min(1, x / 0.18)))"


def add_spear(shape, position, base, azimuth, length, half_width, inner, phase, detail_place):
    """An unopened leaf standing in the crown."""
    x, y = position
    # In meters, so that the sharp folds have the bits of the C++: MikkTSpace joins the two triangles of a flat cell by those of their normals.
    stations = blade_stations(shape, detail_place, 4, 3, 8, "single(0.5 * size)", stalk_width=0.5, widest=(0.35, 0.55), fold=(0.9, 0.9), inputs={"size": half_width}, size="size")
    arc = shape.part_node("leaf_arc", (x, y), {"base": base, "azimuth": azimuth, "length": length}, elevation=1.50098312, end_elevation=1.32645023)
    ribbon = shape.part_node("ribbon", (x + 360, y), {"arc": arc, "stations": stations}, slot=2, section="ridged", skin="creased", foot="blunt", weight="along")
    leaf = fluttering(shape, (x + 720, y), ribbon, (arc, "root"), inner, flutter=0.3)
    return on_branch(shape, (x + 1080, y), arc, phase, leaf, flexibility=0.5)


SHRUB_SPECIES = ["palmetto", "cycad", "seedling"]
SHRUB_STEMS = [
    [(0, 1.25, 0.25), (0.5, 1.0, 0.1), (1, 0.7, 0)], [(0, 0.95, 0.1), (0.3, 1.15, 0), (0.7, 1.1, 0), (1, 0.75, 0)], [(0, 1.5, 0.3), (0.2, 1.0, 0), (1, 0.8, 0)]
]


def author_palm_shrub(editor):
    draws, cells = Stream("palm shrub v2"), Stream("palm shrub v2 cells")
    shape = Shape_author(editor, "Palm Shrub", part="stem")
    shape.image_zoom = 0.5
    species = shape.choice((0, 0), "species", "Growth form of the crown", SHRUB_SPECIES)
    size = shape.length((0, 420), "size", "Size of the crown", 1.2, (0.3, 6.0), (0.6, 2.5, 0.1), scale="meters", by_default=True)
    fronds = shape.seeded_int((0, 840), "fronds", "Fronds or fan leaves", 10, (3, 16), (5, 16), by_default=True)
    seed = shape.seed((-300, 0))
    detail = (shape.add("detail", (0, 1260)), "factor")

    # The draws: one for each side of the stem, one for the first leaf, five for each fan, three for each frond or four for each leaf of a
    # seedling. Then the spear, and two for each dead fan; or the first of the flush, and two for each of it.
    sizes = shape.formulas((400, 0), {"seed": ("int", seed), "species": ("int", species), "size": size, "fronds": ("int", fronds)}, [
        "bool cycad = eq(species, 1)",
        f"int stem_sides = {pick('species', (7, 8, 6))}",
        f"int rings = {pick('species', (3, 4, 3))}",
        "int fans = select(eq(species, 0), fronds, 0)",
        "int feathers = select(cycad, fronds, 0)",
        "int leaves = select(eq(species, 2), fronds, 0)",
        f"int spear_draw = stem_sides + 1 + {pick('species', (5, 3, 4))} * fronds",
        "int spears = not(cycad)",
        f"int dead = select(eq(species, 0), 1 + {cells.whole(0, 2)}, 0)",
        f"int flush = select(cycad, 2 + {cells.whole(0, 2)}, 0)",
        "int pairs = select(gt(fronds, 12), 8, 11)",
        *rounded_rows(
            f"stem_radius = {pick('species', (0.075, 0.11, 0.035))} * size",
            f"stem_height = {pick('species', (0.14, 0.24, 0.16))} * size",
            f"scales = {pick('species', (0.06, 0.08, 0))}",
            f"turn = {draws.turn('stem_sides')}",
            f"spear_azimuth = {draws.turn('spear_draw')}",
            "vec3 spear_base = 0; select(eq(species, 0), 0.10 * size, stem_height - 0.03 * size); 0",
            "spear_length = 0.5 * size",
            "spear_width = select(eq(species, 0), 0.035, 0.028) * size",
            "spear_inner = 0.5 * spear_width"
        ),
        f"spear_phase = {SWAY.unit('fronds')}"
    ], width=640)
    stations = shape.formula_points((940, -900), {"form": ("int", species)}, stem_rows(SHRUB_STEMS), count=sizes["rings"])
    stem = shape.part_node("stem", (1500, -520), {"stations": stations, "height": sizes["stem_height"], "radius": sizes["stem_radius"], "sides": sizes["stem_sides"], "scales": sizes["scales"],
                                                  "detail": detail, "seed": seed}, node=shape.part, stream=draws.name)
    common = {"size": size, "seed": ("int", seed), **sizes.take("turn", stem_sides="int")}
    stalks = stalk_stations(shape, (800, 500))

    def add_fans(position, label, count, rows, fingers, notch, pleat, scale):
        """Leaves of fingers on stalks from the stem; rows give the arc of the stalk and the values of a fan."""
        with shape.for_each(position, label, "wind_branch", count, **common, stations=("points", stalks), stem=sizes["stem_height"]) as each:
            fan = each.formulas([
                *rows,
                *rounded_rows("lowest = 0.03 * size + low * radius", f"scale = {scale} * size", "lift = 0.012 * size", "thickness = 0.006 * size", "ground = 0.03 * size", *fan_directions("tilt")),
                f"phase = {SWAY.unit('i')}"
            ], width=640, n=("int", each.n), i=("int", each.i))
            arc = add_arc(shape, (1080, 0), fan, fall="over_lowest")
            stalk = shape.part_node("ribbon", (1800, 0), {"arc": arc, "stations": each.inputs["stations"], "scale": fan["scale"]}, slot=1, section="ridged", skin="round", foot="blunt", weight="along")
            on_branch(shape, (2160, 0), arc, fan["phase"], stalk, node=each.part)
            # The fan follows the tip of its stalk.
            points = fan_points(shape, (1080, 640), fan, {}, fingers, notch, pleat)
            leaf = shape.part_node("leaf_shell", (1800, 500), {"frame": (arc, "frame"), "points": points, "floor": fan["ground"], **{name: fan[name] for name in ("direction", "normal", "thickness")}},
                                   slot=1, rim="open", folds="all", ground="over_floor", flutter=1.0)
            shape.link(on_branch(shape, (2160, 500), arc, fan["phase"], leaf, weight=(arc, "weight")), each.output, "part")
            shape.placed[each.output] = (2520, 0)
        return each.node

    def leaf_rows(per_leaf, *more):
        """The rank of a leaf, 0 for the oldest, and the rows after it over the draws from first on."""
        return ["int first = stem_sides + 1 + %d * i" % per_leaf, *rounded_rows("rank = select(gt(n, 1), i / max(n - 1, 1), 1)", *more)]

    x, z = around("azimuth", "0.04 * size")
    fans = add_fans((1500, 0), "Fans", sizes["fans"], leaf_rows(
        5,
        f"azimuth = turn + {GOLDEN} * i + 0.25 * {draws.signed('first')}",
        f"radius = size * 0.36 * (1 - 0.25 * rank) * (1 + 0.1 * {draws.signed('first + 3')})",
        "low = 0.3",
        f"vec3 base = {x}; 0.10 * size; {z}",
        f"length = size * (0.46 + 0.06 * {draws.signed('first + 2')}) * (1 - 0.2 * rank)",
        f"elevation = {radians(f'28 + 54 * rank + 6 * {draws.signed('first + 1')}')}",
        f"end_elevation = elevation - {radians('18 - 10 * rank')}",
        "power = 1.5",
        f"tilt = {radians(f'20 + 30 * (1 - rank) + 8 * {draws.signed('first + 4')}')}",
        f"half_angle = {radians('112 - 30 * rank')}",
        "droop = 0.12 + 0.3 * (1 - rank)"
    ), 8, 0.56, 0.11, 0.012)

    x, z = around("azimuth", "0.015 * size")
    leaves = add_fans((1500, 500), "Pleated Leaves", sizes["leaves"], leaf_rows(
        4,
        f"azimuth = turn + {GOLDEN} * i + 0.25 * {draws.signed('first')}",
        f"radius = size * 0.52 * (1 + 0.1 * {draws.signed('first + 2')}) * (1 - 0.15 * rank)",
        "low = 0.2",
        f"vec3 base = {x}; stem - 0.03 * size; {z}",
        "length = size * 0.26 * (1 - 0.2 * rank)",
        f"elevation = {radians(f'50 + 34 * rank + 5 * {draws.signed('first + 1')}')}",
        f"end_elevation = elevation - {radians('10')}",
        "power = 1",
        f"tilt = {radians(f'6 + 16 * (1 - rank) + 4 * {draws.signed('first + 3')}')}",
        f"half_angle = {radians('27 - 7 * rank')}",
        "droop = 0.08 + 0.2 * (1 - rank)"
    ), 4, 0.86, 0.045, 0.011)

    # A cycad's fronds, and the flush of new ones that stand in their middle.
    def add_feathers(position, label, count, pairs, rows, first, slot, sweep, flexibility, **parameters):
        with shape.for_each(position, label, "wind_branch", count, **common, stem=sizes["stem_height"], pairs=("int", pairs), fronds=("int", fronds)) as each:
            frond = each.formulas([*rows], width=640, n=("int", each.n), i=("int", each.i))
            arc = add_arc(shape, (1080, 0), frond, fall="over_lowest" if "lowest" in frond else "free")
            leaflets = frond_leaflets(shape, (1080, 640), {"leaflet": frond["leaflet"]}, each.inputs["pairs"], first, FEATHER, radians(sweep))
            leaf = shape.part_node("frond", (1640, 0), {"arc": arc, "leaflets": leaflets, "rachis width": frond["rachis"], "leaflet width": frond["root"]}, slot=slot, weight="along", **parameters)
            on_branch(shape, (2000, 0), arc, frond["phase"], leaf, node=each.part, flexibility=flexibility)
            shape.placed[each.output] = (2360, 0)
        return each.node

    pairs = shape.part_node("detail", (800, 1000), {"own": sizes["pairs"]}, least=3, most=22)
    x, z = around("azimuth", "0.05 * size")
    feathers = add_feathers((1500, 1000), "Fronds", sizes["feathers"], (pairs, "count"), [
        *leaf_rows(
            3,
            f"azimuth = turn + {GOLDEN} * i + 0.2 * {draws.signed('first')}",
            f"vec3 base = {x}; stem - 0.03 * size; {z}",
            f"length = size * 0.66 * (1 + 0.08 * {draws.signed('first + 2')}) * (1 - 0.22 * rank)",
            f"elevation = {radians(f'14 + 56 * rank + 5 * {draws.signed('first + 1')}')}",
            f"end_elevation = elevation - {radians('58 - 22 * rank')}",
            "power = 1.3",
            "rachis = 0.011 * size",
            "leaflet = 0.2 * length",
            "root = 0.5 * 0.78 * ((0.96 - 0.14) * length / pairs)",
            "lowest = 0.03 * size + 0.5 * leaflet"
        ),
        f"phase = {SWAY.unit('i')}"
    ], 0.14, 1, "14", 1.0, rise=0.453785598)
    flush_pairs = shape.add("detail", (800, 1500), own=5, least=3, most=10)
    x, z = around("azimuth", "0.02 * size")
    flush = add_feathers((1500, 1500), "Flush", sizes["flush"], (flush_pairs, "count"), [
        "int first = stem_sides + 2 + 3 * fronds + 2 * i",
        "int sway = fronds + i",
        *rounded_rows(
            f"azimuth = {draws.turn('stem_sides + 1 + 3 * fronds')} + 2 * pi * (i + 0.2 * {draws.signed('first')}) / n",
            f"vec3 base = {x}; stem - 0.02 * size; {z}",
            f"length = size * (0.36 + 0.1 * {draws.unit('first + 1')})",
            f"elevation = {radians('84')}",
            f"end_elevation = {radians('62')}",
            "rachis = 0.009 * size",
            "leaflet = 0.17 * length",
            "root = 0.5 * 0.6 * ((0.96 - 0.2) * length / pairs)"
        ),
        f"phase = {SWAY.unit('sway')}"
    ], 0.2, 2, "35", 0.5, rise=0.872664630)

    # The unopened leaf, which a cycad has not, and dead fans on the ground.
    spear = add_spear(shape, (1140, 2100), sizes["spear_base"], sizes["spear_azimuth"], sizes["spear_length"], sizes["spear_width"], sizes["spear_inner"], sizes["spear_phase"], (800, 2100))
    spears = shape.part_node("switch_part", (2560, 2100), {"index": sizes["spears"]})
    shape.join_option(spears, 1, spear)
    x, z = around("azimuth", "0.05 * size")
    with shape.for_each((1500, 2600), "Dead Fans", "ribbon", sizes["dead"], **common, stations=("points", stalks), before=("int", sizes["spear_draw"])) as each:
        fan = each.formulas([
            "int first = before + 1 + 2 * i",
            *rounded_rows(
                f"azimuth = {draws.turn('first')}",
                f"vec3 base = {x}; 0.09 * size; {z}",
                "length = 0.3 * size",
                f"elevation = {radians(f'-5 - 10 * {draws.unit('first + 1')}')}",
                f"end_elevation = elevation - {radians('15')}",
                "lowest = 1.6 * (0.03 * size)",
                "scale = 0.011 * size",
                "radius = 0.26 * size",
                "lift = 0.012 * size",
                "thickness = 0.006 * size",
                "ground = 0.5 * (0.03 * size)",
                *fan_directions(radians("30"))
            )
        ], width=640)
        arc = add_arc(shape, (1080, 0), fan, fall="over_lowest")
        shape.part_node("ribbon", (1640, 0), {"arc": arc, "stations": each.inputs["stations"], "scale": fan["scale"]}, node=each.part, slot=0, section="ridged", skin="round", foot="blunt")
        points = fan_points(shape, (1080, 640), fan, {"half_angle": radians("55"), "droop": 0.3, "tilt": radians("30")}, 5, 0.6, 0.08)
        leaf = shape.part_node("leaf_shell", (1640, 500), {"frame": (arc, "frame"), "points": points, "floor": fan["ground"], **{name: fan[name] for name in ("direction", "normal", "thickness")}},
                               slot=0, rim="open", folds="all", ground="over_floor")
        shape.link(leaf, each.output, "part")
        shape.placed[each.output] = (2000, 0)

    shape.shape_output(
        (2300, 0), (1900, 0), stem,
        id="nature.palm_shrub", kit="nature", display_name="Palm shrub",
        description="Trunkless palm crown at the ground at its origin: palmetto (pleated fans of pointed fingers on long stalks, "
                    "the old ones low, dead ones on the ground), cycad (a rosette of arching feather fronds on a scaly barrel "
                    "about a flush of new ones) or seedling (a few pleated undivided leaves standing on a thin stem). The "
                    "youngest leaves are slot shoot, the stem and dead leaves slot bark.",
        tags=["obstacle", "decoration", "tropical", "size:1x1x1"], material_slots=["bark", "leaf", "young_leaf"], normal_style="smooth_with_hard_edges", hard_edge_angle=75.0,
        default_shading="smooth", collision="convex_hull", foliage_radius=0.6, wind=wind(0.15, 0.1, 0.4, 0.1, 0.25)
    )
    shape.show_parts(fans, leaves, feathers, flush, spears, each.node)
    for side in ("+x", "-x", "+y"):
        shape.handle(size, side, "proportional")
    return shape


PLANT_FORMS = ["banana", "taro", "strelitzia", "fern", "tree_fern"]
MOUND = [(0, 1.2, 0.25), (0.55, 0.95, 0.1), (1, 0.5, 0)]
PLANT_STEMS = [
    [(0, 1.35, 0.12), (0.1, 1.1, 0.04), (0.55, 0.9, 0), (1, 0.66, 0)], MOUND, MOUND, MOUND, [(0, 1.5, 0.25), (0.08, 1.1, 0.1), (0.5, 0.95, 0), (0.88, 1.0, 0), (1, 1.25, 0)]
]
# The outline of a heart about its hub: (forward, to the side) in lengths, counter-clockwise from its tip.
HEART = [(0.80, 0), (0.45, 0.40), (0.05, 0.50), (-0.28, 0.36), (-0.31, 0.13), (-0.07, 0), (-0.31, -0.13), (-0.28, -0.36), (0.05, -0.50), (0.45, -0.40)]


def author_leaf_plant(editor):
    draws, cells = Stream("leaf plant v2"), Stream("leaf plant v2 cells")
    shape = Shape_author(editor, "Leaf Plant", part="stem")
    shape.image_zoom = 0.45
    form = shape.choice((0, 0), "form", "Growth form", PLANT_FORMS)
    height = shape.length((0, 420), "height", "Height of the plant", 1.8, (0.3, 8.0), (0.4, 4.0, 0.1), scale="meters", by_default=True)
    leaves = shape.seeded_int((0, 840), "leaves", "Leaves or fronds", 8, (3, 14), (4, 12), by_default=True)
    droop = shape.input((0, 1260), name="droop", type="float", default=0.4, description="How far the leaves hang down", unit="ratio", min=0.0, max=1.0,
                        derive={"min": 0.1, "max": 0.7, "step": 0.01, "by_default": True})
    leaf_width = shape.input((0, 1680), name="leaf_width", type="float", default=0.35, description="Width of a leaf, a share of its length", unit="ratio", min=0.1, max=0.6,
                             derive={"min": 0.25, "max": 0.45, "step": 0.01})
    seed = shape.seed((-300, 0))
    detail = (shape.add("detail", (0, 2100)), "factor")

    # The draws: two for the lean of a banana or a tree fern, one for each side of the stem, for a tree fern one and one for each dead frond,
    # one for the first leaf, then four for each leaf or three for each frond. Then the leaf that is rolled up and one for each dead leaf; or
    # one and three for each crozier.
    sizes = shape.formulas((400, 0), {"seed": ("int", seed), "form": ("int", form), "height": height, "leaves": ("int", leaves)}, [
        "bool banana = eq(form, 0)",
        "bool tree = eq(form, 4)",
        "bool fern = ge(form, 3)",
        "bool leaning = or(banana, tree)",
        "int stem_draw = select(leaning, 2, 0)",
        "int stem_sides = select(leaning, 7, 6)",
        f"int rings = {pick('form', (4, 3, 3, 3, 5))}",
        f"int dead_fronds = select(tree, 2 + {cells.whole(0, 2)}, 0)",
        "int crown_draw = stem_draw + stem_sides + select(tree, 1 + dead_fronds, 0)",
        "int after_draw = crown_draw + 1 + select(fern, 3, 4) * leaves",
        f"int croziers = select(fern, 2 + select(tree, {cells.whole(1, 2)}, {cells.whole(0, 2)}), 0)",
        f"int dead_leaves = select(banana, 1 + {cells.whole(0, 2)}, 0)",
        *(f"int {name} = select({flag}, leaves, 0)" for name, flag in (("blades", "banana"), ("hearts", "eq(form, 1)"), ("paddles", "eq(form, 2)"), ("fronds", "fern"))),
        *rounded_rows(
            f"stem_height = {pick('form', (0.45, 0.07, 0.08, 0.06, 0.62))} * height",
            f"stem_radius = {pick('form', (0.055, 0.06, 0.08, 0.07, 0.045))} * height",
            f"lean = select(leaning, {draws.between(1, 0, 0.08)}, 0) * stem_height",
            "scales = select(tree, 0.05, 0)",
            f"lean_x = lean * cos({draws.turn(0)})",
            f"lean_z = -lean * sin({draws.turn(0)})",
            "vec3 lean_by = lean_x; 0; lean_z",
            f"turn = {draws.turn('crown_draw')}"
        )
    ], width=660)
    stations = shape.formula_points((940, -900), {"form": ("int", form)}, stem_rows(PLANT_STEMS), count=sizes["rings"])
    stem = shape.part_node("stem", (1500, -520), {"stations": stations, "height": sizes["stem_height"], "radius": sizes["stem_radius"], "sides": sizes["stem_sides"], "lean": sizes["lean_by"],
                                                  "scales": sizes["scales"], "detail": detail, "seed": seed, "first draw": sizes["stem_draw"]}, node=shape.part, stream=draws.name)
    common = {"height": height, "seed": ("int", seed), "droop": droop, "leaf_width": leaf_width, **sizes.take("turn", crown_draw="int")}
    crown = sizes.take("lean_x", "lean_z", "stem_height")

    def leaf_rows(per_leaf, *more):
        """The rank of a leaf, 0 for the oldest, and the rows after it over the draws from first on."""
        return ["int first = crown_draw + 1 + %d * i" % per_leaf, *rounded_rows("rank = i / (n - 1)", *more), f"phase = {SWAY.unit('i')}"]

    def add_blades(position, label, count, stations, stalk, stalk_width, rows):
        """Blades that widen from a stalk of a share of their length."""
        with shape.for_each(position, label, "wind_branch", count, **common, **crown, stations=("points", stations)) as each:
            blade = each.formulas([*rows], width=640, n=("int", each.n), i=("int", each.i))
            arc = add_arc(shape, (1080, 0), blade, at=stalk, fall="over_lowest")
            ribbon = shape.part_node("ribbon", (1440, 0), {"arc": arc, "stations": each.inputs["stations"], "scale": blade["scale"]}, slot=1, section="ridged", skin="creased", foot="blunt", weight="along")
            inner = shape.expression((1440, 560), f"a + {stalk_width} * b", (arc, "reach"), blade["scale"])
            leaf = fluttering(shape, (1800, 0), ribbon, (arc, "root"), inner)
            on_branch(shape, (2160, 0), arc, blade["phase"], leaf, node=each.part)
            shape.placed[each.output] = (2520, 0)
        return each.node

    # Broad oblong leaves arching from the stem.
    banana_stations = blade_stations(shape, (800, 200), 6, 3, 12, "0.014 / (0.5 * leaf_width)", stalk=0.14, stalk_width=0.14, stalks=(1, 1, 2), widest=(0.28, 0.72), fold=(0.45, -0.2),
                                     inputs={"leaf_width": leaf_width})
    x, z = around("azimuth", "0.025 * height", "lean_x", "lean_z")
    blades = add_blades((1500, 0), "Blades", sizes["blades"], banana_stations, 0.14, 0.14, leaf_rows(
        4,
        f"azimuth = turn + {GOLDEN} * i + 0.2 * {draws.signed('first')}",
        f"vec3 base = {x}; stem_height - 0.04 * height; {z}",
        f"length = 0.6 * height * (0.8 + 0.25 * {draws.unit('first + 2')}) * (0.82 + 0.18 * rank)",
        f"elevation = {radians(f'30 + 52 * rank + 6 * {draws.signed('first + 1')}')}",
        f"end_elevation = elevation - {radians('35 + 95 * droop * (1.15 - 0.6 * rank)')}",
        "power = 1.7",
        f"twist = 0.35 * {draws.signed('first + 3')}",
        "scale = 0.5 * leaf_width * length",
        "lowest = 0.03 * height + 0.5 * scale"
    ))

    # Paddles on long stalks standing in one fan, to either side by turns.
    paddle_stations = blade_stations(shape, (800, 1200), 5, 3, 10, "0.011 / (0.5 * leaf_width * 0.48)", stalk=0.52, stalk_width=0.16, stalks=(2, 1, 4), widest=(0.3, 0.62), fold=(0.55, 0.05),
                                     inputs={"leaf_width": leaf_width})
    x, z = around("heading", "aside")
    paddles = add_blades((1500, 500), "Paddles", sizes["paddles"], paddle_stations, 0.52, 0.16, leaf_rows(
        4,
        "side = select(eq(i % 2, 0), 1, -1)",
        "aside = side * (0.012 * height * (1 + floor(i / 2)))",
        f"heading = turn + 0.2 * {draws.signed('first')}",
        "azimuth = heading + select(eq(i % 2, 0), 0, pi)",
        f"lean = {radians(f'8 + 36 * (1 - rank) + 4 * {draws.signed('first + 1')}')}",
        f"vec3 base = {x}; 0.05 * height; {z}",
        f"length = 0.95 * height * (0.72 + 0.28 * rank) * (0.9 + 0.1 * {draws.unit('first + 2')})",
        "elevation = 0.5 * pi - 0.5 * lean",
        "end_elevation = 0.5 * pi - lean * (1 + 1.4 * droop)",
        "power = 1.3",
        f"twist = 0.5 * {draws.signed('first + 3')}",
        "scale = 0.5 * leaf_width * (0.48 * length)",
        "lowest = 0.03 * height + scale"
    ))

    # Hearts hanging from the tips of stalks that rise from the ground.
    stalks = stalk_stations(shape, (800, 2200))
    x, z = around("azimuth", "0.03 * height")
    with shape.for_each((1500, 1000), "Hearts", "wind_branch", sizes["hearts"], **common, stations=("points", stalks)) as each:
        heart = each.formulas(leaf_rows(
            4,
            f"azimuth = turn + {GOLDEN} * i + 0.2 * {draws.signed('first')}",
            f"grown = (0.78 + 0.22 * {draws.unit('first + 2')}) * (1 - 0.25 * rank)",
            "blade = 0.42 * height * grown",
            f"vec3 base = {x}; 0.045 * height; {z}",
            "length = 0.68 * height * grown",
            f"elevation = {radians(f'60 + 24 * rank + 5 * {draws.signed('first + 1')}')}",
            f"end_elevation = elevation - {radians('22 + 30 * droop * (1 - 0.5 * rank)')}",
            "ground = 0.03 * height",
            "lowest = ground + 0.3 * blade",
            "scale = 0.011 * height",
            f"hang = {radians(f'38 + 28 * droop + 8 * {draws.signed('first + 3')}')}",
            "vec3 out = cos(azimuth); 0; -sin(azimuth)",
            "vec3 direction = cos(hang); -sin(hang); 0",
            "vec3 normal = sin(hang); cos(hang); 0",
            "thickness = 0.012 * blade"
        ), width=640, n=("int", each.n), i=("int", each.i))
        arc = add_arc(shape, (1080, 0), heart, power=1.5, fall="over_lowest")
        stalk = shape.part_node("ribbon", (1800, 0), {"arc": arc, "stations": each.inputs["stations"], "scale": heart["scale"]}, slot=1, section="ridged", skin="round", foot="blunt", weight="along")
        on_branch(shape, (2160, 0), arc, heart["phase"], stalk, node=each.part)
        hub = shape.part_node("frame", (1440, 500), {"origin": (arc, "place"), "direction": heart["out"]}, form=1)
        # The halves rise from the midrib, the tip hangs and the lobes stand up behind the stalk.
        points = shape.formula_points((1080, 760), {"blade": heart["blade"], "hang": heart["hang"], "leaf_width": each.inputs["leaf_width"]}, [
            "if eq(i, 0): 0; 0.03 * blade; 0",
            f"forward = {pick('i', [forward for forward, _ in HEART])}",
            f"ahead = forward * blade",
            f"side = {pick('i', [side for _, side in HEART])} * blade * leaf_width / 0.35",
            "cup = 0.24 * abs(side) - 0.3 * forward * abs(forward) * blade",
            "ahead * cos(hang) + cup * sin(hang); 0.03 * blade - ahead * sin(hang) + cup * cos(hang); -side"
        ], count=len(HEART), width=520)
        leaf = shape.part_node("leaf_shell", (1800, 560), {"frame": hub, "points": points, "floor": heart["ground"], **{name: heart[name] for name in ("direction", "normal", "thickness")}},
                               slot=1, folds="first", ground="over_floor", flutter=1.0)
        shape.link(on_branch(shape, (2160, 560), arc, heart["phase"], leaf, weight=(arc, "weight")), each.output, "part")
        shape.placed[each.output] = (2520, 0)
    hearts = each.node

    # The fronds of a fern at the ground or on its trunk, the croziers that unroll in their middle, and dead fronds that hang down the trunk.
    pairs = shape.add("integer", (400, 1300))
    shape.link(shape.expression((400, 1160), "select(gt(a, 10), 7, 9)", leaves), pairs, "value")
    frond_pairs = shape.part_node("detail", (800, 2700), {"own": pairs}, least=3, most=18)
    fern_common = {**common, **crown, **sizes.take(tree="bool")}
    root = "select(tree, stem_height - 0.02 * height, 0.045 * height)"
    x, z = around("azimuth", "0.03 * height", "lean_x", "lean_z")
    with shape.for_each((1500, 1500), "Fronds", "wind_branch", sizes["fronds"], **fern_common, pairs=("int", (frond_pairs, "count"))) as each:
        frond = each.formulas(leaf_rows(
            3,
            f"azimuth = turn + {GOLDEN} * i + 0.2 * {draws.signed('first')}",
            f"root = {root}",
            f"vec3 base = {x}; root; {z}",
            f"length = select(tree, 0.66, 0.95) * height * (0.78 + 0.22 * {draws.unit('first + 2')}) * (1 - 0.3 * rank)",
            f"elevation = {radians(f'select(tree, 8, 36) + 44 * rank + 6 * {draws.signed('first + 1')}')}",
            f"end_elevation = elevation - {radians('50 + 75 * droop * (1.2 - 0.5 * rank)')}",
            "rachis = 0.009 * height",
            "leaflet = 0.8 * leaf_width * length",
            "leaflet_root = 0.5 * 0.8 * ((0.96 - 0.12) * length / pairs)",
            "lowest = 0.03 * height + 0.3 * leaflet"
        ), width=640, n=("int", each.n), i=("int", each.i))
        arc = add_arc(shape, (1080, 0), frond, power=1.4, fall="over_lowest")
        leaflets = frond_leaflets(shape, (1080, 640), {"leaflet": frond["leaflet"]}, each.inputs["pairs"], 0.12, FERN, radians("16"))
        leaf = shape.part_node("frond", (1640, 0), {"arc": arc, "leaflets": leaflets, "rachis width": frond["rachis"], "leaflet width": frond["leaflet_root"]}, slot=1, weight="along",
                               rise=0.139626339, sag=0.12)
        on_branch(shape, (2000, 0), arc, frond["phase"], leaf, node=each.part)
        shape.placed[each.output] = (2360, 0)
    fronds = each.node

    crozier_count = shape.add("detail", (500, 3300), own=7, least=3, most=14)
    crozier_stations = shape.formula_points((800, 3300), {}, [
        f"at = select(eq(n, 7), {pick('i', (0, 0.22, 0.42, 0.58, 0.72, 0.84, 0.94))}, 0.94 * i / (n - 1))",
        "at; 1 - 0.45 * at; 0",
        "1.2; -1; 0"
    ], count=(crozier_count, "count"))
    x, z = around("azimuth", "0.012 * height", "lean_x", "lean_z")
    with shape.for_each((1500, 2000), "Croziers", "wind_branch", sizes["croziers"], **fern_common, stations=("points", crozier_stations), leaves=("int", leaves), after=("int", sizes["after_draw"])) as each:
        crozier = each.formulas([
            "int first = after + 1 + 3 * i",
            "int sway = leaves + i",
            *rounded_rows(
                f"azimuth = {draws.turn('after')} + 2 * pi * (i + 0.25 * {draws.signed('first')}) / n",
                f"root = {root}",
            f"vec3 base = {x}; root; {z}",
                f"length = 0.45 * (select(tree, 0.66, 0.95) * height) * (0.7 + 0.3 * {draws.unit('first + 1')})",
                f"elevation = {radians('80')}",
                f"end_elevation = elevation + {radians(f'330 + 60 * {draws.unit('first + 2')}')}",
                "scale = 0.016 * height"
            ),
            f"phase = {SWAY.unit('sway')}"
        ], width=640, n=("int", each.n), i=("int", each.i))
        arc = add_arc(shape, (1080, 0), crozier, power=2.4)
        curl = shape.part_node("ribbon", (1640, 0), {"arc": arc, "stations": each.inputs["stations"], "scale": crozier["scale"]}, slot=2, section="ridged", skin="round", foot="blunt", weight="along")
        on_branch(shape, (2000, 0), arc, crozier["phase"], curl, node=each.part, flexibility=0.5)
        shape.placed[each.output] = (2360, 0)
    croziers = each.node

    dead_pairs = shape.add("detail", (800, 3800), own=5, least=3, most=10)
    x, z = around("azimuth", "0.04 * height", "lean_x", "lean_z")
    with shape.for_each((1500, -1200), "Dead Fronds", "frond", sizes["dead_fronds"], **common, **crown, pairs=("int", (dead_pairs, "count")), stem=("int", sizes["stem_sides"])) as each:
        frond = each.formulas([
            "int first = 2 + stem",
            "int own = first + 1 + i",
            *rounded_rows(
                f"azimuth = {draws.turn('first')} + 2 * pi * (i + 0.25 * {draws.signed('own')}) / n",
                f"vec3 base = {x}; stem_height - 0.06 * height; {z}",
                "length = 0.36 * height",
                "rachis = 0.008 * height",
                "leaflet = 0.07 * height",
                "root = 0.5 * 0.7 * ((0.96 - 0.15) * length / pairs)"
            )
        ], width=640, n=("int", each.n), i=("int", each.i))
        arc = add_arc(shape, (1080, 0), frond, elevation=-0.785398185, end_elevation=-1.46607661)
        leaflets = frond_leaflets(shape, (1080, 640), {"leaflet": frond["leaflet"]}, each.inputs["pairs"], 0.15, FERN, radians("25"))
        shape.part_node("frond", (1640, 0), {"arc": arc, "leaflets": leaflets, "rachis width": frond["rachis"], "leaflet width": frond["root"]}, node=each.part, slot=0,
                        rise=-0.261799395, sag=0.3, flutter=0.0)
        shape.placed[each.output] = (2000, 0)
    dead_fronds = each.node

    # The youngest leaf, still rolled up, but of a fern; then the dry leaves that hang down a banana.
    rolled = shape.formulas((400, 1500), {"seed": ("int", seed), "form": ("int", form), "height": height, "leaves": ("int", leaves), **crown, **sizes.take(banana="bool", fern="bool", after_draw="int")}, [
        "int rolled = not(fern)",
        *rounded_rows(
            f"azimuth = {draws.turn('after_draw')}",
            "vec3 base = select(banana, lean_x, 0); select(banana, stem_height - 0.03 * height, select(eq(form, 1), 0.045, 0.05) * height); select(banana, lean_z, 0)",
            f"length = {pick('form', (0.5, 0.55, 0.6))} * height",
            f"width = {pick('form', (0.04, 0.03, 0.028))} * height",
            "inner = 0.5 * width"
        ),
        f"phase = {SWAY.unit('leaves')}"
    ])
    spear = add_spear(shape, (1140, 4300), rolled["base"], rolled["azimuth"], rolled["length"], rolled["width"], rolled["inner"], rolled["phase"], (800, 4300))
    spears = shape.part_node("switch_part", (2560, 4300), {"index": rolled["rolled"]})
    shape.join_option(spears, 1, spear)

    dead_stations = blade_stations(shape, (800, 5000), 4, 3, 8, "0.012 * 0.3 / 0.055", stalk_width=0.25, fold=(-0.3, -0.5))
    x, z = around("azimuth", "0.035 * height", "0.85 * lean_x", "0.85 * lean_z")
    with shape.for_each((1500, 2500), "Dead Leaves", "ribbon", sizes["dead_leaves"], **common, **crown, stations=("points", dead_stations), after=("int", sizes["after_draw"])) as each:
        blade = each.formulas([
            "int own = after + 1 + i",
            *rounded_rows(
                f"azimuth = {draws.turn('own')}",
                f"vec3 base = {x}; 0.92 * stem_height; {z}",
                "length = 0.3 * height",
                "scale = 0.055 * height",
                "lowest = 0.03 * height + 0.06 * height"
            )
        ])
        arc = add_arc(shape, (1080, 0), blade, elevation=-0.610865235, end_elevation=-1.65806282, power=0.6, fall="over_lowest")
        shape.part_node("ribbon", (1440, 0), {"arc": arc, "stations": each.inputs["stations"], "scale": blade["scale"]}, node=each.part, slot=0, section="ridged", skin="creased", foot="blunt")
        shape.placed[each.output] = (1800, 0)

    shape.shape_output(
        (2300, 0), (1900, 0), stem,
        id="nature.leaf_plant", kit="nature", display_name="Leaf plant",
        description="Lush plant of large leaves standing at its origin: banana (broad oblong leaves arching from a stout stem, dry "
                    "ones hanging down it), taro (heart-shaped blades hanging from long stalks), strelitzia (paddle leaves on "
                    "stalks in one fan), fern (arching fronds of leaflets about unrolling croziers) or tree fern (a fern's crown "
                    "on a trunk over a skirt of dead fronds). The old leaves are low and droop, the young ones stand; the youngest "
                    "are slot shoot, stems and dead leaves slot bark. No body, a walker passes through it.",
        tags=["decoration", "tropical", "size:2x2x2"], material_slots=["bark", "leaf", "young_leaf"], normal_style="smooth_with_hard_edges", hard_edge_angle=75.0,
        default_shading="smooth", collision="none", foliage_radius=0.6, wind=wind(0.25, 0.1, 0.3, 0.2, 0.30)
    )
    shape.show_parts(dead_fronds, blades, hearts, paddles, fronds, croziers, spears, each.node)
    shape.handle(height, "+y", "proportional", at=(0.4, 0.5, (0.0, None)))
    return shape


# What a cane of a bamboo has by the count of the canes, up to 4, 8, 12 or more: (sides, joints and one, sprays, leaves of a spray).
BAMBOO = [(6, 8, 7, 4), (5, 6, 5, 3), (4, 5, 3, 3), (3, 5, 3, 3)]


def curve_share(t):
    """The share of the length of a cane's line up to t: that of a parabola whose slope goes from lean to lean + 2 * arch."""
    def length(slope):
        return f"({slope} * sqrt(1 + {slope} * {slope}) + ln({slope} + sqrt(1 + {slope} * {slope})))"

    return [f"slope = lean + 2 * arch * {t}", "end = lean + 2 * arch", f"share = clamp(({length('slope')} - {length('lean')}) / ({length('end')} - {length('lean')}), 0, 1)"]


def author_bamboo(editor):
    draws = Stream("bamboo")
    shape = Shape_author(editor, "Bamboo", part="loft")
    shape.image_zoom = 0.6
    height = shape.length((0, 0), "height", "Height of the tallest cane", 1.5, (1.0, 16.0), (1.0, 4.0, 0.25), scale="wall_heights", by_default=True)
    culms = shape.seeded_int((0, 420), "culms", "Canes", 6, (3, 16), (3, 16), by_default=True)
    radius = shape.length((0, 840), "radius", "Radius of the canes' feet", 0.5, (0.1, 4.0), (0.3, 1.0, 0.1))
    lean = shape.input((0, 1260), name="lean", type="float", default=5.0, description="Outward lean of the outermost canes", unit="degrees", min=0.0, max=20.0,
                       derive={"min": 0.0, "max": 10.0, "step": 1.0, "by_default": True})
    cane_width = shape.length((0, 1680), "cane_width", "Width of the thickest cane at its foot", 0.1, (0.03, 0.3), (0.07, 0.14, 0.01), scale="meters")
    seed = shape.seed((-300, 0))

    # The draws: 0 the turn; of a cane its direction, its reach, but of the first its size, then five more; three for each spray and four
    # for each of its leaves. So a cane takes 8 and those of its sprays, the first one less.
    of_canes = [f"select(le(culms, 4), {a}, select(le(culms, 8), {b}, select(le(culms, 12), {c}, {d})))" for a, b, c, d in zip(*BAMBOO)]
    sizes = shape.formulas((400, 0), {"seed": ("int", seed), "culms": ("int", culms), "lean": lean}, [
        *(f"int {name} = {value}" for name, value in zip(("own_sides", "joints", "sprays", "leaves"), of_canes)),
        "int rings = 2 * joints",
        "int cane_draws = 8 + sprays * (3 + 4 * leaves)",
        *float_rows(f"turn = {draws.turn(0)}", f"slope = tan({radians('lean')})")
    ])
    sides = shape.part_node("detail", (760, 560), {"own": sizes["own_sides"]}, least=3, most=12)

    with shape.for_each((1100, 0), "Canes", "wind_branch", culms, height=height, radius=radius, slope=sizes["slope"], cane_width=cane_width, seed=("int", seed), turn=sizes["turn"],
                        sides=("int", (sides, "count")), **{name: ("int", sizes[name]) for name in ("joints", "rings", "sprays", "leaves", "cane_draws")}) as each:
        read = each.inputs
        foot_x, foot_z = around("azimuth", "reach")
        cane = each.formulas([
            "int first = select(i, i * cane_draws, 1)",
            "int own = first + 2 + gt(i, 0)",
            *float_rows(
                "place = sqrt(i / (n - 1))",
                f"azimuth = turn + {GOLDEN} * i + 0.3 * {draws.signed('first')}",
                f"reach = radius * place * {draws.between('first + 1', 0.8, 1.0)}",
                f"size = select(i, {draws.between('first + 2', 0.55, 0.95)}, 1)",
                f"out = azimuth + 0.5 * {draws.signed('own')}",
                f"foot_x = {foot_x}",
                f"foot_z = {foot_z}",
                "out_x = cos(out)",
                "out_z = -sin(out)",
                "tall = height * size",
                f"thick = 0.5 * cane_width * (0.55 + 0.45 * size) * {draws.between('own + 1', 0.85, 1.0)}",
                f"lean = slope * (0.35 + 0.65 * place) * {draws.between('own + 2', 0.6, 1.0)}",
                f"arch = (0.04 + 1.4 * slope) * {draws.between('own + 3', 0.5, 1.0)}",
                f"phase = {draws.turn('own + 4')}",
                "band = min(2.4 * thick / tall, 0.3 / joints)",
                "vec3 root = foot_x; 0; foot_z",
                "vec3 tip = foot_x + tall * (lean + arch) * out_x; tall; foot_z + tall * (lean + arch) * out_z",
                "around = 2 * pi * (thick * (1 - 0.7 * (1 / joints - 0.5 * band)) * 1.22)",
                "leaf_length = min(clamp(0.12 * tall, 0.3, 0.85), 0.2 * tall) * select(lt(leaves, 4), 1.25, 1)"
            ),
            f"sway = {SWAY.unit('i')}",
            "int spray_draw = own + 5"
        ], width=640, n=("int", each.n), i=("int", each.i))
        line = cane.take("foot_x", "foot_z", "out_x", "out_z", "tall", "thick", "lean", "arch", "band", "phase")

        # Level rings: at the foot, under and over every joint and at the tip. The bands over the joints are dark.
        ring_place = [
            "int joint = floor((i + 1) / 2)",
            *float_rows("t = select(eq(i, 0), 0, select(eq(i, n - 1), 1, joint / joints + select(eq(i % 2, 1), -0.5, 0.5) * band))")
        ]
        joints = ("int", read["joints"])
        rings = shape.formula_points((1120, 0), {**line, "joints": joints}, [
            *ring_place,
            *float_rows(
                "reach = thick * (1 - 0.7 * t) * select(eq(i, 0), 1, select(eq(i, n - 1), 0.6, select(eq(i % 2, 1), 1.22, 0.96)))",
                "run = tall * (lean * t + arch * t * t)",
                "angle = phase + 2 * pi * j / m",
                "foot_x + run * out_x + reach * cos(angle); tall * t; foot_z + run * out_z - reach * sin(angle)"
            )
        ], count=read["rings"], around=read["sides"], width=520)
        weights = shape.formula_points((1120, 560), {**cane.take("lean", "arch", "band"), "joints": joints}, [*ring_place, *curve_share("t"), "share; 0; 0"], count=read["rings"], width=520)
        slots = shape.formula_profile((1120, 960), {}, ["0; i; select(gt(i, 0) * eq(i % 2, 0), 1, 0)"], count=read["rings"])
        loft = shape.part_node("loft", (1760, 0), {"points": rings, "ring points": read["sides"], "profile": slots, "around length": cane["around"], "ring weights": weights})
        shape.part_node("wind_branch", (2120, 0), {"part": loft, "root": cane["root"], "tip": cane["tip"], "phase": cane["sway"]}, node=each.part)

        # A spray stands on the tip, the others leave the joints below it, two to a joint on opposite sides.
        with shape.for_each((1760, 1300), "Sprays", "wind_branch", read["sprays"], **line, joints=joints, leaves=("int", read["leaves"]), seed=("int", read["seed"]), leaf_length=cane["leaf_length"],
                            spray_draw=("int", cane["spray_draw"]), sway=cane["sway"]) as spray:
            twig = spray.formulas([
                "int first = spray_draw + i * (3 + 4 * leaves)",
                "int joint = select(i, max(joints - 1 - floor((i - 1) / 2), 1), joints)",
                *float_rows(
                    "t = joint / joints",
                    f"azimuth = phase + {GOLDEN} * joint + select(eq(i % 2, 0), 0, pi) + 0.6 * {draws.signed('first')}",
                    f"elevation = select(i, {draws.between('first + 1', 0.45, 0.9)}, {draws.between('first + 1', 1.0, 1.3)})",
                    f"reach = leaf_length * {draws.between('first + 2', 0.7, 1.1)}",
                    "at = t - select(i, 0, 0.3 * band)",
                    "run = tall * (lean * at + arch * at * at)",
                    "x = foot_x + run * out_x",
                    "y = tall * at",
                    "z = foot_z + run * out_z",
                    "vec3 anchor = x; y; z",
                    "ahead = reach * (cos(elevation) * cos(azimuth))",
                    "rise = reach * sin(elevation)",
                    "aside = reach * (cos(elevation) * -sin(azimuth))",
                    "far_x = x + ahead",
                    "far_y = y + rise",
                    "far_z = z + aside",
                    "thin = max(0.3 * (thick * (1 - 0.7 * t)), 0.004)",
                    "vec3 root = foot_x; 0; foot_z",
                    "vec3 tip = foot_x + tall * (lean + arch) * out_x; tall; foot_z + tall * (lean + arch) * out_z"
                ),
                *curve_share("at")
            ], width=640)
            foot = shape.formula_profile((1120, 0), twig.take("azimuth", "thin"), float_rows(
                "angle = azimuth + 2 * pi * (2 - i) / 3", "thin * cos(angle); -(thin * sin(angle))"
            ), count=3)
            place = shape.part_node("frame", (1120, 300), {"origin": twig["anchor"]}, form=0)
            wood = shape.part_node("extrusion", (1500, 0), {"frame": place, "outline": foot, "back": twig["rise"], "point 1": twig["ahead"], "point 2": twig["aside"]}, axis="y", end="point", front=0.0)
            shape.part_node("wind_branch", (2220, 0), {"part": wood, "root": twig["root"], "tip": twig["tip"], "phase": spray.inputs["sway"], "weight": twig["share"]}, node=spray.part, weights="one")

            # The last leaf goes on from the end of the twig, the others leave it to the left and the right.
            with shape.for_each((1500, 600), "Leaves", "pointed_leaf", spray.inputs["leaves"], **twig.take("x", "y", "z", "far_x", "far_y", "far_z", "azimuth", first="int"),
                                seed=("int", spray.inputs["seed"]), leaf_length=spray.inputs["leaf_length"]) as one:
                leaf = one.formulas([
                    "int own = first + 3 + 4 * i",
                    "bool last = eq(i, n - 1)",
                    *float_rows(
                        "share = select(last, 0.97, 0.45 + 0.5 * i / (n - 1))",
                        f"turned = select(last, 0.3 * {draws.signed('own')}, select(eq(i % 2, 0), 1, -1) * {draws.between('own', 0.6, 1.1)})",
                        "out = azimuth + turned",
                        "vec3 base = x + share * (far_x - x); y + share * (far_y - y); z + share * (far_z - z)",
                        f"length = leaf_length * {draws.between('own + 1', 0.75, 1.15)}",
                        "width = 0.24 * length",
                        f"lift = {draws.between('own + 2', 0.0, 0.25)}",
                        f"droop = {draws.between('own + 3', 0.25, 0.55)}"
                    )
                ], width=560, n=("int", one.n), i=("int", one.i))
                shape.part_node("pointed_leaf", (1080, 0), {"azimuth": leaf["out"], **{name: leaf[name] for name in ("base", "length", "width", "lift", "droop")}}, node=one.part, slot=2)
                shape.placed[one.output] = (1440, 0)
            shape.link(one.node, spray.part, "part")
            shape.placed[one.node] = (1860, 600)
            shape.placed[spray.output] = (2580, 0)
        shape.link(spray.node, each.output, "part")
        shape.placed[spray.node] = (2120, 1300)
        shape.placed[each.output] = (2560, 0)
    canes = each.node

    shape.drop_first_part()
    shape.shape_output(
        (1700, 0), (1300, 420), canes,
        id="nature.bamboo", kit="nature", display_name="Bamboo",
        description="Clump of jointed canes, the tallest at its origin and the others around it, leaning and arching outward, a "
                    "dark band at every node (slot bark) and sprays of pointed leaves at the tips and the upper nodes. The more "
                    "canes, the fewer sides, nodes and leaves each has.",
        tags=["obstacle", "decoration", "tropical", "size:1x1x6"], material_slots=["cane", "bark", "leaf"], normal_style="smooth", default_shading="smooth", collision="triangle_mesh",
        foliage_radius=0.5, wind=wind(0.15, 0.2, 0.6, 0.05, 0.30)
    )
    shape.from_base_handle(height, "+y", at=(0.25, 0.5, (0.0, None)))
    return shape


# The palms (doc/editor/level_kit_shapes.md "Palm"). The crown of one is at crown_x, crown_y, crown_z, over a trunk whose top is top_radius
# wide. A frond takes three draws; its rank is 0 for the oldest, 1 for the youngest.
def palm_leaf_rows(draws, first, low, high):
    """The rows of what each frond and each fan leaf of a crown has: its direction, its length, how far it hangs, and its base."""
    x, z = "crown_x + 0.4 * top_radius * out_x", "crown_z + 0.4 * top_radius * out_z"
    return [
        f"int first = {first}",
        *float_rows(
            "rank = i / (n - 1)",
            f"azimuth = turn + {GOLDEN} * i + {draws.between('first', -0.15, 0.15)}",
            "out_x = cos(azimuth)",
            "out_z = -sin(azimuth)",
            f"elevation = {radians(f'{low} + ({high} - {low}) * rank + {draws.between('first + 1', -6, 6)}')}",
            "ahead_x = cos(elevation) * out_x",
            "ahead_y = sin(elevation)",
            "ahead_z = cos(elevation) * out_z",
            f"length = frond_length * (0.85 + 0.25 * {draws.unit('first + 2')}) * (1 - 0.25 * rank)",
            "sag = clamp(droop * (1.3 - 0.8 * rank), 0, 1)",
            f"vec3 base = {x}; crown_y - 0.04 * length * (1 - rank); {z}"
        )
    ]


def palm_point(name, reach, drop=None):
    """The row of a point so far from the base along the leaf, and down, no lower than the input lowest."""
    down = "" if drop is None else f" - {drop}"
    return f"vec3 {name} = base.x + {reach} * ahead_x; max(base.y + {reach} * ahead_y{down}, lowest); base.z + {reach} * ahead_z"


def add_palm_fronds(shape, each, rows, branch, phase, width="frond_width", fold=None):
    """A folded frond for each index: a wind branch of its own, or with branch "stem" one that hangs on the tip of the stem from the input root to tip.
    width is a number or the name of an input, and so is the fold, None for the input of that name."""
    read = each.inputs
    frond = each.formulas([
        *rows,
        *float_rows(
            palm_point("rising", "(0.35 * length)"),
            palm_point("bending", "(0.7 * length)", "0.3 * sag * length"),
            palm_point("end", "(0.85 * length * (1 - 0.2 * sag))", "0.7 * sag * length"),
            f"width = {width} * length",
            "thickness = max(0.01, 0.006 * length)"
        ),
        *([f"phase = {phase}"] if branch == "own" else [])
    ], width=640, n=("int", each.n), i=("int", each.i))
    is_own = branch == "own"
    across = {"across": read["across"]} if "across" in read else {}
    folds = {"fold": read["fold"]} if fold is None else {}
    leaf = shape.part_node("leaf", (1120, 0), {
        "base": frond["base"], "base handle": frond["rising"], "tip handle": frond["bending"], "tip": frond["end"], "width": frond["width"], "thickness": frond["thickness"],
        "steps": read["steps"], **across, **folds
    }, slot=1, section="folded", weight="along" if is_own else "of_branch", flutters="across", widest_at=0.35, base_width=0.12, **({} if fold is None else {"fold": fold}))
    ends = {"root": frond["base"], "tip": frond["end"]} if is_own else {"root": read["root"], "tip": read["tip"]}
    shape.part_node("wind_branch", (1480, 0), {"part": leaf, **ends, "phase": frond["phase"] if is_own else read["phase"]}, node=each.part, **({} if is_own else {"weights": "one"}))
    shape.placed[each.output] = (1840, 0)


def palm_fan_shell(shape, position, fan, points, sectors, half_angle, slot, node=None):
    """A pleated fan about the point x, y, z of the rows of fan, over the half angle to both sides of its direction u in the upright plane
    of out. sectors is a number or a source, points that of the count of points."""
    left, top = position
    is_number = shape.is_number(sectors)
    middle = fan.take("x", "y", "z", "ux", "uy", "uz", "radius", "thickness")
    axes = shape.formulas(position, fan.take("ux", "uy", "uz", "out_x", "out_z", "radius"), float_rows(
        "level = 1 / sqrt(out_x * out_x + out_z * out_z)",
        "vx = out_z * level",
        "vz = -out_x * level",
        "cross_x = uy * vz",
        "cross_y = uz * vx - vz * ux",
        "cross_z = -(vx * uy)",
        "scale = 1 / sqrt(cross_x * cross_x + cross_y * cross_y + cross_z * cross_z)",
        "nx = cross_x * scale",
        "ny = cross_y * scale",
        "nz = cross_z * scale",
        "vec3 direction = ux; uy; uz",
        "vec3 normal = nx; ny; nz",
        f"half = {radians(half_angle)}",
        "nearest = min(0, radius * cos(half))",
        "widest = radius * select(ge(half, 0.5 * pi), 1, sin(half))"
    ))
    rim = shape.formula_points((left + 520, top), {**middle, **axes.take("vx", "vz", "nx", "ny", "nz", "half"), **({} if is_number else {"sectors": ("int", sectors)})}, float_rows(
        f"angle = -half + 2 * half * (i - 1) / {sectors if is_number else 'sectors'}",
        "ahead = select(i, radius, 0) * (cos(angle) * ux + sin(angle) * vx)",
        "rise = select(i, radius, 0) * (cos(angle) * uy)",
        "aside = select(i, radius, 0) * (cos(angle) * uz + sin(angle) * vz)",
        "pleat = select(i, select(eq(i % 2, 1), 1, -1) * (0.07 * radius), 0)",
        "over = 0.5 * thickness",
        "x + ahead + pleat * nx + over * nx; y + rise + pleat * ny + over * ny; z + aside + pleat * nz + over * nz"
    ), count=points, width=640)
    return shape.part_node("leaf_shell", (left + 1200, top), {
        "points": rim, "image from": axes["nearest"], "image to": fan["radius"], "image half width": axes["widest"], "thickness": fan["thickness"], **{name: axes[name] for name in ("direction", "normal")}
    }, node=node, slot=slot, rim="open", folds="all")


def add_palm_fans(shape, each, rows, branch, phase=None):
    """A pleated fan leaf on a stalk for each index; the fan follows the tip of the stalk."""
    read = each.inputs
    fan = each.formulas([
        *rows,
        *float_rows(
            "stalk = 0.4 * length",
            palm_point("rising", "(stalk / 3)"),
            palm_point("bending", "(2 * stalk / 3)"),
            palm_point("hub", "stalk"),
            "x = hub.x",
            "y = hub.y",
            "z = hub.z",
            "stalk_width = max(0.03, 0.025 * length)",
            f"tilt = elevation - {radians('10 + 30 * sag')}",
            "ux = cos(tilt) * out_x",
            "uy = sin(tilt)",
            "uz = cos(tilt) * out_z",
            "radius = 0.33 * length",
            "thickness = max(0.012, 0.006 * length)"
        ),
        *([f"phase = {phase}"] if branch == "own" else []),
        "int points = sectors + 2"
    ], width=640, n=("int", each.n), i=("int", each.i))
    is_own = branch == "own"
    stalk = shape.part_node("leaf", (1140, 0), {"base": fan["base"], "base handle": fan["rising"], "tip handle": fan["bending"], "tip": fan["hub"], "width": fan["stalk_width"]},
                            slot=1, section="thick", weight="along" if is_own else "of_branch", widest_at=0.1, base_width=1.0, steps=2)
    ends = {name: read[name] for name in ("root", "tip", "phase")} if not is_own else {"root": fan["base"], "tip": fan["hub"], "phase": fan["phase"]}
    shape.part_node("wind_branch", (3060, 0), {"part": stalk, **ends}, node=each.part, **({} if is_own else {"weights": "one"}))
    shell = palm_fan_shell(shape, (1140, 640), fan, fan["points"], read["sectors"], "100", 1)
    leaf = fluttering(shape, (2700, 640), shell, fan["hub"])
    shape.link(shape.part_node("wind_branch", (3060, 640), {"part": leaf, **ends}, weights="one"), each.output, "part")
    shape.placed[each.output] = (3420, 0)


def taper_rows(name, keys):
    """The row of a taper at t between its keys (t, share)."""
    text = str(keys[-1][1])
    for (t0, share0), (t1, share1) in reversed(list(zip(keys, keys[1:]))):
        text = f"select(le(t, {t1}), {share0} + (t - {t0}) / ({t1} - {t0}) * ({share1} - {share0}), {text})"
    return f"{name} = {text}"


PALM_SPECIES = ["coconut", "date", "royal", "fan", "bottle"]
PALM_TAPERS = [
    [(0, 1.3), (0.12, 1.0), (1, 0.75)], [(0, 1.2), (0.1, 1.0), (1, 0.95)], [(0, 1.3), (0.1, 1.0), (0.5, 1.1), (1, 0.85)], [(0, 1.25), (0.1, 1.0), (1, 0.85)],
    [(0, 1.0), (0.2, 1.45), (0.4, 1.55), (0.7, 1.0), (0.9, 0.62), (1, 0.58)]
]


def author_palm(editor):
    trunk_draws, draws = Stream("palm trunk"), Stream("palm fronds")
    shape = Shape_author(editor, "Palm", part="tube")
    shape.image_zoom = 0.5
    species = shape.choice((0, 0), "species", "Growth form: trunk line and crown", PALM_SPECIES)
    height = shape.length((0, 420), "height", "Height of the crown above the base", 2.0, (1.5, 40.0), (1.0, 5.0, 0.1), scale="wall_heights", by_default=True)
    bend = shape.input((0, 840), name="bend", type="float", default=0.15, description="Horizontal offset of the crown, a share of the height", unit="ratio", min=0.0, max=0.5,
                       derive={"min": 0.0, "max": 0.35, "step": 0.01, "by_default": True})
    fronds = shape.seeded_int((0, 1260), "fronds", "Fronds or fan leaves in the crown", 14, (3, 24), (8, 20), by_default=True)
    frond_length = shape.length((0, 1680), "frond_length", "Length of a frond", 4.0, (0.3, 8.0), (3.0, 5.5, 0.1), scale="meters")
    droop = shape.input((0, 2100), name="droop", type="float", default=0.4, description="How far the fronds hang down", unit="ratio", min=0.0, max=1.0,
                        derive={"min": 0.2, "max": 0.7, "step": 0.01, "by_default": True})
    seed = shape.seed((-300, 0))
    segments = shape.seeded_int((0, 2520), "segments", "Trunk sides", 6, (4, 12))
    detail = shape.add("detail", (0, 2900), own=9, least=3, most=18)

    # The draws: one of the trunk, where it leans; one of the crown, its turn, and three for each frond.
    trunk = shape.formulas((400, 0), {"seed": ("int", seed), "species": ("int", species), "height": height, "bend": bend, "fronds": ("int", fronds)}, [
        f"int own_steps = {pick('species', (10, 12, 8, 10, 10))}",
        "int shafts = or(eq(species, 2), eq(species, 4))",
        *float_rows(
            f"heading = {trunk_draws.turn(0)}",
            "lean_x = cos(heading)",
            "lean_z = -sin(heading)",
            f"offset = bend * {pick('species', (1, 0.35, 0.12, 0.5, 0.2))} * height",
            f"shaft = {pick('species', (0, 0, 0.14, 0, 0.11))} * height",
            "tall = height - shaft",
            f"radius = max(0.08, {pick('species', (0.022, 0.045, 0.03, 0.032, 0.05))} * height)",
            "vec3 rising = 0; tall / 3; 0",
            "vec3 bending = 0.25 * offset * lean_x; 0.68 * tall; 0.25 * offset * lean_z",
            "vec3 top = offset * lean_x; tall; offset * lean_z",
            f"rings = {pick('species', (0.05, 0.16, 0.015, 0.08, 0.03))}",
            f"widest = {pick('species', [max(share for _, share in keys) for keys in PALM_TAPERS])} * (1 + rings)",
            f"top_radius = radius * {pick('species', [keys[-1][1] for keys in PALM_TAPERS])}",
            # The crownshaft goes on from the trunk, whose end it covers.
            "step_x = 3 * (top.x - bending.x)",
            "step_y = 3 * (top.y - bending.y)",
            "step_z = 3 * (top.z - bending.z)",
            "scale = 1 / sqrt(step_x * step_x + step_y * step_y + step_z * step_z)",
            "shaft_radius = 1.15 * top_radius",
            "vec3 crown = top.x + shaft * (step_x * scale); top.y + shaft * (step_y * scale); top.z + shaft * (step_z * scale)",
            "vec3 shaft_start = top.x - 0.1 * shaft * (step_x * scale); top.y - 0.1 * shaft * (step_y * scale); top.z - 0.1 * shaft * (step_z * scale)"
        ),
        f"turn = {float_rows(draws.turn(0))[0]}"
    ], width=660)
    crown = shape.formulas((400, 1400), {
        "species": ("int", species), "height": height, "fronds": ("int", fronds), "frond_length": frond_length, "droop": droop, "detail": (detail, "factor"),
        **trunk.take("tall", "radius", "top_radius")
    }, [
        "bool fan = eq(species, 3)",
        "int feathers = select(fan, 0, fronds)",
        "int fans = select(fan, fronds, 0)",
        "int skirt = select(fan, max(3, floor(fronds / 3)), 0)",
        "int nuts = select(species, 0, 3)",
        # From 5/3 of the default detail on a half of a frond is two segments, and its rings have the rest of the detail.
        "bool arched = ge(detail, single(single(10 / 6) - single(0.0001)))",
        "int across = select(arched, 2, 1)",
        f"int steps = clamp(floor({float_rows('5 * select(arched, detail / (10 / 6), detail) + 0.0001')[0]}), 2, 10)",
        *float_rows(
            "length = clamp(frond_length, 0.1 * height, 0.6 * height)",
            f"hang = droop * {pick('species', (1, 0.5, 0.9, 0.8, 0.8))}",
            f"low = {pick('species', (0, 15, 5, -20, 5))}",
            f"high = {pick('species', (45, 70, 50, 70, 50))}",
            f"width = {pick('species', (0.16, 0.13, 0.18, 0, 0.16))}",
            f"fold = {pick('species', (0.6, 0.35, 0.8, 0, 0.5))}",
            # The skirt of dead leaves about the trunk of a fan palm, and the nuts under the crown of a coconut palm.
            "dead_drop = min(0.3 * length, 0.25 * tall)",
            "dead_radius = min(0.3 * length, 0.3 * tall)",
            "dead_out = radius * 1.4",
            "nut = clamp(0.03 * height, 0.08, 0.2)",
            "nut_out = top_radius + 0.6 * nut"
        )
    ], width=620)
    places = {name: shape.part_node("components", (760, 1400 + 260 * n), {"value": trunk[name]}) for n, name in enumerate(("crown", "top"))}

    steps = shape.part_node("detail", (760, -500), {"own": trunk["own_steps"]}, least=2, most=24, dimensions=2, step=2)
    ring_count = shape.expression((760, -300), "a + 1", (steps, "count"))
    ring_count = shape.part_node("integer", (760, -180), {"value": ring_count})
    taper = shape.formula_profile((1100, -500), {"species": ("int", species), "rings": trunk["rings"]}, float_rows(
        "t = i / (n - 1)",
        *(taper_rows(name, keys) for name, keys in zip(PALM_SPECIES, PALM_TAPERS)),
        f"t; {pick('species', PALM_SPECIES)} * (1 + select(eq(i % 2, 1), rings, 0))"
    ), count=ring_count)
    wood = shape.part_node("tube", (1500, -500), {
        "start handle": trunk["rising"], "end handle": trunk["bending"], "end": trunk["top"], "taper": taper, "radius": trunk["radius"], "sides": segments, "steps": (steps, "count"),
        "widest": trunk["widest"]
    }, node=shape.part)
    shaft_taper = shape.add("profile", (1100, 0), rows=[[0.0, 1.0], [0.5, 1.08], [1.0, 0.8]])
    shaft = shape.part_node("tube", (1500, 100), {
        "start": trunk["shaft_start"], "end": trunk["crown"], "taper": shaft_taper,
        "radius": trunk["shaft_radius"], "sides": segments
    }, slot=1, axis="line", steps=2)
    shafts = shape.part_node("switch_part", (1860, 100), {"index": trunk["shafts"]})
    shape.join_option(shafts, 1, shaft)

    common = {
        **{f"crown_{axis}": (places["crown"], axis) for axis in "xyz"}, "top_radius": trunk["top_radius"], "turn": trunk["turn"], "seed": ("int", seed), "frond_length": crown["length"], "droop": crown["hang"],
        **crown.take("low", "high"), "lowest": shape.add("float", (760, 2100), value=-1.0e9)
    }
    rows = palm_leaf_rows(draws, "1 + 3 * i", "low", "high")
    with shape.for_each((1500, 700), "Fronds", "wind_branch", crown["feathers"], **common, frond_width=crown["width"], fold=crown["fold"], steps=("int", crown["steps"]), across=("int", crown["across"])) as each:
        add_palm_fronds(shape, each, rows, "own", SWAY.unit("i"))
    feathers = each.node
    with shape.for_each((1500, 1300), "Fan Leaves", "wind_branch", crown["fans"], **common, sectors=("int", (detail, "count"))) as each:
        add_palm_fans(shape, each, rows, "own", SWAY.unit("i"))
    fans = each.node

    top = {f"top_{axis}": (places["top"], axis) for axis in "xyz"}
    with shape.for_each((1500, 1900), "Dead Leaves", "leaf_shell", crown["skirt"], **top, turn=trunk["turn"], out=crown["dead_out"], drop=crown["dead_drop"], radius=crown["dead_radius"]) as each:
        dead = each.formulas([*float_rows(
            "azimuth = turn + 2 * pi * (i + 0.5) / n",
            "out_x = cos(azimuth)",
            "out_z = -sin(azimuth)",
            "x = top_x + out * out_x",
            "y = top_y - drop",
            "z = top_z + out * out_z",
            "level_x = 0.3 * out_x",
            "level_z = 0.3 * out_z",
            "scale = 1 / sqrt(level_x * level_x + 0.95 * 0.95 + level_z * level_z)",
            "ux = level_x * scale",
            "uy = -0.95 * scale",
            "uz = level_z * scale",
            "thickness = 0.02"
        )], width=560, n=("int", each.n), i=("int", each.i))
        dead["radius"] = each.inputs["radius"]
        palm_fan_shell(shape, (1000, 0), dead, 8, 6, "70", 0, node=each.part)
        shape.placed[each.output] = (2580, 0)
    skirt = each.node

    nut_sides = shape.add("detail", (1100, 2400), own=6, least=4, most=12)
    nut_taper = shape.add("profile", (1100, 2700), rows=[[0.0, 0.5], [0.45, 1.0], [1.0, 0.0]])
    with shape.for_each((1500, 2500), "Nuts", "tube", crown["nuts"], **top, turn=trunk["turn"], out=crown["nut_out"], size=crown["nut"], taper=("profile", nut_taper), sides=("int", (nut_sides, "count"))) as each:
        nut = each.formulas(float_rows(
            "azimuth = turn + 2 * pi * i / n + 0.4",
            "x = top_x + out * cos(azimuth)",
            "y = top_y - 0.2 * size",
            "z = top_z - out * sin(azimuth)",
            "vec3 start = x; y; z",
            "vec3 end = x; y - 2.2 * size; z"
        ), width=460, n=("int", each.n), i=("int", each.i))
        shape.part_node("tube", (900, 0), {"start": nut["start"], "end": nut["end"], "taper": each.inputs["taper"],
                                           "radius": each.inputs["size"], "sides": each.inputs["sides"]}, node=each.part, axis="line", steps=3)
        shape.placed[each.output] = (1260, 0)

    shape.shape_output(
        (2300, 0), (1900, 700), wood,
        id="nature.palm", kit="nature", display_name="Palm",
        description="Single-trunk palm standing at its origin; the species sets the trunk line and the crown: coconut (curved slender "
                    "trunk, feather fronds, nuts), date (thick ringed trunk, stiff fronds), royal (straight column with a green "
                    "crownshaft), fan (palmate leaves and a skirt of dead ones) or bottle (swollen trunk with a crownshaft).",
        tags=["obstacle", "decoration", "tropical", "size:4x4x6"], material_slots=["bark", "leaf"], normal_style="smooth_with_hard_edges", hard_edge_angle=75.0,
        default_shading="smooth", collision="triangle_mesh", foliage_radius=2.0, wind=wind(0.15, 0.3, 0.5, 0.1, 0.40)
    )
    shape.show_parts(shafts, feathers, fans, skirt, each.node)
    shape.detail_count(segments, dimensions=2)
    shape.handle(height, "+y", "proportional")
    return shape


CLUMP_SPECIES = ["areca", "rhapis", "nipa"]


def author_palm_clump(editor):
    stems_draws, draws = Stream("palm clump stems"), Stream("palm clump fronds")
    shape = Shape_author(editor, "Palm Clump", part="prism")
    shape.image_zoom = 0.6
    species = shape.choice((0, 0), "species", "Growth form of the stems and crowns", CLUMP_SPECIES)
    stems = shape.seeded_int((0, 420), "stems", "Stems from the root", 5, (1, 9), (3, 9), by_default=True)
    height = shape.length((0, 840), "height", "Height of the tallest stem's crown", 1.2, (0.5, 16.0), (0.6, 1.6, 0.1), scale="wall_heights", by_default=True)
    spread = shape.input((0, 1260), name="spread", type="float", default=0.5, description="How far the outer stems lean out", unit="ratio", min=0.0, max=1.0,
                         derive={"min": 0.2, "max": 0.8, "step": 0.05})
    fronds = shape.seeded_int((0, 1680), "fronds", "Fronds or fan leaves per stem", 6, (2, 10), (4, 8))
    seed = shape.seed((-300, 0))
    detail = shape.add("detail", (0, 2100), own=5, least=3, most=10)
    sides = shape.add("detail", (0, 2400), own=5, least=3, most=10, dimensions=2)

    sizes = shape.formulas((400, 0), {"species": ("int", species), "stems": ("int", stems), "height": height, "fronds": ("int", fronds), "seed": ("int", seed), "detail": (detail, "factor")}, [
        "bool nipa = eq(species, 2)",
        "int most_fronds = min(stems * fronds, 40)",
        f"int own_steps = {pick('species', (3, 3, 2))}",
        f"int steps = clamp(floor({float_rows('3 * detail + 0.0001')[0]}), 2, 6)",
        *float_rows(
            f"turn = {stems_draws.turn(0)}",
            "root = clamp(0.05 * height, 0.08, 0.6)",
            f"least_radius = {pick('species', (0.02, 0.015, 0.04))}",
            "ball = root + max(0.05, 0.4 * least_radius * height)",
            "ball_height = max(0.04, 0.03 * height)"
        )
    ], width=560)
    trunk_steps = shape.part_node("detail", (760, -400), {"own": sizes["own_steps"]}, least=2, most=6, dimensions=2, step=2)

    with shape.for_each((1100, 0), "Stems", "switch_part", stems, species=("int", species), height=height, spread=spread, seed=("int", seed), **sizes.take("turn", "root", "least_radius", nipa="bool", most_fronds="int", steps="int"),
                        sides=("int", (sides, "count")), trunk_steps=("int", (trunk_steps, "count")), sectors=("int", (detail, "count"))) as each:
        read = each.inputs
        # The draws: 0 the turn; four for the first stem but its place and size, the others five. A frond takes three, after one for its crown.
        x, z = around("heading", "away")
        stem = each.formulas([
            "int first = select(i, 5 * i - 1, 1)",
            "int own = first + select(i, 3, 1)",
            "int share = floor(most_fronds / n)",
            "int more = most_fronds % n",
            "int leaves = max(2, share + lt(i, more))",
            "int leaf = i * share + min(i, more)",
            "int crown_draw = 3 * leaf + i",
            *float_rows(
                f"heading = turn + {GOLDEN} * i + {stems_draws.between('first', -0.3, 0.3)}",
                f"away = select(i, root * sqrt({stems_draws.between('first + 1', 0.3, 1.0)}), 0)",
                f"size = height * select(i, {stems_draws.between('first + 2', 0.55, 0.95)}, 1)",
                "tall = select(nipa, 0.1, 1) * size",
                f"offset = spread * {stems_draws.between('own', 0.25, 0.6)} * {pick('species', (1, 0.6, 0.1))} * tall",
                f"droop = {pick('species', (0.9, 0.5, 0.35))} * {stems_draws.between('own + 1', 0.4, 0.8)}",
                f"frond_length = {pick('species', (0.5, 0.42, 0.9))} * size",
                f"radius = max(least_radius, {pick('species', (0.016, 0.016, 0.4))} * tall)",
                f"top_radius = radius * {pick('species', (0.8, 0.85, 0.7))}",
                f"widest = {pick('species', (1.25, 1, 1.2))} * (1 + {pick('species', (0.08, 0.12, 0))})",
                f"vec3 base = {x}; 0; {z}",
                "vec3 rising = base.x; tall / 3; base.z",
                "vec3 bending = base.x + 0.25 * offset * cos(heading); 0.68 * tall; base.z - 0.25 * offset * sin(heading)",
                "top_x = base.x + offset * cos(heading)",
                "top_z = base.z - offset * sin(heading)",
                "vec3 top = top_x; tall; top_z",
                f"turned = {draws.turn('crown_draw')}",
                # No point of a leaf is lower, so that the leaf's own reach under its line stays over the ground.
                f"lowest = select(eq(species, 1), 0.02 + 0.22 * frond_length, 0.02 + 0.5 * select(nipa, 0.15, 0.2) * frond_length * select(nipa, 0.4, 0.5) + 0.01 * frond_length)"
            ),
            f"phase = {SWAY.unit('i')}"
        ], width=660, n=("int", each.n), i=("int", each.i))
        ring_count = shape.expression((1140, -300), "a + 1", read["trunk_steps"])
        ring_count = shape.part_node("integer", (1140, -160), {"value": ring_count})
        taper = shape.formula_profile((1460, -300), {"species": ("int", read["species"])}, float_rows(
            "t = i / (n - 1)",
            taper_rows("areca", [(0, 1.25), (0.15, 1.0), (1, 0.8)]),
            taper_rows("rhapis", [(0, 1.0), (1, 0.85)]),
            taper_rows("nipa", [(0, 1.2), (1, 0.7)]),
            f"t; {pick('species', CLUMP_SPECIES)} * (1 + select(eq(i % 2, 1), {pick('species', (0.08, 0.12, 0))}, 0))"
        ), count=ring_count)
        trunk = shape.part_node("tube", (1860, -300), {"start": stem["base"], "start handle": stem["rising"], "end handle": stem["bending"], "end": stem["top"], "taper": taper,
                                                       "radius": stem["radius"], "widest": stem["widest"], "sides": read["sides"], "steps": read["trunk_steps"]}, weight="along")
        # The stem carries its crown on one branch; a nipa's is a stub and its fronds sway.
        swaying = shape.part_node("wind_branch", (2220, -300), {"part": trunk, "root": stem["base"], "tip": stem["top"], "phase": stem["phase"]})
        shape.part_node("switch_part", (2580, -300), {"index": read["nipa"], "option 0": swaying, "option 1": trunk}, node=each.part)

        counts = shape.formulas((1140, 200), {"species": ("int", read["species"]), "leaves": ("int", stem["leaves"])}, [
            *(f"int {name} = select(eq(species, {n}), leaves, 0)" for n, name in enumerate(CLUMP_SPECIES))
        ])
        common = {"crown_x": stem["top_x"], "crown_y": stem["tall"], "crown_z": stem["top_z"], "turn": stem["turned"], "seed": ("int", read["seed"]),
                  **stem.take("top_radius", "frond_length", "droop", "lowest", crown_draw="int")}
        on_stem = {**common, "phase": stem["phase"], "root": ("vec3", stem["base"]), "tip": ("vec3", stem["top"])}
        nodes = []
        first = "crown_draw + 1 + 3 * i"
        with shape.for_each((1860, 200), "Arching Fronds", "wind_branch", counts["areca"], **on_stem, steps=("int", read["steps"])) as leaves:
            add_palm_fronds(shape, leaves, palm_leaf_rows(draws, first, 20, 70), "stem", None, 0.2, 0.5)
        nodes.append(leaves.node)
        with shape.for_each((1860, 700), "Fan Leaves", "wind_branch", counts["rhapis"], **on_stem, sectors=("int", read["sectors"])) as leaves:
            add_palm_fans(shape, leaves, palm_leaf_rows(draws, first, 15, 75), "stem")
        nodes.append(leaves.node)
        with shape.for_each((1860, 1200), "Erect Fronds", "wind_branch", counts["nipa"], **common, leaf=("int", stem["leaf"]), steps=("int", read["steps"])) as leaves:
            add_palm_fronds(shape, leaves, palm_leaf_rows(draws, first, 50, 80), "own", SWAY.unit("(leaf + i)"), 0.15, 0.4)
        nodes.append(leaves.node)
        for part in nodes:
            shape.link(part, each.output, "part")
        shape.placed[each.output] = (2940, 0)

    turned = shape.add("frame", (760, 1000), form=1, direction=[0.98006657784124, 0.0, -0.19866933079506])
    ball = shape.part_node("prism", (1500, 1000), {"frame": turned, "radius": sizes["ball"], "high y": sizes["ball_height"]}, node=shape.part, segments=7, low_y=0.0)
    shape.shape_output(
        (1900, 0), (1500, 0), each.node,
        id="nature.palm_clump", kit="nature", display_name="Palm clump",
        description="Several slender palm stems rising from one root ball at its origin, the tallest in the middle and the others "
                    "leaning out, each with a small crown: areca (ringed canes with arching feather fronds), rhapis "
                    "(thin canes with fan leaves) or nipa (long erect fronds from short stems at the ground).",
        tags=["obstacle", "decoration", "tropical", "size:2x2x4"], material_slots=["bark", "leaf"], normal_style="smooth_with_hard_edges", hard_edge_angle=75.0,
        default_shading="smooth", collision="triangle_mesh", foliage_radius=1.0, wind=wind(0.12, 0.2, 0.35, 0.2, 0.30)
    )
    shape.show_parts(ball)
    shape.handle(height, "+y", "proportional", at=(0.3, 0.5, 0.5))
    return shape


AUTHORS = {"nature.bamboo": author_bamboo, "nature.grass_tuft": author_grass_tuft, "nature.leaf_plant": author_leaf_plant, "nature.palm": author_palm, "nature.palm_clump": author_palm_clump, "nature.palm_shrub": author_palm_shrub, "nature.succulent": author_succulent}
