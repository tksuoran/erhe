"""Kit basic."""

from .common import ALL_SIDES, CLEAR_WIDTH, FACE_HANDLES, SIDES, Shape_author, box_connectors, box_part


def author_block(editor):
    shape = Shape_author(editor, "Block")
    lengths = [shape.length((0, y), name, f"Size along {axis}", 1.0, (0.05, 64.0), (0.5, 3.0, 0.25))
               for name, axis, y in (("width", "X", -130), ("height", "Y", 260), ("depth", "Z", 760))]
    shape.reaches = box_part(shape, *lengths)
    shape.shape_output(
        (1280, -130), (960, -130), shape.part,
        id="basic.block", kit="basic", display_name="Block",
        description="Box with its origin at the center of its base; tiles on the module grid.",
        tags=["obstacle", "walkable", "tiles", "size:1x1x1"], material_slots=["stone"], collision="box",
        mirror_planes=["x", "z"], seam_sides=ALL_SIDES
    )
    box_connectors(shape, [("base", "-y", {}), ("top", "+y", {}), ("front", "+z", {}), ("back", "-z", {}), ("left", "-x", {}), ("right", "+x", {})])
    for side, span in FACE_HANDLES:
        shape.handle(lengths["xyz".index(side[1])], side, span)
    return shape


def author_floor_slab(editor):
    shape = Shape_author(editor, "Floor slab")
    width = shape.length((0, -130), "width", "Size along X", 2.0, (0.1, 64.0), (1.0, 4.0, 0.5))
    depth = shape.length((0, 760), "depth", "Size along Z", 2.0, (0.1, 64.0), (1.0, 4.0, 0.5))
    thickness = shape.length((0, 260), "thickness", "Size along Y", 0.2, (0.01, 4.0), (0.1, 0.4, 0.05), scale="meters")
    shape.reaches = box_part(shape, width, thickness, depth)
    shape.shape_output(
        (1280, -130), (960, -130), shape.part,
        id="basic.floor_slab", kit="basic", display_name="Floor slab",
        description="Flat slab with its origin at the center of its base; its top is the walking surface.",
        tags=["walkable", "floor", "tiles", "size:2x2"], material_slots=["floor"], collision="box",
        mirror_planes=["x", "z"], seam_sides=ALL_SIDES
    )
    connectors = box_connectors(shape, [("base", "-y", {}), ("top", "+y", {}), ("front", "+z", {}), ("back", "-z", {}), ("left", "-x", {}), ("right", "+x", {})])
    for name in ("front", "back", "left", "right"):  # at the edge of the walking surface
        shape.link(thickness, connectors[name], "y")
    for side, span in FACE_HANDLES:
        shape.handle({"x": width, "y": thickness, "z": depth}[side[1]], side, span)
    narrow = shape.add("math", (320, 1080), operation=5)  # minimum
    shape.link(width, narrow, "A")
    shape.link(depth, narrow, "B")
    shape.check((960, 1080), "walkability", "less", "'width' {a} m is narrower than the agent's {b} m", narrow, (shape.add("agent", (320, 1240)), CLEAR_WIDTH))
    return shape


def author_cylinder(editor):
    shape = Shape_author(editor, "Cylinder", part="prism")
    shape.image_zoom = 1.0
    radius = shape.length((0, 0), "radius", "Radius", 0.5, (0.025, 32.0), (0.25, 1.5, 0.05))
    height = shape.length((0, 430), "height", "Size along Y", 1.0, (0.05, 64.0), (0.5, 3.0, 0.25))
    segments = shape.input((0, 170), name="segments", type="int", default=16, min=3, max=64, unit="count", description="Sides around the axis")
    shape.seed((-300, 0))
    for source, pin in ((radius, "radius"), (height, "high y"), (segments, "segments")):
        shape.link(source, shape.part, pin)
    shape.placed[shape.part] = (320, 0)
    shape.shape_output(
        (960, 0), (640, 0), shape.part,
        id="basic.cylinder", kit="basic", display_name="Cylinder",
        description="Upright cylinder around Y with its origin at the center of its base.",
        tags=["obstacle", "walkable", "size:1x1x1"], material_slots=["stone"], hard_edge_angle=50.0, default_shading="smooth",
        mirror_planes=["z"]
    )
    shape.connector((320, 380), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((320, 590), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", height))
    shape.detail_count(segments, least=6)
    # The radius across the top cap from the axis to the rim on +X.
    shape.handle(radius, "+x", "from_base", kind="line", at=(0.5, 1.0, 0.5))
    shape.handle(height, "+y", "from_base")
    return shape


def climb_connectors(shape, at):
    """"bottom" at the front edge of the base, "top" at the back edge of the top, then "base" (stairs, wedge). at has the vec3 sources "bottom" and "top"."""
    shape.connector((2000, 420), "bottom", SIDES["+z"], at=("position", at["bottom"]))
    shape.connector((2000, 630), "top", SIDES["-z"], at=("position", at["top"]))
    shape.connector((2000, 840), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))


def author_wedge(editor):
    shape = Shape_author(editor, "Wedge", part="faces")
    run = shape.length((0, 0), "run", "Horizontal length of the slope along Z", 2.0, (0.1, 64.0), (2.0, 4.0, 0.25))
    rise = shape.length((0, 420), "rise", "Height of the high end", 1.0, (0.05, 32.0), (0.25, 1.25, 0.25))
    width = shape.length((0, 840), "width", "Size along X", 1.0, (0.1, 64.0), (1.0, 3.0, 0.25))
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"run": run, "rise": rise, "width": width}, [
        "half_run = run / 2",
        "half_x = width / 2",
        "slope = atan2(rise, run) * 180 / pi",           # degrees
        "vec3 bottom = 0; 0; half_run",
        "vec3 top = 0; rise; -half_run"
    ], width=380)
    # The two feet, the two points of the base's back edge and the two of the top's.
    points = shape.formula_points((900, 0), {**sizes.take("half_run", "half_x"), "rise": rise}, [
        "-half_x; 0; half_run",
        "half_x; 0; half_run",
        "-half_x; 0; -half_run",
        "half_x; 0; -half_run",
        "-half_x; rise; -half_run",
        "half_x; rise; -half_run"
    ], width=300)
    wedge = shape.faces((1300, 0), points, {}, [
        "0; 1; 5; 4",   # slope
        "0; 2; 3; 1",   # -y
        "2; 4; 5; 3",   # -z
        "0; 4; 2",      # -x
        "1; 3; 5"       # +x
    ], node=shape.part, map="planar")

    shape.shape_output(
        (2800, 0), (2450, 0), wedge,
        id="basic.wedge", kit="basic", display_name="Wedge / slope",
        description="Ramp rising toward -Z from its front edge at +Z; origin at the center of its base.",
        tags=["walkable", "slope", "size:1x1x2"], material_slots=["stone"], mirror_planes=["x"], seam_sides=["-y", "-z"]
    )
    climb_connectors(shape, sizes)
    agent = shape.add("agent", (340, 1300))
    shape.check((1300, 900), "walkability", "greater", "slope {a:2} degrees is steeper than the agent's {b:2} degrees", sizes["slope"], (agent, "max slope"))
    shape.check((1300, 1200), "walkability", "less", "'width' {a} m is narrower than the agent's {b} m", width, (agent, CLEAR_WIDTH))
    for side in ("+x", "-x"):
        shape.handle(width, side)
    shape.handle(rise, "+y", "from_base", at=(0.5, 0.5, 0.06))  # on the high end
    for side in ("+z", "-z"):
        shape.handle(run, side, at=(0.5, 0.05, 0.5))           # on the low end's edge
    return shape


def author_stairs(editor):
    shape = Shape_author(editor, "Stairs", part="faces")
    shape.image_zoom = 0.4
    rise = shape.length((0, 0), "rise", "Total height climbed", 1.0, (0.1, 16.0), (0.25, 1.5, 0.05), scale="wall_heights")
    width = shape.length((0, 420), "width", "Size along X", 1.0, (0.3, 32.0), (1.0, 3.0, 0.25))
    limit = shape.input((0, 840), name="step_rise_limit", type="float", default=0.2, description="Highest allowed single step", unit="m",
                        min=0.05, max=1.0, default_scale="meters")
    shape.seed((-300, 0))

    sizes = shape.formulas((340, 0), {"rise": rise, "width": width, "limit": limit}, [
        # single(): a count from a length
        "int steps = max(1, ceil(single(single(rise / limit) - single(1e-4))))",
        "step_rise = rise / steps",
        "tread = 1.5 * step_rise",
        "run = tread * steps",
        "slope = atan2(step_rise, tread) * 180 / pi",    # degrees
        "int columns = 2 * (steps + 1)",                 # of the two sides
        "int cells = 7 * steps + 1",                     # risers and treads, the bottom, the back, the two side walls
        "int corners = 3 * steps + 1",                   # the points of a side
        "half_x = width / 2",
        "half_run = run / 2",
        "vec3 bottom = 0; 0; half_run",
        "vec3 top = 0; rise; -half_run"
    ], width=540)
    # A side's points from the front, column by column: the foot on the ground, the foot of the riser (the first is the ground's) and its
    # top. The left side, then the right.
    column = [
        "int col = i % (steps + 1)",
        "bool left = lt(i, steps + 1)"
    ]
    points = shape.formula_points((1000, 0), {**sizes.take("half_x", "half_run", "run", steps="int"), "rise": rise}, column + [
        "x = select(left, -half_x, half_x)",
        "z = half_run - run * col / steps",
        "x; 0; z",
        "if gt(col, 0): x; rise * col / steps; z",
        "if lt(col, steps): x; rise * (col + 1) / steps; z"
    ], count=sizes["columns"], width=460)
    # The bottom's coordinates, run along the stairs: s from the front, t from the +X side.
    lengths = shape.formula_points((1000, 620), {**sizes.take("run", steps="int"), "width": width}, column + [
        "s = run * col / steps",
        "t = left * width",
        "s; t; 0",
        "if gt(col, 0): s; t; 0",
        "if lt(col, steps): s; t; 0"
    ], count=sizes["columns"], width=460)
    body = shape.faces((1700, 0), points, sizes.take(steps="int", corners="int"), [
        # The facets are few enough rows for 128 steps: the faces node takes 4096 for its count times its rows.
        # The riser's foot (r) and nose of a column k on the left; those of the right side are corners further.
        "int k = floor(i / 2)",
        "int r = 3 * k",
        "int nose = 3 * k + 1",
        "bool stair = lt(i, 2 * steps)",
        "bool riser = and(stair, eq(i % 2, 0))",
        "int under = i - 2 * steps",                     # the bottom's cell
        "bool bottom = and(ge(under, 0), lt(under, steps))",
        "int front = max(3 * under - 1, 0)",             # the point of the ground at its front
        "int behind = 3 * under + 2",
        # The side walls, the left one and then the right: a quad below each step and the triangle of the step above it.
        "int side = i - 3 * steps - 1",
        "int wall = ge(side, 2 * steps)",
        "int cell = side - 2 * steps * wall",
        "int col = floor(cell / 2)",
        "int o = wall * corners",
        "int bn = max(3 * col - 1, 0) + o",
        "int bm = 3 * col + 2 + o",
        "int rn = select(eq(col, 0), 1, 3 * col) + o",       # the upper point at the front of a column
        "int rm = 3 * col + 3 + o",
        "bool quad = and(ge(side, 0), eq(cell % 2, 0))",
        "bool tri = and(ge(side, 0), and(eq(cell % 2, 1), gt(col, 0)))",
        # A riser, a tread or a side quad.
        "int a = select(stair, select(riser, r, nose), bn)",
        "int b = select(stair, select(riser, r, nose) + corners, select(wall, bm, rn))",
        "int c = select(stair, select(riser, nose, r + 3) + corners, rm)",
        "int d = select(stair, select(riser, nose, r + 3), select(wall, rn, bm))",
        "if stair + quad: a; b; c; d",
        "if bottom: given front; behind; behind + corners; front + corners",
        "if eq(under, steps): first_edge 3 * steps - 1; 3 * steps; 3 * steps + corners; 3 * steps - 1 + corners",
        "if tri: 3 * col + o; 3 * col + o + select(wall, 3, 1); 3 * col + o + select(wall, 1, 3)"
    ], node=shape.part, count=sizes["cells"], width=620, map="planar", links={"texture points": lengths})

    shape.shape_output(
        (3300, 0), (2950, 0), body,
        id="basic.stairs", kit="basic", display_name="Straight stairs",
        description="Straight run of equal steps rising toward -Z from the front edge at +Z; the step count is the least that keeps each "
                    "step within the step rise limit and the tread depth is 1.5 times the step rise.",
        tags=["walkable", "stairs", "size:1xNx1"], material_slots=["stone"], collision="triangle_mesh", mirror_planes=["x"], seam_sides=["-y", "-z"]
    )
    climb_connectors(shape, sizes)
    shape.check((2450, 1300), "combination", "greater", "'rise' {c} m over 'step_rise_limit' {d} m makes {a:0} steps, more than {b:0}",
                sizes["steps"], 128.0, rise, limit)
    agent = shape.add("agent", (340, 1500))
    shape.check((2450, 1600), "walkability", "greater", "step rise {a} m is higher than the agent's climb {b} m", sizes["step_rise"], (agent, "max climb"))
    shape.check((2450, 1900), "walkability", "greater", "slope {a:2} degrees is steeper than the agent's {b:2} degrees", sizes["slope"], (agent, "max slope"))
    shape.check((2450, 2200), "walkability", "less", "'width' {a} m is narrower than the agent's {b} m", width, (agent, CLEAR_WIDTH))
    for side in ("+x", "-x"):
        shape.handle(width, side)
    shape.handle(rise, "+y", "from_base", at=(0.5, 0.5, 0.05))  # on the top step
    return shape


AUTHORS = {"basic.block": author_block, "basic.floor_slab": author_floor_slab, "basic.cylinder": author_cylinder, "basic.stairs": author_stairs,
    "basic.wedge": author_wedge}
