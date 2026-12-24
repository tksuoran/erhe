"""Kit nature."""

from .common import TURN, Shape_author, add, constant, cosine, float_drawn, golden_angle, mul, pick, signed, sine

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


AUTHORS = {"nature.rock": author_rock, "nature.tree": author_tree}
