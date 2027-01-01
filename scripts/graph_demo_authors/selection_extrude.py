"""res/editor/graphs/demo/selection_extrude.json: Extrude Faces on the top of a block whose faces are divided into quads. Left the
block; in the middle a panel sunk into its top: an inset leaves a rim, and the extrusion takes the top but for the rim, so its
side faces stand inside the top; right the top raised in the mode individual, which moves the flat top as one face. A panel sunk
deeper than the block is high stops just short of the bottom, and the node says so."""

from .common import COLUMN, Case, Demo, Demo_author

BLOCK = (1.0, 0.5, 1.0)  # size of the block, in meters
PITCH = 1.4              # from one solid to the next along x
NAMES = ("block", "sunk panel", "raised top")
# The canvas: the block, the selections, the nodes that take them, each result at its place and its measure, the outputs.
MESH, SELECTION, TAKER, PLACED, MEASURE, RESULT = COLUMN, 2 * COLUMN, 3 * COLUMN, 5 * COLUMN, 6 * COLUMN, 7 * COLUMN + 60
ROW = 520


def author_selection_extrude(editor):
    demo = Demo_author(editor, "Selections: extrude", first="mesh_box")
    demo.image_zoom = 0.5
    rim  = demo.value((0, ROW),       "rim",   "float", 0.15, "Width of the rim that the inset leaves around the panel", (0.05, 0.3), "m")
    sink = demo.value((0, ROW + 170), "sink", "float", 0.25, "How far the panel is sunk; more than the block is high stops just short of its bottom", (0.05, 1.5), "m")
    rise = demo.value((0, 2 * ROW + 60), "rise", "float", 0.3,  "How far the top is raised", (0.05, 1.0), "m")

    # The block stands on the ground. Its top is nine quads, which are one flat face.
    box = demo.place(demo.first, (0, 0), size=list(BLOCK), subdivisions=[2, 0, 2])
    block = demo.add("transform", (MESH, 0), translation=[0.0, BLOCK[1] / 2, 0.0])
    demo.link(box, block, "in")

    top = demo.add("select_tag", (SELECTION, ROW + 430), tag="top")
    # The panel: the top but for the rim that the inset has left around it.
    rim_faces = demo.add("select_tag", (SELECTION, ROW + 260), tag="rim")
    panel = demo.add("select_combine", (TAKER, ROW + 260), operation="without")
    demo.link(top, panel, "a")
    demo.link(rim_faces, panel, "b")
    frame = demo.add("inset_faces", (TAKER, ROW - 260))
    for source, pin in ((block, "geometry"), (top, "selection"), (rim, "thickness")):
        demo.link(source, frame, pin)
    down = demo.formulas((TAKER, ROW + 520), {"sink": sink}, ["down = -sink"], width=260)
    sunk = demo.add("extrude_faces", (TAKER + COLUMN, ROW))
    for source, pin in ((frame, "geometry"), (panel, "selection"), (down["down"], "distance")):
        demo.link(source, sunk, pin)

    # Each flat face by itself: the nine quads of the top are one face, so they rise as one block with side faces at its outline.
    raised = demo.add("extrude_faces", (TAKER + COLUMN, 2 * ROW + 60), mode="individual")
    for source, pin in ((block, "geometry"), (top, "selection"), (rise, "distance")):
        demo.link(source, raised, pin)

    measures = {}
    for row, (name, source) in enumerate(zip(NAMES, (block, sunk, raised))):
        moved = demo.add("transform", (PLACED, row * ROW), translation=[PITCH * (row - 1), 0.0, 0.0])
        demo.link(source, moved, "in")
        demo.result((RESULT, row * ROW), name, "geometry", moved)
        measures[name] = demo.add("mesh_measure", (MEASURE, row * ROW + 120))
        demo.link(source, measures[name], "geometry")
    for row, name in enumerate(NAMES):
        demo.result((RESULT, row * ROW + 170), f"{name} volume", "float", (measures[name], "volume"))
    return demo


CLOSED = {"closed": True, "genus": 0, "component_count": 1, "boundary_edge_count": 0}
VOLUME = BLOCK[0] * BLOCK[1] * BLOCK[2]


def volumes(rim=0.15, sink=0.25, rise=0.3):
    """The volumes by formula: the pit is the panel times the depth, the raised block the top times the rise."""
    panel = (BLOCK[0] - 2 * rim) * (BLOCK[2] - 2 * rim)
    return {"block volume": VOLUME, "sunk panel volume": VOLUME - panel * sink, "raised top volume": VOLUME + BLOCK[0] * BLOCK[2] * rise}


REPORTS = {name: CLOSED for name in NAMES}
STOPPED = "The distance -1.5 is limited to -0.4995, where face 1 of the input is reached: the faces stop just short of it. A hole through the solid takes a Boolean"

DEMO = Demo(
    author_selection_extrude,
    materials={"block": {"base_color": [0.80, 0.80, 0.78]}, "sunk panel": {"base_color": [0.16, 0.36, 0.75]}, "raised top": {"base_color": [0.85, 0.42, 0.10]}},
    eye=[0.0, 2.6, 4.2], target=[0.0, 0.3, 0.0],
    cases=[
        Case("defaults", {}, volumes(), REPORTS),
        Case("wide rim", {"rim": 0.3, "sink": 0.4, "rise": 0.05}, volumes(0.3, 0.4, 0.05), REPORTS),
        Case("high", {"rim": 0.05, "sink": 0.05, "rise": 1.0}, volumes(0.05, 0.05, 1.0), REPORTS),
        # Deeper than the block is high: the floor of the pit stops at 0.999 of the height, and the node names the distance with room.
        Case("too deep", {"sink": 1.5}, volumes(sink=0.999 * BLOCK[1]), REPORTS, warnings=[("Extrude Faces", STOPPED)]),
    ],
)
