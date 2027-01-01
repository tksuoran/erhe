"""res/editor/graphs/demo/mesh_report.json: a closed mesh beside an open one, what mesh_measure and mesh_clearance say of them, and
gauges that show the numbers."""

from .common import COLUMN, Case, Demo, Demo_author

PLINTH = 0.05  # metres a column stands at the value 0, as a box has no height 0
THICK = 0.04   # half of the thickness of the clearance rod
POST = 0.6     # metres the rod stands over the meshes while they overlap
# The canvas: the closed mesh in the top row, the open one in the bottom row, and between them what reads both.
SOLID, SOLID_COLUMN, BETWEEN, ROD, CRATE_COLUMN, CRATE = -760, -400, 0, 150, 560, 960
PLACES, MESH, MOVED, MEASURE, GAUGE, JOIN, RESULT = 340, 800, 1240, 1580, 1920, 2260, 2600


def in_place(demo, x, part, at, name):
    """The end of a gauge's group: its part as a mesh, moved to the input `at`, as the output."""
    mesh = demo.add("part_to_geometry", (x, 0))
    demo.link(part, mesh, "part")
    moved = demo.add("transform", (x + COLUMN, 0))
    demo.link(mesh, moved, "in")
    demo.link(at, moved, "translation")
    demo.result((x + 2 * COLUMN, 0), name, "geometry", moved)


def author_mesh_report(editor):
    demo = Demo_author(editor, "Mesh report", first="mesh_box")
    demo.image_zoom = 0.5
    width  = demo.value((0, BETWEEN - 170), "width",  "float", 1.2,  "Size of both meshes along X and Z", (0.2, 3.0), "m")
    height = demo.value((0, BETWEEN),       "height", "float", 0.8,  "Size of both meshes along Y", (0.2, 3.0), "m")
    gap    = demo.value((0, BETWEEN + 170), "gap",    "float", 0.75, "Space between the meshes; at 0 and below they overlap", (-1.0, 4.0), "m")
    lid    = demo.value((0, CRATE + 60),    "lid",    "bool",  False, "Closes the crate: its report turns closed and its column rises")

    places = demo.formulas((PLACES, BETWEEN - 170), {"width": width, "height": height, "gap": gap}, [
        "offset = (gap + width) / 2",
        "beside = offset + width / 2 + 0.5",
        "vec3 solid_at = -offset; height / 2; 0",
        "vec3 solid_column = -beside; 0; 0",
        "vec3 rod_at = -gap / 2; height; 0",
        "vec3 crate_column = beside; 0; 0",
        "vec3 crate_at = offset; 0; 0",
    ], width=330)

    # The closed mesh: a box on the ground, left of the origin.
    solid_box = demo.place(demo.first, (MESH, SOLID), subdivisions=[0, 0, 0])
    for pin in ("x size", "z size"):
        demo.link(width, solid_box, pin)
    demo.link(height, solid_box, "y size")
    solid = demo.add("transform", (MOVED, SOLID))
    demo.link(solid_box, solid, "in")
    demo.link(places["solid_at"], solid, "translation")

    # The open mesh: a crate without its top, right of the origin.
    with demo.group((MESH, CRATE), "Crate", "faces") as crate:
        sizes = {"width": demo.value((0, 0), "width", "float", 1.0, "Size along X and Z", (0.2, 3.0), "m"),
                 "height": demo.value((0, 170), "height", "float", 1.0, "Size along Y", (0.2, 3.0), "m")}
        has_lid = demo.value((COLUMN, 470), "lid", "bool", False, "Adds the top face, which closes the mesh")
        points = demo.formula_points((COLUMN, 0), sizes, [
            "half = width / 2",
            "-half; 0; half",
            "half; 0; half",
            "half; 0; -half",
            "-half; 0; -half",
            "-half; height; half",
            "half; height; half",
            "half; height; -half",
            "-half; height; -half",
        ], width=300)
        demo.faces((2 * COLUMN + 60, 0), points, {"lid": ("bool", has_lid)}, [
            "0; 3; 2; 1",          # bottom
            "0; 1; 5; 4",          # +z
            "1; 2; 6; 5",          # +x
            "2; 3; 7; 6",          # -z
            "3; 0; 4; 7",          # -x
            "if lid: 4; 5; 6; 7",  # top
        ], node=crate.first, width=300)
        mesh = demo.add("part_to_geometry", (3 * COLUMN + 120, 0))
        demo.link(crate.first, mesh, "part")
        demo.result((4 * COLUMN + 120, 0), "crate", "geometry", mesh)
    for name, source in (("width", width), ("height", height), ("lid", lid)):
        demo.link(source, crate.node, name)
    open_mesh = demo.add("transform", (MOVED, CRATE))
    demo.link(crate.node, open_mesh, "in")
    demo.link(places["crate_at"], open_mesh, "translation")

    # What the nodes of this demonstration say of the two.
    solid_measure = demo.add("mesh_measure", (MEASURE, SOLID + 120))
    demo.link(solid, solid_measure, "geometry")
    crate_measure = demo.add("mesh_measure", (MEASURE, CRATE + 120))
    demo.link(open_mesh, crate_measure, "geometry")
    clearance = demo.add("mesh_clearance", (MEASURE, BETWEEN))
    demo.link(solid, clearance, "a")
    demo.link(open_mesh, clearance, "b")

    # A column beside each mesh, as high as its volume.
    with demo.group((GAUGE, SOLID_COLUMN), "Column", "box") as column:
        at = demo.value((3 * COLUMN, 300), "at", "vec3", [0.0, 0.0, 0.0], "Center of the base")
        value = demo.value((0, 0), "value", "float", 1.0, "Height over the plinth", unit="m")
        top = demo.formulas((COLUMN, 0), {"value": value}, [f"top = {PLINTH} + value"], width=260)
        demo.place(column.first, (2 * COLUMN, 0), lo=[-0.15, 0.0, -0.15], hi=[0.15, 1.0, 0.15])
        demo.link(top["top"], column.first, "high y")
        in_place(demo, 3 * COLUMN, column.first, at, "column")
    crate_column = demo.instance((GAUGE, CRATE_COLUMN), column)
    for node, place, measure in ((column.node, "solid_column", solid_measure), (crate_column, "crate_column", crate_measure)):
        demo.link(places[place], node, "at")
        demo.link((measure, "volume"), node, "value")

    # A rod from the top edge of the solid, as long as the clearance. While the meshes overlap it has no length: it stands as a
    # post then.
    with demo.group((GAUGE, ROD), "Rod", "box") as rod:
        at = demo.value((3 * COLUMN + 70, 300), "at", "vec3", [0.0, 0.0, 0.0], "Where the rod starts")
        distance = demo.value((0, 0), "distance", "float", 0.5, "Length along X", unit="m")
        overlap = demo.value((0, 170), "overlap", "bool", False, "Makes the rod a post")
        sides = demo.formulas((COLUMN, 0), {"distance": distance, "overlap": ("bool", overlap)}, [
            f"low_x = select(overlap, -{THICK}, 0)",
            f"high_x = select(overlap, {THICK}, distance)",
            f"high_y = select(overlap, {POST}, 0)",
        ], width=330)
        demo.box((2 * COLUMN + 70, 0), (sides["low_x"], -2 * THICK, -THICK), (sides["high_x"], sides["high_y"], THICK), node=rod.first)
        in_place(demo, 3 * COLUMN + 70, rod.first, at, "rod")
    demo.link(places["rod_at"], rod.node, "at")
    for name in ("distance", "overlap"):
        demo.link((clearance, name), rod.node, name)
    gauges = demo.join((JOIN, ROD), column.node, rod.node, crate_column)

    # In the order of the pins: the meshes, then the values.
    demo.result((RESULT, SOLID),         "solid", "geometry", solid)
    demo.result((RESULT, CRATE),         "crate", "geometry", open_mesh)
    demo.result((RESULT, ROD),           "gauges", "geometry", gauges)
    demo.result((RESULT, SOLID + 170),   "solid volume", "float", (solid_measure, "volume"))
    demo.result((RESULT, CRATE + 170),   "crate volume", "float", (crate_measure, "volume"))
    demo.result((RESULT, CRATE + 340),   "crate closed", "bool", (crate_measure, "closed"))
    demo.result((RESULT, BETWEEN - 340), "clearance", "float", (clearance, "distance"))
    demo.result((RESULT, BETWEEN - 170), "overlap", "bool", (clearance, "overlap"))
    return demo


OPEN = ("Mesh Measure", "the mesh is not closed: it has no volume")  # the crate's, while it has no lid


DEMO = Demo(
    author_mesh_report,
    # Both faces of the crate are drawn, as the open top shows its inside.
    materials={"solid": {"base_color": [0.16, 0.36, 0.75]}, "crate": {"base_color": [0.85, 0.42, 0.10], "double_sided": True},
               "gauges": {"base_color": [0.92, 0.90, 0.82]}},
    eye=[1.2, 2.5, 4.9], target=[0.1, 0.3, 0.0],
    cases=[
        Case("defaults", {},
             {"solid volume": 1.152, "crate volume": 0.0, "crate closed": False, "clearance": 0.75, "overlap": False},
             {"solid": {"closed": True, "volume": 1.152, "area": 6.72}, "crate": {"closed": False, "boundary_edge_count": 4, "area": 5.28},
              "gauges": {"closed": True, "component_count": 3, "bounds_max": [None, PLINTH + 1.152, None]}}, [OPEN]),
        Case("lid", {"lid": True},
             {"solid volume": 1.152, "crate volume": 1.152, "crate closed": True, "clearance": 0.75, "overlap": False},
             {"solid": {"closed": True}, "crate": {"closed": True, "volume": 1.152, "area": 6.72},
              "gauges": {"closed": True, "component_count": 3, "bounds_max": [None, PLINTH + 1.152, None]}}),
        Case("overlap", {"gap": -0.3},
             {"solid volume": 1.152, "crate volume": 0.0, "clearance": 0.0, "overlap": True},
             {"solid": {"closed": True}, "crate": {"closed": False},
              "gauges": {"closed": True, "component_count": 3, "bounds_max": [None, 0.8 + POST, None]}}, [OPEN]),
        Case("tall", {"width": 0.6, "height": 1.5, "gap": 2.0, "lid": True},
             {"solid volume": 0.54, "crate volume": 0.54, "crate closed": True, "clearance": 2.0, "overlap": False},
             {"solid": {"closed": True, "volume": 0.54}, "crate": {"closed": True, "volume": 0.54},
              "gauges": {"closed": True, "component_count": 3, "bounds_max": [None, 1.5, None]}}),
    ])
