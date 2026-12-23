"""Kit traversal."""

from .common import SIDES, Shape_author


def author_ladder(editor):
    shape = Shape_author(editor, "Ladder")
    shape.image_zoom = 0.6
    height = shape.length((0, 0), "height", "Size along Y", 1.0, (0.5, 12.0), (0.75, 1.25, 0.05), scale="wall_heights")
    width = shape.length((0, 1050), "width", "Size along X", 0.5, (0.3, 1.5), (0.4, 0.6, 0.05))
    spacing = shape.input((0, 160), name="rung_spacing", type="float", default=0.3, description="The most from a rung to the next", unit="m", min=0.15, max=0.5)
    lean = shape.input((0, 420), name="lean", type="float", default=10.0, description="How far the ladder leans toward -Z from upright",
                       unit="degrees", min=0.0, max=20.0, derive={"min": 0.0, "max": 20.0, "step": 5.0})
    shape.seed((-300, 0))

    # Equal steps from the ground to the top, each at most the spacing; the rungs are one less.
    rungs = shape.expression((320, 80), "ceil(a / b - 0.0001) - 1", height, spacing)
    rise = shape.expression((640, 80), "a / (b + 1)", height, rungs)
    count = shape.add("integer", (640, -20))
    shape.link(rungs, count, "value")
    # How far a point goes along Z per meter up.
    lean_z = shape.expression((320, 420), "-tan(rad(a))", lean)
    step = shape.add("vector", (1280, 80))
    shape.link(rise, step, "y")
    shape.link(shape.expression((960, 160), "a * b", rise, lean_z), step, "z")
    place = shape.add("frame", (1600, 80))
    shape.link(step, place, "origin")

    leaning = shape.add("frame", (640, 420), form=2)
    shape.link(lean_z, leaning, "lean z")
    rail = shape.expression((320, 1050), "clamp(0.09 * a, 0.025, 0.06)", width)
    left, right = shape.times((640, 640), width, -0.5), shape.times((640, 1160), width, 0.5)
    back, front = shape.times((640, 900), rail, -0.8), shape.times((640, 1030), rail, 0.8)
    rails = [shape.part, shape.add("box", (1280, 960))]
    for box, low_x, high_x in ((rails[0], left, shape.expression((960, 640), "a + b", left, rail)), (rails[1], shape.expression((960, 1110), "a - b", right, rail), right)):
        shape.set(box, map_mode="along", map_axis="y")
        for source, pin in ((leaning, "frame"), (low_x, "low x"), (back, "low z"), (high_x, "high x"), (height, "high y"), (front, "high z")):
            shape.link(source, box, pin)

    # A rung ends in the middle of the rails. One map runs over all of them, so that their textures differ.
    rung = shape.expression((640, 1420), "clamp(0.06 * a, 0.018, 0.035)", width)
    reach = shape.expression((960, 1340), "0.5 * (a - b)", width, rail)
    member = shape.add("box", (1600, 1340), map_mode="along", map_axis="x", map_space="piece")
    shape.link(place, member, "frame")
    for i, (source, factor, pin) in enumerate(((reach, -1.0, "low x"), (rung, -0.5, "low y"), (rung, -0.6, "low z"), (rung, 0.5, "high y"), (rung, 0.6, "high z"))):
        shape.link(shape.times((1280, 1520 + 130 * i), source, factor), member, pin)
    shape.link(reach, member, "high x")
    repeat = shape.add("repeat_part", (1920, -20))
    for source, pin in ((member, "in"), (count, "count"), (place, "step")):
        shape.link(source, repeat, pin)

    output = shape.shape_output(
        (2560, -20), (2240, 1204), shape.part,
        id="traversal.ladder", kit="traversal", display_name="Ladder",
        description="Ladder standing on its origin: two rails with level feet and tops, and rungs in equal steps of at most "
                    "the rung spacing. It stands upright or leans toward -Z, its top connector on the rails' tops facing -Z.",
        tags=["traversal", "ladder", "climb", "size:0.5x3"], material_slots=["wood"], collision="triangle_mesh", mirror_planes=["x"]
    )
    for source in (rails[1], repeat):
        shape.link(source, output, "mesh")
        shape.link(source, shape.mesh, "part")
    shape.placed.update({shape.part: (1280, 420), shape.mesh: (2560, 510), shape.mesh_output: (2880, 420)})
    shape.set(shape.mesh_output, name="mesh")
    shape.connector((2240, 720), "bottom", SIDES["-y"], up=(0.0, 0.0, 1.0))
    top = shape.connector((2240, 930), "top", SIDES["-z"], at=("y", height))
    shape.link(shape.expression((1920, 930), "a * b", height, lean_z), top, "z")
    shape.handle(width, "+x")
    shape.handle(width, "-x")
    shape.handle(height, "+y", "from_base", at=(0.05, 0.5, 0.05))
    return shape


AUTHORS = {"traversal.ladder": author_ladder}
