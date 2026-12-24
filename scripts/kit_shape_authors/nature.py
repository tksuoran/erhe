"""Kit nature."""

from .common import CLEAR_HEIGHT, CLEAR_WIDTH, SIDES, TURN, Shape_author, Stream, add, constant, cosine, float_drawn, golden_angle, mul, pick, signed, sine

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


AUTHORS = {"nature.basalt_columns": author_basalt_columns, "nature.cliff": author_cliff, "nature.rock_spire": author_rock_spire, "nature.rock_arch": author_rock_arch, "nature.boulder_cluster": author_boulder_cluster, "nature.stepping_stone": author_stepping_stone, "nature.bush": author_bush, "nature.rock": author_rock, "nature.tree": author_tree}
