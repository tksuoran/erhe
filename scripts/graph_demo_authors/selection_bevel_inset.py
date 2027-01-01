"""res/editor/graphs/demo/selection_bevel_inset.json: what selections are for. One solid of a region, a polygon with a hole, and
beside it the same solid after a node took the faces or edges of a selection: the rims bevelled, the sides inset, the top
deleted, the upright edges bevelled, and the two bevels in one node with the inset after it. The inset is two nodes: one leaves a
rim around each side, and one sinks what is no rim. The selections name no face, so they follow the count of the sides. A mesh
draws one side of its faces, so the open one has its reverse beside it, which shows the inside."""

from .common import COLUMN, Case, Demo, Demo_author

RADIUS = 0.55          # circumradius of the polygon, in meters
PITCH, DEPTH = 1.6, 1.7  # from one solid to the next on the ground, along x and z
# The canvas: the solid, then a row for each result: its selection, the nodes that take it, its place and its measure, the outputs.
OUTLINE, SOLID, MESH, TERM, SELECTION, TAKER, PLACED, MEASURE, RESULT = COLUMN, 3 * COLUMN, 4 * COLUMN, 5 * COLUMN, 6 * COLUMN, 7 * COLUMN, 10 * COLUMN, 11 * COLUMN, 12 * COLUMN + 60
ROW = 520
NAMES = ("base", "bevel rims", "inset sides", "open top", "bevel uprights", "all three")   # three in the far row, three in the near one


def author_selection_bevel_inset(editor):
    demo = Demo_author(editor, "Selections: bevel, inset, delete", first="extrude_region")
    demo.image_zoom = 0.4
    sides  = demo.value((0, 0),   "sides",  "int",   6,    "Sides of the polygon: the selections follow their count", (4, 8))
    height = demo.value((0, 170), "height", "float", 0.5,  "Height of the solid", (0.3, 0.8), "m")
    bore   = demo.value((0, 340), "hole radius", "float", 0.12, "Radius of the hole", (0.05, 0.15), "m")
    width  = demo.value((SOLID, ROW + 60), "width",  "float", 0.04, "Width of the bevels", (0.01, 0.05), "m")
    inset  = demo.value((SOLID, 2 * ROW + 60), "inset",  "float", 0.06, "Width of the rim that the inset leaves around each side", (0.02, 0.08), "m")
    depth  = demo.value((SOLID, 2 * ROW + 230), "depth",  "float", 0.03, "How far the panels of the sides are sunk, and the width of the slope around them", (0.005, 0.05), "m")

    outside = demo.add("region_polygon", (OUTLINE, 0), circumradius=RADIUS)
    demo.link(sides, outside, "sides")
    hole = demo.add("region_circle", (OUTLINE, 400))
    demo.link(bore, hole, "radius")
    outline = demo.add("region_boolean", (OUTLINE + COLUMN, 0), operation="difference")
    demo.link(outside, outline, "a")
    demo.link(hole, outline, "b")
    # The solid stands: the region is (x, z) about the axis y, which gives its ends the tags top and bottom.
    solid = demo.place(demo.first, (SOLID, 0), axis="y", back=0.0)
    demo.link(outline, solid, "region")
    demo.link(height, solid, "front")
    mesh = demo.add("part_to_geometry", (MESH, 0))
    demo.link(solid, mesh, "part")
    sunk = demo.formulas((MESH, 2 * ROW + 400), {"depth": depth}, ["sunk = -depth"], width=260)

    # The terms that the selections are made of. Each is a rule, which the node that reads it applies to its own mesh.
    top = demo.add("select_tag", (TERM, ROW), tag="top")
    side = demo.add("select_tag", (TERM, 2 * ROW), tag="side")
    upright = demo.add("select_slope", (TERM, 2 * ROW + 200))
    sharp = demo.add("select_sharp", (TERM, 4 * ROW + 200))
    # The sides: upright faces with the tag side, which the wall of the hole has not.
    walls = demo.add("select_combine", (SELECTION, 2 * ROW), operation="and")
    demo.link(side, walls, "a")
    demo.link(upright, walls, "b")
    # The panels: the sides but for the rim that an inset has left around them.
    rim = demo.add("select_tag", (TERM, 3 * ROW - 130), tag="rim")
    panels = demo.add("select_combine", (SELECTION, 3 * ROW - 130), operation="without")
    demo.link(walls, panels, "a")
    demo.link(rim, panels, "b")
    # The upright edges: where two sides meet at an angle.
    meet = demo.add("select_between", (SELECTION, 4 * ROW))
    demo.link(side, meet, "a")
    demo.link(side, meet, "b")
    corners = demo.add("select_combine", (SELECTION + COLUMN, 4 * ROW), operation="and")
    demo.link(meet, corners, "a")
    demo.link(sharp, corners, "b")

    def bevel(position, source, selection):
        node = demo.add("bevel_edges", position, loop_slide=False)  # the rims stay even: a slide would follow the edges inside the flat top
        for link, pin in ((source, "geometry"), (selection, "selection"), (width, "width")):
            demo.link(link, node, pin)
        return node

    def sink(position, source):
        """Two insets: the first leaves a flat rim around each side, whose faces get the tag rim; the second sinks what is no rim."""
        x, y = position
        frame = demo.add("inset_faces", (x, y), mode="individual")
        for link, pin in ((source, "geometry"), (walls, "selection"), (inset, "thickness")):
            demo.link(link, frame, pin)
        node = demo.add("inset_faces", (x + COLUMN, y), mode="individual")
        for link, pin in ((frame, "geometry"), (panels, "selection"), (depth, "thickness"), (sunk["sunk"], "depth")):
            demo.link(link, node, pin)
        return node

    # As edges the faces of the top are their rims, that of the hole too.
    rims = bevel((TAKER, ROW), mesh, top)
    sunk_sides = sink((TAKER, 2 * ROW), mesh)
    opened = demo.add("delete_faces", (TAKER, 3 * ROW))
    demo.link(mesh, opened, "geometry")
    demo.link(top, opened, "selection")
    uprights = bevel((TAKER + COLUMN, 4 * ROW), mesh, corners)
    # Three at once and after each other. One bevel takes the rims or the upright edges, so it makes the corners where three of them
    # meet. The tags stay with the faces: the inset after it takes the same sides, and leaves the faces of the bevel, which
    # have the tag bevel alone.
    either = demo.add("select_combine", (SELECTION, 5 * ROW), operation="or")
    demo.link(top, either, "a")
    demo.link(corners, either, "b")
    all_three = sink((TAKER + COLUMN, 5 * ROW), bevel((TAKER, 5 * ROW), mesh, either))

    results = dict(zip(NAMES, (mesh, rims, sunk_sides, opened, uprights, all_three)))
    measures = {}
    for row, (name, source) in enumerate(results.items()):
        moved = demo.add("transform", (PLACED, row * ROW), translation=[PITCH * (row % 3 - 1), 0.0, DEPTH * (row // 3 - 0.5)])
        demo.link(source, moved, "in")
        demo.result((RESULT, row * ROW), name, "geometry", moved)
        if name == "open top":  # an open mesh has no volume
            inside = demo.add("reverse", (MEASURE, row * ROW + 120))
            demo.link(moved, inside, "in")
        else:
            measures[name] = demo.add("mesh_measure", (MEASURE, row * ROW + 120))
            demo.link(source, measures[name], "geometry")
    demo.result((RESULT, 3 * ROW + 170), "inside", "geometry", inside)
    # After the meshes, in the order of the pins: the volumes of the closed ones.
    for row, name in enumerate(NAMES):
        if name in measures:
            demo.result((RESULT, row * ROW + 170), f"{name} volume", "float", (measures[name], "volume"))
    return demo


CLOSED = {"closed": True, "genus": 1, "component_count": 1, "boundary_edge_count": 0}


def reports(sides):
    """The fields of the mesh reports: every solid is closed but the one without its top, which is open at the edges the top had: those of the
    sides and the 32 of the hole."""
    return {**{name: CLOSED for name in NAMES if name != "open top"},
            **{name: {"closed": False, "component_count": 1, "boundary_edge_count": sides + 32} for name in ("open top", "inside")}}


def volumes(*values):
    return {f"{name} volume": value for name, value in zip((name for name in NAMES if name != "open top"), values)}


DEMO = Demo(
    author_selection_bevel_inset,
    materials={"base": {"base_color": [0.80, 0.80, 0.78]}, "bevel rims": {"base_color": [0.16, 0.36, 0.75]}, "inset sides": {"base_color": [0.85, 0.42, 0.10]},
               "open top": {"base_color": [0.20, 0.55, 0.35]}, "inside": {"base_color": [0.13, 0.36, 0.23]}, "bevel uprights": {"base_color": [0.55, 0.30, 0.70]},
               "all three": {"base_color": [0.88, 0.72, 0.12]}},
    eye=[0.0, 3.4, 4.6], target=[0.0, 0.2, 0.1],
    cases=[
        Case("defaults", {}, volumes(0.37048, 0.36725, 0.34523, 0.36841, 0.34737), reports(6)),
        Case("square", {"sides": 4, "hole radius": 0.15, "width": 0.05}, volumes(0.26738, 0.26235, 0.24098, 0.26488, 0.24098), reports(4)),
        Case("octagon", {"sides": 8, "height": 0.8, "inset": 0.08, "depth": 0.05}, volumes(0.64852, 0.64523, 0.59840, 0.64490, 0.61258), reports(8)),
        Case("shallow", {"depth": 0.005, "width": 0.01, "inset": 0.02, "height": 0.3}, volumes(0.22229, 0.22209, 0.21843, 0.22221, 0.21845), reports(6)),
    ])
