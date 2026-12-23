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
    shape.placed.update({shape.part: (320, 0), shape.mesh: (960, 530), shape.mesh_output: (1240, 320)})
    shape.set(shape.mesh, hard_edge_angle=45.0)
    shape.set(shape.mesh_output, name="mesh")
    shape.shape_output(
        (960, 0), (640, 0), shape.part,
        id="basic.cylinder", kit="basic", display_name="Cylinder",
        description="Upright cylinder around Y with its origin at the center of its base.",
        tags=["obstacle", "walkable", "size:1x1x1"], material_slots=["stone"], hard_edge_angle=45.0, default_shading="smooth",
        mirror_planes=["z"]
    )
    shape.connector((320, 380), "base", SIDES["-y"], up=(0.0, 0.0, 1.0))
    shape.connector((320, 590), "top", SIDES["+y"], up=(0.0, 0.0, 1.0), at=("y", height))
    shape.detail_count(segments, least=6)
    # The radius across the top cap from the axis to the rim on +X.
    shape.handle(radius, "+x", "from_base", kind="line", at=(0.5, 1.0, 0.5))
    shape.handle(height, "+y", "from_base")
    return shape


AUTHORS = {"basic.block": author_block, "basic.floor_slab": author_floor_slab, "basic.cylinder": author_cylinder}
