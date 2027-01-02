"""res/editor/graphs/demo/selection_extrude.json: Extrude Faces on the top of a block whose faces are divided into quads. Left the
block; in the middle a panel sunk into its top: an inset leaves a rim, and the extrusion takes the top but for the rim, so its
side faces stand inside the top; right the top raised in the mode individual, which moves the flat top as one face. A panel sunk
deeper than the block is high stops just short of the bottom, and the node says so. The fourth solid has `cut` on: a panel of
the front sunk through the block is a tunnel, a pocket in the top opens into it, and the top around the pocket sunk leaves a
lower block, with no side face left on its sides."""

from .common import COLUMN, Case, Demo, Demo_author

BLOCK = (1.0, 0.5, 1.0)  # size of the block, in meters
PITCH = 1.4              # from one solid to the next along x
NAMES = ("block", "sunk panel", "raised top", "cut block")
FRAME = 0.15             # around the panels of the cut block: the tunnel and the pocket have two sides in one plane
THROUGH = 1.5            # how far the panel of the front is sunk: more than the block is deep
# The canvas: the block, the selections, the nodes that take them, each result at its place and its measure, the outputs.
MESH, SELECTION, TAKER, PLACED, MEASURE, RESULT = COLUMN, 2 * COLUMN, 3 * COLUMN, 5 * COLUMN, 6 * COLUMN, 7 * COLUMN + 60
ROW = 520


def author_selection_extrude(editor):
    demo = Demo_author(editor, "Selections: extrude", first="mesh_box")
    demo.image_zoom = 0.5
    rim  = demo.value((0, ROW),       "rim",   "float", 0.15, "Width of the rim that the inset leaves around the panel", (0.05, 0.3), "m")
    sink = demo.value((0, ROW + 170), "sink", "float", 0.25, "How far the panel is sunk; more than the block is high stops just short of its bottom", (0.05, 1.5), "m")
    rise = demo.value((0, 2 * ROW + 60), "rise", "float", 0.3,  "How far the top is raised", (0.05, 1.0), "m")
    depth = demo.value((0, 3 * ROW), "depth", "float", 0.25, "How deep the pocket of the cut block is; from 0.15 on it opens into the tunnel", (0.05, 0.45), "m")
    lower = demo.value((0, 3 * ROW + 170), "lower", "float", 0.1, "How far the top of the cut block is sunk; from 0.15 on the tunnel is an open channel", (0.02, 0.3), "m")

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

    # With cut: a tunnel from the front, a pocket from the top that meets it, and the top around the pocket sunk.
    front = demo.add("select_tag", (SELECTION, 3 * ROW + 90), tag="front")
    door = demo.add("select_combine", (TAKER, 3 * ROW + 90), operation="without")
    demo.link(front, door, "a")
    demo.link(rim_faces, door, "b")
    ring = demo.add("select_combine", (TAKER, 3 * ROW + 300), operation="and")
    demo.link(top, ring, "a")
    demo.link(rim_faces, ring, "b")
    frames = demo.add("inset_faces", (TAKER, 3 * ROW - 170), thickness=FRAME, mode="individual")
    for source, pin in ((block, "geometry"), (front, "selection"), (top, "selection")):
        demo.link(source, frames, pin)
    into = demo.formulas((TAKER, 3 * ROW + 520), {"depth": depth, "lower": lower}, ["pocket = -depth", "level = -lower"], width=260)
    tunnel = demo.add("extrude_faces", (TAKER + COLUMN, 3 * ROW - 170), distance=-THROUGH, cut=True)
    for source, pin in ((frames, "geometry"), (door, "selection")):
        demo.link(source, tunnel, pin)
    pocket = demo.add("extrude_faces", (TAKER + COLUMN, 3 * ROW + 90), cut=True)
    for source, pin in ((tunnel, "geometry"), (panel, "selection"), (into["pocket"], "distance")):
        demo.link(source, pocket, pin)
    lowered = demo.add("extrude_faces", (TAKER + COLUMN, 3 * ROW + 350), cut=True)
    for source, pin in ((pocket, "geometry"), (ring, "selection"), (into["level"], "distance")):
        demo.link(source, lowered, pin)

    measures = {}
    for row, (name, source) in enumerate(zip(NAMES, (block, sunk, raised, lowered))):
        moved = demo.add("transform", (PLACED, row * ROW), translation=[PITCH * (row - 1.5), 0.0, 0.0])
        demo.link(source, moved, "in")
        demo.result((RESULT, row * ROW), name, "geometry", moved)
        measures[name] = demo.add("mesh_measure", (MEASURE, row * ROW + 120))
        demo.link(source, measures[name], "geometry")
    for row, name in enumerate(NAMES):
        demo.result((RESULT, row * ROW + 170), f"{name} volume", "float", (measures[name], "volume"))
    return demo


CLOSED = {"closed": True, "genus": 0, "component_count": 1, "boundary_edge_count": 0}
VOLUME = BLOCK[0] * BLOCK[1] * BLOCK[2]


def union_volume(boxes):
    """Of boxes along the axes, each (low, high): by inclusion and exclusion."""
    total = 0.0
    for chosen in range(1, 1 << len(boxes)):
        picked = [box for index, box in enumerate(boxes) if chosen & (1 << index)]
        sides = [min(box[1][axis] for box in picked) - max(box[0][axis] for box in picked) for axis in range(3)]
        if min(sides) > 0.0:
            total += (1 if len(picked) % 2 else -1) * sides[0] * sides[1] * sides[2]
    return total


def cut_volume(depth=0.25, lower=0.1):
    """The block less the tunnel, the pocket and the slab of the top."""
    x, y, z = BLOCK
    tunnel = ((FRAME, FRAME, 0.0), (x - FRAME, y - FRAME, z))
    pocket = ((FRAME, y - depth, FRAME), (x - FRAME, y, z - FRAME))
    slab = ((0.0, y - lower, 0.0), (x, y, z))
    return VOLUME - union_volume([tunnel, pocket, slab])


def volumes(rim=0.15, sink=0.25, rise=0.3, depth=0.25, lower=0.1):
    """The volumes by formula: the pit is the panel times the depth, the raised block the top times the rise."""
    panel = (BLOCK[0] - 2 * rim) * (BLOCK[2] - 2 * rim)
    return {"block volume": VOLUME, "sunk panel volume": VOLUME - panel * sink, "raised top volume": VOLUME + BLOCK[0] * BLOCK[2] * rise,
            "cut block volume": cut_volume(depth, lower)}


def reports(handles=2):
    """The cut block has a handle for its tunnel and one for the pocket that opens into it."""
    return {**{name: CLOSED for name in NAMES[:3]}, "cut block": {**CLOSED, "genus": handles}}


REPORTS = reports()
STOPPED = "The distance -1.5 is limited to -0.4995, where face 1 of the input is reached: the faces stop just short of it. Turn cut on for a hole through the solid"

DEMO = Demo(
    author_selection_extrude,
    materials={"block": {"base_color": [0.80, 0.80, 0.78]}, "sunk panel": {"base_color": [0.16, 0.36, 0.75]}, "raised top": {"base_color": [0.85, 0.42, 0.10]},
               "cut block": {"base_color": [0.20, 0.55, 0.30]}},
    eye=[0.8, 2.7, 5.0], target=[0.0, 0.25, 0.0],
    cases=[
        Case("defaults", {}, volumes(), REPORTS),
        Case("wide rim", {"rim": 0.3, "sink": 0.4, "rise": 0.05}, volumes(0.3, 0.4, 0.05), REPORTS),
        Case("high", {"rim": 0.05, "sink": 0.05, "rise": 1.0}, volumes(0.05, 0.05, 1.0), REPORTS),
        # Deeper than the block is high: the floor of the pit stops at 0.999 of the height, and the node names the distance with room.
        Case("too deep", {"sink": 1.5}, volumes(sink=0.999 * BLOCK[1]), REPORTS, warnings=[("Extrude Faces", STOPPED)]),
        # The pocket ends above the tunnel: its floor stays, and the tunnel is the one handle.
        Case("shallow pocket", {"depth": 0.1, "lower": 0.05}, volumes(depth=0.1, lower=0.05), reports(1)),
        # The pocket goes through the floor of the tunnel too, down to 0.05 above the ground.
        Case("deep pocket", {"depth": 0.45}, volumes(depth=0.45), reports(2)),
        # The top sunk below the ceiling of the tunnel: an open channel, and no handle.
        Case("channel", {"lower": 0.2}, volumes(lower=0.2), reports(0)),
    ],
)
