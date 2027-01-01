"""res/editor/graphs/demo/tags_and_selection.json: the facet tags of a solid, made visible. A region of three sources with edge
names is extruded, its top rim bevelled and a ball cut out of a corner; beside the solid stand its faces by tag, each a mesh of its
own that a selection took, so each has a material. The bottom, which nobody sees, has none."""

from .common import COLUMN, Case, Demo, Demo_author

BAR = (1.6, 0.8)       # the rectangle of the outline, in meters; the circle is at its +x end
ROUND = 0.5            # radius of that circle
CORNER = 0.1           # corner radius of the rectangle
BALL_AT = (-BAR[0] / 2, BAR[1] / 2)   # the corner the ball is cut out of, in x and z
# On the ground: the solid on the left, its faces by tag on the right.
SOLID_AT, PARTS_AT = (-1.55, 0.0, 0.0), (1.05, 0.0, 0.0)
# The faces by tag: (output, tag, material colour, how far `explode` moves them in x and y).
PARTS = (
    ("top",    "top",    [0.16, 0.36, 0.75], (0.0, 2.0)),
    ("bevel",  "bevel",  [0.88, 0.72, 0.12], (0.0, 1.0)),
    ("wall",   "wall",   [0.85, 0.42, 0.10], (-1.0, 0.0)),
    ("round",  "round",  [0.20, 0.55, 0.35], (1.0, 0.0)),
    ("hole",   "hole",   [0.55, 0.30, 0.70], (0.0, 0.0)),
    ("seam",   "seam",   [0.78, 0.14, 0.14], (-1.0, 2.0)),
)
# The canvas: the outline, the solid, its bevel and its cut in a row; below it the faces of each tag, three and three.
COLUMNS = [n * COLUMN for n in range(10)]
PARTS_ROW, ROW = 1340, 340
BLOCKS = (4 * COLUMN, 7 * COLUMN + 120)   # where the two blocks of tags start


def part_group(demo, position):
    """The group Tagged faces: the faces of a mesh that a selection takes, as a mesh at the input `at`. It deletes the faces the
    selection does not take."""
    with demo.group(position, "Tagged faces", "delete_faces") as part:
        mesh = demo.value((0, 0), "mesh", "geometry", None, "The mesh with the tags")
        taken = demo.value((0, 170), "selection", "selection", None, "The faces to keep")
        at = demo.value((2 * COLUMN, 340), "at", "vec3", [0.0, 0.0, 0.0], "Where the faces go")
        others = demo.add("select_combine", (COLUMN, 170), operation="not")
        demo.link(taken, others, "a")
        demo.place(part.first, (2 * COLUMN, 0))
        demo.link(mesh, part.first, "geometry")
        demo.link(others, part.first, "selection")
        moved = demo.add("transform", (3 * COLUMN, 0))
        demo.link(part.first, moved, "in")
        demo.link(at, moved, "translation")
        demo.result((4 * COLUMN, 0), "faces", "geometry", moved)
    return part


def author_tags_and_selection(editor):
    demo = Demo_author(editor, "Tags and selection", first="extrude_region")
    demo.image_zoom = 0.5
    c = COLUMNS
    height  = demo.value((0, 0),    "height",      "float", 0.4,  "Height of the solid", (0.2, 0.8), "m")
    bore    = demo.value((0, 170),  "hole radius", "float", 0.25, "Radius of the hole", (0.1, 0.35), "m")
    bevel   = demo.value((0, 340),  "bevel",       "float", 0.04, "Width of the bevel of the top rim", (0.01, 0.08), "m")
    cut     = demo.value((0, 510),  "cut",         "float", 0.3,  "Radius of the ball that is cut out of a corner", (0.1, 0.5), "m")
    explode = demo.value((0, PARTS_ROW), "explode", "float", 0.06, "How far the faces by tag stand apart", (0.0, 0.5), "m")

    # The outline: each source names its edges, and the sides of the solid have the names.
    bar = demo.add("region_rectangle", (c[1], 0), size_x=BAR[0], size_y=BAR[1], corner_radius=CORNER, edge_name="wall")
    end = demo.add("region_circle", (c[1], 340), radius=ROUND, edge_name="round")
    end_at = demo.add("region_transform", (c[2], 340), x=BAR[0] / 2)
    demo.link(end, end_at, "region")
    both = demo.add("region_boolean", (c[3], 0), operation="union")
    demo.link(bar, both, "a")
    demo.link(end_at, both, "b")
    hole = demo.add("region_circle", (c[1], 780), edge_name="bore")
    demo.link(bore, hole, "radius")
    hole_at = demo.add("region_transform", (c[2], 780), x=BAR[0] / 2)
    demo.link(hole, hole_at, "region")
    outline = demo.add("region_boolean", (c[3], 340), operation="difference")
    demo.link(both, outline, "a")
    demo.link(hole_at, outline, "b")

    # The solid stands: the region is (x, z) about the axis y, which gives its ends the tags top and bottom.
    solid = demo.place(demo.first, (c[4], 0), axis="y", back=0.0)
    demo.link(outline, solid, "region")
    demo.link(height, solid, "front")
    mesh = demo.add("part_to_geometry", (c[5], 0))
    demo.link(solid, mesh, "part")

    # The bevel of the outer top rim: the edges between the top and the sides. Its new faces have the tag bevel. It does not
    # slide, which would follow the edges inside the flat top and leave the bevel uneven.
    top = demo.add("select_tag", (c[5], 330), tag="top")
    side = demo.add("select_tag", (c[5], 460), tag="side")
    rim = demo.add("select_between", (c[5], 590))
    demo.link(top, rim, "a")
    demo.link(side, rim, "b")
    bevelled = demo.add("bevel_edges", (c[6], 0), loop_slide=False)
    for source, pin in ((mesh, "geometry"), (rim, "selection"), (bevel, "width")):
        demo.link(source, bevelled, pin)

    # The cut: a ball, which tag_faces names before the boolean. Its faces in the result have that name and the tag seam.
    reach = demo.formulas((c[3], 1120), {"height": height, "cut": cut}, [
        f"vec3 ball_at = {BALL_AT[0]}; height; {BALL_AT[1]}",
        "vec3 ball_size = cut; cut; cut",
    ], width=420)
    ball = demo.add("mesh_sphere", (c[3], 720))
    ball_moved = demo.add("transform", (c[4], 720))
    for source, pin in ((ball, "in"), (reach["ball_at"], "translation"), (reach["ball_size"], "scale")):
        demo.link(source, ball_moved, pin)
    named = demo.add("tag_faces", (c[6], 560), tag="ball")
    demo.link(ball_moved, named, "geometry")
    cut_out = demo.add("mesh_boolean", (c[7], 0), operation=2)  # difference
    demo.link(bevelled, cut_out, "A")
    demo.link(named, cut_out, "B")

    whole = demo.add("transform", (c[8], 0), translation=[float(value) for value in SOLID_AT])
    demo.link(cut_out, whole, "in")
    measure = demo.add("mesh_measure", (c[8], 330))
    demo.link(cut_out, measure, "geometry")
    demo.result((c[9], 0), "solid", "geometry", whole)

    # The faces of each tag: a select_tag and the group that keeps what it takes, at a place that `explode` moves.
    places = demo.formulas((c[1], PARTS_ROW), {"explode": explode}, [
        f"vec3 {name}_at = {PARTS_AT[0]} + {x} * explode; {y} * explode; {PARTS_AT[2]}" for name, _, _, (x, y) in PARTS
    ], width=520)
    group = part_group(demo, (BLOCKS[0] + COLUMN, PARTS_ROW))
    parts = {}
    for index, (name, tag, _, _) in enumerate(PARTS):
        x, y = BLOCKS[index // 3], PARTS_ROW + (index % 3) * ROW
        taken = demo.add("select_tag", (x, y), tag=tag)
        parts[name] = group.node if index == 0 else demo.instance((x + COLUMN, y), group)
        for source, pin in ((cut_out, "mesh"), (taken, "selection"), (places[f"{name}_at"], "at")):
            demo.link(source, parts[name], pin)
        demo.result((x + 2 * COLUMN + 60, y), name, "geometry", (parts[name], "faces"))

    # After the meshes, in the order of the pins: what the solid measures.
    demo.result((c[9], 330), "solid volume", "float", (measure, "volume"))
    demo.result((c[9], 500), "solid area", "float", (measure, "area"))
    return demo


def faces(area, components=1):
    """The fields of the mesh report of the faces of one tag: an open mesh with that area."""
    return {"closed": False, "component_count": components, "area": area}


WHOLE = {"closed": True, "genus": 1, "component_count": 1, "boundary_edge_count": 0}
AREAS = {"top": faces(1.24898), "bevel": faces(0.27634), "wall": faces(1.08827), "round": faces(0.79625), "hole": faces(0.62807), "seam": faces(0.13641)}


DEMO = Demo(
    author_tags_and_selection,
    materials={"solid": {"base_color": [0.80, 0.80, 0.78]}, **{name: {"base_color": color} for name, _, color, _ in PARTS}},
    eye=[-0.3, 2.5, 4.0], target=[0.0, 0.3, 0.0],
    cases=[
        # The faces by tag and the bottom, 1.51226 m2, are the whole surface: their areas add up to that of the solid.
        Case("defaults", {}, {"solid volume": 0.58771, "solid area": 5.68657}, {"solid": WHOLE, **AREAS}),
        Case("exploded", {"explode": 0.35}, {"solid volume": 0.58771, "solid area": 5.68657}, {"solid": WHOLE, **AREAS}),
        # A ball larger than the height cuts through the bottom, and the wall into two pieces.
        Case("deep cut", {"cut": 0.5, "height": 0.3}, {"solid volume": 0.39959, "solid area": 4.69771},
             {"solid": WHOLE, "wall": faces(0.63327, 2), "seam": faces(0.23334), "top": faces(1.14012)}),
        Case("tall, wide hole", {"height": 0.8, "hole radius": 0.35, "bevel": 0.08, "cut": 0.1}, {"solid volume": 1.04206, "solid area": 8.56138},
             {"solid": WHOLE, "hole": faces(1.75859), "bevel": faces(0.59237), "seam": faces(0.00522)}),
    ])
