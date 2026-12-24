"""Kit nature."""

from .common import CLEAR_HEIGHT, CLEAR_WIDTH, SIDES, TURN, Shape_author, Stream, add, constant, cosine, float_drawn, golden_angle, mul, pick, rounded, rounded_rows, signed, sine

# By form: boulder, angular, slab, layered. The stations are (share of the footprint, share of the height).
ROCK_FORMS = ["boulder", "angular", "slab", "layered"]
ROCK_STATIONS = [
    [(1.0, 0.34), (0.82, 0.72), (0.46, 1.0)],
    [(1.0, 0.30), (0.80, 0.70), (0.32, 1.0)],
    [(1.0, 0.40), (0.90, 0.50), (0.86, 0.88), (0.70, 1.0)],
    [(1.0, 0.22), (0.90, 0.27), (0.93, 0.50), (0.78, 0.55), (0.80, 0.80), (0.64, 0.85), (0.60, 1.0)]
]
ROCK_COUNTS = {"least": (6, 5, 5, 5), "choices": (3, 2, 3, 3), "fracture": (4, 2, 5, 3)}
ROCK_NUMBERS = {
    "high": (0.62, 0.90, 0.30, 0.70), "deep": (0.85, 0.70, 0.75, 0.80), "flare": (0.07, 0.04, 0.05, 0.05), "dip": (0.18, 0.45, 0.12, 0.25),
    "lean": (0.10, 0.40, 0.15, 0.20), "tilt": (0.6, 0.9, 0.25, 0.3), "crown": (0.09, 0.16, 0.0, 0.0)
}


def rock_draws(first, sides):
    """How many draws a rock piece takes, over the rows stations and crown: a formula for its next draw."""
    return f"{first} + 8 + stations + {sides} * (6 + stations) + select(gt(crown, 0), 2, 0)"


def author_rock(editor):
    shape = Shape_author(editor, "Rock", part="rock_piece")
    shape.image_zoom = 0.6
    form = shape.choice((0, 0), "form", "Boulder, angular shard, low slab or layered ledges", ROCK_FORMS)
    size = shape.length((0, 420), "size", "Width of the largest piece before roughness", 1.0, (0.05, 32.0), (0.6, 1.5, 0.05), by_default=True)
    roughness = shape.input((0, 840), name="roughness", type="float", default=0.5, description="Irregular sides, strata dip and lean", unit="ratio", min=0.0, max=1.0,
                            derive={"min": 0.25, "max": 0.8, "step": 0.01})
    pieces = shape.seeded_int((0, 1260), "pieces", "The largest piece and the smaller ones against its flank", 3, (1, 4), (1, 4))
    seed = shape.seed((-300, 0))

    stations = shape.add("switch_profile", (760, -300))
    shape.link(form, stations, "index")
    for n, rows in enumerate(ROCK_STATIONS):
        shape.link(shape.add("profile", (340, -1100 + 260 * n), rows=[list(row) for row in rows]), stations, f"option {n}")
    kind = shape.formulas((340, 0), {"form": ("int", form)}, [
        f"int stations = {pick('form', map(len, ROCK_STATIONS))}",
        *(f"int {name} = {pick('form', values)}" for name, values in ROCK_COUNTS.items()),
        *(f"{name} = {pick('form', values)}" for name, values in ROCK_NUMBERS.items())
    ])

    # Two points for each piece: the number of its first draw, its size and its turn; where it stands. The draw 0 is the turn of
    # the largest one, which takes the draws after it. Then come the azimuth of the first companion and, before the draws of
    # each companion, four of where it leans on the largest one.
    placed = shape.formula_points((1000, 0), {
        "seed": ("int", seed), "size": size, **kind.take("crown", "deep", stations="int", least="int", choices="int")
    }, [
        "int first = select(eq(i, 0), 1, next + select(eq(i, 1), 5, 4))",
        "int sides = least + draw_int(seed, first, choices)",
        f"int next = {rock_draws('first', 'sides')}",
        "int own = max(first - 4, 0)",
        f"about = select(eq(i, 1), {TURN} * draw(seed, max(own - 1, 0)), about)",
        # Each about 137 degrees on from the last. Rounded as in C++: at 19 m from the axis the last bit of an angle shows, and a
        # drag of a proportional handle writes the bits of the bounds into the size.
        f"azimuth = {golden_angle('about', 'i', 'own')}",
        f"reach = 0.5 * size * {float_drawn('own + 1', 0.95, 1.2)}",
        f"share = {constant(pick('i', (1, 0.62, 0.45, 0.30)))} * size",
        f"wide = select(eq(i, 0), size, share * {add('1', mul(constant(0.15), signed('own + 2')))})",
        f"main = {TURN} * draw(seed, 0)",
        f"turn = select(eq(i, 0), main, {TURN} * draw(seed, own + 3))",
        f"ahead = select(eq(i, 0), 0, reach * {cosine('azimuth')})",
        f"aside = select(eq(i, 0), 0, reach * {mul('deep', sine('azimuth'))})",
        "first; wide; turn",
        f"{mul('ahead', cosine('main'))} - {mul('aside', sine('main'))}; 0; -({mul('ahead', sine('main'))} + {mul('aside', cosine('main'))})"
    ], count=pieces, width=620)

    with shape.for_each((1840, 0), "Pieces", "rock_piece", pieces, placed=("points", placed), stations=("profile", stations), seed=("int", seed), roughness=roughness,
                        **kind.take(*ROCK_NUMBERS, **{name: "int" for name in ROCK_COUNTS})) as each:
        number = shape.formulas((340, 0), {"i": each.i}, ["int own = 2 * i", "int at = own + 1"], width=240)
        own, at = (shape.part_node("point_at", (660, 300 * n), {"points": each.inputs["placed"], "index": number[name]}) for n, name in enumerate(("own", "at")))
        drawing = shape.formulas((980, 0), {"number": (own, "x"), "x": (at, "x"), "z": (at, "z")}, ["int first = number", "vec3 at = x; 0; z"], width=300)
        read = each.inputs
        shape.part_node("rock_piece", (1360, 0), {
            "stations": read["stations"], "origin": drawing["at"], "size": (own, "y"), "turn": (own, "z"), "roughness": read["roughness"], "least sides": read["least"],
            "side choices": read["choices"], "height": read["high"], "depth": read["deep"], "flare": read["flare"], "dip": read["dip"], "lean": read["lean"],
            "top tilt": read["tilt"], "crown": read["crown"], "fracture": read["fracture"], "seed": read["seed"], "first draw": drawing["first"]
        }, node=each.part)
        shape.placed[each.output] = (1740, 0)

    shape.drop_first_part()
    shape.shape_output(
        (2700, 0), (2340, 0), each.node,
        id="nature.rock", kit="nature", display_name="Rock",
        description="Rock of one to four pieces, the largest at the origin: each a stack of convex strata rings on a flat base whose "
                    "side faces are planar, some sides one fracture plane from foot to top; the strata dip and the piece leans with "
                    "the roughness. Forms: boulder, angular (tall shards), slab (low and wide), layered (ledges and overhangs).",
        tags=["obstacle", "decoration", "size:1x1"], material_slots=["rock"], normal_style="smooth", default_shading="faceted", collision="convex_hull"
    )
    for side in ("+x", "-x", "+y"):
        shape.handle(size, side, "proportional")
    return shape


TREE_SPECIES = ["broadleaf", "conifer", "bare"]
CLUMP_DRAWS = 51  # those of a foliage_clump
TIER_DRAWS = 55   # those of a foliage_tier
WIND_TAPER = {"0.1": 0.545333, "0.2": 0.256802}  # the c4 share by the taper, erhe::scene::c_wind_c4_share_taper_*


def wind(flexibility, taper, branch_flexibility, leaves):
    """The field wind of a shape whose parts are on wind branches."""
    return {"flexibility": flexibility, "c4_share": WIND_TAPER[taper], "level1_flexibility": branch_flexibility, "level1_c4_share": WIND_TAPER["0.1"],
            "leaf_amplitude": leaves, "data": "branches"}


def trunk_center(share):
    """The axis of a trunk node at the share of its height, for a vec3 row; bend_x, bend_z and height are rows or inputs."""
    return f"{mul('bend_x', share, share)}; {mul(share, 'height')}; {mul('bend_z', share, share)}"


def hypotenuse(a, b):
    """The length of the diagonal over a and b."""
    return f"sqrt(({a}) ^ 2 + ({b}) ^ 2)"


def ahead(x, z, reach, angle, height):
    """The vec3 at that height, the reach away from x and z in the direction of the angle around +Y."""
    return f"{add(x, mul(reach, cosine(angle)))}; {height}; {add(z, '-' + mul(reach, sine(angle)))}"


def bent(start, end, lift):
    """The middle between two vec3, raised, for a vec3 row."""
    middle = {axis: add(f"{start}.{axis}", f"single(({end}.{axis} - {start}.{axis}) / 2)") for axis in "xyz"}
    return f"{middle['x']}; {add(middle['y'], f'single({lift})')}; {middle['z']}"


def distance(a, b):
    """The length between two vec3."""
    squares = (f"single(single({b}.{axis} - {a}.{axis}) ^ 2)" for axis in "xyz")
    return f"single(sqrt({add(*squares)}))"


def scaled(size, across, high):
    """The radii of a clump, for a vec3 row, as shares of a size."""
    return f"{size} * {constant(across)}; {size} * {constant(high)}; {size} * {constant(across)}"


def tree_limb(share, radius, lift):
    """The rows of a limb from the trunk at the share of its height to the vec3 end, with its elbow over the straight line: no
    lower than the limb's own width above the ground. Its radii are thick, 0.75 and 0.45 of it."""
    return [
        f"thick = {radius}",
        f"leaves = max({share}, 2.2 * thick / height)",
        f"vec3 start = {trunk_center('leaves')}",
        f"vec3 elbow = {bent('start', 'end', lift)}",
        "elbow_thick = 0.75 * thick",
        "end_thick = single(0.45) * thick"
    ]


def limb_links(rows, sides):
    """The links of a limb node to the rows of tree_limb()."""
    return {"start": rows["start"], "elbow": rows["elbow"], "end": rows["end"], "start radius": rows["thick"], "elbow radius": rows["elbow_thick"], "end radius": rows["end_thick"],
            "sides": sides}


def author_tree(editor):
    shape = Shape_author(editor, "Tree", part="trunk")
    shape.image_zoom = 0.55
    trunk_height = shape.length((0, 0), "trunk_height", "Height of the canopy's base", 0.6, (0.1, 32.0), (0.4, 0.8, 0.05), scale="wall_heights", by_default=True)
    canopy_size = shape.length((0, 420), "canopy_size", "Diameter of the canopy", 2.0, (0.2, 32.0), (1.5, 3.0, 0.1), by_default=True)
    species = shape.choice((0, 840), "species", "Broadleaf, conifer or bare", TREE_SPECIES)
    seed = shape.seed((-300, 0))
    detail = shape.add("detail", (0, 1160), own=5, least=3, most=10)
    limb_sides, factor = (detail, "count"), (detail, "factor")

    # The draws of the seed: 0 and 1 the bend, 2 to 9 the trunk's roots, 10 and 11 the count and the first azimuth of what grows
    # on it, then 56 for each branch, tier or fork.
    sizes = shape.formulas((400, 0), {"seed": ("int", seed), "low": trunk_height, "canopy": canopy_size, "species": ("int", species)}, [
        "bool broad = eq(species, 0)",
        "bool conifer = eq(species, 1)",
        f"canopy_height = single({pick('species', (0.85, 1.4, 1))}) * canopy",
        f"height = low + single(single({pick('species', (0.5, 0.9, 0.85))}) * canopy_height)",
        f"thick = max(single({pick('species', (0.07, 0.055, 0.07))}) * canopy, select(conifer, single(0.015) * single(low + canopy_height), single(0.02) * single(low + canopy)))",
        f"turn = {TURN} * draw(seed, 0)",
        f"bent = {pick('species', (float_drawn(1, 0, 0.1), float_drawn(1, 0, 0.04), float_drawn(1, 0.04, 0.14)))} * canopy",
        f"vec3 bend = {mul('bent', cosine('turn'))}; 0; -{mul('bent', sine('turn'))}",
        "bend_x = bend.x",
        "bend_z = bend.z",
        "int branches = select(broad, 3 + draw_int(seed, 10, 2), 0)",
        "int tiers = select(conifer, 4 + draw_int(seed, 10, 2), 0)",
        "int forks = select(eq(species, 2), 4, 0)",
        f"about = {TURN} * draw(seed, select(broad, 11, 10))",
        "int clumps = select(broad, 3, 0)"
    ])
    trunk = shape.part_node("trunk", (1240, -420), {"height": sizes["height"], "radius": sizes["thick"], "bend": sizes["bend"], "detail": factor, "seed": seed}, node=shape.part, first_draw=2)
    plan = {"low": trunk_height, "canopy": canopy_size, "seed": ("int", seed), **sizes.take("height", "canopy_height", "bend_x", "bend_z")}

    # A limb and a clump of leaves on its end: one wind branch, whose tip the clump follows.
    with shape.for_each((1240, 0), "Branches", "wind_branch", sizes["branches"], detail=factor, sides=("int", limb_sides), **plan, trunk=sizes["thick"], about=sizes["about"]) as each:
        read = each.inputs
        branch = each.formulas([
            "int first = 12 + 56 * i",
            f"angle = {add('about', 'single(' + mul(TURN, add('i', mul(constant(0.3), signed('first')))) + ' / n)')}",
            f"reach = {float_drawn('first + 2', 0.25, 0.31)} * canopy",
            f"vec3 end = {ahead('bend_x', 'bend_z', 'reach', 'angle', add('low', mul(float_drawn('first + 3', 0.30, 0.55), 'canopy_height')))}",
            *tree_limb(f"single(low / height) * {float_drawn('first + 1', 0.72, 1.0)}", "0.5 * trunk", "single(0.06) * canopy"),
            f"wide = canopy * {float_drawn('first + 4', 0.85, 1.15)}",
            f"vec3 radii = {scaled('wide', 0.29, 0.22)}",
            "vec3 center = end.x; end.y + single(single(0.04) * canopy); end.z",
            "int leaves_draw = first + 5"
        ], width=560, n=("int", each.n), i=("int", each.i))
        phase = shape.part_node("random", (340, 1100), {"seed": read["seed"], "index": each.i}, stream="wind")
        limb = shape.part_node("limb", (980, 0), limb_links(branch, read["sides"]), weight="along")
        clump = shape.part_node("foliage_clump", (980, 560), {"center": branch["center"], "radii": branch["radii"], "carrier": branch["elbow"], "detail": read["detail"],
                                                              "seed": read["seed"], "first draw": branch["leaves_draw"]}, slot=1)
        sway(shape, 1400, each, branch, phase, (limb, {}), (clump, {"weights": "one"}))
    branches = each.node

    # The crown on the trunk's top, and two small clumps that break the outline.
    with shape.for_each((1240, 420), "Crown", "foliage_clump", sizes["clumps"], detail=factor, branches=("int", sizes["branches"]), **plan) as each:
        read = each.inputs
        clump = each.formulas([
            f"int first = 12 + 56 * branches + select(eq(i, 0), 0, {CLUMP_DRAWS} + {CLUMP_DRAWS + 3} * (i - 1))",
            "bool top = eq(i, 0)",
            f"angle = {TURN} * draw(seed, first)",
            f"reach = select(top, 0, {float_drawn('first + 1', 0.30, 0.38)} * canopy)",
            f"rise = select(top, {constant(0.70)}, {float_drawn('first + 2', 0.35, 0.80)})",
            f"vec3 center = {ahead('bend_x', 'bend_z', 'reach', 'angle', add('low', mul('rise', 'canopy_height')))}",
            "vec3 radii = canopy * select(top, single(0.34), single(0.17)); canopy * select(top, single(0.25), single(0.13)); canopy * select(top, single(0.34), single(0.17))",
            "vec3 carrier = bend_x; select(top, height, center.y); bend_z",
            "int leaves_draw = select(top, first, first + 3)"
        ], width=560, i=("int", each.i))
        shape.part_node("foliage_clump", (980, 0), {"center": clump["center"], "radii": clump["radii"], "carrier": clump["carrier"], "detail": read["detail"],
                                                    "seed": read["seed"], "first draw": clump["leaves_draw"]}, node=each.part, slot=1)
        shape.placed[each.output] = (1400, 0)
    crown = each.node

    with shape.for_each((1240, 840), "Tiers", "foliage_tier", sizes["tiers"], detail=factor, **plan) as each:
        read = each.inputs
        tier = each.formulas([
            "int first = 11 + 56 * i",
            "apart = single(single(0.8) * canopy_height) / n",
            "y = low + single(i * apart)",
            "at = y / height",
            f"vec3 base = {mul('bend_x', 'at', 'at')}; y; {mul('bend_z', 'at', 'at')}",
            "share = i / n",
            f"radius = {mul('0.5 * canopy', add('1', '-' + mul(constant(0.78), 'share')), add('1', mul(constant(0.08), signed('first'))))}",
            "high = select(eq(i, n - 1), single(low + canopy_height) - y, 1.75 * apart)",
            "droop = min(0.12 * high, 0.7 * y)",
            "int tier_draw = first + 1"
        ], width=520, n=("int", each.n), i=("int", each.i))
        phase = shape.part_node("random", (340, 800), {"seed": read["seed"], "index": each.i}, stream="wind")
        shape.part_node("foliage_tier", (980, 0), {"base": tier["base"], "radius": tier["radius"], "height": tier["high"], "droop": tier["droop"], "phase": phase,
                                                   "detail": read["detail"], "seed": read["seed"], "first draw": tier["tier_draw"]}, node=each.part, slot=1)
        shape.placed[each.output] = (1400, 0)
    tiers = each.node

    # A bare limb with a fork from its elbow, and on the first three a last tuft of leaves: one wind branch.
    with shape.for_each((1240, 1260), "Forks", "wind_branch", sizes["forks"], detail=factor, sides=("int", limb_sides), **plan, trunk=sizes["thick"], about=sizes["about"]) as each:
        read = each.inputs
        fork = each.formulas([
            "int first = 11 + 56 * i",
            "share = i / (n - 1)",
            "low_share = low / height",
            "at = low_share + single(single(single(single(0.92) - low_share) * single(0.8)) * share)",
            f"angle = {golden_angle('about', 'i', 'first')}",
            f"reach = {mul(float_drawn('first + 1', 0.32, 0.46), 'canopy', add('1', '-' + mul(constant(0.35), 'share')))}",
            f"rise = {float_drawn('first + 2', 0.25, 0.45)} * canopy",
            f"vec3 foot = {trunk_center('at')}",
            f"vec3 end = {ahead('foot.x', 'foot.z', 'reach', 'angle', add('foot.y', 'rise'))}",
            *tree_limb("at", "single(0.42) * trunk", "single(0.05) * canopy"),
            f"vec3 fork = {bent('foot', 'end', 'single(0.05) * canopy')}",
            f"aside = angle + {float_drawn('first + 3', 0.5, 0.9)} * select(eq(draw_int(seed, first + 4, 2), 0), 1, -1)",
            "fork_reach = single(0.6) * reach",
            f"vec3 fork_end = {ahead('fork.x', 'fork.z', 'fork_reach', 'aside', add('fork.y', mul('0.75', float_drawn('first + 2', 0.25, 0.45), 'canopy')))}",
            f"vec3 fork_elbow = {bent('fork', 'fork_end', 'single(0.03) * canopy')}",
            "fork_thick = single(0.26) * trunk",
            "fork_elbow_thick = single(0.2) * trunk",
            "fork_end_thick = single(0.12) * trunk",
            f"vec3 radii = {scaled('canopy', 0.09, 0.07)}",
            "int leaves_draw = first + 5",
            "bool leafy = lt(i, 3)",
            # How far along the limb its elbow is: the fork sways as that point of it.
            f"to_elbow = {distance('start', 'elbow')}",
            f"elbow_at = to_elbow / {add('to_elbow', distance('elbow', 'end'))}"
        ], width=620, n=("int", each.n), i=("int", each.i))
        phase = shape.part_node("random", (340, 1400), {"seed": read["seed"], "index": each.i}, stream="wind")
        limb = shape.part_node("limb", (1040, 0), limb_links(fork, read["sides"]), weight="along")
        other = shape.part_node("limb", (1040, 460), {"start": fork["fork"], "elbow": fork["fork_elbow"], "end": fork["fork_end"], "start radius": fork["fork_thick"],
                                                      "elbow radius": fork["fork_elbow_thick"], "end radius": fork["fork_end_thick"], "sides": read["sides"]})
        tuft = shape.part_node("foliage_clump", (1040, 920), {"center": fork["end"], "radii": fork["radii"], "carrier": fork["elbow"], "detail": read["detail"], "seed": read["seed"],
                                                              "first draw": fork["leaves_draw"]}, slot=1)
        chosen = shape.part_node("switch_part", (1460, 1100), {"index": fork["leafy"], "option 1": tuft})
        sway(shape, 1800, each, fork, phase, (limb, {}), (other, {"weights": "one", "weight": fork["elbow_at"]}), (chosen, {"weights": "one"}))
    forks = each.node

    shape.shape_output(
        (2100, 0), (1720, 0), trunk,
        id="nature.tree", kit="nature", display_name="Tree",
        description="Tree standing at the origin: a tapering trunk with a root flare (slot bark) and, by species, limbs carrying "
                    "clumps of leaves (broadleaf), tiers of drooping skirts (conifer) or forked bare limbs with a few last tufts "
                    "(bare), all slot foliage. Every part is closed and they overlap.",
        tags=["obstacle", "decoration", "size:2x2x3"], material_slots=["bark", "foliage"], normal_style="smooth", default_shading="smooth", collision="triangle_mesh",
        foliage_radius=1.5, wind=wind(0.15, "0.2", 0.4, 0.40)
    )
    shape.show_parts(branches, crown, tiers, forks)
    shape.from_base_handle(trunk_height, "+y")
    for labels, height in ((["broadleaf", "bare"], 0.72), (["conifer"], 0.42)):
        for side in ("+x", "-x"):
            shape.handle(canopy_size, side, "proportional", at=(0.5, height, 0.5), only_if=(species, labels))
    return shape


def sway(shape, x, each, limb, phase, *parts):
    """Puts the parts of a for_each() group of wind_branch nodes on one branch from the start to the end of a limb. Each is (node, the
    fields of its wind_branch); a weight that is a source is linked."""
    for n, (part, fields) in enumerate(parts):
        links = {"part": part, "root": limb["start"], "tip": limb["end"], "phase": phase}
        if isinstance(fields.get("weight"), tuple):
            links["weight"] = fields["weight"]
        node = shape.part_node("wind_branch", (x, 420 * n), links, node=each.part if n == 0 else None, **{name: value for name, value in fields.items() if name not in links})
        if n > 0:
            shape.link(node, each.output, "part")
    shape.placed[each.output] = (x + 380, 0)


def author_bush(editor):
    shape = Shape_author(editor, "Bush", part="foliage_clump")
    shape.image_zoom = 0.6
    size = shape.length((0, 0), "size", "Diameter", 1.0, (0.1, 16.0), (0.6, 1.4, 0.05), by_default=True)
    twigs = shape.seeded_int((0, 420), "twigs", "Bare twigs reaching past the leaves", 3, (1, 6), (2, 4))
    seed = shape.seed((-300, 0))
    detail = shape.add("detail", (0, 740), own=4, least=3, most=8)
    factor = (detail, "factor")

    # The draws of the seed: those of the heart, 51 the count and 52 the first azimuth of the ring, four and a clump for each of the
    # ring, three and a clump for each of the two on top, then the first azimuth of the twigs and three for each.
    sizes = shape.formulas((400, 0), {"seed": ("int", seed), "size": size}, [
        f"vec3 heart = {scaled('size', 0.30, 0.56)}",
        f"int rings = 4 + draw_int(seed, {CLUMP_DRAWS}, 2)",
        f"about = {TURN} * draw(seed, {CLUMP_DRAWS + 1})",
        "int tops = 2",
        f"int tops_draw = {CLUMP_DRAWS + 2} + {CLUMP_DRAWS + 4} * rings",
        f"int twigs_draw = tops_draw + tops * {CLUMP_DRAWS + 3}",
        f"twig_about = {TURN} * draw(seed, twigs_draw)"
    ])
    heart = shape.part_node("foliage_clump", (1000, -420), {"radii": sizes["heart"], "detail": factor, "seed": seed}, node=shape.part, base="flat")

    # Clumps on the ground about the heart, each a wind branch upward from its base.
    with shape.for_each((1000, 0), "Ring", "wind_branch", sizes["rings"], size=size, detail=factor, seed=("int", seed), about=sizes["about"]) as each:
        read = each.inputs
        clump = each.formulas([
            f"int first = {CLUMP_DRAWS + 2} + {CLUMP_DRAWS + 4} * i",
            f"angle = {add('about', 'single(' + mul(TURN, add('i', mul(constant(0.3), signed('first')))) + ' / n)')}",
            f"reach = {float_drawn('first + 1', 0.22, 0.30)} * size",
            f"wide = size * {float_drawn('first + 2', 0.20, 0.27)}",
            f"high = size * {float_drawn('first + 3', 0.26, 0.46)}",
            f"vec3 start = {ahead('0', '0', 'reach', 'angle', '0')}",
            "vec3 end = start.x; high; start.z",
            "vec3 radii = wide; high; wide",
            "vec3 carrier = start.x; -1; start.z",
            "int leaves_draw = first + 4"
        ], width=520, n=("int", each.n), i=("int", each.i))
        phase = shape.part_node("random", (340, 760), {"seed": read["seed"], "index": each.i}, stream="wind")
        leaves = shape.part_node("foliage_clump", (940, 0), {"center": clump["start"], "radii": clump["radii"], "carrier": clump["carrier"], "detail": read["detail"],
                                                             "seed": read["seed"], "first draw": clump["leaves_draw"]}, base="flat")
        sway(shape, 1360, each, clump, phase, (leaves, {}))
    ring = each.node

    with shape.for_each((1000, 420), "Tops", "foliage_clump", sizes["tops"], size=size, detail=factor, seed=("int", seed), first_draw=("int", sizes["tops_draw"])) as each:
        read = each.inputs
        clump = each.formulas([
            f"int first = first_draw + {CLUMP_DRAWS + 3} * i",
            f"angle = {TURN} * draw(seed, first)",
            f"reach = {float_drawn('first + 1', 0.10, 0.22)} * size",
            f"vec3 center = {ahead('0', '0', 'reach', 'angle', float_drawn('first + 2', 0.36, 0.46) + ' * size')}",
            f"vec3 radii = {scaled('size', 0.14, 0.12)}",
            "int leaves_draw = first + 3"
        ], width=520, i=("int", each.i))
        shape.part_node("foliage_clump", (940, 0), {"center": clump["center"], "radii": clump["radii"], "detail": read["detail"], "seed": read["seed"], "first draw": clump["leaves_draw"]},
                        node=each.part, carrier=[0.0, 0.0, 0.0])
        shape.placed[each.output] = (1360, 0)
    tops = each.node

    with shape.for_each((1000, 840), "Twigs", "wind_branch", twigs, size=size, seed=("int", seed), sides=("int", (detail, "count")), about=sizes["twig_about"],
                        first_draw=("int", sizes["twigs_draw"]), rings=("int", sizes["rings"])) as each:
        read = each.inputs
        twig = each.formulas([
            "int first = first_draw + 1 + 3 * i",
            f"angle = {golden_angle('about', 'i', 'first')}",
            f"vec3 start = 0; {constant(0.12)} * size; 0",
            f"reach = {float_drawn('first + 2', 0.22, 0.42)} * size",
            f"vec3 end = {ahead('0', '0', 'reach', 'angle', float_drawn('first + 1', 0.50, 0.72) + ' * size')}",
            f"out = {constant(0.55)} * reach + single({constant(0.05)} * size)",
            f"vec3 elbow = {ahead('0', '0', 'out', 'angle', 'start.y + ' + mul(constant(0.55), 'single(end.y - start.y)'))}",
            f"thick = {constant(0.022)} * size",
            f"elbow_thick = {constant(0.016)} * size",
            f"end_thick = {constant(0.009)} * size",
            "int wind_draw = rings + i"
        ], width=520, i=("int", each.i))
        phase = shape.part_node("random", (340, 900), {"seed": read["seed"], "index": twig["wind_draw"]}, stream="wind")
        limb = shape.part_node("limb", (940, 0), limb_links(twig, read["sides"]), slot=1, weight="along")
        sway(shape, 1360, each, twig, phase, (limb, {}))
    branches = each.node

    shape.shape_output(
        (1800, 0), (1440, 0), heart,
        id="nature.bush", kit="nature", display_name="Bush",
        description="Bush on the origin: a heart clump, a ring of lower clumps about it and small ones on top (slot foliage), with "
                    "bare twigs reaching past the leaves (slot bark). Every part is closed and they overlap.",
        tags=["obstacle", "decoration", "size:1x1"], material_slots=["foliage", "bark"], normal_style="smooth", default_shading="smooth", collision="convex_hull",
        foliage_radius=0.6, wind=wind(0.35, "0.1", 0.5, 0.30)
    )
    shape.show_parts(ring, tops, branches)
    for side in ("+x", "-x", "+y"):
        shape.handle(size, side, "proportional")
    return shape


# By form of a stone: angular, worn. The stations are as those of a rock.
STONE_STATIONS = [[(1.0, 0.28), (0.93, 0.35), (0.80, 0.76), (0.52, 1.0)], [(1.0, 0.26), (0.93, 0.58), (0.72, 0.86), (0.46, 1.0)]]
STONE_NUMBERS = {
    "deep": (0.72, 0.85), "base": (1.05, 0.88), "least_cut": (0.05, 0.18), "most_cut": (0.14, 0.30), "dip": (0.40, 0.25), "lean": (0.30, 0.20), "level": (0.80, 0.50),
    "crown": (0.0, 0.07)
}
STONE_CHOICES = (2, 3)  # of counts of sides, from 5 on


def stone_draws(first, sides, stations):
    """How many draws a stone takes: a formula for its next draw."""
    return f"{first} + 9 + 7 * {sides} + {stations + 1} * (1 + {sides})"


def author_boulder_cluster(editor):
    draws = Stream("boulder cluster")
    shape = Shape_author(editor, "Boulder Cluster", part="stone")
    shape.image_zoom = 0.6
    radius = shape.length((0, 0), "radius", "Radius of the footprint", 2.0, (0.3, 16.0), (1.0, 4.0, 0.25), by_default=True)
    count = shape.seeded_int((0, 420), "count", "Boulders", 5, (2, 10), (3, 9), by_default=True)
    spread = shape.input((0, 740), name="size_spread", type="float", default=0.5, description="How much smaller the smallest boulder is than the largest", unit="ratio", min=0.0,
                         max=1.0, derive={"min": 0.3, "max": 0.8, "step": 0.05})
    form = shape.choice((0, 1160), "form", "Angular, worn or both", ["angular", "worn", "mixed"], default=2)
    roughness = shape.input((0, 1480), name="roughness", type="float", default=0.6, description="Irregular sides, lean and tilted tops", unit="ratio", min=0.0, max=1.0,
                            derive={"min": 0.3, "max": 0.9, "step": 0.05})
    seed = shape.seed((-300, 0))

    # The draw 0 is the first azimuth. Each stone has eight for its form, size and place, then those of its node. The first is
    # the largest and stands over the origin; its place and height carry the others.
    worn = f"or(eq(form, 1), and(eq(form, 2), {draws.whole('first', 2)}))"
    size = f"* {add('1', mul(constant(0.08), draws.signed('first + 1')))}"
    high = f"select(worn, {constant(0.58)}, {constant(0.78)})"
    taller = add("1", mul(constant(0.15), draws.signed("first + 2")))
    heart = shape.formulas((400, 0), {"seed": ("int", seed), "radius": radius, "count": ("int", count), "form": ("int", form)}, [
        f"about = {draws.turn(0)}",
        f"largest = radius * single({constant(1.16)} - single({constant(0.045)} * count))",
        "int first = 1",
        f"bool worn = {worn}",
        f"high = {high} * single(largest {size}) * {taller}",
        f"angle = {add('about', mul(constant(0.3), draws.signed('first + 3')))}",
        f"vec3 at = {ahead('0', '0', mul(constant(0.06), 'radius'), 'angle', '0')}",
        "x = at.x",
        "z = at.z"
    ], width=560)
    firsts = shape.formula_points((1040, 420), {"seed": ("int", seed), "form": ("int", form)}, [
        "int first = select(eq(i, 0), 1, next)",
        f"int sides = 5 + {draws.whole('first + 8', f'select({worn}, {STONE_CHOICES[1]}, {STONE_CHOICES[0]})')}",
        f"int next = {stone_draws('first + 8', 'sides', len(STONE_STATIONS[0]))}",
        "first; 0; 0"
    ], count=count)
    stations = [shape.add("profile", (1040, 860 + 260 * n), rows=[list(row) for row in rows]) for n, rows in enumerate(STONE_STATIONS)]

    with shape.for_each((1700, 0), "Boulders", "stone", count, firsts=("points", firsts), angular=("profile", stations[0]), worn_stations=("profile", stations[1]), seed=("int", seed),
                        form=("int", form), radius=radius, spread=spread, roughness=roughness, **heart.take("about", "largest", "x", "z", "high")) as each:
        read = each.inputs
        first = shape.part_node("point_at", (340, -300), {"points": read["firsts"], "index": each.i})
        stone = shape.formulas((680, 0), {"i": each.i, "n": ("int", each.n), "seed": ("int", read["seed"]), "number": (first, "x"), "form": ("int", read["form"]),
                                          **{name: read[name] for name in ("radius", "spread", "about", "largest", "x", "z", "high")}}, [
            "int first = number",
            f"bool worn = {worn}",
            "bool lies = and(gt(i, 0), eq(i % 3, 0))",
            f"size = largest * {add('1', '-' + mul(constant(0.85), 'spread', 'single((i / max(n - 1, 1)) ^ ' + constant(0.7) + ')'))} {size}",
            f"wide = select(lies, {constant(0.62)}, 1) * size",
            f"tall = {high} * wide * {taller}",
            f"angle = {add('about', mul(constant(2.39996323), 'i'), mul(constant(0.3), draws.signed('first + 3')))}",
            # A stone that lies is on the shoulder of the largest one; the others lean on its flank, out to the footprint's edge.
            f"flank = {constant(0.31)} * single(largest + size)",
            f"edge = max(radius - 0.5 * size, flank)",
            f"reach = select(lies, {constant(0.22)} * largest, flank + {constant(0.4)} * {draws.unit('first + 4')} * (edge - flank))",
            f"vec3 at = {ahead('select(eq(i, 0), 0, x)', 'select(eq(i, 0), 0, z)', f'select(eq(i, 0), {constant(0.06)} * radius, reach)', 'angle', 'select(lies, 0.5 * high, 0)')}",
            f"turn = {draws.turn('first + 5')}",
            f"tilt = select(lies, {draws.between('first + 6', 0.15, 0.4)}, 0)",
            f"azimuth = {draws.turn('first + 7')}",
            "int own = first + 8"
        ], width=620)
        kind = shape.formulas((680, 760), {"worn": ("bool", stone["worn"])}, [
            f"int choices = {pick('worn', STONE_CHOICES)}",
            "int fracture = select(worn, 4, 2)",
            *(f"{name} = {pick('worn', values)}" for name, values in STONE_NUMBERS.items())
        ])
        chosen = shape.part_node("switch_profile", (1160, 1240), {"index": stone["worn"], "option 0": read["angular"], "option 1": read["worn_stations"]})
        shape.part_node("stone", (1400, 0), {
            "stations": chosen, "origin": stone["at"], "size": stone["wide"], "height": stone["tall"], "turn": stone["turn"], "roughness": read["roughness"],
            "side choices": kind["choices"], "depth": kind["deep"], "base": kind["base"], "least chamfer": kind["least_cut"], "most chamfer": kind["most_cut"], "dip": kind["dip"],
            "lean": kind["lean"], "top tilt": kind["level"], "crown": kind["crown"], "fracture": kind["fracture"], "tilt": stone["tilt"], "tilt azimuth": stone["azimuth"],
            "seed": read["seed"], "first draw": stone["own"]
        }, node=each.part, stream=draws.name, least_sides=5, variation=0.3)
        shape.placed[each.output] = (1780, 0)

    shape.drop_first_part()
    shape.shape_output(
        (2460, 0), (2100, 0), each.node,
        id="nature.boulder_cluster", kit="nature", display_name="Boulder cluster",
        description="Heap of boulders in a round footprint: the largest over the origin, smaller ones leaning on its flank out to "
                    "the footprint's edge, every third one lying tilted on its shoulder. Each is a stack of convex rings with "
                    "planar sides and chamfered corners: angular (few sides, fracture planes, a tilted flat top), worn (more "
                    "sides, wide chamfers, a rounded top) or mixed.",
        tags=["obstacle", "rock", "size:4x4x2"], material_slots=["rock"], normal_style="smooth", default_shading="smooth", collision="triangle_mesh"
    )
    for side in ("+x", "-x"):
        shape.handle(radius, side, "proportional", at=(0.5, 0.2, 0.5))
    return shape


def author_stepping_stone(editor):
    draws = Stream("stepping stone")
    shape = Shape_author(editor, "Stepping Stone", part="stone")
    diameter = shape.length((0, 0), "diameter", "Width before the outline's variation", 0.9, (0.3, 4.0), (0.6, 1.5, 0.05), scale="meters", by_default=True)
    thickness = shape.length((0, 420), "thickness", "Height of the level top", 0.25, (0.05, 0.5), (0.2, 0.4, 0.05), scale="meters")
    sides = shape.seeded_int((0, 840), "sides", "Sides of the outline", 7, (5, 9), (5, 9))
    seed = shape.seed((-300, 0))
    stations = shape.add("profile", (340, -300), rows=[[1.0, 0.45], [0.99, 0.80], [0.90, 1.0]])
    turn = shape.formulas((340, 0), {"seed": ("int", seed)}, [f"turn = {draws.turn(0)}"])
    stone = shape.part_node("stone", (840, -300), {"stations": stations, "size": diameter, "height": thickness, "turn": turn["turn"], "least sides": sides, "seed": seed}, node=shape.part,
                            stream=draws.name, first_draw=1, roughness=1.0, side_choices=1, depth=0.82, base=0.94, least_chamfer=0.10, most_chamfer=0.22, variation=0.12, dip=0.0,
                            lean=0.0, top_tilt=0.0, crown=0.0, fracture=4)
    shape.shape_output(
        (1640, 0), (1240, 0), stone,
        id="nature.stepping_stone", kit="nature", display_name="Stepping stone",
        description="Flat-topped stone to step on: a convex outline of the sides with chamfered corners, undercut at the ground "
                    "and bevelled round its level top.",
        tags=["walkable", "rock", "path", "size:1x1"], material_slots=["rock"], normal_style="smooth", default_shading="smooth", collision="convex_hull"
    )
    shape.base_and_top((840, 560), thickness)
    shape.handle(thickness, "+y", "from_base")
    for side in ("+x", "-x"):
        shape.handle(diameter, side, kind="line")
    return shape



ARCH_POINTS = 10  # of a section of the rock arch


def arch_section(turn, grain):
    """The rows of the point j of a squarish section, from the opening's side (j = 0) over +Z to the outside and back over -Z: over the
    vec3 center and radial and the float deep. grain moves a point out, on the opening's side never past the opening."""
    return [
        f"phi = pi - 2 * pi * j / {ARCH_POINTS} + {turn}",
        "cp = cos(phi)",
        "sp = sin(phi)",
        "square = (abs(cp) ^ 3.2 + abs(sp) ^ 3.2) ^ (-1 / 3.2)",
        f"grain = select(eq(j, 0), 1, {grain})",
        "across = cp * square * select(lt(cp, 0), min(grain, 1), grain)",
        "center.x + across * radial.x; center.y + across * radial.y; center.z + 0.5 * deep * sp * square * grain"
    ]


def author_rock_arch(editor):
    draws, talus = Stream("rock arch"), Stream("rock arch talus")
    shape = Shape_author(editor, "Rock Arch", part="loft")
    shape.image_zoom = 0.55
    span = shape.length((0, 0), "span", "Clear width of the opening at the ground", 3.0, (1.0, 12.0), (2.5, 5.0, 0.25), scale="meters")
    rise = shape.length((0, 420), "rise", "Clear height of the opening at its center", 3.0, (1.0, 10.0), (2.6, 4.0, 0.2), scale="meters")
    thickness = shape.length((0, 840), "thickness", "Thickness of the rock over the crown", 1.2, (0.4, 4.0), (0.8, 2.0, 0.1), scale="meters", by_default=True)
    depth = shape.length((0, 1260), "depth", "Size along Z at the crown", 1.6, (0.5, 6.0), (1.2, 2.6, 0.2), scale="meters")
    roughness = shape.input((0, 1680), name="roughness", type="float", default=0.6, description="Irregular outline and sections", unit="ratio", min=0.0, max=1.0,
                            derive={"min": 0.3, "max": 0.9, "step": 0.05})
    seed = shape.seed((-300, 0))
    segments = shape.seeded_int((0, 2100), "segments", "Stations along the arch", 14, (8, 24))

    # The draws: one for each station of the opening between its feet, then which leg is heavy and which shoulder worn, a leg and a
    # corner for each side, the tilt, the sway (2), one for each line of points along the arch; then those of the stations.
    def side(name, index):
        leg, corner = f"segments + {1 + 2 * index}", f"segments + {2 + 2 * index}"
        return [
            f"{name}_reach = half + thickness * select(eq(heavy, {index}), {draws.between(leg, 1.5, 2.0)}, {draws.between(leg, 0.9, 1.3)})",
            f"{name}_corner = select(eq(worn, {index}), {draws.between(corner, 0.7, 0.85)}, {draws.between(corner, 0.5, 0.62)})"
        ]

    # The opening is at least the stated ellipse: its outline is drawn outside it by the jitter and the sag of the chords.
    sizes = shape.formulas((400, 0), {"seed": ("int", seed), "span": span, "rise": rise, "thickness": thickness, "depth": depth, "roughness": roughness, "segments": ("int", segments)}, [
        "jitter = 0.07 * roughness",
        "wider = 1 / ((1 - jitter) * cos(pi / segments))",
        "half = 0.5 * span * wider",
        "high = rise * wider",
        f"int heavy = {draws.whole('segments - 1', 2)}",
        f"int worn = {draws.whole('segments', 2)}",
        *side("right", 0),
        *side("left", 1),
        "left_x = -left_reach",
        "top = high + thickness",
        f"tilt = 0.12 * roughness * {draws.signed('segments + 5')}",
        f"sway_phase = {draws.turn('segments + 6')}",
        f"sway_turns = {draws.between('segments + 7', 0.7, 1.4)}",
        "sway = 0.12 * depth * roughness",
        "int stations = segments + 1",
        "int loose = 4",
        "vec3 right_foot = (half + right_reach) / 2; 0; sway * sin(sway_phase)",
        "vec3 left_foot = -(half + left_reach) / 2; 0; sway * sin(sway_phase + sway_turns * pi)"
    ], width=560)
    points = shape.formula_points((1100, 0), {
        "seed": ("int", seed), "depth": depth, "roughness": roughness, "segments": ("int", segments),
        **sizes.take("jitter", "half", "high", "top", "right_reach", "right_corner", "left_reach", "left_corner", "tilt", "sway", "sway_phase", "sway_turns")
    }, [
        "bool foot = or(eq(i, 0), eq(i, segments))",
        "int first = segments + 18 + select(eq(i, 0), 0, 12 * i - 2)",
        "int next = first + select(foot, 0, 1)",
        # Rounded as in C++: near the crown the shoulder goes with a root of the cosine.
        "angle = single(single(single(pi) * i) / segments)",
        "c = cos(angle)",
        "s = max(sin(angle), 0)",
        "bool right = lt(2 * i, segments)",
        "corner = select(right, right_corner, left_corner)",
        f"moved = select(foot, 1, 1 + jitter * {draws.signed('max(i - 1, 0)')})",
        "vec3 inner = half * c * moved; select(foot, 0, high * s * moved); 0",
        "vec3 outer = select(lt(c, 0), -1, 1) * select(right, right_reach, left_reach) * abs(c) ^ corner; select(foot, 0, top * s ^ corner * (1 + tilt * c)); 0",
        f"grow = select(foot, 1, 1 + 0.2 * roughness * {draws.signed('first')})",
        "vec3 radial = grow * (outer.x - inner.x) / 2; grow * (outer.y - inner.y) / 2; 0",
        "vec3 center = inner.x + radial.x; inner.y + radial.y; sway * sin(sway_phase + sway_turns * angle)",
        f"deep = depth * (0.8 + 0.45 * c * c + 0.14 * roughness * {draws.signed('next')})",
        f"twist = select(foot, 0, 0.2 * roughness * {draws.signed('next + 1')})",
        "int grains = next + select(foot, 0, 1)",
        *arch_section("select(eq(j, 0), 0, twist)", f"(1 + 0.3 * roughness * {draws.signed('segments + 8 + j')}) * (1 + 0.24 * roughness * {draws.signed('grains + j')})")
    ], count=sizes["stations"], around=ARCH_POINTS, width=640)

    # The texture has the lengths of the stated arch with the noise at its most, so they do not follow the draws or the stations: half
    # of the arch, and half of each section.
    stated = shape.formula_points((1100, 1300), {"span": span, "rise": rise, "thickness": thickness, "depth": depth, "roughness": roughness}, [
        "angle = pi * i / 64",
        "c = select(eq(i, 32), 0, cos(angle))",
        "s = sin(angle)",
        "vec3 inner = 0.5 * span * c; rise * s; 0",
        "vec3 outer = (0.5 * span + 1.425 * thickness) * c ^ 0.6675; (rise + thickness) * s ^ 0.6675; 0",
        "grow = 1 + 0.2 * roughness",
        "vec3 radial = grow * (outer.x - inner.x) / 2; grow * (outer.y - inner.y) / 2; 0",
        "vec3 center = inner.x + radial.x; inner.y + radial.y; 0",
        "deep = depth * (0.8 + 0.45 * c * c + 0.14 * roughness)",
        *arch_section("0", "(1 + 0.3 * roughness) * (1 + 0.24 * roughness)")
    ], count=33, around=ARCH_POINTS // 2 + 1, width=560)
    half = shape.part_node("loft_lengths", (1800, 1300), {"points": stated}, ring_points=ARCH_POINTS // 2 + 1, wrap="open")
    whole = shape.formulas((2060, 1300), {"half_along": (half, "along"), "half_around": (half, "around")}, ["along = 2 * half_along", "around = 2 * half_around"])
    arch = shape.part_node("loft", (2060, 0), {"points": points, "first point": sizes["right_foot"], "last point": sizes["left_foot"], "around length": whole["around"]}, node=shape.part,
                           ring_points=ARCH_POINTS, first_end="point", last_end="point", cells="1", map="along", around="widest_cell", along="longest_cell", seam_point=0)
    shape.link(whole["along"], arch, "along length")

    # Loose rocks before and behind the feet: two rings of six under a point.
    with shape.for_each((2060, 1700), "Loose Rocks", "loft", sizes["loose"], seed=("int", seed), thickness=thickness, depth=depth, **sizes.take("half", "right_reach", "left_reach")) as each:
        rock = each.formulas([
            "int first = 24 * i",
            f"radius = thickness * {talus.between('first', 0.3, 0.55)}",
            "bool right = eq(i % 2, 0)",
            f"x = select(right, 1, -1) * (half + radius + (select(right, right_reach, left_reach) - half) * {talus.between('first + 1', 0.2, 0.9)})",
            f"z = select(lt(i, 2), 1, -1) * (0.55 * depth + radius * {talus.between('first + 2', 0.3, 0.9)})",
            f"turn = {talus.turn('first + 3')}",
            f"height = radius * {talus.between('first + 4', 0.7, 1.1)}",
            f"lean_angle = {talus.turn('first + 5')}",
            "lean_x = 0.25 * radius * cos(lean_angle)",
            "lean_z = -0.25 * radius * sin(lean_angle)",
            "vec3 base = x; 0; z",
            "vec3 tip = x + 1.6 * lean_x; height; z + 1.6 * lean_z"
        ], width=520, i=("int", each.i))
        rings = shape.formula_points((1000, 0), {"seed": ("int", each.inputs["seed"]), "first": ("int", rock["first"]), **rock.take("radius", "x", "z", "turn", "height", "lean_x", "lean_z")}, [
            "int own = first + 6 + 3 * j",
            "angle = turn + 2 * pi * j / m",
            f"wide = radius * select(eq(i, 0), {talus.between('own', 0.75, 1.1)}, {talus.between('own + 1', 0.5, 0.8)})",
            f"x + i * lean_x + wide * cos(angle); i * height * {talus.between('own + 2', 0.5, 0.7)}; z + i * lean_z - wide * sin(angle)"
        ], count=2, around=6)
        shape.part_node("loft", (1600, 0), {"points": rings, "first point": rock["base"], "last point": rock["tip"]}, node=each.part, ring_points=6, first_end="point", last_end="point",
                        cells="1", around="widest_cell", along="longest_cell")
        shape.placed[each.output] = (1960, 0)

    shape.shape_output(
        (2900, 0), (2500, 0), arch,
        id="nature.rock_arch", kit="nature", display_name="Rock arch",
        description="Natural arch across X over its origin, walked through along Z: a band of rock of squarish sections from foot "
                    "to foot, heavy at the feet and the shoulders, with loose rocks beside the feet. The opening is at least the "
                    "half ellipse of the span and the rise.",
        tags=["obstacle", "rock", "opening", "size:6x4x2"], material_slots=["rock"], normal_style="smooth", default_shading="faceted", collision="triangle_mesh"
    )
    shape.show_parts(each.node)
    shape.connector((2500, 900), "start", SIDES["-x"], at=("x", sizes["left_x"]))
    shape.connector((2500, 1110), "end", SIDES["+x"], at=("x", sizes["right_reach"]))
    shape.connector((2500, 1320), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    agent = shape.add("agent", (2500, 1700))
    clear = shape.formulas((2760, 1700), {"span": span, "rise": rise, "height": (agent, CLEAR_HEIGHT)}, ["width = span * sqrt(max(1 - (height / rise) ^ 2, 0))"])
    shape.check((3240, 1700), "walkability", "less", "opening width {a} m is narrower than the agent's {b} m", clear["width"], (agent, CLEAR_WIDTH))
    shape.check((3240, 2000), "walkability", "less", "opening height {a} m is lower than the agent's {b} m", rise, (agent, CLEAR_HEIGHT))
    for name in ("+x", "-x"):
        shape.handle(span, name, kind="line", at=(0.5, 0.0, 0.5))
    shape.from_base_handle(rise, "+y")
    for name in ("+z", "-z"):
        shape.handle(depth, name, kind="line", at=(0.5, 0.85, 0.5))
    shape.detail_count(segments)
    return shape


SPIRE_FORMS = ["pinnacle", "stack", "hoodoo", "mesa"]
# The rows of the foot: the share of the radius, that of the height.
SPIRE_FEET = [[(1.0, 0.0), (0.80, 0.08)], [(1.0, 0.0), (0.92, 0.04), (0.84, 0.11), (0.90, 0.22)], [(1.0, 0.0), (0.76, 0.08)], [(1.0, 0.0), (0.86, 0.10), (0.74, 0.22)]]


def spire_profile(x):
    """The reach of a shaft at x, from 0 over the foot to 1, as a share of that at 0: over the rows form, taper and slim. Rounded as in
    C++, as the rows are: on a stack of 60 m the last bit of a row shows."""
    neck = f"max(single(single({x} - {constant(0.7)}) / {constant(0.3)}), 0)"
    column = add("1", "-" + mul(add(constant(0.36), mul(constant(0.2), "taper")), x))
    return pick("form", (
        add("1", mul("single(slim - 1)", f"single({x} ^ {constant(0.9)})")),
        add("1", "-" + mul(constant(0.35), "taper", x), mul(constant(0.05), sine(f"single(single(pi) * {x})"))),
        mul(column, add("1", "-" + mul(constant(0.28), neck, neck))),
        add("1", "-" + mul(constant(0.12), "taper", x))
    ))


def author_rock_spire(editor):
    draws, cells = Stream("rock spire v2"), Stream("rock spire v2 cells")
    shape = Shape_author(editor, "Rock Spire", part="rock_shaft")
    shape.image_zoom = 0.5
    form = shape.choice((0, 0), "form", "Pinnacle, sea stack, hoodoo or mesa", SPIRE_FORMS)
    height = shape.length((0, 420), "height", "Height of the top", 2.0, (0.5, 60.0), (1.0, 6.0, 0.1), scale="wall_heights", by_default=True)
    radius = shape.length((0, 840), "radius", "Radius of the base", 1.0, (0.2, 32.0), (0.5, 4.0, 0.1), by_default=True)
    taper = shape.input((0, 1260), name="taper", type="float", default=0.5, description="How much narrower the top is", unit="ratio", min=0.0, max=1.0, derive={"min": 0.2, "max": 0.8, "step": 0.05})
    lean = shape.input((0, 1680), name="lean", type="float", default=3.0, description="Lean of the rock from the vertical", unit="degrees", min=0.0, max=15.0,
                       derive={"min": 0.0, "max": 8.0, "step": 0.5, "by_default": True})
    roughness = shape.input((0, 2100), name="roughness", type="float", default=0.6, description="Amount of lobes, grooves, dip, faults and lean of the top", unit="ratio", min=0.0, max=1.0,
                            derive={"min": 0.3, "max": 0.9, "step": 0.05})
    strata = shape.seeded_int((0, 2520), "strata", "Bands of rock between the foot and the top", 9, (4, 16), (7, 11))
    seed = shape.seed((-300, 0))
    segments = shape.seeded_int((0, 2940), "segments", "Columns around the axis", 12, (6, 20))

    kind = shape.formulas((400, 0), {"form": ("int", form), "height": height, "radius": radius, "taper": taper, "lean": lean, "roughness": roughness, "strata": ("int", strata)}, [
        f"foot_reach = {pick('form', [rows[-1][0] for rows in SPIRE_FEET])}",
        f"foot_top = {pick('form', [rows[-1][1] for rows in SPIRE_FEET])}",
        "bool pointed = eq(form, 0)",
        "bool capped = eq(form, 2)",
        "strata_end = select(capped, 0.8, 1)",
        f"int ledges = {pick('form', (3, 2, 2, 2))}",
        f"ledge_depth = {pick('form', (0.22, 0.16, 0.12, 0.14))}",
        f"top_shift = {pick('form', (1, 0.5, 1, 0))}",
        f"int top_slot = {pick('form', (0, 1, 0, 1))}",
        f"slim = {constant(0.24)} + {mul(constant(0.3), 'single(1 - taper)')}",
        f"neck = foot_reach * ({spire_profile('1')})",
        f"top = radius * {mul('neck', constant('select(capped, 1.3, 1)'))}",
        f"apex_rise = select(pointed, min({add(mul(constant(1.1), 'top'), mul(constant(0.04), 'radius'))}, 0.25 * height), min({mul(constant(0.05), 'top')}, {mul(constant(0.02), 'height')}))",
        "apex_drift = select(pointed, 0.45 * top * roughness, 0)",
        "slope = tan(single(lean * single(pi / 180)))",
        "int caps = select(capped, 3, 0)",
        "int first = 2 * strata"
    ], width=560)

    # The rows, two points for each (Rock Shaft): the foot, the strata of uneven thickness with a ledge after some, the cap rock.
    feet = shape.add("switch_profile", (760, 1500))
    shape.link(form, feet, "index")
    for n, rows in enumerate(SPIRE_FEET):
        shape.link(shape.add("profile", (400, 1300 + 260 * n), rows=[list(row) for row in rows]), feet, f"option {n}")
    foot = shape.formula_points((1100, 1500), {"form": ("int", form)}, ["p.x; p.y; select(and(eq(form, 1), eq(i, 2)), 0.24, 0)", "1; 0; 0"], over=feet)
    def thick(index):
        return add("1", mul(constant(0.45), "roughness", draws.signed(index)))

    def reach(x):
        return f"foot_reach * ({spire_profile(x)})"

    def level(x):
        return f"foot_top + {mul('single(strata_end - foot_top)', x)}"

    thickness = shape.formula_points((1100, 1000), {"seed": ("int", seed), "roughness": roughness}, [f"total = total + {thick('i')}", "if eq(i, n - 1): total; 0; 0"], count=strata)
    total = shape.add("point_at", (1600, 1000))
    shape.link(thickness, total, "points")
    shaft = shape.formula_points((1900, 1000), {"seed": ("int", seed), "roughness": roughness, "strata": ("int", strata), "form": ("int", form), "taper": taper, "total": (total, "x"),
                                                **kind.take("slim", "foot_reach", "foot_top", "strata_end", ledges="int")}, [
        f"sum = sum + {thick('i')}",
        "x = sum / total",
        "int ledge = ledge + lip",
        "bool lip = and(and(lt(ledge, ledges), lt(i + 1, strata)), eq(i + 1, floor((ledge + 1) * strata / (ledges + 1))))",
        f"band = 1 + {mul(constant(0.09), 'roughness', draws.between('strata + i', 0.3, 1.0))} * select(eq(i % 2, 1), 1, -1)",
        f"middle = 0.5 * single(x + single({add('sum', thick('i + 1'))} / total))",
        f"{reach('x')}; {level('x')}; 0",
        "band; i + 1; lip",
        f"if lip: {reach('middle')}; {level('middle')}; 0",
        "if lip: 1; i + 1; 2"
    ], count=strata, width=640, before=foot)
    rows = shape.formula_points((2620, 1000), kind.take("neck"), [
        f"neck * {constant(pick('i', (1.55, 1.80, 1.30)))}; {pick('i', (0.835, 0.915, 0.975))}; 0",
        "1; -1; 0"
    ], count=kind["caps"], before=shaft)
    rock = shape.part_node("rock_shaft", (3100, 0), {
        "rows": rows, "columns": segments, "radius": radius, "height": height, "lean": kind["slope"], "roughness": roughness, "ledge depth": kind["ledge_depth"], "top shift": kind["top_shift"],
        "apex rise": kind["apex_rise"], "apex drift": kind["apex_drift"], "top slot": kind["top_slot"], "seed": seed, "first draw": kind["first"]
    }, node=shape.part, stream=draws.name, cell_stream=cells.name, ledge_stream="rock spire ledges", shelf_slot=1)

    # Fallen blocks half sunk in the foot: five-sided stumps with an uneven top.
    blocks = shape.formulas((3500, 900), {"seed": ("int", seed), "form": ("int", form), "drawn": ("int", (rock, "next cell draw"))}, [
        f"int count = {pick('form', (2, 1, 2, 3))} + {cells.whole('drawn', pick('form', (3, 2, 2, 3)))}"])
    with shape.for_each((3900, 900), "Blocks", "loft", blocks["count"], seed=("int", seed), radius=radius, first_draw=("int", (rock, "next draw"))) as each:
        block = each.formulas([
            "int first = first_draw + 36 * i",
            f"about = {draws.turn('first')}",
            f"away = radius * {draws.between('first + 1', 0.92, 1.22)}",
            f"size = radius * {draws.between('first + 2', 0.20, 0.38)}",
            f"phase = {draws.turn('first + 3')}",
            f"vec3 base = {ahead('0', '0', 'away', 'about', '0')}",
            f"top_x = base.x + 0.15 * size * {draws.signed('first + 4')}",
            f"top_z = base.z + 0.15 * size * {draws.signed('first + 5')}",
            "vec3 tip = top_x; 0.92 * size; top_z",
            "x = base.x",
            "z = base.z"
        ], width=520, i=("int", each.i))
        rings = shape.formula_points((1000, 0), {"seed": ("int", each.inputs["seed"]), "first": ("int", block["first"]), **block.take("size", "phase", "x", "z", "top_x", "top_z")}, [
            "int own = first + 6 + 3 * (m * i + j)",
            f"angle = phase + 2 * pi * (j + 0.25 * {draws.signed('own')}) / m",
            f"wide = size * select(eq(i, 0), 0.6, 0.42) * (1 + 0.2 * {draws.signed('own + 1')})",
            f"select(i, top_x, x) + wide * cos(angle); i * size * {draws.between('own + 2', 0.45, 0.85)}; select(i, top_z, z) - wide * sin(angle)"
        ], count=2, around=5)
        shape.part_node("loft", (1600, 0), {"points": rings, "first point": block["base"], "last point": block["tip"]}, node=each.part, ring_points=5, first_end="point", last_end="point",
                        cells="1", around="widest_cell", along="longest_cell")
        shape.placed[each.output] = (1960, 0)

    shape.shape_output(
        (4500, 0), (4140, 0), rock,
        id="nature.rock_spire", kit="nature", display_name="Rock spire",
        description="Standing rock on a flat base at its origin, a weathered shaft over a flaring foot with fallen blocks about it: a "
                    "pinnacle tapering to a leaning point, a sea stack over a wave-cut notch, a hoodoo whose narrowing column carries "
                    "a wider cap rock, or a mesa of steep walls over a talus foot with a flat top. Strata of uneven thickness dip and "
                    "are broken by faults from column to column, grooves run up the faces, and ledges set a part of the perimeter "
                    "back; the ledge tops and a flat top are slot grass.",
        tags=["obstacle", "rock", "coast", "size:2x2x6"], material_slots=["rock", "grass"], normal_style="smooth", default_shading="faceted", collision="triangle_mesh"
    )
    shape.show_parts(each.node)
    shape.connector((4140, 900), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.handle(height, "+y", "proportional", at=(0.5, 0.5, 0.4))
    for name in ("+z", "-z"):
        shape.handle(radius, name, "proportional", at=(0.5, 0.1, 0.5))
    shape.detail_count(segments, step=2)
    return shape


def author_basalt_columns(editor):
    draws = Stream("basalt columns")
    shape = Shape_author(editor, "Basalt Columns", part="prism")
    shape.image_zoom = 0.6
    radius = shape.length((0, 0), "radius", "Radius of the footprint", 1.5, (0.25, 16.0), (1.0, 3.0, 0.25), by_default=True)
    wide = shape.length((0, 420), "column_width", "Width of a column across its flats", 0.5, (0.15, 4.0), (0.4, 0.8, 0.05))
    height = shape.length((0, 840), "height", "Height of the highest column", 1.0, (0.2, 32.0), (0.5, 1.5, 0.05), scale="wall_heights")
    spread = shape.input((0, 1260), name="height_spread", type="float", default=0.35, description="Share of the height the lowest columns stand below the highest", unit="ratio", min=0.0, max=0.9,
                         derive={"min": 0.1, "max": 0.6, "step": 0.05, "by_default": True})
    step = shape.input((0, 1680), name="step", type="float", default=0.3, description="Height quantum of the tops", unit="m", min=0.05, max=2.0, default_scale="meters")
    seed = shape.seed((-300, 0))

    lattice = shape.part_node("hex_lattice", (400, 0), {"radius": radius, "spacing": wide}, most=72)
    # Rounded as in C++: a height is a whole number of steps. The field rises toward a seeded side and toward the middle, with
    # a wave across and a little noise.
    field = shape.formulas((400, 420), {"seed": ("int", seed), "height": height, "spread": spread, "quantum": step, "spacing": (lattice, "spacing")}, [
        f"heading = {draws.turn(0)}",
        f"rise_x = {cosine('heading')}",
        f"rise_z = -{sine('heading')}",
        f"phase = {draws.turn(1)}",
        f"int most = floor({add(f'single({mul("height", "spread")} / quantum)', constant(0.0001))})",
        "reach = 1.1 * spacing"
    ])
    along = add(mul("x", "rise_x"), mul("z", "rise_z"))
    across = add(mul("x", "-rise_z"), mul("z", "rise_x"))
    away = add(mul("x", "x"), mul("z", "z"))
    steps = shape.formula_points((960, 0), {"seed": ("int", seed), "radius": radius, **field.take("rise_x", "rise_z", "phase", most="int")}, [
        "x = p.x / max(radius, single(0.001))",
        "z = p.y / max(radius, single(0.001))",
        f"side = {add('0.5', mul('0.5', along))}",
        f"middle = {add('1', '-' + away)}",
        f"wave = {add('0.5', mul('0.5', sine(add(mul('3', across), 'phase'))))}",
        f"level = {add(mul(constant(0.45), 'side'), mul(constant(0.35), 'middle'), mul(constant(0.2), 'wave'), draws.between('2 + i', -0.08, 0.08))}",
        "p.x; round(single(most * clamp(single(1 - level), 0, 1))); p.y"
    ], over=lattice, width=560)
    terraces = shape.part_node("limit_rise", (1600, 0), {"points": steps, "reach": field["reach"]}, rise=1.0)

    with shape.for_each((1960, 0), "Columns", "prism", (lattice, "count"), tops=("points", terraces), seed=("int", seed), spacing=(lattice, "spacing"), height=height, quantum=step) as each:
        read = each.inputs
        place = shape.part_node("point_at", (340, -300), {"points": read["tops"], "index": each.i})
        # Joints: each column stands 2 to 4 cm in from its cell, so neighbours share no vertex.
        column = shape.formulas((680, 0), {"i": each.i, "n": ("int", each.n), "seed": ("int", read["seed"]), **{name: read[name] for name in ("spacing", "height", "quantum")},
                                           "x": (place, "x"), "down": (place, "y"), "z": (place, "z")}, [
            f"corner = (0.5 * spacing - (0.02 + 0.03 * {draws.unit('2 + n + i')})) * 2 / sqrt(3)",
            "top = height - down * quantum",
            "vec3 at = x; 0; z"
        ])
        frame = shape.part_node("frame", (1200, -200), {"origin": column["at"]})
        shape.part_node("prism", (1500, 0), {"frame": frame, "radius": column["corner"], "high y": column["top"]}, node=each.part, segments=6, phase="side")
        shape.placed[each.output] = (1860, 0)

    shape.drop_first_part()
    shape.shape_output(
        (2700, 0), (2340, 0), each.node,
        id="nature.basalt_columns", kit="nature", display_name="Basalt columns",
        description="Cluster of hexagonal basalt columns in a round footprint at its origin, their flat tops whole steps below the "
                    "height, rising toward a seeded side; neighbouring tops differ by at most one step, so at the agent's climb the "
                    "tops are stairs.",
        tags=["walkable", "obstacle", "rock", "coast", "size:3x3x3"], material_slots=["rock"], normal_style="smooth", default_shading="faceted", collision="triangle_mesh"
    )
    shape.connector((2340, 700), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    agent = shape.add("agent", (2340, 1000))
    shape.check((2700, 1000), "walkability", "greater", "step {a} m is higher than the agent's climb {b} m", step, (agent, "max climb"))
    shape.handle(height, "+y", "proportional")
    shape.from_base_handle(radius, "+x", at=(0.5, 0.2, 0.5))
    return shape


def author_cliff(editor):
    draws = Stream("cliff face")
    shape = Shape_author(editor, "Cliff", part="grid_solid")
    shape.image_zoom = 0.5
    length = shape.length((0, 0), "length", "Size along X", 4.0, (1.0, 64.0), (2.0, 16.0, 0.5))
    height = shape.length((0, 420), "height", "Height of the flat top", 1.0, (0.5, 48.0), (1.0, 4.0, 0.1), scale="wall_heights", by_default=True)
    depth = shape.length((0, 840), "depth", "Size along Z from the back to the face's plane", 2.0, (1.5, 32.0), (1.5, 3.0, 0.25))
    strata = shape.choice((0, 1260), "strata", "Face structure", ["massive", "layered", "blocky"])
    overhang = shape.input((0, 1580), name="overhang", type="float", default=-0.1, description="How far the face leans out at the top, a share of the height; negative leans back (a batter)",
                           unit="ratio", min=-0.25, max=0.25, derive={"min": -0.2, "max": 0.05, "step": 0.05, "by_default": True})
    roughness = shape.input((0, 2000), name="roughness", type="float", default=0.5, description="Amount of random jitter of the face", unit="ratio", min=0.0, max=1.0,
                            derive={"min": 0.3, "max": 0.8, "step": 0.05})
    ledges = shape.seeded_int((0, 2420), "ledges", "Shelves where the face above steps back", 1, (0, 3), (0, 3))
    seed = shape.seed((-300, 0))

    # Rounded as in C++: the counts, and the row a shelf is at.
    counts = shape.formulas((400, 0), {"length": length, "height": height, "strata": ("int", strata), "ledges": ("int", ledges)}, [
        f"int bands = select(eq(strata, 0), 0, clamp(floor(single(height / {constant('select(eq(strata, 1), 1, 1.6)')})) - 1, 0, 8))",
        f"int levels = clamp(round(single(height / {constant(0.4)})), 2, 14)",
        "int shelves = min(ledges, floor((levels - 2) / 2))",
        f"int columns = clamp(round(single(length / {constant(0.35)})), 2, 28)",
        "int rows = levels + 1",
        "cell = height / levels"
    ])
    # A walk over the levels: a ledge or the border of a band is a shelf at the level nearest to it. The one that is lower takes a
    # level both want, and a ledge where they are alike.
    walk = [
        "int ledge = ledge + at_ledge",
        "int border = border + at_border",
        "ledge_y = single(height * (ledge + 1)) / (shelves + 1)",
        "border_y = single(height * (border + 1)) / (bands + 1)",
        "bool at_ledge = and(lt(ledge, shelves), eq(clamp(round(single(ledge_y / cell)), 1, n - 2), i))",
        "bool at_border = and(lt(border, bands), eq(clamp(round(single(border_y / cell)), 1, n - 2), i))",
        "bool shelf = or(at_ledge, at_border)",
        "int band = band_over",
        "int setbacks = setbacks_over",
        "int band_over = band + shelf",
        "int setbacks_over = setbacks + and(at_ledge, or(not(at_border), le(ledge_y, border_y)))"
    ]
    walked = {"height": height, **counts.take("cell", shelves="int", bands="int")}
    sums = shape.formula_points((1000, 420), walked, [*walk, "if eq(i, n - 1): setbacks_over; band_over + 1; 0"], count=counts["rows"], width=560)
    last = shape.add("point_at", (1640, 420))
    shape.link(sums, last, "points")

    # The setbacks are scaled down together so that the top keeps 1.5 m of depth. No value here is of the seed, so segments of equal
    # values join in a run.
    sizes = shape.formulas((1900, 0), {"length": length, "height": height, "depth": depth, "overhang": overhang, "roughness": roughness, "columns": ("int", counts["columns"]),
                                       "strata": ("int", strata), "setbacks": (last, "x"), "bands": (last, "y")}, [
        "leans = overhang * height",
        f"back = max(-leans, 0) + {mul('setbacks', constant(0.4))}",
        "allowed = max(depth - 1.5, 0)",
        "kept = select(gt(back, allowed), allowed / max(back, 0.001), 1)",
        f"lean = {mul('min(leans, 0)', 'kept')} + max(leans, 0)",
        f"ledge_depth = {constant(0.4)} * kept",
        f"talus = clamp({mul(constant(0.08), 'height')}, 0.2, 1)",
        f"top_offset = {add(mul('lean', 'height') + ' / height', '-' + mul('setbacks', 'ledge_depth'))}",
        f"top_deep = {add('depth', 'top_offset', '-' + constant(0.4))}",
        f"top_z = 0.5 * {add('-0.5 * depth', add('0.5 * depth', 'top_offset'))}",
        "start_x = -length / 2",
        "end_x = length / 2",
        "back_z = -depth / 2",
        "least_z = back_z + 0.75",
        f"relief = roughness * clamp({mul(constant(0.45), 'depth')}, {constant(0.4)}, {constant(1.2)})",
        "side_jitter = single(0.25 * single(length / columns)) * roughness",
        f"noise = {constant(0.1)} * roughness",
        "bulge_weight = select(eq(strata, 0), 1.5, 0.5)",
        "int row_points = columns + 1",
        "bool blocky = eq(strata, 2)",
        "int blocks = floor(columns / 3) + 1",
        "int patch_width = select(blocky, 3, columns + 1)",
        # The draws: one for each band, one for each block of each band, four for each bulge, those of the columns, the face.
        "int patches = select(eq(strata, 0), 0, bands * select(blocky, blocks, 1))",
        "int patch_draw = select(blocky, bands, 0)",
        "int bulge_draw = bands + bands * blocks",
        f"int bulges = 4 + floor(columns / 2) + floor(single(height / 3))",
        "int column_draw = bulge_draw + 4 * bulges"
    ], width=560)
    # Rounded as in C++: a facet between two shelves is a sliver, whose normal shows the last bit of a point.
    def at(y, foot, setbacks):
        lean, talus = f"single({mul('lean', y)} / height)", mul("talus", foot, foot)
        return add("0.5 * depth", add(lean, talus, "-" + mul(setbacks, "ledge_depth")))

    rows = shape.formula_points((2700, 0), {**walked, "depth": depth, "roughness": roughness, **sizes.take("lean", "ledge_depth", "talus")}, [
        *walk,
        "y = select(eq(i, n - 1), height, i * cell)",
        f"y_over = y + min({constant(0.06)}, 0.25 * cell)",
        "foot = max(1 - single(y / (0.25 * height)), 0)",
        "foot_over = max(1 - single(y_over / (0.25 * height)), 0)",
        "bool level = or(shelf, or(eq(i, 0), eq(i, n - 1)))",
        f"{at('y', 'foot', 'setbacks')}; y; select(level, 0, {mul(constant(0.2), constant(0.4))} * roughness)",
        "band; 0; 0",
        f"if shelf: {at('y_over', 'foot_over', 'setbacks_over')}; y_over; 0",
        "if shelf: band_over; 0; 0"
    ], count=counts["rows"], width=640)
    # Bands step in and out (layered), and blocks of three columns in each (blocky).
    patches = shape.formula_points((2700, 900), {"seed": ("int", seed), "first": ("int", sizes["patch_draw"])}, [f"{constant(0.6)} * {draws.signed('first + i')}; 0; 0"], count=sizes["patches"])
    bulges = shape.formula_points((2700, 1200), {"seed": ("int", seed), "first_draw": ("int", sizes["bulge_draw"]), "length": length, "height": height}, [
        "int first = first_draw + 4 * i",
        f"{add('-0.5 * length', mul('length', draws.unit('first')))}; height * {draws.unit('first + 1')}; {draws.between('first + 2', 0.7, 2.2)}",
        f"{draws.signed('first + 3')}; 0; 0"
    ], count=sizes["bulges"])
    # A crack is one column cut in, a buttress two standing out; a column that a buttress has taken draws nothing. The y is the
    # number of the draw after those up to a column.
    features = shape.formula_points((2700, 1600), {"seed": ("int", seed), "first": ("int", sizes["column_draw"])}, [
        "bool second = buttress",
        "int number = number + is_drawn",
        "bool is_drawn = and(and(ge(i, 2), lt(i + 2, n)), not(second))",
        f"pick = select(is_drawn, {draws.unit('first + number')}, 1)",
        f"bool crack = lt(pick, {constant(0.12)})",
        f"bool buttress = and(and(not(crack), lt(pick, {constant(0.22)})), lt(i + 3, n))",
        f"{constant(0.8)} * select(crack, -1, select(or(buttress, second), {constant(0.7)}, 0)); first + number + is_drawn; 0"
    ], count=sizes["row_points"])
    drawn = shape.add("point_at", (3340, 1600))
    shape.link(features, drawn, "points")
    face_draw = shape.formulas((3600, 1600), {"number": (drawn, "y")}, ["int first = number"], width=240)
    face = shape.part_node("rock_face", (3600, 0), {
        "rows": rows, "columns": counts["columns"], "length": length, "relief": sizes["relief"], "side jitter": sizes["side_jitter"], "noise": sizes["noise"], "bulges": bulges,
        "bulge weight": sizes["bulge_weight"], "patches": patches, "patch width": sizes["patch_width"], "features": features, "least z": sizes["least_z"], "seed": seed,
        "first draw": face_draw["first"]
    }, stream=draws.name, rim=0.4)
    solid = shape.part_node("grid_solid", (4000, 0), {"points": face, "row points": sizes["row_points"], "end": sizes["back_z"]}, node=shape.part, side="wall", top_slot=1)

    shape.shape_output(
        (4800, 0), (4400, 0), solid,
        id="nature.cliff", kit="nature", display_name="Cliff",
        description="Cliff segment along X: a rock face toward +Z, battered and with a talus foot, of massive, layered or blocky "
                    "strata stepping in and out, with cracks, buttresses and up to three ledges; flat ends, back and base, and a "
                    "flat walkable grass top whose rim wanders; segments of equal values join end to end in a run.",
        tags=["walkable", "obstacle", "ground", "tiles", "size:4x2x3"], material_slots=["cliff", "grass"], normal_style="smooth", default_shading="faceted", collision="triangle_mesh",
        seam_sides=["-z"]
    )
    shape.connector((4400, 900), "start", SIDES["-x"], at=("x", sizes["start_x"]))
    shape.connector((4400, 1110), "end", SIDES["+x"], at=("x", sizes["end_x"]))
    shape.connector((4400, 1320), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    top = shape.connector((4400, 1530), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", height))
    shape.link(sizes["top_z"], top, "z")
    agent = shape.add("agent", (4400, 1900))
    shape.check((4800, 1900), "walkability", "less", "top {a} m deep is narrower than the agent's {b} m", sizes["top_deep"], (agent, CLEAR_WIDTH))
    for name in ("+x", "-x"):
        shape.handle(length, name)
    shape.handle(height, "+y", "from_base")
    shape.handle(depth, "-z", "proportional")
    return shape


def author_shore(editor):
    draws = Stream("shore undulation")
    shape = Shape_author(editor, "Shore", part="grid_solid")
    shape.image_zoom = 0.6
    length = shape.length((0, 0), "length", "Size along X", 4.0, (1.0, 64.0), (2.0, 8.0, 1.0))
    run = shape.length((0, 420), "run", "Size along Z from the berm's back edge to the front lip", 6.0, (2.0, 64.0), (5.0, 10.0, 1.0))
    rise = shape.input((0, 840), name="rise", type="float", default=1.0, description="Height of the berm above the front lip", unit="m", min=0.1, max=4.0, default_scale="meters")
    undulation = shape.length((0, 1160), "undulation", "Height of the seeded waves of the sand", 0.08, (0.0, 1.0), (0.0, 0.15, 0.01), scale="meters", by_default=True)
    berm = shape.input((0, 1580), name="berm", type="float", default=0.25, description="Flat part at the back, a share of the run", unit="ratio", min=0.0, max=0.8,
                       derive={"min": 0.0, "max": 0.4, "step": 0.05})
    seed = shape.seed((-300, 0))

    # Two crossing waves of a seeded heading, phase and length.
    def wave(index):
        return [
            f"heading_{index} = {mul('single(pi)', draws.unit(3 * index))}",
            f"wave_x_{index} = cos(heading_{index})",
            f"wave_z_{index} = sin(heading_{index})",
            f"phase_{index} = {draws.turn(3 * index + 1)}",
            f"number_{index} = {TURN} / (3 * (1 + {draws.unit(3 * index + 2)}))"
        ]

    sizes = shape.formulas((400, 0), {"seed": ("int", seed), "length": length, "run": run, "rise": rise, "undulation": undulation, "berm": berm}, [
        "int columns = clamp(round(single(length / 0.5)), 2, 30)",
        "int rows = clamp(round(single(run / 0.5)), 2, 30)",
        "int stations = columns + 1",
        "int row_points = rows + 1",
        *wave(0),
        *wave(1),
        "start_x = -length / 2",
        "end_x = length / 2",
        "back_z = -run / 2",
        "top_y = 0.1 + rise",
        "slope = atan(1.5 * rise / ((1 - berm) * run) + 2 * pi * undulation / 3) * 180 / pi"
    ])
    # The berm, then an S curve that flattens toward the front lip. The waves fade out at the four edges, so tiles meet with equal ends.
    sand = shape.formula_points((1000, 0), {
        "length": length, "run": run, "rise": rise, "undulation": undulation, "berm": berm,
        **sizes.take(*(f"{name}_{index}" for index in (0, 1) for name in ("wave_x", "wave_z", "phase", "number")))
    }, [
        # Rounded as in C++: the normal of a long low side of the tile shows the last bits of its points.
        *rounded_rows(
            "u = i / (n - 1)",
            "x = -0.5 * length + length * u",
            "s = j / (m - 1)",
            "z = -0.5 * run + run * s",
            "q = clamp((s - berm) / (1 - berm), 0, 1)",
            "height = 0.1 + rise * (1 - q * q * (3 - 2 * q))"
        ),
        "bool edge = or(or(eq(i, 0), eq(i, n - 1)), or(eq(j, 0), eq(j, m - 1)))",
        *rounded_rows(
            "wave = 0.5 * sin(number_0 * (wave_x_0 * x + wave_z_0 * z) + phase_0) + 0.5 * sin(number_1 * (wave_x_1 * x + wave_z_1 * z) + phase_1)",
            "x; select(edge, height, max(0.05, height + undulation * (sin(pi * u) * sin(pi * s)) * wave)); z"
        )
    ], count=sizes["stations"], around=sizes["row_points"], width=620)
    solid = shape.part_node("grid_solid", (1720, 0), {"points": sand, "row points": sizes["row_points"]}, node=shape.part, side="ground")

    shape.shape_output(
        (2500, 0), (2100, 0), solid,
        id="nature.shore", kit="nature", display_name="Shore",
        description="Beach tile along X: sand from a flat berm at its back edge sloping down toward +Z to a low front lip, with a "
                    "seeded undulation that fades out at the edges, so tiles join end to end; a water piece placed below the berm "
                    "meets the sand along the shoreline.",
        tags=["walkable", "ground", "beach", "tiles", "size:4x6x1"], material_slots=["sand"], normal_style="smooth", default_shading="smooth", collision="triangle_mesh",
        seam_sides=["-y"]
    )
    shape.connector((2100, 700), "start", SIDES["-x"], at=("x", sizes["start_x"]))
    shape.connector((2100, 910), "end", SIDES["+x"], at=("x", sizes["end_x"]))
    top = shape.connector((2100, 1120), "top", SIDES["-z"], at=("y", sizes["top_y"]))
    shape.link(sizes["back_z"], top, "z")
    shape.connector((2100, 1330), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    slope_check(shape, (2100, 1600), sizes["slope"])
    for name in ("+x", "-x"):
        shape.handle(length, name)
    for name in ("+z", "-z"):
        shape.handle(run, name, at=(0.5, 0.05, 0.5))
    shape.handle(rise, "+y", "proportional", at=(0.5, 0.5, 0.06))
    return shape


def slope_check(shape, position, slope):
    """That the slope, a source of degrees, is one the agent walks."""
    x, y = position
    agent = shape.add("agent", (x, y))
    shape.check((x + 400, y), "walkability", "greater", "slope {a:2} degrees is steeper than the agent's {b:2} degrees", slope, (agent, "max slope"))


def author_water(editor):
    shape = Shape_author(editor, "Water", part="faces")
    width = shape.length((0, 0), "width", "Size along X", 8.0, (1.0, 64.0), (4.0, 16.0, 1.0))
    depth = shape.length((0, 420), "depth", "Size along Z", 8.0, (1.0, 64.0), (4.0, 16.0, 1.0))
    quads = shape.seeded_int((0, 840), "subdivisions", "Quads along each side", 1, (1, 31))
    shape.seed((-300, 0))
    sizes = shape.formulas((400, 0), {"width": width, "depth": depth, "quads": ("int", quads)}, [
        "int points = quads + 1", "left_x = -width / 2", "right_x = width / 2", "front_z = depth / 2", "back_z = -depth / 2"])
    grid = shape.formula_points((960, 0), {"width": width, "depth": depth}, ["width * (i / (n - 1) - 0.5); 0; depth * (j / (m - 1) - 0.5)"], count=sizes["points"], around=sizes["points"])
    surface = shape.faces((1500, 0), grid, {"side": ("int", sizes["points"])}, ["a = side * i + j", "a; a + 1; a + side + 1; a + side"], node=shape.part,
                          count=quads, around=quads)
    shape.shape_output(
        (2400, 0), (2020, 0), surface,
        id="nature.water", kit="nature", display_name="Water",
        description="Flat rectangular water surface at y = 0, facing up: a stated surface (open mesh) with no physics body, left "
                    "out of the navigation input; other pieces pass through it, and patches tile by their edge connectors.",
        tags=["water", "surface", "beach", "tiles", "size:8x8"], material_slots=["water"], default_shading="faceted", collision="none", mesh_kind="surface", mirror_planes=["x", "z"]
    )
    for n, (name, side, axis, at) in enumerate((("left", "-x", "x", "left_x"), ("right", "+x", "x", "right_x"), ("front", "+z", "z", "front_z"), ("back", "-z", "z", "back_z"))):
        shape.connector((2020, 600 + 210 * n), name, SIDES[side], at=(axis, sizes[at]))
    for source, side in ((width, "+x"), (width, "-x"), (depth, "+z"), (depth, "-z")):
        shape.handle(source, side)
    return shape


LOBES = (2, 3, 5)


def lobe_rows(depth):
    """The rows of an outline with three lobes, for a formulas node with the seed: a phase and a weight for each, from the draws 0 to 5."""
    return [
        *(f"phase_{k} = {TURN} * draw(seed, {2 * k})" for k in range(3)),
        *(f"weight_{k} = {float_drawn(2 * k + 1, 0.3, 1.0)} / {count}" for k, count in enumerate(LOBES)),
        f"lobe_sum = {add('weight_0', 'weight_1', 'weight_2')}",
        f"lobe_depth = {constant(depth)}"
    ]


LOBE_NAMES = [*(f"{name}_{k}" for name in ("phase", "weight") for k in range(3)), "lobe_sum", "lobe_depth"]


def lobe(angle):
    """The radius of the outline in that direction, as a share, over the rows of lobe_rows()."""
    waves = " + ".join(f"weight_{k} * cos({count} * ({angle}) + phase_{k})" for k, count in enumerate(LOBES))
    return rounded(f"1 - lobe_depth * (0.5 + 0.5 * ({waves}) / lobe_sum)")


def hill_profile():
    """The rows up to profile, the height share at the distance share t from the crest: a rounded crest, a straight flank, a foot that
    eases out. Rounded as in C++, as the points are."""
    return rounded_rows(
        "flank = 1 / (1 - 0.5 * 0.35 - 0.5 * (1 - 0.3) * 0.3)",
        "at_foot = (t - (1 - 0.3)) / 0.3",
        "crest_end = 1 - 0.5 * flank * 0.35",
        "profile = select(lt(t, single(0.35)), 1 - 0.5 * flank * t * t / 0.35, select(lt(t, single(0.7)), crest_end - flank * (t - 0.35), "
        "crest_end - flank * (1 - 0.3 - 0.35) - flank * 0.3 * (at_foot - 0.5 * (1 - 0.3) * at_foot * at_foot)))"
    )


def plain_hill_profile(t):
    """The same in one formula without the roundings, for a list of many points."""
    return (f"select(lt({t}, 0.35), 1 - {t} ^ 2 / 0.504, select(lt({t}, 0.7), 1 - ({t} - 0.175) / 0.72, "
            f"1 - (0.525 + ({t} - 0.7) * (1 - ({t} - 0.7) * 0.35 / 0.3)) / 0.72))")


def author_hill(editor):
    crest, rocks = Stream("hill crest"), Stream("hill rocks")
    shape = Shape_author(editor, "Hill", part="loft")
    shape.image_zoom = 0.55
    # Derived height over radius stays at most 0.36, which keeps the steep side under the agent's slope.
    radius = shape.length((0, 0), "radius", "Radius of the foot before its lobes", 3.0, (0.5, 128.0), (2.5, 6.0, 0.5))
    height = shape.length((0, 420), "height", "Height of the crest", 1.0, (0.05, 32.0), (0.5, 0.9, 0.05), by_default=True)
    count = shape.seeded_int((0, 840), "rocks", "Rocks cropping out of the steep side", 2, (1, 4), (1, 3))
    seed = shape.seed((-300, 0))
    segments = shape.seeded_int((0, 1260), "segments", "Columns around the crest; rings are a quarter of it and one", 18, (8, 40))

    # The crest stands off the middle, toward a direction of its own, so one side is steep and the other long.
    sizes = shape.formulas((400, 0), {"seed": ("int", seed), "radius": radius, "height": height, "segments": ("int", segments)}, [
        *lobe_rows(0.16),
        f"steep = {crest.turn(0)}",
        f"outline = {lobe('steep')}",
        *rounded_rows(f"reach = {crest.between(1, 0.08, 0.18)} * radius * outline", "crest_x = reach * cos(steep)", "crest_z = -reach * sin(steep)"),
        f"spur = {crest.turn(2)}",
        "vec3 crest = crest_x; height; crest_z",
        "int rings = max(3, floor(segments / 4) + 1)",
        *rounded_rows("around = 2 * pi * radius"),
        "int steps = 64 * (rings + 1)"
    ])
    outline = {"seed": ("int", seed), "radius": radius, "height": height, **sizes.take(*LOBE_NAMES, "crest_x", "crest_z", "spur")}
    # A spur: the flank stands higher along one direction and lower across it.
    points = shape.formula_points((1040, 0), outline, [
        # Rounded as in C++: on a hill of 128 m the slope that the check compares shows the last bits of its points.
        f"outline = {lobe('2 * pi * j / m')}",
        *rounded_rows("t = 1 - i / n"),
        *hill_profile(),
        *rounded_rows(
            "middle = 4 * t * t * (1 - t)",
            "high = height * profile",
            "spurred = cos(4 * pi * j / m + spur)",
            f"turned = 2 * pi * (j + {float_drawn('6 + j', -0.15, 0.15)}) / m",
            "rim = radius * outline",
            f"y = high * (1 + middle * (0.12 * spurred + 0.05 * {signed('6 + m * (i + 1) + j')}))",
            "crest_x + t * (rim * cos(turned) - crest_x); select(eq(i, 0), 0, y); crest_z + t * (-rim * sin(turned) - crest_z)"
        )
    ], count=sizes["rings"], around=segments, width=640)
    # The texture has the lengths of the longest column with the flank at its highest, so they do not follow the draws or the rings: up
    # to each ring in 64 steps from the rim, then up to the ground's middle and to the crest.
    places = shape.formula_points((1040, 700), {"radius": radius, "height": height, "rings": ("int", sizes["rings"])}, [
        "ring = floor(i / 64)",
        "k = i - 64 * ring",
        "before = select(k, last, 0)",
        "t = 1 - ring / rings * (k + 1) / 64",
        f"last = height * {plain_hill_profile('t')} * (1 + 0.68 * t * t * (1 - t))",
        f"length = select(k, length, 0) + {hypotenuse('1.18 * radius * ring / rings / 64', 'last - before')}",
        "if and(eq(k, 63), eq(ring, rings)): 0; 0; 0",
        "if eq(k, 63): length; 0; 0"
    ], count=sizes["steps"], width=560)
    hill = shape.part_node("loft", (1800, 0), {"points": points, "ring points": segments, "last point": sizes["crest"], "around length": sizes["around"], "ring places": places}, node=shape.part,
                           first_end="point", last_end="point", cells="1")

    # Rocks sunk into the steep side: two points for each, the number of its first draw, its size and its turn, then where it stands.
    placed = shape.formula_points((1040, 1300), {**outline, "steep": sizes["steep"]}, [
        "int first = next",
        f"int sides = {ROCK_COUNTS['least'][0]} + {rocks.whole('first + 4', ROCK_COUNTS['choices'][0])}",
        f"int next = {rock_draws('(first + 4)', 'sides').replace('stations', '3').replace('gt(crown, 0)', '1')}",
        *rounded_rows(
            f"angle = steep + 20 * 0.017453292519943295 * (i - 1 + {rocks.whole('first', 2)})",
            f"t = 1 - (1 + {rocks.whole('first + 1', 4)}) / 5",
            f"size = radius * {rocks.between('first + 2', 0.30, 0.46)} / (1 + 0.25 * i)"
        ),
        f"outline = {lobe('angle')}",
        *hill_profile(),
        *rounded_rows(
            "rim = radius * outline",
            "high = height * profile * (1 + 4 * t * t * (1 - t) * 0.12 * cos(2 * angle + spur))"
        ),
        f"first + 4; size; {rocks.turn('first + 3')}",
        *rounded_rows("crest_x + t * (rim * cos(angle) - crest_x); max(0, high - 0.42 * size); crest_z + t * (-rim * sin(angle) - crest_z)")
    ], count=count, width=640)
    stations = shape.add("profile", (1040, 2000), rows=[list(row) for row in ROCK_STATIONS[0]])
    with shape.for_each((1800, 1300), "Rocks", "rock_piece", count, placed=("points", placed), stations=("profile", stations), seed=("int", seed)) as each:
        read = each.inputs
        number = shape.formulas((340, 0), {"i": each.i}, ["int own = 2 * i", "int at = own + 1"], width=240)
        own, at = (shape.part_node("point_at", (660, 300 * n), {"points": read["placed"], "index": number[name]}) for n, name in enumerate(("own", "at")))
        drawing = shape.formulas((980, 0), {"number": (own, "x"), "x": (at, "x"), "y": (at, "y"), "z": (at, "z")}, ["int first = number", "vec3 at = x; y; z"], width=300)
        numbers = {name: values[0] for name, values in ROCK_NUMBERS.items()}
        shape.part_node("rock_piece", (1360, 0), {
            "stations": read["stations"], "origin": drawing["at"], "size": (own, "y"), "turn": (own, "z"), "seed": read["seed"], "first draw": drawing["first"]
        }, node=each.part, stream=rocks.name, slot=1, roughness=0.8, least_sides=ROCK_COUNTS["least"][0], side_choices=ROCK_COUNTS["choices"][0], fracture=ROCK_COUNTS["fracture"][0],
                        height=numbers["high"], depth=numbers["deep"], flare=numbers["flare"], dip=numbers["dip"], lean=numbers["lean"], top_tilt=numbers["tilt"], crown=numbers["crown"])
        shape.placed[each.output] = (1740, 0)

    shape.shape_output(
        (2700, 0), (2340, 0), hill,
        id="nature.hill", kit="nature", display_name="Hill / mound",
        description="Hill with a lobed foot and its crest off center: one side steep, the other long, a rounded crest and an easing "
                    "foot; rocks crop out of the steep side (slot rock). Its sides are walkable.",
        tags=["walkable", "ground", "size:6x6x1"], material_slots=["grass", "rock"], normal_style="smooth_with_hard_edges", hard_edge_angle=38.0, default_shading="smooth", collision="convex_hull"
    )
    shape.show_parts(each.node)
    slope = shape.part_node("loft_slope", (1800, 700), {"points": points, "ring points": segments, "last point": sizes["crest"]})
    slope_check(shape, (2340, 900), slope)
    for name in ("+x", "-x"):
        shape.handle(radius, name, "proportional", at=(0.5, 0.05, 0.5))
    shape.from_base_handle(height, "+y")
    shape.detail_count(segments, dimensions=2)
    return shape


# The rings of a land mass from the ground up: ground, talus top, cliff brow, bench back, cliff top, soil top, turf rim. The inset is a
# share of the run, as is the depth of the gullies, and the level one of the height.
LAND_RINGS = {"inset": (0.0, 0.42, 0.52, 0.52, 0.95, 0.84, 0.90), "level": (0.0, 0.20, 0.52, 0.56, 0.84, 0.94, 1.0), "gully": (0.0, 0.10, 0.22, 0.22, 0.22, 0.0, 0.0)}
LAND_BANDS = (1, 2, 2, 2, 1, 0)  # their slots


def bench_level(share, center, half_width):
    """2 where the share of the turn is on the bench about the center, 1 on its tapering ends of a twentieth, else 0."""
    away = f"abs(abs({share} - {center}) - round(abs({share} - {center})))"
    return f"(le({away}, {half_width}) + le({away}, {half_width} + 0.05))"


def column_share(index, count):
    """The share of the turn of a column, which stands a little beside its place."""
    return f"{add(index, float_drawn(f'6 + 2 * {index}', -0.22, 0.22))} / {count}"


def author_land_mass(editor):
    benches = Stream("land mass benches")
    shape = Shape_author(editor, "Land Mass", part="loft")
    shape.image_zoom = 0.6
    footprint = shape.length((0, 0), "footprint", "Diameter of the foot before the outline's lobes", 4.0, (0.5, 128.0), (3.0, 8.0, 0.5))
    height = shape.length((0, 420), "height", "Height of the flat top", 1.0, (0.05, 32.0), (0.5, 2.0, 0.25))
    erosion = shape.input((0, 840), name="erosion", type="float", default=0.5, description="Depth of the gullies and roughness of the cliff", unit="ratio", min=0.0, max=1.0,
                          derive={"min": 0.2, "max": 0.9, "step": 0.01, "by_default": True})
    seed = shape.seed((-300, 0))
    segments = shape.seeded_int((0, 1260), "segments", "Columns around the axis", 20, (8, 48))

    sizes = shape.formulas((400, 0), {"seed": ("int", seed), "footprint": footprint, "height": height}, [
        *lobe_rows(0.32),
        "radius = footprint / 2",
        *rounded_rows("run = min(0.9 * height, 0.34 * radius)"),
        "around = pi * footprint",
        f"first_bench = {benches.unit(0)}",
        f"second_bench = first_bench + 0.5 + {benches.between(1, 0, 0.1)}",
        "vec3 top = 0; height; 0",
        "across = 2 * 0.68 * (radius - 0.9 * run)"
    ])
    # Two points for each column: its share of the turn and its gully, and how far it is on a bench.
    columns = shape.formula_points((1000, 700), {"seed": ("int", seed), **sizes.take("first_bench", "second_bench")}, [
        f"share = {column_share('i', 'n')}",
        f"share; max({bench_level('share', 'first_bench', '1 / 6')}, {bench_level('share', 'second_bench', '0.1')}); draw(seed, 7 + 2 * i)"
    ], count=segments, width=620)
    # Worn rings move with the draws; the ground, the soil and the turf keep their lines. The bench lies just above the brow.
    points = shape.formula_points((1000, 0), {"seed": ("int", seed), "height": height, "erosion": erosion, **sizes.take(*LOBE_NAMES, "radius", "run", "first_bench", "second_bench")}, [
        *(f"{name} = {pick('i', values)}" for name, values in LAND_RINGS.items()),
        "bool worn = and(ge(i, 1), le(i, 4))",
        "bool bench = eq(i, 3)",
        "level_ring = select(bench, 2, i)",
        # Rounded as in C++: on a land mass 128 m wide and 5 cm high the facets are slivers, whose normals show the last bits of the points.
        f"share = {column_share('j', 'm')}",
        f"back = select(bench, 0.15 * max({bench_level('share', 'first_bench', '1 / 6')}, {bench_level('share', 'second_bench', '0.1')}), 0)",
        "int own = 6 + 2 * m + 2 * (m * i + j)",
        "int level_own = 7 + 2 * m + 2 * (m * level_ring + j)",
        f"outline = {lobe('2 * pi * j / m')}",
        *rounded_rows(
            f"reach = outline * (radius - run * (inset + back)) - run * gully * erosion * draw(seed, 7 + 2 * j) + select(worn, 0.05 * run * erosion * {signed('own')}, 0)",
            f"y = select(bench, single(0.52), level) * height + select(worn, 0.02 * height * {signed('level_own')}, 0) + select(bench, 0.04 * height, 0)",
            "angle = 2 * pi * share",
            "reach * cos(angle); y; -reach * sin(angle)"
        )
    ], count=7, around=segments, width=700)
    # A cell of the cliff over a full bench is grass.
    slots = shape.formula_points((1000, 1100), sizes.take("first_bench", "second_bench") | {"seed": ("int", seed)}, [
        f"slot = {pick('i', LAND_BANDS)}",
        "next = (j + 1) % m",
        f"here = {column_share('j', 'm')}",
        f"there = {column_share('next', 'm')}",
        *(f"bool {name}_full = or(eq({bench_level(name, 'first_bench', '1 / 6')}, 2), eq({bench_level(name, 'second_bench', '0.1')}, 2))" for name in ("here", "there")),
        "select(and(eq(i, 2), and(here_full, there_full)), 0, slot); 0; 0"
    ], count=6, around=segments, width=620)
    # The texture has the length of a column where a full bench, the deepest gully and the draws all reach out, so it does not follow
    # the draws: up to each ring, then to the middles of the ground and the top.
    places = shape.formula_points((1000, 1700), {"height": height, "erosion": erosion, **sizes.take("radius", "run")}, [
        *(f"{name}_over = {pick('i', values)}" for name, values in LAND_RINGS.items()),
        "bool worn_over = and(ge(i, 1), le(i, 4))",
        "far = run * (abs(inset_over - inset) + 0.3 * or(eq(i, 3), eq(i, 4)) + erosion * abs(gully_over - gully) + 0.05 * erosion * (worn + worn_over))",
        "up = height * (abs(level_over - level) + select(eq(i, 3), 0, 0.02 * (worn + worn_over)))",
        f"length = length + {hypotenuse('far', 'up')}",
        *(f"{name} = {name}_over" for name in LAND_RINGS),
        "worn = worn_over",
        "length; 0; 0",
        "if eq(i, n - 1): -radius; 0; 0",
        "if eq(i, n - 1): length + radius - 0.9 * run; 0; 0"
    ], count=7, width=620)
    land = shape.part_node("loft", (1900, 0), {"points": points, "ring points": segments, "last point": sizes["top"], "around length": sizes["around"], "cell slots": slots, "point places": columns,
                                               "ring places": places}, node=shape.part, first_end="point", last_end="point", cells="1", first_slot=1, last_slot=0)

    shape.shape_output(
        (2700, 0), (2300, 0), land,
        id="nature.land_mass", kit="nature", display_name="Land mass",
        description="Plateau with a lobed outline and a flat walkable top of turf: an overhanging turf rim over a soil band, a cliff "
                    "with gullies and a bench or two of turf, and a talus foot.",
        tags=["walkable", "ground", "size:4x4x1"], material_slots=["grass", "earth", "rock"], normal_style="smooth", default_shading="faceted", collision="triangle_mesh"
    )
    shape.base_and_top((2300, 700), height)
    agent = shape.add("agent", (2300, 1200))
    shape.check((2700, 1200), "walkability", "less", "flat top at least {a} m across is narrower than the agent's {b} m", sizes["across"], (agent, CLEAR_WIDTH))
    shape.handle(height, "+y", "from_base")
    for name in ("+x", "-x"):
        shape.handle(footprint, name, "proportional", at=(0.5, 0.1, 0.5))
    shape.detail_count(segments)
    return shape


def author_dune(editor):
    draws = Stream("dune")
    shape = Shape_author(editor, "Dune", part="loft")
    shape.image_zoom = 0.6
    # In meters: the lee's slope bounds the height by the width, so derived dunes stay walkable at any level lengths.
    length = shape.length((0, 0), "length", "Size along X", 10.0, (2.0, 64.0), (9.0, 15.0, 0.5), scale="meters", by_default=True)
    width = shape.length((0, 420), "width", "Size along Z", 5.5, (2.0, 32.0), (4.5, 7.0, 0.25), scale="meters", by_default=True)
    height = shape.length((0, 840), "height", "Height of the crest", 0.9, (0.05, 8.0), (0.5, 0.85, 0.05), scale="meters", by_default=True)
    asymmetry = shape.input((0, 1260), name="asymmetry", type="float", default=0.3, description="How far the crest lies toward the lee (+Z) side, a share of the half width", unit="ratio",
                            min=0.0, max=0.8, derive={"min": 0.0, "max": 0.4, "step": 0.05})
    seed = shape.seed((-300, 0))
    segments = shape.seeded_int((0, 1580), "segments", "Points around the mound; an odd count uses one less", 16, (8, 48))

    sizes = shape.formulas((400, 0), {"seed": ("int", seed), "length": length, "width": width, "height": height, "asymmetry": asymmetry, "segments": ("int", segments)}, [
        "int half = floor(segments / 2)",
        "int ring_points = 2 * half",
        "int strips = half - 1",
        "straight = (length - width) / 2",
        "around = 2 * (length - width) + pi * width",
        f"lobe_2 = {draws.signed(0)}",
        f"lobe_3 = {draws.signed(1)}",
        "outline = max(0.001, abs(lobe_2) + abs(lobe_3))",
        f"phase_2 = {draws.turn(2)}",
        f"phase_3 = {draws.turn(3)}",
        f"horn = {rounded('0.1 * 0.5 * width')} * {draws.signed(4)}",
        # The steepest slope: from ring to ring at the least distance the outline and the crest's drift leave, less the reach of a chord.
        "near_by = 0.5 * width * (0.94 - sqrt(asymmetry ^ 2 + 0.01))",
        "slope = atan(1.25 * height / (0.974 * cos(pi / (2 * strips)) * near_by)) * 180 / pi",
        "least = 1.04 * width"
    ])
    # Rings from the rim to the narrow flat crest, each a stadium: the half circle at +X from the front to the back, then the one at -X. The
    # outline's lobes fade out at the rim and the crest, so the strips of the ends pair points of equal z.
    points = shape.formula_points((1000, 0), {"width": width, "height": height, "asymmetry": asymmetry, **sizes.take("straight", "lobe_2", "lobe_3", "outline", "phase_2", "phase_3", "horn", half="int")}, [
        # Rounded as in C++: at a height of 5 cm the texture directions of a nearly level facet turn with the last bits of its points.
        "side = floor(j / half)",
        "around = j - half * side",
        *rounded_rows(
            "t = 0.92 * i / (n - 1)",
            "high = height * (select(lt(t, single(0.2)), t * t / 0.4, select(lt(t, single(0.8)), t - 0.1, 0.7 + (t - 0.8) - (t - 0.8) * (t - 0.8) / 0.4)) / 0.8)",
            "fade = sin(pi * i / (n - 1))",
            "angle = pi * (side - 0.5) + pi * around / (half - 1)",
            "factor = 1 + fade * 0.06 * (lobe_2 * sin(2 * angle + phase_2) + lobe_3 * sin(3 * angle + phase_3)) / outline",
            "wide = 0.5 * width * (1 - t)",
            "horn * t + select(side, -straight, straight) + factor * wide * cos(angle); high; 0.5 * width * asymmetry * t - factor * wide * sin(angle)"
        )
    ], count=9, around=sizes["ring_points"], width=640)
    dune = shape.part_node("loft", (1760, 0), {"points": points, "ring points": sizes["ring_points"], "around length": sizes["around"], "piece count": sizes["strips"]}, node=shape.part,
                           cells="1", along="longest_cell", pieces=[["i", "i+1", "n-2-i", "n-1-i"]])

    shape.shape_output(
        (2500, 0), (2140, 0), dune,
        id="nature.dune", kit="nature", display_name="Dune",
        description="Elongated sand mound along X, at least 1.04 times as long as wide: a long gentle windward slope toward -Z, a "
                    "narrow crest shifted toward +Z by the asymmetry and a steeper lee below it, eased into the ground at its foot; "
                    "its outline and the crest's drift along X are seeded. Its sides are walkable.",
        tags=["walkable", "ground", "beach", "size:8x5x1"], material_slots=["sand"], normal_style="smooth_with_hard_edges", hard_edge_angle=30.0, default_shading="smooth", collision="convex_hull"
    )
    shape.check((2140, 700), "combination", "less", "length {a} m is less than 1.04 times the width {c} m", length, sizes["least"], width)
    slope_check(shape, (2140, 1100), sizes["slope"])
    for source, sides in ((length, ("+x", "-x")), (width, ("+z", "-z"))):
        for name in sides:
            shape.handle(source, name, kind="line", at=(0.5, 0.05, 0.5))
    shape.from_base_handle(height, "+y")
    shape.detail_count(segments)
    return shape


def author_ground_patch(editor):
    draws = Stream("ground patch")
    shape = Shape_author(editor, "Ground Patch", part="loft")
    size = shape.length((0, 0), "size", "Diameter", 3.0, (0.2, 32.0), (1.0, 6.0, 0.25), by_default=True)
    thickness = shape.input((0, 420), name="thickness", type="float", default=0.05, description="Height of the edge", unit="m", min=0.01, max=0.4, default_scale="meters")
    irregularity = shape.input((0, 740), name="irregularity", type="float", default=0.3, description="How far the outline wanders from a circle", unit="ratio", min=0.0, max=0.6,
                               derive={"min": 0.1, "max": 0.5, "step": 0.01, "by_default": True})
    dome = shape.input((0, 1160), name="dome", type="float", default=0.03, description="How far the middle rises, a share of the size", unit="ratio", min=0.0, max=0.1,
                       derive={"min": 0.0, "max": 0.1, "step": 0.01})
    seed = shape.seed((-300, 0))
    segments = shape.seeded_int((0, 1480), "segments", "Points of the outline", 24, (8, 48))

    # The outline: a circle and three harmonics, whose shares of the irregularity are drawn.
    sizes = shape.formulas((400, 0), {"seed": ("int", seed), "size": size, "thickness": thickness, "irregularity": irregularity, "dome": dome}, [
        *(f"drawn_{k} = {draws.between(2 * k, 0.3, 1.0)} / {k + 1}" for k in range(3)),
        *(f"part_{k} = drawn_{k} / {add('drawn_0', 'drawn_1', 'drawn_2')}" for k in range(3)),
        *(f"phase_{k} = {draws.turn(2 * k + 1)}" for k in range(3)),
        "rise = dome * size",
        "vec3 top = 0; thickness + rise; 0",
        "around = pi * size"
    ])
    # The rim on the ground, the bevelled edge and the ring of the dome.
    points = shape.formula_points((960, 0), {"size": size, "thickness": thickness, "irregularity": irregularity, **sizes.take("rise", *(f"{name}_{k}" for name in ("part", "phase") for k in range(3)))}, [
        # Rounded as in C++: a patch of 32 m has points whose last bits are 0.01 mm apart when they add up.
        f"share = {constant(pick('i', (1, 0.97, 0.55)))}",
        "high = " + pick("i", (0, "thickness", rounded("thickness + 0.7 * rise"))),
        *rounded_rows(
            "angle = 2 * pi * j / m",
            "wave = part_0 * sin(2 * angle + phase_0) + part_1 * sin(3 * angle + phase_1) + part_2 * sin(4 * angle + phase_2)",
            "wide = 0.5 * size * share * (1 + irregularity * wave)",
            "wide * cos(angle); high; -wide * sin(angle)"
        )
    ], count=3, around=segments, width=600)
    patch = shape.part_node("loft", (1640, 0), {"points": points, "ring points": segments, "last point": sizes["top"], "around length": sizes["around"]}, node=shape.part,
                            first_end="point", last_end="point", cells="1")
    shape.shape_output(
        (2400, 0), (2020, 0), patch,
        id="nature.ground_patch", kit="nature", display_name="Ground patch",
        description="Thin irregular patch of earth, sand or grass lying on other ground: a seeded lobed outline, a bevelled edge "
                    "no higher than the agent's climb and a low dome; walkable, a convex hull body.",
        tags=["walkable", "ground", "decoration", "size:3x3"], material_slots=["earth"], normal_style="smooth", default_shading="smooth", collision="convex_hull"
    )
    agent = shape.add("agent", (2020, 500))
    shape.check((2400, 500), "walkability", "greater", "edge {a} m is higher than the agent's climb {b} m", thickness, (agent, "max climb"))
    # The outline varies between neighbouring points, so the slope is that of the facets, but for the bevelled edge, which is a step.
    slope = shape.part_node("loft_slope", (1640, 800), {"points": points, "ring points": segments, "last point": sizes["top"]}, first_ring=1)
    slope_check(shape, (2020, 900), slope)
    for name in ("+x", "-x"):
        shape.handle(size, name, kind="line", at=(0.5, 0.0, (-0.1, size)))
    shape.detail_count(segments)
    return shape


LOG_FORMS = ["log", "stump", "driftwood"]
LOG_BANDS = 8  # of a lying trunk
# The rings of a stump: height share, radius share, a root's reach in radii, unevenness of the height; then those of the cut.
STUMP_RINGS = [(0.0, 1.15, 1.0, 0.0), (0.12, 1.06, 0.45, 0.03), (0.3, 0.98, 0.12, 0.04), (0.65, 0.94, 0.0, 0.03), (1.0, 0.92, 0.0, 0.0)]


def lying_share(s):
    """The radius share of a lying trunk at s, -0.5 to 0.5 along it: a log tapers, driftwood is full about the middle and thin at both ends."""
    return f"select(drift, 1 - 0.72 * (max(abs({s}) - 0.125, 0) / 0.375) ^ 1.4, 1 - 0.1 * {s})"


def lying_axis(s):
    """The y and the z of its axis there: bowed toward -Z, and the ends of driftwood rise."""
    return f"axis + select(drift, (0.12 + 0.4 * bend) * length * max(abs({s}) - 0.125, 0) ^ 2, 0)", f"-0.6 * bend * length * {s} * {s}"


def author_log(editor):
    draws = Stream("log")
    shape = Shape_author(editor, "Log", part="switch_part")
    shape.image_zoom = 0.55
    form = shape.choice((0, 0), "form", "A lying log, a stump or driftwood", LOG_FORMS)
    length = shape.length((0, 420), "length", "Size along X; a stump is 0.4 of it high", 2.0, (0.3, 8.0), (0.5, 4.0, 0.25), scale="meters", by_default=True)
    width = shape.length((0, 840), "width", "Width of the trunk", 0.4, (0.1, 2.0), (0.2, 0.8, 0.05), scale="meters", by_default=True)
    bend = shape.input((0, 1260), name="bend", type="float", default=0.3, description="How far a lying trunk bows toward -Z at its ends, and a stump leans", unit="ratio", min=0.0, max=1.0,
                       derive={"min": 0.0, "max": 0.6, "step": 0.05, "by_default": True})
    stubs = shape.seeded_int((0, 1680), "stubs", "Branch stubs", 2, (0, 4), (0, 4))
    seed = shape.seed((-300, 0))
    segments = shape.seeded_int((0, 2100), "segments", "Points around the trunk", 10, (6, 14))

    # The draws. Log: 0 and 1 the lean of the cuts, the rings, then four rings of the cuts and the two piths. Driftwood: the same, with two
    # more for each ring but the middle three, then its two points. Stump: the lean, the phase, a root for each line, the cut (2), two for each
    # point and one at the top, a ring of the cut and the pith. Then five for each stub.
    sizes = shape.formulas((400, 0), {"seed": ("int", seed), "form": ("int", form), "length": length, "width": width, "bend": bend, "segments": ("int", segments)}, [
        "bool drift = eq(form, 2)",
        "bool stump = eq(form, 1)",
        "radius = width / 2",
        "axis = 0.9 * radius * cos(pi / segments)",
        "high = 0.4 * length",
        "top_y = select(stump, high, axis + radius)",
        "around = 2 * pi * radius * select(drift, 1, 1.05)",
        f"int lying_rings = select(stump, 0, select(drift, {LOG_BANDS + 1}, {LOG_BANDS + 5}))",
        "int lying_cells = select(stump, 0, lying_rings + 1)",
        f"int stump_rings = select(stump, {len(STUMP_RINGS) + 2}, 0)",
        "int ends_draw = 9 * segments + select(drift, 21, 9 + 4 * segments)",
        "int stub_draw = select(stump, 11 * segments + 6, ends_draw + select(drift, 6, 4))",
        # The points of the two ends of a lying trunk: the pith in the cut, or a broken point beyond the end.
        f"cut_start = 0.3 * {draws.signed(0)}",
        f"cut_end = 0.3 * {draws.signed(1)}",
        "end_y = " + lying_axis("0.5")[0],
        "end_z = " + lying_axis("0.5")[1],
        f"start_z = select(drift, 0.3 * radius * {draws.signed('ends_draw + 2')} + 0.25 * radius * {draws.signed(3)}, 0.12 * radius * {draws.signed('ends_draw')})",
        f"last_z = select(drift, 0.3 * radius * {draws.signed('ends_draw + 5')} + 0.25 * radius * {draws.signed('8 * segments + 20')}, 0.12 * radius * {draws.signed('ends_draw + 2')})",
        f"start_y = select(drift, 0.3 * radius * {draws.unit('ends_draw + 1')}, 0.1 * radius * {draws.signed('ends_draw + 1')})",
        f"last_y = select(drift, 0.3 * radius * {draws.unit('ends_draw + 4')}, 0.1 * radius * {draws.signed('ends_draw + 3')})",
        f"vec3 first = -length / 2 + select(drift, -0.06 * length * {draws.between('ends_draw', 0.6, 1.2)}, cut_start * start_z); end_y + start_y; end_z + start_z",
        f"vec3 last = length / 2 + select(drift, 0.06 * length * {draws.between('ends_draw + 3', 0.6, 1.2)}, cut_end * last_z); end_y + last_y; end_z + last_z"
    ], width=620)
    trunk = {"seed": ("int", seed), "length": length, "bend": bend, **sizes.take("radius")}

    # Rings along X, on the ground by the two lowest lines of points. In a cut of a log lie two more rings, that of the bark's edge and that of
    # the heartwood, which its rings 0 and 1 and its last two are.
    rings = shape.formula_points((1100, 0), {**trunk, **sizes.take("axis", "cut_start", "cut_end", drift="bool")}, [
        f"k = clamp(i - select(drift, 0, 2), 0, {LOG_BANDS})",
        f"s = k / {LOG_BANDS} - 0.5",
        f"bool middle = and(gt(k, 0), lt(k, {LOG_BANDS}))",
        "bool uneven = and(drift, gt(abs(k - 4), 1))",
        "int first = 2 + k * m + clamp(k - 1, 0, 7) + select(drift, 2 * (min(k, 3) + max(k - 6, 0)), 0)",
        "int own = first + middle",
        "int grains = own + select(uneven, 2, 0)",
        # Rounded as in C++: the normals of a trunk 8 m long and 0.1 m wide show the last bits of its points.
        "cut = select(or(drift, middle), 0, select(eq(k, 0), cut_start, cut_end))",
        "ring = select(drift, 2, min(i, n - 1 - i))",
        "inner = select(eq(ring, 0), 0.5, select(eq(ring, 1), 0.86, 1))",
        "int inner_draw = 9 * m + 9 + select(eq(k, 0), 0, 3 * m)",
        *rounded_rows(
            f"center_x = s * length + select(middle, 0.2 * (length / {LOG_BANDS}) * {draws.signed('first')}, 0)",
            f"center_y = {lying_axis('s')[0]}",
            f"center_z = {lying_axis('s')[1]} + select(uneven, 0.25 * radius * {draws.signed('own + 1')}, 0)",
            f"wide = {lying_share('s')} * select(uneven, 1 + 0.18 * {draws.signed('own')}, 1)",
            "angle = -0.5 * pi + (j + 0.5) * (2 * pi) / m",
            f"reach = radius * wide * (1 + 0.03 * {draws.signed('grains + j')})",
            f"share = inner * select(eq(ring, 0), 1 + 0.12 * {draws.signed('inner_draw + j')}, 1)",
            "aside = reach * -cos(angle)",
            "at_x = center_x + cut * aside",
            "at_y = max(center_y + reach * sin(angle), 0)",
            "at_z = center_z + aside",
            "center_x + share * (at_x - center_x); center_y + share * (at_y - center_y); center_z + share * (at_z - center_z)"
        )
    ], count=sizes["lying_rings"], around=segments, width=700)
    # The slots of the cells, then of the two ends: the cuts show sapwood and heartwood; driftwood has a patch of bark on its upper side.
    slots = shape.formula_points((1100, 800), sizes.take(drift="bool"), [
        "quarter = floor(m / 4)",
        "bool end = ge(i, n - 2)",
        "bool patch = and(and(ge(i, 2), le(i, 4)), and(ge(j, quarter), le(j, 2 * quarter)))",
        "bool cut = or(eq(i, 0), eq(i, n - 3))",
        "select(end, 2, select(drift, not(patch), cut)); 0; 0"
    ], count=sizes["lying_cells"], around=segments)
    lying = shape.part_node("loft", (1900, 0), {"points": rings, "ring points": segments, "first point": sizes["first"], "last point": sizes["last"], "around length": sizes["around"],
                                                "cell slots": slots}, first_end="point", last_end="point", cells="1", along="longest_cell")

    foot = shape.formulas((1100, 1300), {"seed": ("int", seed), "segments": ("int", segments), "bend": bend, **sizes.take("radius", "high")}, [
        "lean = min(0.3 * bend * high, 0.6 * radius)",
        f"lean_angle = {draws.turn(0)}",
        "lean_x = lean * cos(lean_angle)",
        "lean_z = -lean * sin(lean_angle)",
        f"phase = {draws.turn(1)}",
        # The cut's rise per run; that of a low wide stump is nearly level.
        f"tilt = min({draws.between('segments + 2', 0.05, 0.2)}, 0.25 * high / radius)",
        f"tilt_angle = {draws.turn('segments + 3')}",
        "tilt_x = tilt * cos(tilt_angle)",
        "tilt_z = -tilt * sin(tilt_angle)",
        f"pith_x = 0.12 * radius * {draws.signed('11 * segments + 4')}",
        f"pith_z = 0.12 * radius * {draws.signed('11 * segments + 5')}",
        "vec3 pith = lean_x + pith_x; high + pith_x * tilt_x + pith_z * tilt_z; lean_z + pith_z",
        # At the ring of the roots, by their mean reach.
        "around = 2 * pi * radius * (1.15 + 0.4)"
    ])
    stump_rows = [f"{name} = {pick('i', [*(ring[n] for ring in STUMP_RINGS), *more])}" for n, (name, more) in enumerate((
        ("level", (1, 1)), ("wide", (0.92, 0.92)), ("roots", (0, 0)), ("uneven", (0, 0))))]
    # Every second line of points is a root, which reaches out by its own share. The last two rings lie in the cut, as shares of the third
    # last one.
    stump_points = shape.formula_points((1800, 1300), {"seed": ("int", seed), **sizes.take("radius", "high"), **foot.take("lean_x", "lean_z", "phase", "tilt_x", "tilt_z")}, [
        *stump_rows,
        "bool top = ge(i, 4)",
        "bool heart = eq(i, 6)",
        "inner = select(heart, 0.5, select(eq(i, 5), 0.86, 1))",
        "angle = phase + 2 * pi * j / m",
        f"root = select(eq(j % 2, 0), {draws.between('2 + j', 0.35, 1.0)}, {draws.between('2 + j', 0.05, 0.2)})",
        "int own = m + 4 + 2 * m * min(i, 4) + select(top, j, 2 * j)",
        f"reach = radius * (wide + roots * root) * (1 + 0.04 * {draws.signed('own')}) * inner * select(heart, 1 + 0.12 * {draws.signed('10 * m + 4 + j')}, 1)",
        "x = reach * cos(angle)",
        "z = -reach * sin(angle)",
        f"y = select(top, x * tilt_x + z * tilt_z, uneven * high * {draws.signed('own + 1')})",
        "level * level * lean_x + x; level * high + y; level * level * lean_z + z"
    ], count=sizes["stump_rings"], around=segments, width=640)
    stump_slots = shape.formula_profile((1800, 2100), {}, [f"0; 0; {pick('i', (0, 0, 0, 0, 0, 0, 1))}"], count=sizes["stump_rings"])
    # The texture has the lengths of the form without its draws, whose points follow the detail: along by the longer of a root at its
    # farthest and a hollow at its nearest.
    stump_places = shape.formula_points((1800, 2400), sizes.take("radius", "high"), [
        *stump_rows[:3],
        "far_over = far_x",
        "near_over = near_x",
        "level_over = last_level",
        "inner = select(eq(i, 6), 0.44, select(eq(i, 5), 0.86, 1))",
        "far_x = radius * (wide + roots) * inner",
        "near_x = radius * (wide + 0.05 * roots) * inner",
        "last_level = level",
        f"length = select(eq(i, 0), 0, length + max({hypotenuse('far_x - far_over', 'high * (level - level_over)')}, {hypotenuse('near_x - near_over', 'high * (level - level_over)')}))",
        "length; 0; 0"
    ], count=sizes["stump_rings"], width=560)
    standing = shape.part_node("loft", (2560, 1300), {"points": stump_points, "ring points": segments, "profile": stump_slots, "last point": foot["pith"], "around length": foot["around"],
                                                      "ring places": stump_places}, first_end="point", last_end="point", cells="1", last_slot=2)
    trunks = shape.part_node("switch_part", (2960, 0), {"index": form}, node=shape.part)
    for option, part in enumerate((lying, standing, lying)):
        shape.join_option(trunks, option, part)

    # A stub from inside the trunk: a collar where it leaves it, then a cut end with its bark, or the broken point of driftwood.
    with shape.for_each((2960, 1300), "Stubs", "loft", stubs, **trunk, **sizes.take("axis", "high", drift="bool", stump="bool", stub_draw="int"), **foot.take("lean_x", "lean_z", "phase")) as each:
        stub = each.formulas([
            "int first = stub_draw + 5 * i",
            # On a lying trunk along its middle, on its upper half, to the two sides in turn and toward the trunk's end.
            f"s = select(stump, 0.4 + 0.4 * (i + 0.5) / n + 0.04 * {draws.signed('first')}, 0.6 * (i + 0.5) / n - 0.3 + 0.05 * {draws.signed('first')})",
            f"angle = select(stump, phase + 2.39996323 * i + 0.4 * {draws.signed('first + 1')}, pi / 2 + select(eq(i % 2, 0), 1, -1) * {draws.between('first + 1', 0.35, 1.1)})",
            "vec3 radial = select(stump, cos(angle), 0); select(stump, 0, sin(angle)); select(stump, -sin(angle), -cos(angle))",
            f"lean = select(stump, {draws.between('first + 2', 0.4, 0.9)}, select(lt(s, 0), -1, 1) * {draws.between('first + 2', 0.3, 0.8)})",
            "long = sqrt(1 + lean * lean)",
            "vec3 out = (radial.x + select(stump, 0, lean)) / long; (radial.y + select(stump, lean, 0)) / long; radial.z / long",
            f"trunk = radius * select(stump, 1, {lying_share('s')})",
            f"thick = select(stump, min(trunk * {draws.between('first + 3', 0.22, 0.32)}, 0.2 * high), min(trunk * {draws.between('first + 3', 0.26, 0.36)}, 0.1 * length))",
            f"reach = trunk * select(drift, {draws.between('first + 4', 1.2, 2.4)}, {draws.between('first + 4', 0.5, 1.0)})",
            "inside = trunk * select(stump, 0.7, 0.75)",
            f"vec3 root = select(stump, s * s * lean_x, s * length) + 0.4 * trunk * radial.x; select(stump, s * high, {lying_axis('s')[0]}) + 0.4 * trunk * radial.y; "
            f"select(stump, s * s * lean_z, {lying_axis('s')[1]}) + 0.4 * trunk * radial.z",
            # Across the stub: at right angles to it and to X, or to Y where it runs along X.
            "bool level = gt(abs(out.x), 0.9)",
            f"across = select(level, {hypotenuse('out.x', 'out.z')}, {hypotenuse('out.y', 'out.z')})",
            "vec3 u = select(level, -out.z, 0) / across; select(level, 0, out.z) / across; select(level, out.x, -out.y) / across",
            "vec3 v = out.y * u.z - out.z * u.y; out.z * u.x - out.x * u.z; out.x * u.y - out.y * u.x",
            "under = min(0.1 * inside, 0.25 * root.y)",
            "vec3 start = root.x - under * out.x; root.y - under * out.y; root.z - under * out.z",
            "tip = inside + select(drift, 1.45, 1) * reach",
            "aside = select(drift, 0.4 * thick, 0)",
            "vec3 end = root.x + tip * out.x + aside * u.x; root.y + tip * out.y + aside * u.y; root.z + tip * out.z + aside * u.z",
            "int rings = select(drift, 4, 5)",
            "int slot_rows = rings + 1"
        ], width=700, n=("int", each.n), i=("int", each.i))
        read = each.inputs
        vectors = {"center": "root", "out": "out", "u": "u", "v": "v"}
        parts = {name: shape.part_node("components", (1140, -500 + 160 * n), {"value": stub[row]}) for n, (name, row) in enumerate(vectors.items())}
        points = shape.formula_points((1440, 0), {"drift": ("bool", read["drift"]), **stub.take("inside", "reach", "thick"),
                                                  **{f"{name}_{axis}": (node, axis) for name, node in parts.items() for axis in "xyz"}}, [
            f"along = {pick('i', (0, 'inside', 'inside + 0.4 * reach', 'inside + reach', 'inside + reach'))}",
            f"wide = thick * {pick('i', (1.4, 1.25, 0.95, 'select(drift, 0.5, 0.85)', 0.62))}",
            "a = wide * cos(2 * pi * j / m)",
            "b = wide * sin(2 * pi * j / m)",
            "; ".join(f"center_{axis} + along * out_{axis} + a * u_{axis} + b * v_{axis}" for axis in "xyz")
        ], count=stub["rings"], around=5, width=560)
        stub_slots = shape.formula_points((1440, 600), {"drift": ("bool", read["drift"])}, ["select(drift, select(eq(i, n - 1), 2, 1), eq(i, n - 1)); 0; 0"], count=stub["slot_rows"], around=5)
        shape.part_node("loft", (2100, 0), {"points": points, "first point": stub["start"], "last point": stub["end"], "cell slots": stub_slots}, node=each.part, ring_points=5,
                        first_end="point", last_end="point", cells="1", around="widest_cell", along="longest_cell")
        shape.placed[each.output] = (2460, 0)

    shape.shape_output(
        (3800, 0), (3400, 0), trunks,
        id="nature.log", kit="nature", display_name="Log",
        description="Dead wood at its origin. Log: a trunk lying along X, pressed a little into the ground, its two ends cut on a "
                    "slant and showing bark, sapwood and heartwood. Stump: a trunk 0.4 of the length high on spreading roots, cut "
                    "on a slant. Driftwood: a barkless trunk thinning to broken points that rise off the ground. Branch stubs "
                    "leave the trunk: cut short, or long and pointed on driftwood.",
        tags=["obstacle", "decoration", "wood", "size:2x0.4"], material_slots=["bark", "sapwood", "heartwood"], default_shading="smooth", collision="convex_hull"
    )
    shape.show_parts(each.node)
    shape.base_and_top((3400, 700), sizes["top_y"])
    lying_forms = (form, ["log", "driftwood"])
    for name in ("+x", "-x"):
        shape.handle(length, name, kind="line", at=(0.5, 0.3, 0.4), only_if=lying_forms)
    shape.from_base_handle(width, "+y", at=(0.5, 0.5, 0.45), only_if=lying_forms)
    for name in ("+x", "-x"):
        shape.handle(width, name, "proportional", at=(0.5, 0.05, 0.5), only_if=(form, ["stump"]))
    shape.detail_count(segments)
    return shape


SHELL_FORMS = ["conch", "scallop", "starfish"]
# The rings of a conch: the place along it, the radius, the height of its knobs and how much of the lip's flare it has.
CONCH_RINGS = {
    "at": (-0.36, -0.31, -0.27, -0.2, -0.16, -0.05, 0.1, 0.26, 0.42, 0.54), "wide": (0.035, 0.075, 0.07, 0.135, 0.125, 0.21, 0.215, 0.165, 0.085, 0.04),
    "knobs": (0, 0.3, 0, 0.35, 0, 0.32, 0, 0, 0, 0), "lip": (0, 0, 0, 0, 0.1, 0.6, 1, 0.8, 0.35, 0)
}
# The rings of a starfish from the ground up: the height, the shoulders' share, that of the tip and that of the notch between two arms.
STARFISH_RINGS = {"level": (0.0, 0.03, 0.075, 0.105), "shoulder": (0.96, 1.0, 0.6, 0.14), "tip": (0.97, 1.0, 0.93, 0.78), "notch": (0.98, 1.0, 0.8, 0.5)}
SCALLOP_RAY = 8  # the points of a ray: four pairs of one on the upper side and one on the underside, out to the rim


def author_shell(editor):
    draws = Stream("shell")
    shape = Shape_author(editor, "Shell", part="switch_part")
    shape.image_zoom = 0.5
    form = shape.choice((0, 0), "form", "Conch, scallop or starfish", SHELL_FORMS)
    size = shape.length((0, 420), "size", "A conch's length, a scallop's width, a starfish's width", 0.3, (0.05, 2.0), (0.1, 0.6, 0.05), scale="meters", by_default=True)
    ribs = shape.seeded_int((0, 840), "ribs", "A scallop's ribs, a starfish's arms, the knobs around a conch's whorl", 8, (5, 12), (5, 12))
    seed = shape.seed((-300, 0))
    given = {"seed": ("int", seed), "size": size}
    counts = shape.formulas((400, 0), {"form": ("int", form), "ribs": ("int", ribs)}, [
        "int around = 2 * ribs",
        "int conch_rings = select(eq(form, 0), 10, 0)",
        "int conch_cells = select(eq(form, 0), 11, 0)",
        "int rays = select(eq(form, 1), 2 * ribs + 5, 1)",
        "int columns = rays - 1",
        "int arm_points = 4 * ribs",
        "int star_rings = select(eq(form, 2), 4, 0)",
        "int knobs = select(eq(form, 2), 3 * ribs + 1, 0)"
    ])
    conch = conch_part(shape, (1000, 0), draws, given, counts)
    scallop = scallop_part(shape, (1000, 1500), draws, given, counts, ribs)
    starfish, knobs = starfish_parts(shape, (1000, 4200), draws, given, counts, ribs)
    chosen = shape.part_node("switch_part", (3600, 0), {"index": form}, node=shape.part)
    for option, part in enumerate((conch, scallop, starfish)):
        shape.join_option(chosen, option, part)

    shape.shape_output(
        (4400, 0), (4000, 0), chosen,
        id="nature.shell", kit="nature", display_name="Shell",
        description="Sea life left on the sand at its origin. Conch: a spire of stepped whorls with knobs on their shoulders, a "
                    "body whorl and a canal along X, the outer lip flaring over the coral aperture. Scallop: a round ribbed valve "
                    "with two ears at its hinge, bands of colour along its ribs. Starfish: arms about a disc, each turning aside "
                    "toward its tip, with knobs along the ridges.",
        tags=["decoration", "beach", "size:0.3x0.3"], material_slots=["shell", "coral"], default_shading="smooth", collision="none"
    )
    shape.show_parts(knobs)
    for name in ("+x", "-x"):
        shape.handle(size, name, "proportional", at=(0.5, 0.35, 0.5))
    return shape


def conch_part(shape, position, draws, given, counts):
    """A loft along X from the point of the spire over the whorls to that of the canal; it lies on its two lowest lines of points."""
    x, y = position
    form = shape.formulas((x, y), {**given, "m": ("int", counts["around"])}, [
        "axis = size * 0.189 * cos(pi / m)",
        f"flare = {draws.between(0, 0.5, 0.75)}",
        f"lip_at = pi * {draws.between(1, 0.66, 0.74)}",
        f"lean = {draws.between(2, 0.2, 0.35)}",
        "vec3 first = -0.4324 * size; axis + 0.01 * size; 0",
        "vec3 last = 0.5704 * size; axis - 0.02 * size; 0.02 * size"
    ])
    # Knobs stand on the upper half, but not on the lip; the aperture under the lip is hollow.
    points = shape.formula_points((x + 560, y), {**given, **form.take("axis", "flare", "lip_at", "lean")}, [
        *(f"{name} = {pick('i', values)}" for name, values in CONCH_RINGS.items()),
        "angle = pi * ((2 * j + 1) / m - 0.5)",
        "to_lip = max(1 - abs(angle - lip_at) / 0.8, 0)",
        f"knob = select(eq(j % 2, 1), 1, -0.12) * knobs * max(sin(angle), 0) * (1 - to_lip) * (1 + 0.3 * {draws.signed('3 + m * i + j')})",
        "bool inside = and(gt(j, floor(2 * m / 3)), lt(j + 1, m))",
        "reach = size * wide * (1 + knob + flare * lip * to_lip * to_lip) * select(inside, 1 - 0.35 * lip, 1)",
        "up = reach * sin(angle)",
        "0.92 * size * at + lean * up; max(axis + up, 0); -reach * cos(angle)"
    ], count=counts["conch_rings"], around=counts["around"], width=660)
    # Coral: the aperture on the body whorl, and under it the cells to the canal's point.
    slots = shape.formula_points((x + 560, y + 700), {}, [
        "bool aperture = and(ge(j, floor(2 * m / 3)), le(j + 2, m))",
        "and(aperture, or(and(ge(i, 4), le(i, 7)), eq(i, n - 1))); 0; 0"
    ], count=counts["conch_cells"], around=counts["around"])
    return shape.part_node("loft", (x + 1340, y), {"points": points, "ring points": counts["around"], "first point": form["first"], "last point": form["last"], "cell slots": slots},
                           first_end="point", last_end="point", cells="1", around="all_rings", along="longest_cell")


def scallop_part(shape, position, draws, given, counts, ribs):
    """A ribbed valve over a flat underside: rays from the umbo to the rim, an ear, a notch, then a furrow and a rib in turn, a furrow, a
    notch and an ear. The upper side, the underside and the rim wall are welded."""
    x, y = position
    form = shape.formulas((x, y), given, [
        f"dome = size * {draws.between(0, 0.13, 0.18)}",
        f"fan = {draws.between(1, 1.0, 1.12)}",
        "umbo = 0.045 * size",
        # The arch of a ray of the height 1 at each quarter of its length.
        *(f"rise_{k} = dome * {(k + 1) * (3 - k) / 4} ^ 0.7 + 0.03 * size * {k + 1} / 4" for k in range(4))
    ])
    # The end of each ray over the ground from the umbo. The valve is a circle through the umbo, so a ray's length falls with the cosine
    # of its angle.
    rays = shape.formula_profile((x + 560, y), {**given, "fan": form["fan"], "ribs": ("int", ribs)}, [
        "bool ear = or(eq(i, 0), eq(i, 2 * ribs + 4))",
        "bool notch = or(eq(i, 1), eq(i, 2 * ribs + 3))",
        "side = select(lt(i, ribs + 2.5), -1, 1)",
        "angle = select(ear, side * pi / 2, select(notch, side * (fan + 0.1), fan * ((i - 2) / ribs - 1)))",
        "int own = 2 + i + gt(i, 0)",
        f"long = size * select(ear, {draws.between('own + 1', 0.25, 0.3)}, select(notch, 0.21, cos(angle) * select(eq(i % 2, 1), 1, 0.94) * (1 + 0.02 * {draws.signed('own')})))",
        "long * sin(angle); long * cos(angle)"
    ], count=counts["rays"])
    cells = shape.formulas((x, y + 700), {"columns": ("int", counts["columns"])}, ["int both = 2 * columns"], width=240)
    rises = form.take("umbo", *(f"rise_{k}" for k in range(4)))
    last = {"last": ("int", counts["columns"])}
    kinds = [
        "bool ear = or(eq(i, 0), eq(i, last))",
        "bool notch = or(eq(i, 1), eq(i, last - 1))",
        "high = select(ear, 0.2, select(notch, 0.24, select(eq(i % 2, 1), 1, 0.58)))"
    ]
    rise = pick("k", [f"rise_{k}" for k in range(4)])
    points = shape.formula_points((x + 1120, y), {"size": given["size"], **rises, **last}, [
        *kinds,
        "bool under = eq(j % 2, 1)",
        "k = floor(j / 2)",
        "t = (k + 1) / 4",
        f"top = umbo * (1 - t) + high * {rise}",
        "p.x * t; select(and(under, not(ear)), 0, top); p.y * t - 0.46 * size"
    ], over=rays, around=SCALLOP_RAY, width=560)
    points = shape.formula_points((x + 1700, y), {"size": given["size"], **form.take("umbo")}, ["0; umbo; -0.46 * size"], before=points, count=counts["rays"], around=2)
    # In meters: around by the widest cell between two rays, along by the length of the ray. The hinge's point has the middle between its
    # two rays, so each cell has one of its own for each side, which goes with the second ray.
    widths = [
        *kinds,
        f"apart = select(eq(i, 0), 0, {hypotenuse('p.x - before_x', 'p.y - before_y')})",
        "steps = high - before_high",
        "bool beside = or(eq(i, 1), eq(i, last))",
        "wide = " + widest([f"steps * rise_{k}" for k in range(4)]),
        "flat = " + widest([f"beside * (umbo * {3 - k} / 4 + 0.2 * rise_{k})" for k in range(4)]),
        "before_x = p.x",
        "before_y = p.y",
        "before_high = high"
    ]
    whole = shape.formula_points((x + 1120, y + 800), {**rises, **last}, [*widths, "sum = sum + select(eq(i, 0), 0, flat)", "if eq(i, n - 1): sum; 0; 0"], over=rays, width=560)
    total = shape.part_node("point_at", (x + 1700, y + 800), {"points": whole})
    sums = [
        *widths,
        "s_before = s",
        "s = s_before + select(eq(i, 0), 0, wide)",
        "r_before = r",
        "r = r_before + select(eq(i, 0), 0, flat)"
    ]
    mapped = {**rises, **last, "total": (total, "x")}
    valve_map = shape.formula_points((x + 2000, y + 800), mapped, [
        *sums,
        f"part = {hypotenuse('p.x', 'p.y')} / 4",
        f"length_0 = {hypotenuse('part', 'high * rise_0 - umbo / 4')}",
        *(f"length_{k} = length_{k - 1} + {hypotenuse('part', f'high * (rise_{k} - rise_{k - 1}) - umbo / 4')}" for k in (1, 2, 3)),
        "k = floor(j / 2)",
        f"t = {pick('k', [f'length_{k}' for k in range(4)])}",
        f"low_t = select(ear, t, {hypotenuse('part', 'umbo')} + k * part)",
        "select(eq(j % 2, 0), s, total - r); select(eq(j % 2, 0), t, low_t); 0"
    ], over=rays, around=SCALLOP_RAY, width=640)
    valve_map = shape.formula_points((x + 2000, y + 1300), mapped, [*sums, "(s + s_before) / 2; 0; 0", "total - (r + r_before) / 2; 0; 0"], over=rays, before=valve_map, width=560)
    # A rib with half the furrow on each side is one band of colour; every third is coral.
    # The cells of the upper side, then those of the underside, whose facets run the other way.
    def facet(first, second, third):
        return f"slot coral: {first}; select(top, {second}, {third}); select(top, {third}, {second})"

    sides = shape.faces((x + 2760, y), points, {}, [
        "last = n / 2 - 1",
        "bool top = le(i, last)",
        "under = not(top)",
        "cell = i - under * (last + 1)",
        f"hinge = {SCALLOP_RAY} * (last + 2) + 2 * (cell + 1) + under",
        f"a = {SCALLOP_RAY} * cell + under",
        f"b = a + {SCALLOP_RAY}",
        "bool crease = or(eq(cell, 1), eq(cell, last))",
        "coral = and(top, eq(floor(cell / 2) % 3, 1))",
        facet("hinge", "a", "b"),
        *(facet(f"a + {k}", second, third) for k in (0, 2, 4) for second, third in ((f"a + {k + 2}", f"b + {k + 2}"), (f"b + {k + 2}", f"b + {k}"))),
        "hard a + 6; b + 6",
        "if or(crease, and(top, eq(cell, 0))): hard hinge; a; a + 2; a + 4; a + 6",
        "if and(top, eq(cell, last)): hard hinge; b; b + 2; b + 4; b + 6"
    ], count=cells["both"], map="given", edges="named", links={"texture points": valve_map}, width=520)
    # The rim wall: around along the rim, down from its upper edge.
    rim = shape.formula_points((x + 2000, y + 1800), {"size": given["size"], **form.take("rise_3"), **last}, [
        *kinds, "p.x; high * rise_3; p.y - 0.46 * size", "p.x; select(ear, high * rise_3, 0); p.y - 0.46 * size"], over=rays, width=520)
    rim_map = shape.formula_points((x + 2000, y + 2200), {**form.take("rise_3"), **last}, [
        *kinds,
        f"s = s + select(eq(i, 0), 0, {hypotenuse('p.x - before_x', 'p.y - before_y')})",
        "before_x = p.x",
        "before_y = p.y",
        "s; 0; 0",
        "s; select(ear, 0, high * rise_3); 0"
    ], over=rays, width=520)
    wall = shape.faces((x + 2760, y + 1100), rim, {}, [
        "a = 2 * i",
        "if eq(i, 0): 0; 3; 2",
        "if gt(i, 0): a; a + 1; select(eq(i, n - 1), a + 2, a + 3)",
        "if and(gt(i, 0), lt(i, n - 1)): a; a + 3; a + 2",
        "hard a; a + 2"
    ], count=counts["columns"], map="given", edges="named", links={"texture points": rim_map}, width=520)
    return shape.weld((x + 3340, y), sides, wall, edges="named")


def widest(rises):
    """The widest of the four cells between two rays, each apart by its quarters of `apart` and by a rise."""
    cells = [hypotenuse(f"{k + 1} / 4 * apart", rise) for k, rise in enumerate(rises)]
    return f"max(max({cells[0]}, {cells[1]}), max({cells[2]}, {cells[3]}))"


def starfish_parts(shape, position, draws, given, counts, arms):
    """Four rings of four points to an arm, the notch before it, a shoulder, the tip and a shoulder, closed by facets that cross no arm. Then
    the knobs along the ridges and the one on the crown."""
    x, y = position
    form = shape.formulas((x, y), {**given, "arms": ("int", arms)}, [
        "disc = 0.5 * size * (0.2 + 0.012 * arms)",
        f"phase = {draws.turn(0)}",
        "sector = 2 * pi / arms",
        "ridge = 0.105 * size",
        "crown = 0.14 * size",
        "half = 0.6 * disc * sin(sector / 2)",
        "int arm_points = 4 * arms"
    ])

    def arm(index):
        return [
            f"int first = 1 + 4 * {index}",
            f"angle = phase + sector * {index} + 0.12 * sector * {draws.signed('first')}",
            f"reach = 0.5 * size * {draws.between('first + 1', 0.82, 1.0)}",
            f"turned = angle + 0.35 * {draws.signed('first + 2')}",
            f"lift = 0.03 * size * {draws.unit('first + 3')}"
        ]

    rings = shape.formula_points((x + 560, y), {**given, **form.take("disc", "phase", "sector", "half")}, [
        *(f"{name} = {pick('i', values)}" for name, values in STARFISH_RINGS.items()),
        "arm = floor(j / 4)",
        "corner = j % 4",
        *arm("arm"),
        "between = phase + sector * (arm - 0.5)",
        # A shoulder lies across the middle of the arm, the tip on from it.
        "aside = select(eq(corner, 1), -half, half) * shoulder",
        "on = 0.5 * reach * tip",
        "vec3 flank = 0.5 * reach * cos(angle) - aside * sin(angle); level * size; -0.5 * reach * sin(angle) - aside * cos(angle)",
        "vec3 end = 0.5 * reach * cos(angle) + on * cos(turned); 0.55 * level * size + select(eq(i, 0), 0, lift); -0.5 * reach * sin(angle) - on * sin(turned)",
        "vec3 dent = notch * disc * cos(between); select(eq(i, 3), 1.25, 1) * level * size; -notch * disc * sin(between)",
        "; ".join(f"select(eq(corner, 0), dent.{axis}, select(eq(corner, 2), end.{axis}, flank.{axis}))" for axis in "xyz")
    ], count=counts["star_rings"], around=counts["arm_points"], width=700)
    flanks = shape.part_node("loft", (x + 1960, y), {"points": rings, "ring points": counts["arm_points"]}, first_end="open", last_end="open", cells="1", along="longest_cell", slot=1)
    # With the middles of the underside and of the upper side.
    points = shape.formula_points((x + 1340, y + 700), form.take("crown"), ["0; 0; 0", "0; crown; 0"], before=rings, count=1)
    # The upper side seen from above, arm by arm, then the flat underside.
    sides = shape.faces((x + 1960, y + 700), points, {}, [
        "arms = n / 2",
        "ring = 4 * arms",
        "bool top = lt(i, arms)",
        "first = 4 * (i % arms) + select(top, 3 * ring, 0)",
        "next = 4 * ((i + 1) % arms) + select(top, 3 * ring, 0)",
        "if top: projected 4 * ring + 1; first; next",
        "if top: projected first; first + 1; first + 3",
        "if top: projected first; first + 3; next",
        "if top: projected first + 1; first + 2; first + 3",
        "if not(top): 4 * ring; next; first",
        "if not(top): first; first + 3; first + 1",
        "if not(top): first; next; first + 3",
        "if not(top): first + 1; first + 3; first + 2"
    ], count=counts["around"], edges="named", slot=1)
    body = shape.weld((x + 2460, y), flanks, sides, edges="named")

    # A knob is a small pyramid standing in the ridge; its outline starts at the corner nearest to the back.
    with shape.for_each((x + 2460, y + 700), "Knobs", "extrusion", counts["knobs"], **given, arms=("int", arms), **form.take("phase", "sector", "ridge", "crown")) as each:
        knob = each.formulas([
            "arm = floor(i / 3)",
            "place = select(eq(i, 3 * arms), 3, i % 3)",
            *arm("min(arm, arms - 1)"),
            f"out = {pick('place', (0.24, 0.5, 0.5, 0))} * reach",
            "on = select(eq(place, 2), 0.2 * reach, 0)",
            f"height = {pick('place', ('1.12 * ridge', 'ridge', '0.8 * ridge + 0.5 * lift', 'crown'))}",
            "x = out * cos(angle) + on * cos(turned)",
            "z = -out * sin(angle) - on * sin(turned)",
            "thick = 0.016 * size",
            "low = height - 1.2 * thick",
            "high = height + 1.5 * thick",
            f"turn = {draws.turn('1 + 4 * arms + i')}"
        ], width=560, i=("int", each.i))
        outline = shape.formula_profile((1000, 0), knob.take("x", "z", "thick", "turn"), [
            "angle = turn + pi / 2 * (1 - round(2 * turn / pi) - i)", "x + thick * cos(angle); z - thick * sin(angle)"], count=4)
        shape.part_node("extrusion", (1560, 0), {"outline": outline, "front": knob["low"], "back": knob["high"], "point 1": knob["x"], "point 2": knob["z"]}, node=each.part, axis="y", end="point")
        shape.placed[each.output] = (1940, 0)
    return body, each.node


BLOCKY_FORMS = ["cube", "tiers", "cluster"]


def turned_box(shape, x, y, origin, direction, low, high, node=None, **parameters):
    """A box in a frame at the origin, turned about the upright."""
    frame = shape.part_node("frame", (x, y), {"direction": direction, **({"origin": origin} if origin is not None else {})}, form=1)
    return shape.box((x + 340, y), low, high, node=node, frame=frame, **parameters)


def author_blocky_tree(editor):
    draws = Stream("blocky tree")
    shape = Shape_author(editor, "Blocky Tree", part="box")
    shape.image_zoom = 0.6
    form = shape.choice((0, 0), "form", "A cube with smaller ones, tiers, or cubes on branches", BLOCKY_FORMS)
    trunk_height = shape.length((0, 420), "trunk_height", "Height of the trunk under the canopy", 0.6, (0.3, 8.0), (0.4, 0.8, 0.05), scale="wall_heights", by_default=True)
    canopy = shape.length((0, 840), "canopy_size", "Width of the canopy", 2.0, (0.5, 8.0), (1.5, 3.0, 0.25), by_default=True)
    blocks = shape.seeded_int((0, 1260), "blocks", "Canopy blocks", 3, (1, 4), (1, 4), by_default=True)
    seed = shape.seed((-300, 0))

    # The draws: 0 the turn, 1 and 2 the root block, then those of the canopy.
    sizes = shape.formulas((400, 0), {"seed": ("int", seed), "low": trunk_height, "canopy": canopy}, [
        "trunk = min(max(0.13 * canopy, 0.1), 0.25 * low)",
        "root = min(0.14 * low, 1.2 * trunk)",
        f"turn = 0.2 * {draws.signed(0)}",
        "vec3 facing = cos(turn); 0; -sin(turn)",
        "foot = 1.5 * trunk",
        "foot_back = -foot",
        "vec3 above = 0; root / 2; 0",
        "back = -trunk",
        "top = low + canopy / 4 - root / 2",
        f"toward = turn + pi / 2 * {draws.whole(1, 4)}",
        "vec3 side = foot * cos(toward); 0; -foot * sin(toward)",
        "vec3 side_facing = cos(turn + 0.3); 0; -sin(turn + 0.3)",
        f"knee = trunk * {draws.between(2, 0.5, 0.7)}",
        "knee_back = -knee",
        "knee_high = 0.7 * root"
    ])
    foot = turned_box(shape, 1000, -900, None, sizes["facing"], (sizes["foot_back"], 0.0, sizes["foot_back"]), (sizes["foot"], sizes["root"], sizes["foot"]), node=shape.part)
    trunk = turned_box(shape, 1000, -500, sizes["above"], sizes["facing"], (sizes["back"], 0.0, sizes["back"]), (sizes["trunk"], sizes["top"], sizes["trunk"]), map_mode="along", map_axis="y")
    knee = turned_box(shape, 1000, -100, sizes["side"], sizes["side_facing"], (sizes["knee_back"], 0.0, sizes["knee_back"]), (sizes["knee"], sizes["knee_high"], sizes["knee"]))

    with shape.for_each((1900, 0), "Blocks", "switch_part", blocks, form=("int", form), seed=("int", seed), canopy=canopy, low=trunk_height, **sizes.take("turn", "trunk")) as each:
        place = each.formulas([
            "bool first = eq(i, 0)",
            "bool on_beam = and(eq(form, 2), not(first))",
            "int phase_draw = max(i - 1, 0)",
            # A block of the cluster but the first stands on a beam from the trunk.
            "int own = 15 + 16 * phase_draw",
            f"beam_half = canopy * {draws.between('own', 0.17, 0.23)}",
            f"beam_angle = {draws.turn(14)} + 2 * pi * i / max(blocks - 1, 1) + 0.35 * {draws.signed('own + 1')}",
            f"beam_reach = canopy / 2 - beam_half + 0.1 * canopy * {draws.unit('own + 2')}",
            f"beam_low = low * {draws.between('own + 3', 0.5, 0.85)}",
            # A cube on the trunk and smaller ones around it, each higher than the one before; the lowest hangs under its foot, but stays off
            # the ground.
            "main = canopy * select(and(eq(form, 0), eq(blocks, 1)), 0.5, 0.3)",
            "int cube = 15 + 14 * phase_draw",
            f"cube_half = main * (0.78 - 0.08 * i) * {draws.between('cube', 0.9, 1.05)}",
            f"cube_angle = {draws.turn(14)} + 2 * pi * i / 3 + 0.3 * {draws.signed('cube + 1')}",
            f"cube_low = low + max(2 * main * (0.3 * (i - 1) - 0.12 + 0.06 * {draws.signed('cube + 2')}), -0.5 * low)",
            f"first_yaw = turn + 0.22 * {draws.signed(3)}",
            # Slabs on one another, each smaller than the one below and turned against it.
            "int slab = 3 + 13 * i",
            "tier = canopy * (0.45 + 0.2 * blocks) / blocks",
            f"half = {pick('form', ('select(first, main, cube_half)', '0.5 * canopy * (1 - 0.21 * i) * select(eq(blocks, 1), 0.8, 1)', 'select(first, main, beam_half)'))}",
            "high = select(eq(form, 1), tier * select(first, 1, 1.12), 2 * half)",
            "yaw = " + pick("form", (
                f"first_yaw + select(first, 0, 0.5 * {draws.signed('cube + 3')})", f"turn + select(eq(i % 2, 0), 1, -1) * {draws.between('slab', 0.08, 0.22)}",
                f"select(first, first_yaw, beam_angle + 0.22 * {draws.signed('own + 4')})")),
            f"reach = {pick('form', ('select(first, 0, 1.15 * main)', '0.06 * canopy * ' + draws.unit('slab + 1'), 'select(first, 0, beam_reach)'))}",
            f"heading = {pick('form', ('cube_angle', draws.turn('slab + 2'), 'beam_angle'))}",
            "x = reach * cos(heading)",
            f"y = {pick('form', ('select(first, low, cube_low)', 'low + tier * i - select(first, 0, 0.12 * tier)', 'select(first, low, beam_low)'))}",
            "z = -reach * sin(heading)",
            "int block_draw = select(eq(form, 1), slab + 3, select(first, 4, select(eq(form, 0), cube + 4, own + 5)))"
        ], width=700, i=("int", each.i), blocks=("int", each.n), form=("int", each.inputs["form"]))

        beam = each.formulas([
            f"vec3 root = trunk / 2 * cos(beam_angle); beam_low * {draws.between('own + 15', 0.55, 0.75)}; -trunk / 2 * sin(beam_angle)",
            "vec3 tip = x; y + 0.6 * half; z",
            "vec3 way = tip.x - root.x; tip.y - root.y; tip.z - root.z",
            "long = sqrt(way.x ^ 2 + way.y ^ 2 + way.z ^ 2)",
            "wide = 0.55 * trunk",
            "back = -wide"
        ], width=560, position=(1880, 2000), **place.take("beam_angle", "beam_low", "half", "x", "y", "z", own="int"))

        # The block, a lighter one on its top toward one side, and two buds half in it, on two faces next to one another.
        def bud(n):
            draw = f"block_draw + {4 + 3 * n}"
            return [
                f"int face_{n} = (face + {n}) % 4",
                f"bud_{n} = least * {draws.between(draw, 0.3, 0.45)}",
                f"on_{n} = select(lt(face_{n}, 2), 1, -1) * half",
                f"along_{n} = 0.55 * {draws.signed(f'block_draw + {5 + 3 * n}')} * half",
                f"right_{n} = select(eq(face_{n} % 2, 0), on_{n}, along_{n})",
                f"front_{n} = select(eq(face_{n} % 2, 0), along_{n}, on_{n})",
                f"vec3 bud_at_{n} = x + right_{n} * c + front_{n} * s; y + {draws.between(f'block_draw + {6 + 3 * n}', 0.1, 0.85)} * (high - 2 * bud_{n}); z - right_{n} * s + front_{n} * c",
                f"bud_back_{n} = -bud_{n}",
                f"bud_high_{n} = 2 * bud_{n}"
            ]

        block = shape.formulas((1140, 0), {"seed": ("int", each.inputs["seed"]), **place.take("half", "high", "yaw", "x", "y", "z", block_draw="int")}, [
            "c = cos(yaw)",
            "s = sin(yaw)",
            "vec3 facing = c; 0; -s",
            "vec3 foot = x; y; z",
            "back = -half",
            "least = min(half, high / 2)",
            f"top_half = half * {draws.between('block_draw', 0.42, 0.6)}",
            "top_back = -top_half",
            f"toward = pi / 2 * {draws.whole('block_draw + 1', 4)}",
            f"lift = least * {draws.between('block_draw + 2', 0.3, 0.5)}",
            "top_high = 1.3 * lift",
            "vec3 top_at = x + 0.3 * half * (cos(toward) * c + sin(toward) * s); y + high - 0.3 * lift; z + 0.3 * half * (sin(toward) * c - cos(toward) * s)",
            f"int face = {draws.whole('block_draw + 3', 4)}",
            *bud(0),
            *bud(1)
        ], width=620)
        boxes = [
            turned_box(shape, 1880, 0, block["foot"], block["facing"], (block["back"], 0.0, block["back"]), (place["half"], place["high"], place["half"]), slot=1),
            turned_box(shape, 1880, 460, block["top_at"], block["facing"], (block["top_back"], 0.0, block["top_back"]), (block["top_half"], block["top_high"], block["top_half"]), slot=2),
            *(turned_box(shape, 1880, 920 + 460 * n, block[f"bud_at_{n}"], block["facing"], (block[f"bud_back_{n}"], 0.0, block[f"bud_back_{n}"]),
                         (block[f"bud_{n}"], block[f"bud_high_{n}"], block[f"bud_{n}"]), slot=1) for n in range(2))
        ]
        # It flutters from its foot, where its trunk or beam holds it, up to its top, and follows the tip of its beam.
        leaves = shape.part_node("leaf_coordinate", (2640, 0), {"attachment": block["foot"]}, measure="height")
        for box in boxes:
            shape.link(box, leaves, "part")
        phase = shape.part_node("random", (2640, 500), {"seed": each.inputs["seed"], "index": place["phase_draw"]}, stream="wind")
        carried = shape.part_node("wind_branch", (3000, 300), {"part": leaves, "root": beam["root"], "tip": beam["tip"], "phase": phase}, weights="one")
        frame = shape.part_node("frame", (2520, 2000), {"origin": beam["root"], "direction": beam["way"]}, form=6)
        wood = shape.box((2640, 1000), (0.0, beam["back"], beam["back"]), (beam["long"], beam["wide"], beam["wide"]), frame=frame, map_mode="along", map_axis="x")
        held = shape.part_node("wind_branch", (3000, 1000), {"part": wood, "root": beam["root"], "tip": beam["tip"], "phase": phase}, weights="ends")
        shape.part_node("switch_part", (3360, 0), {"index": place["on_beam"], "option 0": leaves}, node=each.part)
        shape.join_option(each.part, 1, carried, held)
        shape.placed[each.output] = (3700, 0)
    shape.shape_output(
        (2800, 0), (2400, 0), foot,
        id="nature.blocky_tree", kit="nature", display_name="Blocky tree",
        description="Tree of boxes at its origin: a square trunk on a root block under one to four canopy blocks, each a little "
                    "turned, with a lighter block on its top (slot shoot) and small blocks standing out of its sides. Cube: a "
                    "cube on the trunk and smaller ones around it. Tiers: slabs on one another, each smaller than the one below. "
                    "Cluster: a cube on the trunk and one on a branch for each further block.",
        tags=["obstacle", "decoration", "tree", "size:2x2x4"], material_slots=["bark", "foliage", "shoot"], default_shading="faceted", collision="triangle_mesh",
        foliage_radius=1.5, wind={**wind(0.12, "0.2", 0.3, 0.15), "level1_c4_share": WIND_TAPER["0.2"]}
    )
    shape.show_parts(trunk, knee, each.node)
    shape.from_base_handle(trunk_height, "+y")
    for name in ("+x", "-x"):
        shape.handle(canopy, name, "proportional", at=(0.5, 0.75, 0.5))
    return shape


AUTHORS = {
    "nature.blocky_tree": author_blocky_tree, "nature.log": author_log, "nature.shell": author_shell,
    "nature.basalt_columns": author_basalt_columns, "nature.boulder_cluster": author_boulder_cluster, "nature.bush": author_bush, "nature.cliff": author_cliff, "nature.dune": author_dune,
    "nature.ground_patch": author_ground_patch, "nature.hill": author_hill, "nature.land_mass": author_land_mass, "nature.rock": author_rock, "nature.rock_arch": author_rock_arch,
    "nature.rock_spire": author_rock_spire, "nature.shore": author_shore, "nature.stepping_stone": author_stepping_stone, "nature.tree": author_tree, "nature.water": author_water
}
