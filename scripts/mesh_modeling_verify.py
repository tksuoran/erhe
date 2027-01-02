#!/usr/bin/env python3
"""Verify the mesh modeling selection commands (doc/plans/mesh_modeling.md
section 4.2, doc/editor/mesh_component_selection.md) over MCP.

Launches a headless editor (ERHE_AI_DRIVER=1), creates a box and checks the
flush rules, the mode conversions (flush and expand), invert, select all,
select none, select linked and the vertex / edge mode region (box and brush)
select against the box's known counts (8 vertices, 12 edges, 6 facets). Loop
and ring select are checked on the box, a torus and a one-sided rectangle
(an open mesh), through select_mesh_loop and through Alt / Ctrl+Alt clicks.
Delete and dissolve (section 4.3) are checked on a box subdivided once with
Catmull-Clark and a box with subdivided flat sides: each operation through its
MCP tool and the Delete / Ctrl+X keys, each followed by undo, comparing
get_mesh_geometry_info counts. Merge (section 4.4) is checked on the
Catmull-Clark box (at center, collapse, at position with the survivor's
position read back, the M key) and merge by distance on the plain box, each followed by
undo. Subdivide edges (section 4.5) is checked on the plain box: two opposite
edges of one face with one and two cuts, and every edge with one cut (grid
fill), each with the selection afterwards (the inner edges) and undo. Edge
and vertex slide (section 4.6) are checked on the Catmull-Clark box: the
middle edge loop slid halfway to either side, even and even + flipped, the
corner texcoords re-interpolated at the slid positions, a refused selection,
a vertex slid onto a neighbour, each followed by undo, and the G key slide in
a viewport cancelled (MCP cancel_component_edit and Escape, positions back and
no undo entry) and confirmed (Enter, one undo entry). Loop cut (section 4.5,
doc/editor/mesh_modeling.md) is checked through loop_cut_mesh on the plain box
(one and two cuts, a slide factor), a ring closing across a quad on the
Catmull-Clark box and the single edge case on an octahedron, each with the
selection afterwards and one undo step, and through Ctrl+R in a viewport:
Escape in the preview, wheel + click + move + click, and Escape in the slide.
Inset (section 4.8, doc/editor/mesh_modeling.md) is checked through
inset_mesh_faces on the plain box (one facet with an inset vertex position,
two adjacent facets, every facet, individual on two facets), each with the
selection afterwards and one undo step, and through the I key in a viewport
(move + Enter: one "Inset" undo entry; move + Escape: unchanged, no entry;
the I and E option keys re-running the topology step).
Bevel (section 4.9 M13a and the segments of M13b, doc/editor/mesh_modeling.md)
is checked through bevel_mesh_edges on the plain box (one edge with the edge
quad selected and its vertices at the offset, every edge, width on one edge
with the quad width, one edge with three segments, every edge with two
segments), each with one undo step, and through Ctrl+B in a viewport (move +
Enter: one "Bevel" undo entry; W and L re-running the topology step, then
Escape: unchanged, no entry; S and two wheel steps to three segments, then
Enter: the three segment counts and one "Bevel" entry).
Split, rip and separate (catalog M9) are checked on the plain box:
split_mesh_components of one face and of one edge (edge split), rip_mesh_vertices
of one vertex and of one edge, separate_mesh_selection of one face (the new
node's place in the hierarchy, its counts, undo and redo), each with undo, and
the Y, V and P keys in a viewport.
Knife (section 4.7, doc/editor/mesh_modeling.md) is checked through
knife_cut_mesh on the plain box (two edge midpoints across the top face, a
vertex to vertex diagonal, three points over two faces with and without cut
through), each with the selection afterwards and one undo step, and through
the K key in a viewport (click, move, click, Enter: one "Knife" undo entry;
click, Escape: unchanged, no entry; click, click, Ctrl+Z, Enter: no cut).
Fill and connect vertex path (section 4.10, catalog M15, M16) are checked on
the plain box: fill_mesh_selection of a deleted face's four vertices (the new
face selected), a nothing-to-fill pair, connect_mesh_vertices of two vertices
of one face and of two antipodal vertices (the cutting plane path), each with
undo, and the F and J keys in a viewport (one undo entry each; F in object
mode queues nothing).
Bridge edge loops (section 4.10, catalog M14) is checked through
bridge_mesh_loops: the plain box's top and bottom faces bridge nothing (each
bridge quad would repeat a side face), and on a box with one interior plane
along y the top and bottom faces are deleted and their rims bridged through
the inside (plain, with one cut, and merged at factor 0.25), each with undo.
The Delete key during a G slide deletes nothing (the component commands
decline while a modal component edit runs).
Flip, recalculate normals and smooth vertices (catalog M10) are checked on the
plain box: flip_mesh_facets of one face (its winding normal, read back through
get_mesh_attribute_values, reversed; the counts and the selection kept),
recalculate_mesh_normals outside on the box with two flipped faces (face mode
and object mode; every face outward) and inside, each with undo; the Shift+N
key recalculates (no frame node) and N alone still creates a frame node with
the mesh counts unchanged; smooth_mesh_vertices of one vertex of the
Catmull-Clark box with factor 1 lands it on its neighbours' average, with undo.
Operations whose result has no facet (merge by distance of the whole
box, delete of every face) are checked to leave an empty mesh the editor keeps
rendering, followed by undo.
Extrude (doc/editor/transform.md "Live vertex writes", section `extrude`) is checked on a
box of a geometry graph, whose faces carry tags: the top face in the transform
modes extrude, extrude_group_normal and extrude_vertex_normal, each cancelled
mid-drag (the counts and the selection back, no undo entry), committed (four
walls with the tag side, a normal and texture coordinates that go on from the
moved edge; the sharpness of a top edge on the moved edge too; one undo entry
with the label of the mode), undone and redone, and dragged back to the start
and released (no undo entry); and one edge and one vertex in each of the three
modes (the counts, the tag side of the new face, undo).
Decimate (section decimate): the button of the Operations window and the tool
decimate give the mesh of the decimate node at the same ratio (places, tags,
texture coordinates, normals), closed, as one undo entry, undone and redone:
a sphere at 0.5 and at a ratio its poles do not allow (the status line tells
the count kept), a box with tags, a material slot and texture seams, a sphere
with a slot on a cap; the arguments bins and regenerate_attributes and the
ratios 0 and 1 are refused.
Stops (section stops): a bevel of every edge of a box to the limit is an
octahedron and is queued; a bevel of two opposite edges and an individual
inset of a subdivided quadrant stop at 0.999 of a limit whose weld would leave
no closed mesh, numeric and dragged; transform_selection is refused during the
inset mode; an extrude released where it started on a turned node far from the
origin queues nothing; the extrude along normals is refused on a node of scale
0; the release of a band of a ball sunk to its stop changes no shown normal;
a stopped value is told as its limit is; a smooth bevel has no crease and leaves
the faces flat, a flat one has flat faces, in the drag as in its commit.
The editor's stderr (where a crash stack goes) is written to
logs/editor_stderr.txt of the working directory.

Usage:
    py -3 scripts/mesh_modeling_verify.py [--editor <path to editor.exe>] [--cwd <working directory>] [--only <section>,<section>]

Exit code 0 when every check passes; otherwise the failing checks are named.
"""

import argparse
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from PIL import Image

import editor_build  # noqa: E402
from erhe_mcp import McpClient, check_refused, check_true, report  # noqa: E402

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STDERR_PATH = os.path.join(REPO_ROOT, "logs", "editor_stderr.txt")
DEFAULT_EDITOR = editor_build.default_editor()
BOX = "mm_box"


def launch_editor(editor_exe, working_directory=REPO_ROOT):
    # The cpptrace crash stack goes to stderr; keep it for the post-mortem.
    stderr_path = STDERR_PATH if (working_directory == REPO_ROOT) else os.path.join(working_directory, "logs", "editor_stderr.txt")
    return editor_build.launch_editor(editor_exe, working_directory=working_directory, stderr_path=stderr_path)


class Editor:
    def __init__(self, client, scene, process):
        self.c = client
        self.process = process
        self.scene = scene

    def call(self, tool, args=None):
        return self.c.call(tool, args or {})

    def advance(self, frames=2):
        for _ in range(frames):
            self.call("advance_time", {"seconds": 0.016})

    def key(self, key, modifiers):
        self.call("key_press", {"key": key, "modifiers": modifiers})
        self.advance(2)

    def select(self, **kwargs):
        args = {"scene_name": self.scene, "node_name": BOX}
        args.update(kwargs)
        return self.call("select_mesh_components", args)

    def counts(self, selection=None):
        """(vertices, edges, facets) of the box's entry in the selection."""
        if selection is None:
            selection = self.call("get_mesh_component_selection")
        for entry in selection.get("entries", []):
            if (entry.get("node_name") == BOX) and entry.get("live", False):
                return (len(entry["vertices"]), len(entry["edges"]), len(entry["facets"]))
        return (0, 0, 0)


def expect(label, actual, expected):
    check_true(label, actual == expected, f"got {actual}, expected {expected}")


def quaternion_from_columns(m):
    """Unit quaternion [x, y, z, w] of the rotation part of a column-major 4x4."""
    # r[row][column]
    r = [[m[(column * 4) + row] for column in range(3)] for row in range(3)]
    for column in range(3):
        length = math.sqrt(sum(r[row][column] ** 2 for row in range(3)))
        for row in range(3):
            r[row][column] /= length
    trace = r[0][0] + r[1][1] + r[2][2]
    if trace > 0.0:
        k = 0.5 / math.sqrt(trace + 1.0)
        q = [(r[2][1] - r[1][2]) * k, (r[0][2] - r[2][0]) * k, (r[1][0] - r[0][1]) * k, 0.25 / k]
    elif (r[0][0] > r[1][1]) and (r[0][0] > r[2][2]):
        k = 2.0 * math.sqrt(1.0 + r[0][0] - r[1][1] - r[2][2])
        q = [0.25 * k, (r[0][1] + r[1][0]) / k, (r[0][2] + r[2][0]) / k, (r[2][1] - r[1][2]) / k]
    elif r[1][1] > r[2][2]:
        k = 2.0 * math.sqrt(1.0 + r[1][1] - r[0][0] - r[2][2])
        q = [(r[0][1] + r[1][0]) / k, 0.25 * k, (r[1][2] + r[2][1]) / k, (r[0][2] - r[2][0]) / k]
    else:
        k = 2.0 * math.sqrt(1.0 + r[2][2] - r[0][0] - r[1][1])
        q = [(r[0][2] + r[2][0]) / k, (r[1][2] + r[2][1]) / k, 0.25 * k, (r[1][0] - r[0][1]) / k]
    length = math.sqrt(sum(c * c for c in q))
    return [c / length for c in q]


def run_region_select(e):
    """Vertex / edge mode box and brush select through debug_region_select.

    The box is placed in front of the first viewport's camera with the
    camera's orientation, so its local -X vertices (one face) project to the
    left half of the viewport and its +X vertices to the right half.
    """
    viewport = e.call("get_viewports")["viewports"][0]
    m = viewport["camera_world_from_camera"]
    position = [m[12], m[13], m[14]]
    forward = [-m[8], -m[9], -m[10]]
    length = math.sqrt(sum(c * c for c in forward))
    distance = 5.0
    translation = [position[i] + (forward[i] / length) * distance for i in range(3)]
    e.call("set_node_transform", {
        "scene_name": e.scene, "node_name": BOX,
        "translation": translation, "rotation_xyzw": quaternion_from_columns(m)
    })
    e.advance(2)

    width = int(viewport["width"])
    height = int(viewport["height"])
    whole = {"x": 0, "y": 0, "width": width, "height": height}
    left_half = {"x": 0, "y": 0, "width": width // 2, "height": height}

    def region(mode, rect, **kwargs):
        args = {"mode": mode}
        args.update(rect)
        args.update(kwargs)
        e.call("debug_region_select", args)
        e.advance(2)
        return e.counts()

    e.call("clear_mesh_component_selection")
    expect("vertex mode box over the viewport -> 8 vertices, 12 edges, 6 facets", region("vertex", whole), (8, 12, 6))
    expect("vertex mode box over the left half -> 4 vertices, 4 edges, 1 facet", region("vertex", left_half), (4, 4, 1))
    expect("edge mode box over the viewport -> 12 edges", region("edge", whole), (8, 12, 6))
    expect("edge mode box over the left half -> 4 edges (both endpoints inside)", region("edge", left_half), (4, 4, 1))
    region("vertex", whole)
    expect("vertex mode Ctrl box (subtract) of the left half -> 4 vertices remain",
           region("vertex", left_half, replace=False, subtract=True), (4, 4, 1))
    region("edge", whole)
    expect("edge mode Ctrl box (subtract) of the left half -> the other 8 edges remain",
           region("edge", left_half, replace=False, subtract=True)[1], 8)
    e.call("clear_mesh_component_selection")
    expect("vertex mode Shift box (extend) of the left half onto nothing -> 4 vertices",
           region("vertex", left_half, replace=False), (4, 4, 1))
    brush = {"x": 0, "y": 0, "width": width, "height": height}
    expect("vertex mode brush covering the viewport -> 8 vertices",
           region("vertex", brush, is_brush=True, brush_radius=float(max(width, height)))[0], 8)
    expect("vertex mode brush of radius 1 at the viewport centre -> nothing (box vertices lie off-centre)",
           region("vertex", brush, is_brush=True, brush_radius=1.0), (0, 0, 0))
    e.call("clear_mesh_component_selection")


TORUS = "mm_torus"
DELETED = "mm_deleted"
RECTANGLE = "mm_rectangle"


def entry_of(selection, node_name):
    """(vertices, edges, facets) lists of node_name's live entry."""
    for entry in selection.get("entries", []):
        if (entry.get("node_name") == node_name) and entry.get("live", False):
            return entry
    return {"vertices": [], "edges": [], "facets": []}


def counts_of(selection, node_name):
    entry = entry_of(selection, node_name)
    return (len(entry["vertices"]), len(entry["edges"]), len(entry["facets"]))


def place_in_front_of_camera(e, node_name, distance=2.0):
    """Move node_name in front of the first viewport's camera, camera-aligned."""
    viewport = e.call("get_viewports")["viewports"][0]
    m = viewport["camera_world_from_camera"]
    position = [m[12], m[13], m[14]]
    forward = [-m[8], -m[9], -m[10]]
    length = math.sqrt(sum(c * c for c in forward))
    translation = [position[i] + (forward[i] / length) * distance for i in range(3)]
    e.call("set_node_transform", {
        "scene_name": e.scene, "node_name": node_name,
        "translation": translation, "rotation_xyzw": quaternion_from_columns(m)
    })
    e.advance(2)
    return viewport


def left_of_centre(viewport):
    """A window point left of the viewport centre, inside a shape placed by
    place_in_front_of_camera, so the nearest edge to it is the shape's left
    edge."""
    x = viewport["x"] + (viewport["width"] * 0.5) - (viewport["height"] * 0.02)
    y = viewport["y"] + (viewport["height"] * 0.5)
    return x, y


def check_pick(e, viewport, node_name, x, y):
    """The click point hovers node_name (pick_at takes viewport pixels)."""
    pick = e.call("pick_at", {"x": x - viewport["x"], "y": y - viewport["y"]})
    node = pick.get("nearest", {}).get("node")
    check_true(f"the click point hovers {node_name}", node == node_name, f"hovers {node}")


def run_loop_select_mcp(e):
    """select_mesh_loop on the box and a torus (doc/plans/mesh_modeling.md
    section 4.2)."""
    def loop(node_name, edge, kind, action="replace", **kwargs):
        args = {"scene_name": e.scene, "node_name": node_name, "edge": edge, "kind": kind, "action": action}
        args.update(kwargs)
        return e.call("select_mesh_loop", args)

    # A cube edge: the edges of facet 0 give valid seeds.
    e.select(mode="face", facets=[0])
    seed = entry_of(e.call("get_mesh_component_selection"), BOX)["edges"][0]
    e.call("set_mesh_component_mode", {"mode": "edge"})
    selection = loop(BOX, seed, "edge_loop")
    expect("box edge loop from a cube edge -> the edge alone (valence-3 corners)",
           (selection["walked"], counts_of(selection, BOX)), (1, (2, 1, 0)))
    selection = loop(BOX, seed, "edge_ring")
    expect("box edge ring from a cube edge -> 4 edges", (selection["walked"], counts_of(selection, BOX)[1]), (4, 4))
    ring_vertices = sorted({v for edge in entry_of(selection, BOX)["edges"] for v in edge})
    e.select(mode="vertex", vertices=ring_vertices)
    expect("the ring's 8 vertices in vertex mode (flush derives every edge)",
           counts_of(e.call("get_mesh_component_selection"), BOX), (8, 12, 6))
    for mode in ["vertex", "corner"]:
        e.call("set_mesh_component_mode", {"mode": mode})
        try:
            loop(BOX, seed, "edge_ring")
            check_true(f"select_mesh_loop is refused in {mode} mode", False, "no error")
        except RuntimeError as error:
            check_true(f"select_mesh_loop is refused in {mode} mode", "edge or face mode" in str(error), str(error))
    e.call("set_mesh_component_mode", {"mode": "face"})
    selection = loop(BOX, seed, "face_loop")
    expect("box face loop -> 4 facets (flushing to 8 vertices, 12 edges)",
           (selection["walked"], counts_of(selection, BOX)), (4, (8, 12, 4)))
    check_refused("edge_loop in face mode is refused",
                  lambda: loop(BOX, seed, "edge_loop"), "does not apply in face mode")
    e.call("clear_mesh_component_selection")

    # Torus: all quads, valence-4 vertices, closed loops and rings.
    major, minor = 12, 8
    e.call("create_shape", {"scene_name": e.scene, "shape": "torus", "name": TORUS,
                            "major_steps": major, "minor_steps": minor, "motion_mode": "none"})
    e.advance(4)
    info = e.call("get_mesh_geometry_info", {"scene_name": e.scene, "node_name": TORUS})
    counts = info.get("counts", info)
    torus_ok = (counts.get("vertices") == major * minor) and (counts.get("facets") == major * minor)
    check_true("torus is welded: 96 vertices, 96 facets", torus_ok, f"got {counts}")
    if torus_ok:
        e.call("set_mesh_component_mode", {"mode": "face"})
        e.call("select_mesh_components", {"scene_name": e.scene, "node_name": TORUS, "facets": [0]})
        seed = entry_of(e.call("get_mesh_component_selection"), TORUS)["edges"][0]
        e.call("set_mesh_component_mode", {"mode": "edge"})
        selection = loop(TORUS, seed, "edge_loop")
        loop_count = selection["walked"]
        loop_edges = entry_of(selection, TORUS)["edges"]
        check_true("torus edge loop is a closed circle (8 or 12 edges)", loop_count in (major, minor), f"got {loop_count}")
        selection = loop(TORUS, seed, "edge_ring")
        ring_count = selection["walked"]
        expect("torus edge ring crosses the other circle direction (loop + ring = 20)", loop_count + ring_count, major + minor)
        # A ring edge sharing no vertex with the seed lies on a parallel,
        # disjoint loop.
        ring_edges = entry_of(selection, TORUS)["edges"]
        other = next(edge for edge in ring_edges if not (set(edge) & set(seed)))
        selection = loop(TORUS, seed, "edge_loop")
        expect("torus loop (replace) -> loop edges", counts_of(selection, TORUS)[1], loop_count)
        selection = loop(TORUS, other, "edge_loop", action="extend")
        expect("torus extend with a parallel loop -> twice the edges", counts_of(selection, TORUS)[1], 2 * loop_count)
        selection = loop(TORUS, other, "edge_loop", action="deselect")
        expect("torus deselect the parallel loop -> back to the first loop",
               sorted(map(tuple, entry_of(selection, TORUS)["edges"])), sorted(map(tuple, loop_edges)))
        e.call("set_mesh_component_mode", {"mode": "face"})
        selection = loop(TORUS, seed, "face_loop")
        check_true("torus face loop is a closed band (8 or 12 facets)", selection["walked"] in (major, minor),
                   f"got {selection['walked']}")
        e.call("clear_mesh_component_selection")
    # Out of the way of the click tests.
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": TORUS, "translation": [0.0, -100.0, 0.0]})
    e.advance(2)


def open_gesture_combo(e, viewport):
    """The selection gesture combo, right of Unweld; it reports no label."""
    item = e.call("get_imgui_item_rect", {"window": viewport["title"], "label": "Unweld"})
    rect = item.get("rect", item)
    e.call("mouse_click", {"x": rect["x"] + rect["width"] + 25, "y": rect["y"] + 0.5 * rect["height"]})


def empty_point(e, viewport):
    """A window point near a corner of the viewport that hovers nothing; None when every corner is taken."""
    margin = 40.0
    for x in (margin, viewport["width"] - margin):
        for y in (margin, viewport["height"] - margin):
            pick = e.call("pick_at", {"x": x, "y": y})  # origin at the bottom left, the window's at the top left
            if not any(slot["valid"] and (slot["slot"] != "grid") for slot in pick["slots"]):
                return viewport["x"] + x, viewport["y"] + viewport["height"] - y
    return None


def restore_last_selection(e, viewport):
    """Shift+Escape brings back what the user last deselected (doc/editor/selection.md "Restoring the last selection")."""
    def items():
        return sorted(item["name"] for item in e.call("get_selection")["items"])

    def state():
        selection = e.call("get_selection")
        components = e.call("get_mesh_component_selection")
        return items(), selection.get("active_item"), components["mode"], components["entries"]

    def restored(label, before):
        e.key("escape", ["shift"])
        expect(f"{label}: Shift+Escape restores the item, the active item, the mode and the components", state(), before)

    def message_count():
        return e.call("get_editor_references")["selection_change_count"]

    place_in_front_of_camera(e, BOX, distance=6.0)  # room around the box for the clicks on empty space
    e.call("select_items", {"scene_name": e.scene, "paths": [BOX]})
    e.select(mode="vertex", vertices=[0, 1])
    before = state()
    expect("the selection to lose: the box and two points", (before[0], before[2], e.counts()[0]), ([BOX], "vertex", 2))
    depth = undo_count(e)

    e.key("escape", [])
    expect("Escape deselects both", (items(), e.counts()), ([], (0, 0, 0)))
    e.call("set_mesh_component_mode", {"mode": "object"})
    messages = message_count()
    restored("after Escape and a change to object mode", before)
    expect("the restore is one selection change", message_count() - messages, 1)
    restored("a second time (nothing to change)", before)
    expect("the second restore is no selection change", message_count() - messages, 1)

    e.key("escape", [])
    e.key("escape", [])
    restored("after an Escape with nothing selected", before)
    e.key("escape", [])
    e.call("select_items", {"scene_name": e.scene, "ids": []})
    e.select(mode="face", facets=[0])
    restored("in place of an MCP selection, which is not remembered", before)

    e.key("a", ["menu"])
    expect("Alt+A deselects the components only", (items(), e.counts()), ([BOX], (0, 0, 0)))
    restored("after Alt+A", before)

    empty = empty_point(e, viewport)
    check_true("a corner of the viewport hovers nothing", empty is not None)
    if empty is not None:
        x, y = empty
        e.key("c", [])  # the Paint gesture, whose plain click on empty space deselects
        e.call("mouse_click", {"x": x, "y": y})
        e.advance(4)
        expect("a brush dab on empty space deselects the components", (items(), e.counts()), ([BOX], (0, 0, 0)))
        restored("after a brush dab on empty space", before)
        open_gesture_combo(e, viewport)
        e.advance(3)
        e.call("imgui_click", {"label": "Click"})
        e.advance(3)

        e.call("clear_mesh_component_selection")
        e.call("set_mesh_component_mode", {"mode": "bone"})
        e.call("mouse_click", {"x": x, "y": y})
        e.advance(3)
        expect("a click on empty space in Bone mode deselects the items", items(), [])
        e.key("escape", ["shift"])
        expect("Shift+Escape restores them, no components, the mode as it is", (items(), e.counts(), state()[2]), ([BOX], (0, 0, 0), "bone"))
        e.call("set_mesh_component_mode", {"mode": "object"})
    expect("deselecting and restoring make no undo entry", undo_count(e), depth)

    # Shift+Escape with a node gone, and with it back.
    e.call("create_shape", {"scene_name": e.scene, "shape": "box", "name": DELETED, "steps": [0, 0, 0], "motion_mode": "none"})
    e.advance(4)
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": DELETED, "translation": [0.0, 200.0, 0.0]})
    e.call("select_items", {"scene_name": e.scene, "paths": [BOX, DELETED]})
    both = sorted([BOX, DELETED])
    expect("two nodes selected", items(), both)

    # A plain click on a selected object deselects its scene, on another object it replaces the selection.
    place_in_front_of_camera(e, BOX)  # before the scene's own shapes
    offset = 0.2 * viewport["height"]  # on the box, clear of the gizmo
    x, y = viewport["x"] + (0.5 * viewport["width"]) - offset, viewport["y"] + (0.5 * viewport["height"]) + offset
    check_pick(e, viewport, BOX, x, y)

    def click_box():
        e.call("mouse_click", {"x": x, "y": y})
        e.advance(3)
        return items()

    expect("a click on a selected object deselects both", click_box(), [])
    e.key("escape", ["shift"])
    expect("Shift+Escape restores both", items(), both)
    e.call("select_items", {"scene_name": e.scene, "paths": [DELETED]})
    expect("a click on another object selects it instead", click_box(), [BOX])
    e.key("escape", ["shift"])
    expect("which is not remembered: Shift+Escape restores the two from before", items(), both)
    e.key("escape", [])

    def delete_node():
        e.call("select_items", {"scene_name": e.scene, "paths": [DELETED]})
        e.call("delete_selected_scene_items", {"scene_name": e.scene})
        wait_idle(e)

    delete_node()
    e.key("escape", ["shift"])
    expect("a deleted node is left out", items(), [BOX])
    e.call("undo")
    wait_idle(e)
    e.call("Selection.restore")
    e.advance(2)
    expect("the command, with the deletion undone, restores both", items(), both)
    e.call("select_items", {"scene_name": e.scene, "paths": [DELETED]})
    e.key("escape", [])
    delete_node()
    e.call("select_items", {"scene_name": e.scene, "paths": [BOX]})
    e.key("escape", ["shift"])
    expect("with everything remembered gone the present selection stays", items(), [BOX])
    e.key("escape", [])


def escape_with_popups(e, viewport):
    """Escape closes an open menu, combo or context menu and leaves the selection; the next one deselects, Shift+Escape restores."""
    window = viewport["title"]

    def open_context_menu():
        tree = next(w["name"] for w in e.call("get_imgui_windows")["windows"] if w["name"].startswith("Scene Hierarchy"))
        e.call("imgui_click", {"window": tree, "label": BOX, "button": "right"})

    def popups():
        names = [w["name"] for w in e.call("get_imgui_windows")["windows"] if w["active"]]
        return [name for name in names if any(part in name for part in ("##Menu_", "##Combo_", "##Popup_"))]

    def corners():
        return e.call("get_mesh_component_selection")["entries"]

    openers = {
        "main menu":     lambda: e.call("imgui_click", {"window": "##MainMenuBar", "label": "Commands"}),
        "viewport menu": lambda: e.call("imgui_click", {"window": window, "label": "Vectors"}),
        "combo":         lambda: open_gesture_combo(e, viewport),
        "context menu":  open_context_menu
    }
    for name, open_popup in openers.items():
        e.select(mode="corner", corners=[0, 1])
        before = corners()
        open_popup()
        e.advance(3)
        opened = popups()
        kept, presses = True, 0
        while popups() and (presses < 3):  # a menu of a menu bar can take one to leave the bar's layer
            e.key("escape", [])
            presses += 1
            kept = kept and (corners() == before)
        check_true(f"Escape closes the {name} and keeps the selected corners", bool(opened) and not popups() and kept, f"open {opened}, then {popups()}, {len(corners())} entries")
        e.key("escape", [])
        expect(f"the next Escape deselects ({name})", (e.counts(), len(e.call("get_selection")["items"])), ((0, 0, 0), 0))
        e.key("escape", ["shift"])
        check_true(f"Shift+Escape restores the corners ({name})", corners() == before, f"{len(corners())} entries")
    e.key("escape", [])
    e.call("set_mesh_component_mode", {"mode": "vertex"})


def run_loop_select_clicks(e):
    """Alt+click / Ctrl+Alt+click / Shift on the box in front of the camera,
    then the boundary cycle on a one-sided rectangle."""
    viewport = place_in_front_of_camera(e, BOX)
    x, y = left_of_centre(viewport)
    check_pick(e, viewport, BOX, x, y)

    def click(modifiers):
        e.call("mouse_click", {"x": x, "y": y, "modifiers": modifiers})
        e.advance(2)
        return e.call("get_mesh_component_selection")

    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "edge"})
    expect("Alt+click on a cube edge (edge mode) -> the edge alone", counts_of(click(["menu"]), BOX), (2, 1, 0))
    expect("Ctrl+Alt+click on a cube edge -> the 4-edge ring", counts_of(click(["ctrl", "menu"]), BOX)[1], 4)
    expect("Shift+Ctrl+Alt+click on the selected ring -> deselects it", counts_of(click(["shift", "ctrl", "menu"]), BOX)[1], 0)
    expect("Shift+Ctrl+Alt+click again -> extends with the ring", counts_of(click(["shift", "ctrl", "menu"]), BOX)[1], 4)
    e.call("set_mesh_component_mode", {"mode": "face"})
    e.call("clear_mesh_component_selection")
    expect("Alt+click in face mode -> the 4-facet face loop", counts_of(click(["menu"]), BOX)[2], 4)
    expect("Ctrl+Alt+click in face mode -> the face loop too", counts_of(click(["ctrl", "menu"]), BOX)[2], 4)
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    e.call("clear_mesh_component_selection")
    expect("Alt+click in vertex mode -> a plain click, one vertex", counts_of(click(["menu"]), BOX), (1, 0, 0))
    # Escape deselects the components and the items, in any mode.
    for mode in ["vertex", "object"]:
        e.call("select_items", {"scene_name": e.scene, "paths": [BOX]})
        selected = len(e.call("get_selection")["items"])
        e.key("escape", [])
        selection = e.call("get_mesh_component_selection")
        expect(f"Escape in {mode} mode deselects everything and keeps the mode",
               (selected, len(e.call("get_selection")["items"]), counts_of(selection, BOX), selection["mode"]), (1, 0, (0, 0, 0), mode))
        if mode == "vertex":
            click([])
            e.call("set_mesh_component_mode", {"mode": "object"})
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    e.call("clear_mesh_component_selection")

    restore_last_selection(e, viewport)
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    escape_with_popups(e, viewport)
    e.call("set_mesh_component_mode", {"mode": "vertex"})

    # An open mesh: a one-sided rectangle, 4 boundary edges with valence-2
    # corners. Box out of the way first.
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": BOX, "translation": [0.0, 100.0, 0.0]})
    e.call("create_shape", {"scene_name": e.scene, "shape": "rectangle", "name": RECTANGLE,
                            "back_face": False, "motion_mode": "none"})
    e.advance(4)
    viewport = place_in_front_of_camera(e, RECTANGLE)
    x, y = left_of_centre(viewport)
    check_pick(e, viewport, RECTANGLE, x, y)
    e.call("set_mesh_component_mode", {"mode": "edge"})
    selection = click(["menu"])
    expect("Alt+click on a boundary edge -> stops at the outer corners (1 edge)", counts_of(selection, RECTANGLE)[1], 1)
    seed = entry_of(selection, RECTANGLE)["edges"][0] if counts_of(selection, RECTANGLE)[1] == 1 else [0, 1]
    expect("Alt+click again on the selected boundary loop -> the whole boundary (4 edges)",
           counts_of(click(["menu"]), RECTANGLE)[1], 4)
    expect("Alt+click once more -> back to the loop (1 edge)", counts_of(click(["menu"]), RECTANGLE)[1], 1)
    selection = e.call("select_mesh_loop", {"scene_name": e.scene, "node_name": RECTANGLE, "edge": seed, "kind": "boundary_loop"})
    expect("select_mesh_loop boundary_loop on the rectangle -> 4 edges", (selection["walked"], counts_of(selection, RECTANGLE)[1]), (4, 4))
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})


def run_transform_in_component_mode(e):
    """A node transform while a mesh component mode is active and the box is
    object-selected with no component selected (the gizmo is owned by the
    empty component selection, so the node-touched refresh must not run
    against the emptied node entries)."""
    e.call("clear_mesh_component_selection")
    e.call("select_items", {"scene_name": e.scene, "paths": [BOX]})
    e.advance()
    e.call("set_mesh_component_mode", {"mode": "face"})
    e.advance()
    state = e.call("get_transform_state")
    expect("face mode, box object-selected, no facets -> gizmo unanchored, no node entries",
           (state["component_mode"], state["selected_node_count"]), (False, 0))
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": BOX, "translation": [0.0, 1.0, 0.0]})
    e.advance(2)
    selection = e.call("get_mesh_component_selection")
    expect("set_node_transform in face mode keeps the editor alive (empty component selection)",
           (selection.get("mode"), e.counts(selection)), ("face", (0, 0, 0)))
    e.call("set_mesh_component_mode", {"mode": "object"})
    e.advance()
    expect("back to object mode -> the node gizmo drives the box again",
           e.call("get_transform_state")["selected_node_count"], 1)
    e.call("select_items", {"scene_name": e.scene, "paths": []})
    e.advance()


CC_BOX = "mm_cc_box"
FLAT_BOX = "mm_flat_box"


def wait_idle(e, tries=600):
    """Advance frames until no async mesh operation is pending, running or
    queued on the operation stack."""
    keys = ["pending", "running", "queued_operations", "pending_scene_commits"]
    for _ in range(tries):
        e.advance(1)
        status = e.call("get_async_status")
        if all(int(status.get(key, 0)) == 0 for key in keys):
            e.advance(1)
            return True
    return False


def geometry_counts(e, node_name):
    """(vertices, edges, facets) of node_name's first primitive."""
    info = e.call("get_mesh_geometry_info", {"scene_name": e.scene, "node_name": node_name})
    counts = info.get("counts", info)
    return (counts["vertices"], counts["edges"], counts["facets"])


def select_on(e, node_name, **kwargs):
    args = {"scene_name": e.scene, "node_name": node_name}
    args.update(kwargs)
    return e.call("select_mesh_components", args)


def undo_and_check(e, label, node_name, expected):
    e.call("undo")
    wait_idle(e)
    expect(f"{label}: undo restores the counts", geometry_counts(e, node_name), expected)


def ensure_cc_box(e):
    """The Catmull-Clark box the sections share, made by the first that needs it, out of the way of the pointer."""
    nodes = e.call("get_scene_nodes", {"scene_name": e.scene})["nodes"]
    if any(node["name"] == CC_BOX for node in nodes):
        return
    e.call("create_shape", {"scene_name": e.scene, "shape": "box", "name": CC_BOX, "steps": [0, 0, 0], "motion_mode": "none"})
    e.advance(4)
    e.call("catmull_clark", {"scene_name": e.scene, "node_name": CC_BOX})
    wait_idle(e)
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": CC_BOX, "translation": [0.0, -200.0, 0.0]})
    e.advance(2)


def hover_viewport(e):
    """Keyboard commands need the pointer over a viewport, and Delete and Ctrl+X its focus; the first hover also puts the
    Hotbar's node into the scene."""
    viewport = e.call("get_viewports")["viewports"][0]
    e.call("set_window_visibility", {"title": viewport["title"], "visible": True, "focus": True})
    x = viewport["x"] + (viewport["width"] / 2.0)
    y = viewport["y"] + (viewport["height"] / 2.0)
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
    e.advance(3)


def run_delete_dissolve(e):
    """Delete and dissolve (doc/plans/mesh_modeling.md section 4.3)."""
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    ensure_cc_box(e)
    base = geometry_counts(e, CC_BOX)
    expect("Catmull-Clark box -> 26 vertices, 48 edges, 24 facets", base, (26, 48, 24))
    v, ed, f = base

    # Delete faces (face mode, MCP, context by mode).
    e.call("set_mesh_component_mode", {"mode": "face"})
    select_on(e, CC_BOX, facets=[0])
    result = e.call("delete_mesh_components")
    expect("delete_mesh_components in face mode -> context by mode", result.get("queued"), True)
    wait_idle(e)
    expect("delete one facet -> facets minus one, edges and vertices kept (all still used)",
           geometry_counts(e, CC_BOX), (v, ed, f - 1))
    undo_and_check(e, "delete faces", CC_BOX, base)

    # A context whose mode does not match is refused.
    select_on(e, CC_BOX, facets=[0])
    check_refused("delete context vertices in face mode is refused",
                  lambda: e.call("delete_mesh_components", {"context": "vertices"}), "Delete needs a live selection")

    # Dissolve one interior edge (edge mode): its two quads join into a hexagon.
    seed = entry_of(e.call("get_mesh_component_selection"), CC_BOX)["edges"][0]
    e.call("set_mesh_component_mode", {"mode": "edge"})
    select_on(e, CC_BOX, edges=[seed])
    e.call("dissolve_mesh_components", {"kind": "edges", "dissolve_vertices": False})
    wait_idle(e)
    expect("dissolve one edge (dissolve_vertices off) -> one hexagon: facets minus one, edges minus one",
           geometry_counts(e, CC_BOX), (v, ed - 1, f - 1))
    undo_and_check(e, "dissolve edges", CC_BOX, base)

    # Dissolve one vertex (vertex mode): its facets join. Its valence comes
    # from an expand to edge mode.
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    select_on(e, CC_BOX, vertices=[0])
    e.call("set_mesh_component_mode", {"mode": "edge", "conversion": "expand"})
    valence = counts_of(e.call("get_mesh_component_selection"), CC_BOX)[1]
    check_true("vertex 0 has valence 3 or 4", valence in (3, 4), f"got {valence}")
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    select_on(e, CC_BOX, vertices=[0])
    e.call("dissolve_mesh_components", {})
    wait_idle(e)
    expect(f"dissolve a valence-{valence} vertex -> its {valence} facets join, it and its edges go",
           geometry_counts(e, CC_BOX), (v - 1, ed - valence, f - (valence - 1)))
    undo_and_check(e, "dissolve vertices", CC_BOX, base)

    # Dissolve faces: two adjacent facets (those of the seed edge) join.
    e.call("set_mesh_component_mode", {"mode": "edge"})
    select_on(e, CC_BOX, edges=[seed])
    e.call("set_mesh_component_mode", {"mode": "face", "conversion": "expand"})
    facets = entry_of(e.call("get_mesh_component_selection"), CC_BOX)["facets"]
    expect("expand from the seed edge -> its 2 facets", len(facets), 2)
    e.call("dissolve_mesh_components", {"kind": "faces"})
    wait_idle(e)
    expect("dissolve two adjacent facets -> facets minus one, edges minus one",
           geometry_counts(e, CC_BOX), (v, ed - 1, f - 1))
    undo_and_check(e, "dissolve faces", CC_BOX, base)

    # The keys, with the pointer over a viewport (and the box in front of the
    # camera, so the keys reach the viewport).
    viewport = place_in_front_of_camera(e, CC_BOX, distance=5.0)
    x = viewport["x"] + (viewport["width"] / 2.0)
    y = viewport["y"] + (viewport["height"] / 2.0)
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
    e.advance(3)
    # Object-selected too: Selection.delete / Selection.cut would remove the
    # node if they consumed the keys.
    e.call("select_items", {"scene_name": e.scene, "paths": [CC_BOX]})
    e.advance()
    e.call("set_mesh_component_mode", {"mode": "face"})
    select_on(e, CC_BOX, facets=[0])
    e.key("delete", [])
    wait_idle(e)
    expect("Delete key in face mode deletes the facet, not the node",
           geometry_counts(e, CC_BOX), (v, ed, f - 1))
    undo_and_check(e, "Delete key", CC_BOX, base)
    e.call("set_mesh_component_mode", {"mode": "edge"})
    select_on(e, CC_BOX, edges=[seed])
    e.key("x", ["ctrl"])
    wait_idle(e)
    after = geometry_counts(e, CC_BOX)
    check_true("Ctrl+X in edge mode dissolves the edge (facets minus one)", after[2] == f - 1, f"got {after}")
    undo_and_check(e, "Ctrl+X", CC_BOX, base)
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    e.call("select_items", {"scene_name": e.scene, "paths": []})
    e.advance()
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": CC_BOX, "translation": [0.0, -200.0, 0.0]})
    e.advance(2)

    # Limited dissolve: the plain box is unchanged (90 degree dihedrals); a box
    # with subdivided flat sides goes back to the plain box.
    e.call("dissolve_limited", {"scene_name": e.scene, "node_name": BOX})
    wait_idle(e)
    expect("limited dissolve on the plain box changes nothing", geometry_counts(e, BOX), (8, 12, 6))
    e.call("create_shape", {"scene_name": e.scene, "shape": "box", "name": FLAT_BOX, "steps": [1, 1, 1], "motion_mode": "none"})
    e.advance(4)
    flat = geometry_counts(e, FLAT_BOX)
    check_true("stepped box has subdivided flat sides", flat[2] > 6, f"got {flat}")
    e.call("dissolve_limited", {"scene_name": e.scene, "node_name": FLAT_BOX})
    wait_idle(e)
    expect("limited dissolve on the stepped box -> the plain box (8, 12, 6)", geometry_counts(e, FLAT_BOX), (8, 12, 6))
    undo_and_check(e, "limited dissolve", FLAT_BOX, flat)


def vertex_position(e, node_name, vertex):
    elements = e.call("get_mesh_attribute_values", {
        "scene_name": e.scene, "node_name": node_name, "domain": "vertex", "indices": [vertex]
    })["elements"]
    position = elements[0]["position"]
    if isinstance(position, dict):
        return [position["x"], position["y"], position["z"]]
    return list(position)


def run_merge(e):
    """Merge (doc/plans/mesh_modeling.md section 4.4)."""
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    ensure_cc_box(e)
    base = geometry_counts(e, CC_BOX)
    expect("merge: Catmull-Clark box at its base counts", base, (26, 48, 24))
    v, ed, f = base

    # Two adjacent vertices: the endpoints of an edge of facet 0.
    e.call("set_mesh_component_mode", {"mode": "face"})
    select_on(e, CC_BOX, facets=[0])
    seed = entry_of(e.call("get_mesh_component_selection"), CC_BOX)["edges"][0]
    pair = sorted(seed)
    # Merging an edge's two endpoints collapses the edge; its two quads become
    # triangles, so the facet count stays.
    merged = (v - 1, ed - 1, f)

    e.call("set_mesh_component_mode", {"mode": "vertex"})
    select_on(e, CC_BOX, vertices=pair)
    result = e.call("merge_mesh_vertices", {})
    expect("merge_mesh_vertices default type -> at_center", result.get("type"), "at_center")
    wait_idle(e)
    expect("merge at center of two adjacent vertices -> (v-1, e-1, f)", geometry_counts(e, CC_BOX), merged)
    after = entry_of(e.call("get_mesh_component_selection"), CC_BOX)
    expect("merge at center: the survivor is the selection", after["vertices"], [pair[0]])
    undo_and_check(e, "merge at center", CC_BOX, base)

    e.call("set_mesh_component_mode", {"mode": "edge"})
    select_on(e, CC_BOX, edges=[seed])
    e.call("merge_mesh_vertices", {"type": "collapse"})
    wait_idle(e)
    expect("collapse one edge -> (v-1, e-1, f)", geometry_counts(e, CC_BOX), merged)
    undo_and_check(e, "collapse", CC_BOX, base)

    target = [0.125, 0.25, 0.375]
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    select_on(e, CC_BOX, vertices=pair)
    e.call("merge_mesh_vertices", {"type": "at_position", "position": target})
    wait_idle(e)
    expect("merge at position -> (v-1, e-1, f)", geometry_counts(e, CC_BOX), merged)
    position = vertex_position(e, CC_BOX, pair[0])
    check_true("merge at position: the survivor is at the position",
               all(abs(a - b) < 1e-5 for a, b in zip(position, target)), f"got {position}")
    undo_and_check(e, "merge at position", CC_BOX, base)

    # at_position without a position is refused.
    select_on(e, CC_BOX, vertices=pair)
    check_refused("merge at_position without position is refused",
                  lambda: e.call("merge_mesh_vertices", {"type": "at_position"}), "needs position")

    # The M key (merge at center), with the pointer over a viewport.
    viewport = place_in_front_of_camera(e, CC_BOX, distance=5.0)
    x = viewport["x"] + (viewport["width"] / 2.0)
    y = viewport["y"] + (viewport["height"] / 2.0)
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
    e.advance(3)
    select_on(e, CC_BOX, vertices=pair)
    e.key("m", [])
    wait_idle(e)
    expect("M key in vertex mode merges at center -> (v-1, e-1, f)", geometry_counts(e, CC_BOX), merged)
    undo_and_check(e, "M key", CC_BOX, base)
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": CC_BOX, "translation": [0.0, -200.0, 0.0]})
    e.advance(2)

    # Merge by distance on the whole plain box: nothing is closer than 1e-4.
    e.call("merge_mesh_by_distance", {"scene_name": e.scene, "node_name": BOX})
    wait_idle(e)
    expect("merge by distance 1e-4 on the plain box changes nothing", geometry_counts(e, BOX), (8, 12, 6))

    # The four vertices of one box face, with a threshold above the face
    # diagonal: they form one cluster and collapse to one vertex. The face
    # goes, its four neighbours become triangles, the four side edges stay:
    # (8 - 3, 12 - 4, 6 - 1). A threshold that merges the whole box is
    # checked by run_empty_results().
    face_vertices = e.call("get_mesh_attribute_values", {
        "scene_name": e.scene, "node_name": BOX, "domain": "facet", "indices": [0]
    })["elements"][0]["vertices"]
    corners = [vertex_position(e, BOX, vertex) for vertex in face_vertices]
    face_diagonal = max(sum((a - b) ** 2 for a, b in zip(p, q)) ** 0.5 for p in corners for q in corners)
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    select_on(e, BOX, vertices=face_vertices)
    e.call("merge_mesh_by_distance", {"scene_name": e.scene, "node_name": BOX, "threshold": face_diagonal * 1.01})
    wait_idle(e)
    expect("merge by distance of one face's vertices above its diagonal -> (5, 8, 5)", geometry_counts(e, BOX), (5, 8, 5))
    undo_and_check(e, "merge by distance", BOX, (8, 12, 6))
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})


def run_subdivide_edges(e):
    """Subdivide edges (doc/plans/mesh_modeling.md section 4.5) on the plain box."""
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    base = (8, 12, 6)
    expect("subdivide: plain box at its base counts", geometry_counts(e, BOX), base)
    face_vertices = e.call("get_mesh_attribute_values", {
        "scene_name": e.scene, "node_name": BOX, "domain": "facet", "indices": [0]
    })["elements"][0]["vertices"]
    opposite = [sorted([face_vertices[0], face_vertices[1]]), sorted([face_vertices[2], face_vertices[3]])]

    # Two opposite edges of one face, one cut: the face becomes two quads
    # joined by one inner edge, its two neighbours get a boundary vertex:
    # (8 + 2, 12 + 2 + 1, 6 + 1).
    for cuts, expected in ((1, (10, 15, 7)), (2, (12, 18, 8))):
        e.call("set_mesh_component_mode", {"mode": "edge"})
        select_on(e, BOX, edges=opposite)
        result = e.call("subdivide_mesh_edges", {"scene_name": e.scene, "node_name": BOX, "cuts": cuts})
        expect(f"subdivide_mesh_edges cuts {cuts} queued", result.get("queued"), True)
        wait_idle(e)
        expect(f"subdivide two opposite edges, cuts {cuts} -> {expected}", geometry_counts(e, BOX), expected)
        edges = entry_of(e.call("get_mesh_component_selection"), BOX)["edges"]
        expect(f"subdivide cuts {cuts}: the selection is the {cuts} inner edge(s)", len(edges), cuts)
        check_true(f"subdivide cuts {cuts}: the inner edges join new vertices",
                   all(min(edge) >= 8 for edge in edges), str(edges))
        undo_and_check(e, f"subdivide two opposite edges, cuts {cuts}", BOX, base)

    # Every edge, one cut: each face becomes a 3 x 3 vertex grid of four
    # quads around a new centre vertex: (8 + 12 + 6, 24 + 6 * 4, 6 * 4).
    e.call("set_mesh_component_mode", {"mode": "edge"})
    e.call("select_all_mesh_components", {"scene_name": e.scene, "node_name": BOX})
    e.call("subdivide_mesh_edges", {"scene_name": e.scene, "node_name": BOX})
    wait_idle(e)
    expect("subdivide every edge, cuts 1 -> (26, 48, 24)", geometry_counts(e, BOX), (26, 48, 24))
    edges = entry_of(e.call("get_mesh_component_selection"), BOX)["edges"]
    expect("subdivide every edge: the selection is the 24 inner edges", len(edges), 24)
    undo_and_check(e, "subdivide every edge", BOX, base)

    # Without a live selection the tool is refused.
    e.call("clear_mesh_component_selection")
    check_refused("subdivide without a selection is refused",
                  lambda: e.call("subdivide_mesh_edges", {"scene_name": e.scene, "node_name": BOX}), "needs a live selection")
    e.call("set_mesh_component_mode", {"mode": "object"})


def vertex_positions(e, node_name, vertices):
    """{vertex: [x, y, z]} (mesh-local) of node_name's first primitive."""
    elements = e.call("get_mesh_attribute_values", {
        "scene_name": e.scene, "node_name": node_name, "domain": "vertex", "indices": list(vertices)
    })["elements"]
    result = {}
    for element in elements:
        position = element["position"]
        if isinstance(position, dict):
            position = [position["x"], position["y"], position["z"]]
        result[element["index"]] = list(position)
    return result


def distance(a, b):
    return math.sqrt(sum((x - y) ** 2 for x, y in zip(a, b)))


def near(a, b, tolerance=1e-4):
    return distance(a, b) <= tolerance


def corner_texcoord(e, node_name, corner):
    element = e.call("get_mesh_attribute_values", {
        "scene_name": e.scene, "node_name": node_name, "domain": "corner", "indices": [corner]
    })["elements"][0]
    value = element.get("attributes", {}).get("corner_texcoord_0")
    if (not isinstance(value, dict)) or (not value.get("present", False)):
        return None
    return list(value["value"])


def undo_count(e):
    return len(e.call("get_undo_redo_stack")["undo"])


def run_slide(e):
    """Edge slide and vertex slide (doc/plans/mesh_modeling.md section 4.6,
    doc/editor/transform.md "Scalar edits") on the Catmull-Clark box."""
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    ensure_cc_box(e)
    e.call("set_node_transform", {
        "scene_name": e.scene, "node_name": CC_BOX,
        "translation": [0.0, -200.0, 0.0], "rotation_xyzw": [0.0, 0.0, 0.0, 1.0]
    })
    e.advance(2)
    base = geometry_counts(e, CC_BOX)
    expect("slide: Catmull-Clark box at its base counts", base, (26, 48, 24))
    p = vertex_positions(e, CC_BOX, range(base[0]))

    # The middle edge loop: the edges whose two vertices lie at y = 0.
    e.call("set_mesh_component_mode", {"mode": "edge"})
    e.call("select_all_mesh_components", {"scene_name": e.scene, "node_name": CC_BOX})
    edges = entry_of(e.call("get_mesh_component_selection"), CC_BOX)["edges"]
    middle = sorted(sorted(edge) for edge in edges if abs(p[edge[0]][1]) < 1e-5 and abs(p[edge[1]][1]) < 1e-5)
    expect("the box's middle loop has 8 edges", len(middle), 8)
    loop_vertices = sorted({v for edge in middle for v in edge})
    expect("the middle loop has 8 vertices", len(loop_vertices), 8)
    # Each loop vertex's rails: its neighbours above and below the loop.
    rail = {}
    for v in loop_vertices:
        neighbours = [edge[0] if edge[1] == v else edge[1] for edge in edges if v in edge]
        up = [n for n in neighbours if p[n][1] > 1e-5]
        down = [n for n in neighbours if p[n][1] < -1e-5]
        expect(f"loop vertex {v} has one rail up and one down", (len(up), len(down)), (1, 1))
        rail[v] = {"up": up[0], "down": down[0]}

    def select_loop():
        e.call("set_mesh_component_mode", {"mode": "edge"})
        e.call("select_mesh_loop", {"scene_name": e.scene, "node_name": CC_BOX, "edge": middle[0], "kind": "edge_loop"})
        loop = sorted(sorted(edge) for edge in entry_of(e.call("get_mesh_component_selection"), CC_BOX)["edges"])
        return loop

    expect("select_mesh_loop from a middle edge -> the 8 middle edges", select_loop(), middle)

    def slide(label, **kwargs):
        args = {"kind": "edge"}
        args.update(kwargs)
        result = e.call("slide_mesh_components", args)
        wait_idle(e)
        expect(f"{label}: topology unchanged", geometry_counts(e, CC_BOX), base)
        return result, vertex_positions(e, CC_BOX, loop_vertices)

    def undo_slide(label):
        e.call("undo")
        wait_idle(e)
        after = vertex_positions(e, CC_BOX, loop_vertices)
        check_true(f"{label}: undo restores the positions", all(near(after[v], p[v], 1e-6) for v in loop_vertices),
                   str({v: after[v] for v in loop_vertices[:2]}))

    # Factor 0.5: every loop vertex halfway toward one rail side, all on the same side.
    result, after = slide("edge slide 0.5", factor=0.5)
    expect("edge slide 0.5: 8 slide vertices in 1 loop, 8 moved",
           (result.get("slide_vertices"), result.get("loops"), result.get("moved_vertices")), (8, 1, 8))
    side = "up" if after[loop_vertices[0]][1] > 0.0 else "down"
    other = "down" if side == "up" else "up"
    midpoints = {v: [(a + b) * 0.5 for a, b in zip(p[v], p[rail[v][side]])] for v in loop_vertices}
    check_true(f"edge slide 0.5: every loop vertex at the midpoint of its {side} rail",
               all(near(after[v], midpoints[v]) for v in loop_vertices),
               f"vertex {loop_vertices[0]} at {after[loop_vertices[0]]}, expected {midpoints[loop_vertices[0]]}")

    # Correct UVs: a slid corner of a facet on the slid side takes the
    # texcoord of its new position, halfway along the facet's edge.
    v = loop_vertices[0]
    target = rail[v][side]
    facet_corners = None
    for facet in range(base[2]):
        element = e.call("get_mesh_attribute_values", {
            "scene_name": e.scene, "node_name": CC_BOX, "domain": "facet", "indices": [facet]
        })["elements"][0]
        if (v in element["vertices"]) and (target in element["vertices"]):
            facet_corners = dict(zip(element["vertices"], element["corners"]))
            break
    check_true("a facet holds the loop vertex and its rail end", facet_corners is not None)
    if facet_corners is not None:
        uv_slid = corner_texcoord(e, CC_BOX, facet_corners[v])
        uv_end = corner_texcoord(e, CC_BOX, facet_corners[target])
        undo_slide("edge slide 0.5")
        uv_start = corner_texcoord(e, CC_BOX, facet_corners[v])
        check_true("the Catmull-Clark box has corner texcoords", uv_start is not None and uv_slid is not None)
        if (uv_start is not None) and (uv_slid is not None):
            expected_uv = [(a + b) * 0.5 for a, b in zip(uv_start, uv_end)]
            check_true("edge slide 0.5: the slid corner's texcoord is re-interpolated (halfway along the facet edge)",
                       near(uv_slid, expected_uv, 1e-4), f"got {uv_slid}, expected {expected_uv} (start {uv_start})")
            check_true("undo restores the corner texcoord", near(corner_texcoord(e, CC_BOX, facet_corners[v]), uv_start, 1e-6))
    else:
        undo_slide("edge slide 0.5")

    # Factor -0.5: the other side.
    select_loop()
    _, after = slide("edge slide -0.5", factor=-0.5)
    midpoints = {v: [(a + b) * 0.5 for a, b in zip(p[v], p[rail[v][other]])] for v in loop_vertices}
    check_true(f"edge slide -0.5: every loop vertex at the midpoint of its {other} rail",
               all(near(after[v], midpoints[v]) for v in loop_vertices),
               f"vertex {loop_vertices[0]} at {after[loop_vertices[0]]}, expected {midpoints[loop_vertices[0]]}")
    undo_slide("edge slide -0.5")

    # Even: every vertex moves the same distance (the rails differ in length).
    rail_lengths = sorted(round(distance(p[v], p[rail[v][side]]), 5) for v in loop_vertices)
    check_true("the loop's rails differ in length (even is observable)", rail_lengths[0] != rail_lengths[-1], str(rail_lengths))
    select_loop()
    _, after = slide("edge slide 0.5 even", factor=0.5, even=True)
    moved = [distance(after[v], p[v]) for v in loop_vertices]
    check_true("edge slide 0.5 even: every loop vertex moved the same distance",
               (max(moved) - min(moved)) < 1e-4 and min(moved) > 1e-3, str([round(m, 5) for m in moved]))
    undo_slide("edge slide even")

    # Even + flipped: every vertex ends the same distance from its rail end.
    select_loop()
    _, after = slide("edge slide 0.5 even flipped", factor=0.5, even=True, flipped=True)
    to_end = [distance(after[v], p[rail[v][side]]) for v in loop_vertices]
    check_true("edge slide 0.5 even flipped: every loop vertex ends the same distance from its rail end",
               (max(to_end) - min(to_end)) < 1e-4, str([round(d, 5) for d in to_end]))
    undo_slide("edge slide even flipped")

    # Refused: three selected edges at one vertex.
    corner = min(range(base[0]), key=lambda i: -(p[i][0] + p[i][1] + p[i][2]))
    corner_edges = [edge for edge in edges if corner in edge]
    select_on(e, CC_BOX, edges=corner_edges)
    check_refused("edge slide with a vertex on 3 selected edges is refused",
                  lambda: e.call("slide_mesh_components", {"kind": "edge", "factor": 0.5}), "on one or two selected edges")

    # Vertex slide: one vertex onto a neighbour.
    v = loop_vertices[0]
    n = rail[v]["up"]
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    select_on(e, CC_BOX, vertices=[v])
    direction = [b - a for a, b in zip(p[v], p[n])]
    result = e.call("slide_mesh_components", {"kind": "vertex", "factor": 1.0, "direction": direction})
    wait_idle(e)
    expect("vertex slide: 1 slide vertex, 1 moved", (result.get("slide_vertices"), result.get("moved_vertices")), (1, 1))
    position = vertex_positions(e, CC_BOX, [v])[v]
    check_true("vertex slide factor 1 lands on the neighbour", near(position, p[n]), f"got {position}, expected {p[n]}")
    e.call("undo")
    wait_idle(e)
    check_true("vertex slide: undo restores the vertex", near(vertex_positions(e, CC_BOX, [v])[v], p[v], 1e-6))

    # Transform mode edge_slide: the gizmo / numeric translation drives the
    # slide - the translation projected on the first slide vertex's rail is
    # the factor, so every loop vertex moves the same fraction of its rail.
    e.call("set_transform_mode", {"mode": "edge_slide"})
    select_loop()
    e.advance(2)
    anchor = e.call("get_transform_state")["anchor_frame"]["translation"]
    e.call("transform_selection", {"translation": [anchor[0], anchor[1] + 0.05, anchor[2]]})
    wait_idle(e)
    after = vertex_positions(e, CC_BOX, loop_vertices)
    fractions = []
    off_rail = 0.0
    for v in loop_vertices:
        rail_vector = [b - a for a, b in zip(p[v], p[rail[v]["up"]])]
        moved = [b - a for a, b in zip(p[v], after[v])]
        t = sum(a * b for a, b in zip(moved, rail_vector)) / sum(c * c for c in rail_vector)
        fractions.append(t)
        off_rail = max(off_rail, distance(moved, [t * c for c in rail_vector]))
    check_true("transform mode edge_slide: an upward translation slides every loop vertex the same fraction up its rail",
               (min(fractions) > 1e-3) and ((max(fractions) - min(fractions)) < 1e-3) and (off_rail < 1e-4),
               f"fractions {[round(t, 5) for t in fractions]}, off rail {off_rail:.6f}")
    expect("transform mode edge_slide: the undo entry is the edge slide", e.call("get_undo_redo_stack")["undo"][-1]["description"], "Edge Slide")
    expect("transform mode edge_slide: topology unchanged", geometry_counts(e, CC_BOX), base)
    undo_slide("transform mode edge_slide")
    e.call("set_transform_mode", {"mode": "move"})

    # The G key in a viewport: live slide, cancelled and confirmed.
    viewport = place_in_front_of_camera(e, CC_BOX, distance=5.0)
    x = viewport["x"] + (viewport["width"] / 2.0)
    y = viewport["y"] + (viewport["height"] / 2.0)
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
    e.advance(3)

    def start_g_slide(label):
        select_loop()
        e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
        e.advance(2)
        e.key("g", [])
        drag_scale(e, 0.2)
        live = vertex_positions(e, CC_BOX, loop_vertices)
        largest = max(distance(live[v], p[v]) for v in loop_vertices)
        check_true(f"{label}: the scale moves the loop", largest > 1e-5,
                   f"largest displacement {largest:.5f}")
        scale = e.call("get_transform_state")["amount_scale"]
        check_true(f"{label}: the slide has a scale of both sides", (scale["label"], scale["kind"], scale["least"], scale["greatest"]) == ("Slide", "fraction", -1.0, 1.0)
                   and (0.0 < abs(scale["value"]) < 1.0), str(scale))

    before_undo = undo_count(e)
    start_g_slide("cancel_component_edit")
    result = e.call("cancel_component_edit")
    e.advance(2)
    expect("cancel_component_edit cancels the running slide", result.get("cancelled"), True)
    restored = vertex_positions(e, CC_BOX, loop_vertices)
    check_true("cancel_component_edit: positions back at the start", all(near(restored[v], p[v], 0.0) for v in loop_vertices),
               str({v: restored[v] for v in loop_vertices[:2]}))
    wait_idle(e)
    expect("cancel_component_edit: no undo entry", undo_count(e), before_undo)
    expect("cancel_component_edit with nothing active -> cancelled false", e.call("cancel_component_edit").get("cancelled"), False)

    start_g_slide("Escape")
    try:
        e.call("undo")
        check_true("undo over MCP during a G slide is refused", False, "no error")
    except RuntimeError as error:
        check_true("undo over MCP during a G slide is refused", "slide" in str(error), str(error))
    expect("the refused undo leaves the undo count", undo_count(e), before_undo)
    e.key("escape", [])
    wait_idle(e)
    restored = vertex_positions(e, CC_BOX, loop_vertices)
    check_true("Escape: positions back at the start", all(near(restored[v], p[v], 0.0) for v in loop_vertices))
    expect("Escape: no undo entry", undo_count(e), before_undo)

    # Delete during the slide: the component commands decline while a modal
    # component edit runs, so nothing is deleted and no entry is queued.
    start_g_slide("Delete during a G slide")
    e.key("delete", [])
    e.advance(2)
    wait_idle(e)
    expect("Delete during a G slide deletes nothing", geometry_counts(e, CC_BOX), base)
    expect("Delete during a G slide queues no operation", undo_count(e), before_undo)
    e.key("escape", [])
    wait_idle(e)
    restored = vertex_positions(e, CC_BOX, loop_vertices)
    check_true("Delete during a G slide: Escape still cancels the slide", all(near(restored[v], p[v], 0.0) for v in loop_vertices))
    expect("Delete during a G slide: no undo entry after Escape", undo_count(e), before_undo)

    start_g_slide("Enter")
    live = vertex_positions(e, CC_BOX, loop_vertices)
    e.key("enter", [])
    wait_idle(e)
    expect("Enter confirms the G slide: one undo entry", undo_count(e), before_undo + 1)
    expect("the undo entry is the edge slide", e.call("get_undo_redo_stack")["undo"][-1]["description"], "Edge Slide")
    committed = vertex_positions(e, CC_BOX, loop_vertices)
    check_true("Enter keeps the slid positions", all(near(committed[v], live[v], 1e-5) for v in loop_vertices))
    expect("G slide: topology unchanged", geometry_counts(e, CC_BOX), base)
    undo_slide("G slide")

    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": CC_BOX, "translation": [0.0, -200.0, 0.0]})
    e.advance(2)


OCTAHEDRON = "mm_octahedron"


def run_loop_cut(e):
    """Loop cut (doc/plans/mesh_modeling.md section 4.5,
    doc/editor/mesh_modeling.md): loop_cut_mesh and the Ctrl+R gesture."""
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    base = (8, 12, 6)
    expect("loop cut: plain box at its base counts", geometry_counts(e, BOX), base)
    p = vertex_positions(e, BOX, range(base[0]))
    y_min = min(v[1] for v in p.values())
    y_max = max(v[1] for v in p.values())
    vertical = None
    for a in range(base[0]):
        for b in range(a + 1, base[0]):
            if near([p[a][0], p[a][2]], [p[b][0], p[b][2]], 1e-6) and abs(p[a][1] - p[b][1]) > 1e-3:
                vertical = [a, b]
                break
        if vertical is not None:
            break
    check_true("the box has a vertical edge", vertical is not None)
    if vertical is None:
        return

    def loop_cut(node_name, edge, **kwargs):
        args = {"scene_name": e.scene, "node_name": node_name, "edge": edge}
        args.update(kwargs)
        result = e.call("loop_cut_mesh", args)
        wait_idle(e)
        return result

    def new_vertex_heights():
        after = vertex_positions(e, BOX, range(8, geometry_counts(e, BOX)[0]))
        return [(v[1] - y_min) / (y_max - y_min) for v in after.values()]

    # Cuts 1 from a vertical edge: the ring is the 4 vertical edges (closed),
    # one horizontal loop around the sides: (8 + 4, 12 + 4 + 4, 6 + 4).
    e.call("set_mesh_component_mode", {"mode": "face"})
    before_undo = undo_count(e)
    result = loop_cut(BOX, vertical)
    expect("loop_cut_mesh from a vertical box edge: a closed ring of 4",
           (result.get("ring_length"), result.get("ring_closed")), (4, True))
    expect("loop_cut_mesh cuts 1 -> (12, 20, 10)", geometry_counts(e, BOX), (12, 20, 10))
    selection = e.call("get_mesh_component_selection")
    expect("loop cut switches to edge mode", selection.get("mode"), "edge")
    edges = entry_of(selection, BOX)["edges"]
    expect("loop cut cuts 1: the selection is the 4 inner edges", len(edges), 4)
    check_true("loop cut cuts 1: the inner edges join new vertices", all(min(edge) >= 8 for edge in edges), str(edges))
    heights = new_vertex_heights()
    check_true("loop cut factor 0: the new loop at half height", all(abs(h - 0.5) < 1e-4 for h in heights), str(heights))
    expect("loop cut: one undo entry", undo_count(e), before_undo + 1)
    expect("loop cut: the undo entry is the loop cut", e.call("get_undo_redo_stack")["undo"][-1]["description"], "Loop Cut")
    undo_and_check(e, "loop cut cuts 1", BOX, base)
    expect("loop cut: one undo step removes it", undo_count(e), before_undo)

    # Cuts 2: two loops, (8 + 8, 12 + 8 + 8, 6 + 8).
    loop_cut(BOX, vertical, cuts=2)
    expect("loop_cut_mesh cuts 2 -> (16, 28, 14)", geometry_counts(e, BOX), (16, 28, 14))
    expect("loop cut cuts 2: the selection is the 8 inner edges",
           len(entry_of(e.call("get_mesh_component_selection"), BOX)["edges"]), 8)
    undo_and_check(e, "loop cut cuts 2", BOX, base)

    # Factor 0.5: the new loop slides halfway to one rail end, 3/4 (or 1/4)
    # of the height; every loop vertex at the same height.
    result = loop_cut(BOX, vertical, factor=0.5)
    expect("loop cut factor 0.5: 4 slide vertices in 1 loop, 4 moved",
           (result.get("slide_vertices"), result.get("loops"), result.get("moved_vertices")), (4, 1, 4))
    heights = new_vertex_heights()
    check_true("loop cut factor 0.5: the new loop at 3/4 (or 1/4) of the height",
               (len(heights) == 4) and all(abs(abs(h - 0.5) - 0.25) < 1e-4 for h in heights) and (max(heights) - min(heights) < 1e-4),
               str(heights))
    expect("loop cut factor 0.5: cut and slide are one undo entry", undo_count(e), before_undo + 1)
    undo_and_check(e, "loop cut factor 0.5", BOX, base)

    # The Catmull-Clark box: the ring from a middle edge closes across a quad
    # around the box (8 edges): (26 + 8, 48 + 16, 24 + 8).
    ensure_cc_box(e)
    cc_base = geometry_counts(e, CC_BOX)
    expect("loop cut: Catmull-Clark box at its base counts", cc_base, (26, 48, 24))
    cc_p = vertex_positions(e, CC_BOX, range(cc_base[0]))
    e.call("select_all_mesh_components", {"scene_name": e.scene, "node_name": CC_BOX})
    cc_edges = entry_of(e.call("get_mesh_component_selection"), CC_BOX)["edges"]
    middle = [edge for edge in cc_edges if abs(cc_p[edge[0]][1]) < 1e-5 and abs(cc_p[edge[1]][1]) < 1e-5]
    e.call("clear_mesh_component_selection")
    check_true("the Catmull-Clark box has a middle edge", len(middle) > 0)
    if len(middle) > 0:
        result = loop_cut(CC_BOX, middle[0])
        expect("loop_cut_mesh on the Catmull-Clark box: a closed ring of 8",
               (result.get("ring_length"), result.get("ring_closed")), (8, True))
        expect("loop cut on the Catmull-Clark box -> (34, 64, 32)", geometry_counts(e, CC_BOX), (34, 64, 32))
        expect("loop cut on the Catmull-Clark box: the selection is the 8 inner edges",
               len(entry_of(e.call("get_mesh_component_selection"), CC_BOX)["edges"]), 8)
        undo_and_check(e, "loop cut on the Catmull-Clark box", CC_BOX, cc_base)

    # A seed without a quad facet (an all-triangle octahedron): the edge
    # alone is cut, its two triangles fan: (6 + 1, 12 + 3, 8 + 2).
    e.call("create_shape", {"scene_name": e.scene, "shape": "regular_polyhedron", "kind": "octahedron",
                            "name": OCTAHEDRON, "motion_mode": "none"})
    e.advance(4)
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": OCTAHEDRON, "translation": [0.0, 300.0, 0.0]})
    e.advance(2)
    tri_base = geometry_counts(e, OCTAHEDRON)
    expect("loop cut: octahedron at its base counts", tri_base, (6, 12, 8))
    tri_face = e.call("get_mesh_attribute_values", {
        "scene_name": e.scene, "node_name": OCTAHEDRON, "domain": "facet", "indices": [0]
    })["elements"][0]["vertices"]
    result = loop_cut(OCTAHEDRON, [tri_face[0], tri_face[1]], factor=0.5)
    expect("loop cut of a triangle edge: the ring is the edge alone, no inner edges, no slide",
           (result.get("ring_length"), result.get("inner_edges"), result.get("slide_vertices")), (1, 0, 0))
    expect("loop cut of a triangle edge -> (7, 15, 10)", geometry_counts(e, OCTAHEDRON), (7, 15, 10))
    expect("loop cut of a triangle edge selects nothing",
           counts_of(e.call("get_mesh_component_selection"), OCTAHEDRON), (0, 0, 0))
    undo_and_check(e, "loop cut of a triangle edge", OCTAHEDRON, tri_base)

    # Ctrl+R in a viewport, over the box's left (vertical) edge.
    e.call("clear_mesh_component_selection")
    viewport = place_in_front_of_camera(e, BOX)
    x, y = left_of_centre(viewport)
    check_pick(e, viewport, BOX, x, y)
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
    e.advance(3)
    e.call("set_mesh_component_mode", {"mode": "face"})
    before_undo = undo_count(e)

    e.key("r", ["ctrl"])
    e.key("escape", [])
    wait_idle(e)
    expect("Ctrl+R, Escape in the preview: the box unchanged", geometry_counts(e, BOX), base)
    expect("Ctrl+R, Escape in the preview: no undo entry", undo_count(e), before_undo)
    expect("Ctrl+R, Escape in the preview: face mode kept", e.call("get_mesh_component_selection").get("mode"), "face")

    e.key("r", ["ctrl"])
    e.call("mouse_wheel", {"x": x, "y": y, "dy": 1.0})
    e.advance(2)
    e.call("mouse_click", {"x": x, "y": y})
    e.advance(3)
    expect("Ctrl+R, wheel, click: two loops cut", geometry_counts(e, BOX), (16, 28, 14))
    try:
        e.call("undo")
        check_true("undo over MCP during the loop cut slide is refused", False, "no error")
    except RuntimeError as error:
        check_true("undo over MCP during the loop cut slide is refused", "slide" in str(error), str(error))
    drag_scale(e, 0.3)
    e.key("enter", [])
    wait_idle(e)
    expect("Ctrl+R, wheel, click, drag, Enter: two loops cut", geometry_counts(e, BOX), (16, 28, 14))
    expect("Ctrl+R gesture: one undo entry", undo_count(e), before_undo + 1)
    expect("Ctrl+R gesture: the undo entry is the loop cut", e.call("get_undo_redo_stack")["undo"][-1]["description"], "Loop Cut")
    heights = new_vertex_heights()
    check_true("Ctrl+R gesture: the loops slid with the scale",
               (len(heights) == 8) and any((abs(h - (1.0 / 3.0)) > 1e-3) and (abs(h - (2.0 / 3.0)) > 1e-3) for h in heights),
               str([round(h, 4) for h in heights]))
    undo_and_check(e, "Ctrl+R gesture", BOX, base)
    expect("Ctrl+R gesture: one undo step removes it", undo_count(e), before_undo)

    e.call("set_mesh_component_mode", {"mode": "face"})
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
    e.advance(3)
    e.key("r", ["ctrl"])
    e.call("mouse_click", {"x": x, "y": y})
    e.advance(3)
    expect("Ctrl+R, click: the loop is cut while sliding", geometry_counts(e, BOX), (12, 20, 10))
    drag_scale(e, 0.3)
    e.key("escape", [])
    wait_idle(e)
    expect("Escape in the loop cut slide: the box unchanged", geometry_counts(e, BOX), base)
    expect("Escape in the loop cut slide: no undo entry", undo_count(e), before_undo)
    expect("Escape in the loop cut slide: face mode back", e.call("get_mesh_component_selection").get("mode"), "face")
    restored = vertex_positions(e, BOX, range(base[0]))
    check_true("Escape in the loop cut slide: positions back", all(near(restored[v], p[v], 0.0) for v in range(base[0])))

    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": BOX,
                                  "translation": [0.0, 1.0, 0.0], "rotation_xyzw": [0.0, 0.0, 0.0, 1.0]})
    e.advance(2)


def run_empty_results(e):
    """Operations whose result has no facet: the mesh keeps an empty
    primitive that renders and raytraces nothing (doc/erhe/primitive.md
    "Empty primitives"), the editor keeps running, and undo restores the box."""
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    expect("empty results: plain box at its base counts", geometry_counts(e, BOX), (8, 12, 6))
    e.call("select_items", {"scene_name": e.scene, "paths": [BOX]})
    e.advance()

    def check_alive_and_rendering(label):
        check_true(f"{label}: editor alive", e.process.poll() is None, f"exit code {e.process.poll()}")
        shot = e.call("capture_screenshot", {})
        check_true(f"{label}: capture_screenshot works", int(shot.get("width", 0)) > 0, str(shot))
        image = e.call("render_scene_image", {
            "camera": {"eye": [0.0, 2.0, 8.0], "target": [0.0, 0.0, 0.0]},
            "width": 128, "height": 128, "path": "logs/mesh_modeling_empty_result.png"
        })
        check_true(f"{label}: render_scene_image works", int(image.get("width", 0)) == 128, str(image)[:200])

    # Merge by distance of the whole box with a threshold above its diagonal:
    # every vertex joins one cluster, every facet and edge degenerates.
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    e.call("select_all_mesh_components")
    e.call("merge_mesh_by_distance", {"scene_name": e.scene, "node_name": BOX, "threshold": 2.5})
    wait_idle(e)
    expect("merge by distance of the whole box -> (1, 0, 0)", geometry_counts(e, BOX), (1, 0, 0))
    check_alive_and_rendering("merge to a lone vertex")
    undo_and_check(e, "merge to a lone vertex", BOX, (8, 12, 6))

    # Delete every face: the now unused vertices and edges go with them.
    e.call("set_mesh_component_mode", {"mode": "face"})
    e.call("select_all_mesh_components")
    e.call("delete_mesh_components", {"context": "faces"})
    wait_idle(e)
    expect("delete every face -> (0, 0, 0)", geometry_counts(e, BOX), (0, 0, 0))
    check_alive_and_rendering("delete every face")
    undo_and_check(e, "delete every face", BOX, (8, 12, 6))
    check_alive_and_rendering("after undo")

    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})


def run_inset(e):
    """Inset (doc/plans/mesh_modeling.md section 4.8,
    doc/editor/mesh_modeling.md): inset_mesh_faces and the I key."""
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    base = (8, 12, 6)
    expect("inset: plain box at its base counts", geometry_counts(e, BOX), base)
    facets = e.call("get_mesh_attribute_values", {
        "scene_name": e.scene, "node_name": BOX, "domain": "facet", "indices": list(range(base[2]))
    })["elements"]
    facet_vertices = {element["index"]: element["vertices"] for element in facets}
    first = facet_vertices[0]
    adjacent = None
    for facet, vertices in facet_vertices.items():
        if (facet != 0) and (len(set(vertices) & set(first)) == 2):
            adjacent = facet
            break
    check_true("the box has a facet adjacent to facet 0", adjacent is not None)
    p = vertex_positions(e, BOX, range(base[0]))

    def inset(facet_list, **kwargs):
        e.call("set_mesh_component_mode", {"mode": "face"})
        select_on(e, BOX, facets=facet_list)
        result = e.call("inset_mesh_faces", kwargs)
        wait_idle(e)
        return result

    before_undo = undo_count(e)

    # One facet, thickness 0.25 (even offset): 4 inset vertices, 4 rim quads.
    result = inset([0], thickness=0.25)
    expect("inset_mesh_faces one facet: changed", result.get("changed"), True)
    expect("inset one facet -> (12, 20, 10)", geometry_counts(e, BOX), (12, 20, 10))
    selected = entry_of(e.call("get_mesh_component_selection"), BOX)["facets"]
    expect("inset one facet: 1 selected facet", len(selected), 1)
    inset_facet = e.call("get_mesh_attribute_values", {
        "scene_name": e.scene, "node_name": BOX, "domain": "facet", "indices": selected
    })["elements"][0]["vertices"]
    check_true("inset one facet: the selected facet is the inset one (its vertices are new)",
               all(v >= base[0] for v in inset_facet), str(inset_facet))
    # Corner c of a rectangle moves 0.25 along each of its two edges.
    c = p[first[0]]
    n1 = p[first[1]]
    n2 = p[first[-1]]
    expected = [c[i] + 0.25 * (((n1[i] - c[i]) / distance(n1, c)) + ((n2[i] - c[i]) / distance(n2, c))) for i in range(3)]
    new_positions = vertex_positions(e, BOX, range(base[0], base[0] + 4))
    check_true("inset one facet: the inset vertex of the facet's first corner at 0.25 from both edges",
               any(near(q, expected) for q in new_positions.values()),
               f"expected {expected}, got {list(new_positions.values())}")
    expect("inset one facet: one undo entry", undo_count(e), before_undo + 1)
    expect("inset one facet: the undo entry is the inset", e.call("get_undo_redo_stack")["undo"][-1]["description"], "Inset")
    undo_and_check(e, "inset one facet", BOX, base)
    expect("inset one facet: one undo step removes it", undo_count(e), before_undo)

    # Two adjacent facets: one region, the shared edge interior.
    if adjacent is not None:
        inset([0, adjacent], thickness=0.25)
        expect("inset two adjacent facets -> (14, 24, 12)", geometry_counts(e, BOX), (14, 24, 12))
        expect("inset two adjacent facets: 2 selected facets",
               len(entry_of(e.call("get_mesh_component_selection"), BOX)["facets"]), 2)
        undo_and_check(e, "inset two adjacent facets", BOX, base)

        # Individual: each facet on its own.
        inset([0, adjacent], thickness=0.25, individual=True)
        expect("inset individual two facets -> (16, 28, 14)", geometry_counts(e, BOX), (16, 28, 14))
        undo_and_check(e, "inset individual two facets", BOX, base)

    # Every facet: a closed region has no boundary edges.
    result = inset(list(range(base[2])), thickness=0.25)
    expect("inset every facet: not changed", result.get("changed"), False)
    expect("inset every facet: the box unchanged", geometry_counts(e, BOX), base)
    expect("inset every facet: no undo entry", undo_count(e), before_undo)

    # The I key in a viewport: I over the selection, move, Enter.
    e.call("clear_mesh_component_selection")
    viewport = place_in_front_of_camera(e, BOX)
    x, y = left_of_centre(viewport)
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
    e.advance(3)
    e.call("set_mesh_component_mode", {"mode": "face"})
    select_on(e, BOX, facets=[0])
    before_undo = undo_count(e)
    e.key("i", [])
    expect("I: the inset topology is in place", geometry_counts(e, BOX), (12, 20, 10))
    try:
        e.call("undo")
        check_true("undo over MCP during the inset is refused", False, "no error")
    except RuntimeError as error:
        check_true("undo over MCP during the inset is refused", True, str(error))
    drag_scale(e, 0.1)
    e.key("enter", [])
    wait_idle(e)
    expect("I, move, Enter -> (12, 20, 10)", geometry_counts(e, BOX), (12, 20, 10))
    expect("I, move, Enter: one undo entry", undo_count(e), before_undo + 1)
    expect("I, move, Enter: the undo entry is the inset", e.call("get_undo_redo_stack")["undo"][-1]["description"], "Inset")
    expect("I, move, Enter: 1 selected facet",
           len(entry_of(e.call("get_mesh_component_selection"), BOX)["facets"]), 1)
    moved = vertex_positions(e, BOX, range(base[0], base[0] + 4))
    corners = [p[v] for v in first]
    check_true("I, move, Enter: the inset vertices moved off the facet's corners",
               all(min(distance(q, corner) for corner in corners) > 1e-4 for q in moved.values()),
               str(list(moved.values())))
    undo_and_check(e, "I, move, Enter", BOX, base)

    # I, move, Escape: nothing changes, nothing is queued.
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
    e.advance(3)
    e.call("set_mesh_component_mode", {"mode": "face"})
    select_on(e, BOX, facets=[0])
    before_undo = undo_count(e)
    e.key("i", [])
    drag_scale(e, 0.1)
    e.key("escape", [])
    wait_idle(e)
    expect("I, move, Escape: the box unchanged", geometry_counts(e, BOX), base)
    expect("I, move, Escape: no undo entry", undo_count(e), before_undo)
    expect("I, move, Escape: the facet selected again",
           entry_of(e.call("get_mesh_component_selection"), BOX)["facets"], [0])
    restored = vertex_positions(e, BOX, range(base[0]))
    check_true("I, move, Escape: positions back", all(near(restored[v], p[v], 0.0) for v in range(base[0])))

    # The modal option keys re-run the topology step: I on two adjacent
    # facets (one region), I again toggles individual, E even offset.
    if adjacent is not None:
        select_on(e, BOX, facets=[0, adjacent])
        e.key("i", [])
        expect("I on two adjacent facets -> (14, 24, 12)", geometry_counts(e, BOX), (14, 24, 12))
        e.key("i", [])
        expect("I, I (individual) -> (16, 28, 14)", geometry_counts(e, BOX), (16, 28, 14))
        e.key("e", [])
        expect("I, I, E (even offset off) -> (16, 28, 14)", geometry_counts(e, BOX), (16, 28, 14))
        e.key("escape", [])
        wait_idle(e)
        expect("I, I, E, Escape: the box unchanged", geometry_counts(e, BOX), base)
        expect("I, I, E, Escape: no undo entry", undo_count(e), before_undo)

    e.call("clear_mesh_component_selection")
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": BOX,
                                  "translation": [0.0, 1.0, 0.0], "rotation_xyzw": [0.0, 0.0, 0.0, 1.0]})
    e.advance(2)
    run_inset_limit(e)
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})


UNEVEN_L = "mm_uneven_l"
FLAT_2X1 = "mm_2x1"
THIN_PRISM = "mm_thin"
INSET_LIMIT_IMAGE = os.path.join("logs", "mesh_modeling_inset_limit.png")
BEVEL_LIMIT_IMAGE = os.path.join("logs", "mesh_modeling_bevel_limit.png")
SCALE_IMAGE = os.path.join("logs", "mesh_modeling_amount_scale.png")


def scene_has(e, node_name):
    return any(node["name"] == node_name for node in e.call("get_scene_nodes", {"scene_name": e.scene})["nodes"])


def ensure_prism(e, node_name, rows, pieces, translation):
    """The outline of rows in the plane of x and y, from z = -1 to 1: the output of a geometry graph. Returns the facets
    of the cap that looks along +z."""
    if not scene_has(e, node_name):
        e.call("create_graph_mesh", {"name": node_name + "_graph", "scene_name": e.scene})
        outline = graph_node(e, "formula_profile", {"rows": rows})
        extrusion = graph_node(e, "extrusion", {"back": -1.0, "front": 1.0, "pieces": pieces, "piece_count": 1})
        mesh = graph_node(e, "part_to_geometry")
        output = graph_node(e, "output")
        graph_link(e, outline, extrusion, 1)
        graph_link(e, extrusion, mesh, 0)
        graph_link(e, mesh, output, 0)
        bind_graph_mesh(e, node_name, node_name + "_graph", translation)
    return [facet for facet, normal in enumerate(facet_normals(e, node_name)) if normal[2] > 0.9]


def facet_normals(e, node_name):
    """The unit normal of every facet, from the places of its vertices."""
    vertex_count, _, facet_count = geometry_counts(e, node_name)
    p = vertex_positions(e, node_name, range(vertex_count))
    normals = []
    for facet in elements_of(e, node_name, "facet", range(facet_count)):
        q = [p[v] for v in facet["vertices"]]
        normal = [sum((q[i][(a + 1) % 3] - q[(i + 1) % len(q)][(a + 1) % 3]) * (q[i][(a + 2) % 3] + q[(i + 1) % len(q)][(a + 2) % 3]) for i in range(len(q))) for a in range(3)]
        normals.append(normalize3(normal))
    return normals


def unique_places(e, node_name):
    """The places of the vertices, each once."""
    return sorted({tuple(round(c, 4) for c in q) for q in vertex_positions(e, node_name, range(geometry_counts(e, node_name)[0])).values()})


def limit_of(reply, key):
    return None if reply.get(key) is None else round(reply[key], 5)


def pointer_to(e, x, y):
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
    e.advance(3)


def place_on_scale(e, share, name="amount_scale"):
    """The window pixel at which a slider of the running gesture has a share of its end value (doc/editor/transform.md
    "Amount scale")."""
    scale = e.call("get_transform_state")[name]
    edge, edge_x = (scale["greatest"], scale["greatest_x"]) if share >= 0.0 else (scale["least"], scale["least_x"])
    way = abs(share * scale["end"] / edge)
    way = way if scale["kind"] == "fraction" else math.sqrt(way)
    return [scale["zero_x"] + (way * (edge_x - scale["zero_x"])), scale["y"]]


def drag_scale(e, share, name="amount_scale"):
    """Drags a slider of the running gesture from 0 to a share of its end value."""
    e.advance(2)  # the window is drawn
    e.call("mouse_drag", {"from": place_on_scale(e, 0.0, name), "to": place_on_scale(e, share, name)})
    e.advance(3)


def run_inset_limit(e):
    """The inset stops at the limit of inset_faces() and commits with its clamp (doc/editor/transform.md "Limit of a
    drag", doc/editor/mesh_modeling.md "Inset")."""
    top = ensure_prism(e, UNEVEN_L, ["0; 0", "3; 0", "3; 2", "1; 2", "1; 3", "0; 3"], [["0", "1", "2", "3"], ["0", "3", "4", "5"]], [0.0, -380.0, 0.0])
    flat = ensure_prism(e, FLAT_2X1, ["0; 0", "2; 0", "2; 1", "0; 1"], [["0", "1", "2", "3"]], [0.0, -400.0, 0.0])
    e.call("set_mesh_component_mode", {"mode": "face"})

    def numeric(node_name, facets, **kwargs):
        select_on(e, node_name, mode="face", facets=facets)
        reply = e.call("inset_mesh_faces", kwargs)
        wait_idle(e)
        return reply

    def start(node_name, facets, distance=9.0):
        viewport = place_in_front_of_camera(e, node_name, distance)
        x, y = left_of_centre(viewport)
        pointer_to(e, x, y)
        select_on(e, node_name, mode="face", facets=facets)
        before = undo_count(e)
        e.key("i", [])
        return before

    def put_back(node_name, translation):
        e.call("set_node_transform", {"scene_name": e.scene, "node_name": node_name, "translation": translation, "rotation_xyzw": [0.0, 0.0, 0.0, 1.0]})
        e.advance(2)

    # I1. The top of an L of arms 1 and 2: the thin arm is used up at 0.5, the wide one is left.
    label = "inset at its limit, I"
    base = geometry_counts(e, UNEVEN_L)
    before = start(UNEVEN_L, top)
    expect(f"{label}: at the start the value is 0 and the limit is told",
           [(edit["kind"], edit["value"], round(edit["limit"], 5), edit["cause"], edit["edge_length"], edit["stopped"]) for edit in [component_edit(e)]],
           [("inset", 0.0, 0.5, "edge", 1.0, False)])
    drag_scale(e, 0.05)
    edit = component_edit(e)
    check_true(f"{label}: below the limit the value follows the scale", (0.0 < edit["value"] < 0.5) and not edit["stopped"], str(edit))
    drag_scale(e, 1.2)
    edit = component_edit(e)
    check_true(f"{label}: dragged past the end, the value stops at 0.5", edit["stopped"] and (edit["value"] == edit["limit"] == edit["stop"]) and near([edit["value"]], [0.5], 1e-6)
               and (edit["text"] == "Inset 0.5, limit 0.5: an edge 1 long is used up"), str(edit))
    e.advance(2)
    e.call("capture_screenshot", {"path": os.path.join(run_extrude_along_normals.cwd, INSET_LIMIT_IMAGE)})
    held = unique_places(e, UNEVEN_L)
    e.key("enter", [])
    wait_idle(e)
    expect(f"{label}: no component_edit after the commit", component_edit(e), None)
    committed = geometry_counts(e, UNEVEN_L)
    expect(f"{label}: the commit has the places of the drag", unique_places(e, UNEVEN_L), held)
    check_true(f"{label}: the commit welded what met", (committed[0] == len(held)) and is_closed(e, UNEVEN_L), f"{committed}, {len(held)} places")
    stack = e.call("get_undo_redo_stack")["undo"]
    expect(f"{label}: one undo entry Inset", (len(stack), stack[-1]["description"]), (before + 1, "Inset"))
    selected = live_entry(e, UNEVEN_L + " Mesh")["facets"]
    p = vertex_positions(e, UNEVEN_L, range(committed[0]))
    corners = [p[v] for facet in elements_of(e, UNEVEN_L, "facet", selected) for v in facet["vertices"]]
    check_true(f"{label}: the wide arm is selected", (len(selected) > 0) and (len(corners) > 0)
               and near([min(q[0] for q in corners), max(q[0] for q in corners), min(q[1] for q in corners), max(q[1] for q in corners)], [0.5, 2.5, 0.5, 1.5], 1e-5)
               and all(near([q[2]], [1.0], 1e-5) for q in corners), f"{selected}: {corners}")
    e.call("undo")
    wait_idle(e)
    expect(f"{label}: undo -> the L and its selection", (geometry_counts(e, UNEVEN_L), live_entry(e, UNEVEN_L + " Mesh")["facets"]), (base, sorted(top)))
    e.call("redo")
    wait_idle(e)
    expect(f"{label}: redo -> the inset and its selection", (geometry_counts(e, UNEVEN_L), live_entry(e, UNEVEN_L + " Mesh")["facets"]), (committed, selected))
    e.call("undo")
    wait_idle(e)

    label = "inset at its limit, inset_mesh_faces"
    before = undo_count(e)
    reply = numeric(UNEVEN_L, top, thickness=2.0)
    expect(f"{label}: the reply tells the thickness used, the limit and its cause",
           (limit_of(reply, "thickness_used"), limit_of(reply, "thickness_limit"), reply.get("limited"), reply.get("limit_cause"), reply.get("limit_edge_length")), (0.5, 0.5, True, "edge", 1.0))
    expect(f"{label}: the thickness used is the value at which the drag stopped", reply.get("thickness_used"), edit["value"])
    expect(f"{label}: the mesh of the drag", (geometry_counts(e, UNEVEN_L), unique_places(e, UNEVEN_L), live_entry(e, UNEVEN_L + " Mesh")["facets"]), (committed, held, selected))
    check_true(f"{label}: closed, one undo entry", is_closed(e, UNEVEN_L) and (undo_count(e) == before + 1), "")
    undo_and_check(e, label, UNEVEN_L, base)
    reply = numeric(UNEVEN_L, top, thickness=0.2)
    expect(f"{label}: below the limit nothing is limited", (limit_of(reply, "thickness_used"), limit_of(reply, "thickness_limit"), reply.get("limited")), (0.2, 0.5, False))
    undo_and_check(e, f"{label}, 0.2", UNEVEN_L, base)
    reply = numeric(UNEVEN_L, top, thickness=0.0)
    expect(f"{label}: thickness and depth 0 change nothing", (reply.get("changed"), geometry_counts(e, UNEVEN_L), undo_count(e)), (False, base, before))

    # I4. The option keys: each reads the limit of its options, and the value obeys it at once.
    label = "inset option keys"
    names = {"o": "outset", "i": "individual", "b": "boundary", "e": "even_offset", "r": "relative_offset"}
    options = {"outset": False, "individual": False, "boundary": True, "even_offset": True, "relative_offset": False}
    side = next(facet for facet, normal in enumerate(facet_normals(e, UNEVEN_L)) if normal[1] < -0.9)
    taken = top + [side]
    limits = []
    for key in "oiber":
        options[names[key]] = not options[names[key]]
        reply = numeric(UNEVEN_L, taken, thickness=0.01, **options)
        limits.append(limit_of(reply, "thickness_limit"))
        if reply.get("changed"):
            undo_and_check(e, f"{label}, numeric {key}", UNEVEN_L, base)
    before = start(UNEVEN_L, taken)
    drag_scale(e, 1.2)
    shown = []
    for key in "oiber":
        e.key(key, [])
        edit = component_edit(e)
        shown.append(limit_of(edit, "limit"))
        check_true(f"{label}: after {key.upper()} the value is at the limit or where the pointer asks",
                   (edit["stopped"] and (edit["value"] == edit["limit"])) if edit["stopped"] else ((edit["limit"] is None) or (edit["value"] < edit["limit"])), str(edit))
    expect(f"{label}: the limit after O, I, B, E, R is that of inset_mesh_faces with the same options", shown, limits)
    check_true(f"{label}: the options change the limit", len(set(limits)) > 1, str(limits))
    e.key("escape", [])
    wait_idle(e)
    expect(f"{label}: Escape -> the L, its selection, no undo entry", (geometry_counts(e, UNEVEN_L), live_entry(e, UNEVEN_L + " Mesh")["facets"], undo_count(e)), (base, sorted(taken), before))

    # An option that raises the limit gives the value back to the pointer: O (outset) and back.
    label = "inset, a limit that an option raises"
    before = start(UNEVEN_L, top)
    drag_scale(e, 1.2)
    stopped = component_edit(e)
    e.key("o", [])
    outset = component_edit(e)
    e.key("o", [])
    again = component_edit(e)
    check_true(f"{label}: stopped at 0.5, then 0.5 with room above, then stopped again",
               stopped["stopped"] and near([stopped["value"]], [0.5], 1e-6) and near([outset["value"]], [0.5], 1e-6) and not outset["stopped"]
               and again["stopped"] and (again["value"] == stopped["value"]), f"{stopped} / {outset} / {again}")
    e.key("escape", [])
    wait_idle(e)
    put_back(UNEVEN_L, [0.0, -380.0, 0.0])

    # I2. A top of 2 x 1 is used up as a whole: nothing is left to select.
    label = "inset of a face that is used up"
    base = geometry_counts(e, FLAT_2X1)
    before = start(FLAT_2X1, flat)
    drag_scale(e, 1.2)
    edit = component_edit(e)
    check_true(f"{label}: the value stops at 0.5", edit["stopped"] and near([edit["value"]], [0.5], 1e-6), str(edit))
    held = unique_places(e, FLAT_2X1)
    e.key("enter", [])
    wait_idle(e)
    committed = geometry_counts(e, FLAT_2X1)
    expect(f"{label}: the commit has the places of the drag, each once", (unique_places(e, FLAT_2X1), committed[0]), (held, len(held)))
    check_true(f"{label}: closed, no facet selected, one undo entry",
               is_closed(e, FLAT_2X1) and (live_entry(e, FLAT_2X1 + " Mesh")["facets"] == []) and (undo_count(e) == before + 1), str(live_entry(e, FLAT_2X1 + " Mesh")))
    e.call("undo")
    wait_idle(e)
    expect(f"{label}: undo -> the prism and its selection", (geometry_counts(e, FLAT_2X1), live_entry(e, FLAT_2X1 + " Mesh")["facets"]), (base, sorted(flat)))
    reply = numeric(FLAT_2X1, flat, thickness=2.0)
    expect(f"{label}: inset_mesh_faces leaves the same mesh and no inset facet",
           (reply.get("thickness_used"), reply.get("inset_facets"), geometry_counts(e, FLAT_2X1), live_entry(e, FLAT_2X1 + " Mesh")["facets"]), (edit["value"], 0, committed, []))
    undo_and_check(e, label, FLAT_2X1, base)

    # A node scale that is not uniform and mirrors: value and limit are in the units of the mesh.
    label = "inset under a node scale of -2, 1, 1"
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": FLAT_2X1, "scale": [-2.0, 1.0, 1.0]})
    e.advance(2)
    before = start(FLAT_2X1, flat)
    drag_scale(e, 1.2)
    scaled = component_edit(e)
    check_true(f"{label}: the value stops at 0.5", scaled["stopped"] and (scaled["value"] == edit["value"]) and (scaled["limit"] == edit["limit"]), str(scaled))
    e.key("enter", [])
    wait_idle(e)
    expect(f"{label}: the commit is that of the node without a scale", (geometry_counts(e, FLAT_2X1), unique_places(e, FLAT_2X1), undo_count(e)), (committed, held, before + 1))
    undo_and_check(e, label, FLAT_2X1, base)
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": FLAT_2X1, "scale": [1.0, 1.0, 1.0]})
    e.advance(2)

    # The Inset button of the Operations window (thickness 0.1) on a top of 2 x 0.1 tells the limit in the status line.
    label = "Inset button at its limit"
    thin = ensure_prism(e, THIN_PRISM, ["0; 0", "2; 0", "2; 0.1", "0; 0.1"], [["0", "1", "2", "3"]], [0.0, -440.0, 0.0])
    thin_base = geometry_counts(e, THIN_PRISM)
    select_on(e, THIN_PRISM, mode="face", facets=thin)
    before = undo_count(e)
    e.call("imgui_click", {"window": "Operations", "label": "Inset"})
    wait_idle(e)
    expect(f"{label}: the status line tells the thickness used and why", e.call("get_async_status").get("refusal_notice"), "Inset 0.05, limit 0.05: an edge 0.1 long is used up")
    check_true(f"{label}: one undo entry, closed", (undo_count(e) == before + 1) and is_closed(e, THIN_PRISM), "")
    undo_and_check(e, label, THIN_PRISM, thin_base)
    hover_viewport(e)

    # I3. Enter without a move: nothing to commit.
    label = "inset, Enter without a move"
    before = start(FLAT_2X1, flat)
    check_true(f"{label}: the topology is in place", geometry_counts(e, FLAT_2X1) != base, "")
    e.key("enter", [])
    wait_idle(e)
    expect(f"{label}: the prism, its selection, no undo entry", (geometry_counts(e, FLAT_2X1), live_entry(e, FLAT_2X1 + " Mesh")["facets"], undo_count(e)), (base, sorted(flat), before))
    before = start(FLAT_2X1, flat)
    drag_scale(e, 0.05)
    drag_scale(e, 0.0)
    e.key("enter", [])
    wait_idle(e)
    expect(f"{label}, moved out and back: no undo entry", (geometry_counts(e, FLAT_2X1), undo_count(e)), (base, before))
    # I5. The cap and the long side with a depth: the depth moves the fold into the cap, and the limit is read again.
    label = "inset with a depth over a fold"
    side = next(facet for facet, normal in enumerate(facet_normals(e, FLAT_2X1)) if normal[1] < -0.9)
    taken = flat + [side]
    before = start(FLAT_2X1, taken)
    drag_scale(e, 0.1)
    flat_limit = component_edit(e)
    expect(f"{label}: the window has a scale of the depth, of both signs",
           [(scale["label"], scale["value"], scale["least"] == -scale["greatest"]) for scale in [e.call("get_transform_state")["depth_scale"]]], [("Depth", 0.0, True)])
    drag_scale(e, -0.05, "depth_scale")
    deep = component_edit(e)
    check_true(f"{label}: it moves the depth and keeps the thickness", (deep["depth"] < 0.0) and (deep["value"] == flat_limit["value"]) and (flat_limit["depth"] == 0.0), f"{flat_limit} / {deep}")
    check_true(f"{label}: the depth changes the limit", near([flat_limit["limit"]], [1.0], 1e-5) and (deep["limit"] < 0.99), f"{flat_limit['limit']} / {deep['limit']}")
    held = vertex_positions(e, FLAT_2X1, range(geometry_counts(e, FLAT_2X1)[0]))
    held_normals = shown_normals(e, FLAT_2X1)
    e.key("enter", [])
    wait_idle(e)
    expect(f"{label}: below the limit one undo entry", undo_count(e), before + 1)
    check_true(f"{label}: below the limit the commit has the vertices of the drag to the bit", vertex_positions(e, FLAT_2X1, range(geometry_counts(e, FLAT_2X1)[0])) == held, "")
    differing = differing_normals(held_normals, shown_normals(e, FLAT_2X1))
    check_true(f"{label}: below the limit the commit shows the normals of the drag", differing == "", differing)
    undo_and_check(e, f"{label}, below the limit", FLAT_2X1, base)
    before = start(FLAT_2X1, taken)
    drag_scale(e, 0.1)
    drag_scale(e, -0.05, "depth_scale")
    check_true(f"{label}: the same drags give the same values", component_edit(e) == deep, f"{component_edit(e)} / {deep}")
    drag_scale(e, 1.2)
    stopped = component_edit(e)
    check_true(f"{label}: the thickness goes on and stops at the limit of the depth",
               stopped["stopped"] and (stopped["value"] == stopped["limit"] == deep["limit"]) and (stopped["depth"] == deep["depth"]), str(stopped))
    held = unique_places(e, FLAT_2X1)
    e.key("enter", [])
    wait_idle(e)
    expect(f"{label}: the commit has the places of the drag, and one undo entry", (unique_places(e, FLAT_2X1), undo_count(e)), (held, before + 1))
    undo_and_check(e, label, FLAT_2X1, base)
    reply = numeric(FLAT_2X1, taken, thickness=0.01, depth=deep["depth"])
    expect(f"{label}: the limit at the depth is that of inset_mesh_faces at that depth", deep["limit"], reply.get("thickness_limit"))
    undo_and_check(e, f"{label}, numeric", FLAT_2X1, base)
    put_back(FLAT_2X1, [0.0, -400.0, 0.0])


def distance_to_line(p, a, b):
    d = [b[i] - a[i] for i in range(3)]
    length = math.sqrt(sum(c * c for c in d))
    d = [c / length for c in d]
    w = [p[i] - a[i] for i in range(3)]
    t = sum(w[i] * d[i] for i in range(3))
    return math.sqrt(sum((w[i] - t * d[i]) ** 2 for i in range(3)))


def run_bevel(e):
    """Bevel (doc/plans/mesh_modeling.md section 4.9 M13a, M13b segments,
    doc/editor/mesh_modeling.md): bevel_mesh_edges and the Ctrl+B key."""
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    base = (8, 12, 6)
    expect("bevel: plain box at its base counts", geometry_counts(e, BOX), base)
    first = e.call("get_mesh_attribute_values", {
        "scene_name": e.scene, "node_name": BOX, "domain": "facet", "indices": [0]
    })["elements"][0]["vertices"]
    edge = [first[0], first[1]]
    p = vertex_positions(e, BOX, range(base[0]))
    a = p[edge[0]]
    b = p[edge[1]]

    def bevel(select_all=False, **kwargs):
        e.call("set_mesh_component_mode", {"mode": "edge"})
        if select_all:
            e.call("select_all_mesh_components", {"scene_name": e.scene, "node_name": BOX})
        else:
            select_on(e, BOX, edges=[edge])
        result = e.call("bevel_mesh_edges", kwargs)
        wait_idle(e)
        return result

    def selected_quad():
        facets = entry_of(e.call("get_mesh_component_selection"), BOX)["facets"]
        if len(facets) != 1:
            return None, facets
        vertices = e.call("get_mesh_attribute_values", {
            "scene_name": e.scene, "node_name": BOX, "domain": "facet", "indices": facets
        })["elements"][0]["vertices"]
        return vertex_positions(e, BOX, vertices), facets

    before_undo = undo_count(e)

    # One edge, offset 0.25: each end becomes two vertices, the edge a quad.
    result = bevel(amount=0.25)
    expect("bevel_mesh_edges one edge: changed", result.get("changed"), True)
    expect("bevel one edge -> (10, 15, 7)", geometry_counts(e, BOX), (10, 15, 7))
    quad, facets = selected_quad()
    check_true("bevel one edge: the edge quad is the one selected facet", quad is not None, str(facets))
    if quad is not None:
        check_true("bevel one edge: the quad's vertices are 0.25 from the beveled edge",
                   len(quad) == 4 and all(abs(distance_to_line(q, a, b) - 0.25) < 1e-4 for q in quad.values()),
                   str(list(quad.values())))
    expect("bevel one edge: one undo entry", undo_count(e), before_undo + 1)
    expect("bevel one edge: the undo entry is the bevel", e.call("get_undo_redo_stack")["undo"][-1]["description"], "Bevel")
    undo_and_check(e, "bevel one edge", BOX, base)
    expect("bevel one edge: one undo step removes it", undo_count(e), before_undo)

    # Every edge: the classic beveled cube.
    result = bevel(select_all=True, amount=0.25)
    expect("bevel every edge -> (24, 48, 26)", geometry_counts(e, BOX), (24, 48, 26))
    expect("bevel every edge: 12 edge facets", result.get("edge_facets"), 12)
    expect("bevel every edge: 8 vertex facets", result.get("vertex_facets"), 8)
    undo_and_check(e, "bevel every edge", BOX, base)

    # Width 0.25 on one edge (a right angle): the quad is 0.25 wide at each end.
    bevel(amount=0.25, offset_type="width")
    expect("bevel width one edge -> (10, 15, 7)", geometry_counts(e, BOX), (10, 15, 7))
    quad, facets = selected_quad()
    if quad is None:
        check_true("bevel width: the edge quad is selected", False, str(facets))
    else:
        near_a = [q for q in quad.values() if distance(q, a) < distance(q, b)]
        check_true("bevel width: the quad is 0.25 wide at the edge's end",
                   len(near_a) == 2 and abs(distance(near_a[0], near_a[1]) - 0.25) < 1e-4,
                   str(near_a))
    undo_and_check(e, "bevel width one edge", BOX, base)

    # One edge, three segments: two three-valent ends with one beveled edge
    # each, so no vertex patch: 10 + 2 * 2 vertices, 6 + 3 facets, 12 + 3 * 3
    # edges; the strip is three quads.
    result = bevel(amount=0.25, segments=3)
    expect("bevel one edge 3 segments -> (14, 21, 9)", geometry_counts(e, BOX), (14, 21, 9))
    expect("bevel one edge 3 segments: 3 edge facets", result.get("edge_facets"), 3)
    expect("bevel one edge 3 segments: 1 beveled edge", result.get("beveled_edges"), 1)
    expect("bevel one edge 3 segments: no vertex facets", result.get("vertex_facets"), 0)
    expect("bevel one edge 3 segments: one undo entry", undo_count(e), before_undo + 1)
    undo_and_check(e, "bevel one edge 3 segments", BOX, base)

    # Every edge, two segments: the cutoff patch at every corner (a centre
    # triangle and three corner triangles): 48 vertices, 108 edges, 62 facets.
    result = bevel(select_all=True, amount=0.25, segments=2)
    expect("bevel every edge 2 segments -> (48, 108, 62)", geometry_counts(e, BOX), (48, 108, 62))
    expect("bevel every edge 2 segments: 24 edge facets", result.get("edge_facets"), 24)
    expect("bevel every edge 2 segments: 32 vertex facets", result.get("vertex_facets"), 32)
    undo_and_check(e, "bevel every edge 2 segments", BOX, base)
    expect("bevel: no undo entries left", undo_count(e), before_undo)

    # Faces: the edges around them. One face is four edges, and the same mesh as select outline and a bevel.
    def mesh_of():
        counts = geometry_counts(e, BOX)
        return counts, vertex_positions(e, BOX, range(counts[0])), [facet["vertices"] for facet in elements_of(e, BOX, "facet", range(counts[2]))]

    corners = [set(facet["vertices"]) for facet in elements_of(e, BOX, "facet", range(base[2]))]
    beside = next(f for f in range(1, base[2]) if len(corners[0] & corners[f]) == 2)
    for facets, count in (([0], 4), ([0, beside], 6)):
        label = f"bevel {len(facets)} selected faces"
        e.call("set_mesh_component_mode", {"mode": "face"})
        select_on(e, BOX, facets=facets)
        result = e.call("bevel_mesh_edges", {"amount": 0.25, "segments": 2})
        wait_idle(e)
        by_faces = mesh_of()
        expect(f"{label}: {count} edges", result.get("beveled_edges"), count)
        expect(f"{label}: face mode stays, the new facets are selected",
               (result["mode"], len(entry_of(e.call("get_mesh_component_selection"), BOX)["facets"])), ("face", 2 * count))
        undo_and_check(e, label, BOX, base)
        expect(f"{label}: undo brings the faces back", sorted(entry_of(e.call("get_mesh_component_selection"), BOX)["facets"]), sorted(facets))
        e.call("select_mesh_outline")
        e.call("bevel_mesh_edges", {"amount": 0.25, "segments": 2})
        wait_idle(e)
        check_true(f"{label}: the mesh of select outline and a bevel", mesh_of() == by_faces, str(by_faces[0]))
        undo_and_check(e, f"{label}, by select outline", BOX, base)
    e.call("set_mesh_component_mode", {"mode": "face"})
    select_on(e, BOX, facets=list(range(base[2])))
    check_refused("bevel every face of a box: refused, no outline", lambda: e.call("bevel_mesh_edges", {"amount": 0.25}), "no edge lies between")
    expect("bevel every face of a box: nothing changed", (geometry_counts(e, BOX), undo_count(e)), (base, before_undo))

    # The Ctrl+B key in a viewport: Ctrl+B over the selection, move, Enter.
    e.call("clear_mesh_component_selection")
    viewport = place_in_front_of_camera(e, BOX)
    x, y = left_of_centre(viewport)
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
    e.advance(3)
    e.call("set_mesh_component_mode", {"mode": "edge"})
    select_on(e, BOX, edges=[edge])
    before_undo = undo_count(e)
    e.key("b", ["ctrl"])
    expect("Ctrl+B: the bevel topology is in place", geometry_counts(e, BOX), (10, 15, 7))
    drag_scale(e, 0.1)
    e.key("enter", [])
    wait_idle(e)
    expect("Ctrl+B, move, Enter -> (10, 15, 7)", geometry_counts(e, BOX), (10, 15, 7))
    expect("Ctrl+B, move, Enter: one undo entry", undo_count(e), before_undo + 1)
    expect("Ctrl+B, move, Enter: the undo entry is the bevel", e.call("get_undo_redo_stack")["undo"][-1]["description"], "Bevel")
    quad, facets = selected_quad()
    if quad is None:
        check_true("Ctrl+B, move, Enter: the edge quad is selected", False, str(facets))
    else:
        check_true("Ctrl+B, move, Enter: the quad's vertices moved off the edge",
                   all(distance_to_line(q, a, b) > 1e-4 for q in quad.values()), str(list(quad.values())))
    undo_and_check(e, "Ctrl+B, move, Enter", BOX, base)

    # Ctrl+B on a selected face: its four edges; on all faces the status line says why nothing starts.
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
    e.advance(3)
    e.call("set_mesh_component_mode", {"mode": "face"})
    select_on(e, BOX, facets=[0])
    e.key("b", ["ctrl"])
    drag_scale(e, 0.1)
    e.key("enter", [])
    wait_idle(e)
    expect("Ctrl+B on a face, move, Enter -> (12, 20, 10)", geometry_counts(e, BOX), (12, 20, 10))
    expect("Ctrl+B on a face: 4 facets selected in face mode",
           (e.call("get_mesh_component_selection")["mode"], len(entry_of(e.call("get_mesh_component_selection"), BOX)["facets"])), ("face", 4))
    undo_and_check(e, "Ctrl+B on a face, move, Enter", BOX, base)
    select_on(e, BOX, facets=list(range(base[2])))
    e.key("b", ["ctrl"])
    expect("Ctrl+B on every face: the box unchanged", geometry_counts(e, BOX), base)
    check_true("Ctrl+B on every face: the status line says why",
               (e.call("get_async_status").get("refusal_notice") or "").startswith("Bevel: no edge lies between"), str(e.call("get_async_status").get("refusal_notice")))

    # Ctrl+B, move, W, L, Escape: nothing changes, nothing is queued.
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
    e.advance(3)
    e.call("set_mesh_component_mode", {"mode": "edge"})
    select_on(e, BOX, edges=[edge])
    before_undo = undo_count(e)
    e.key("b", ["ctrl"])
    drag_scale(e, 0.1)
    e.key("w", [])
    expect("Ctrl+B, W (width): the bevel topology is in place", geometry_counts(e, BOX), (10, 15, 7))
    e.key("l", [])
    expect("Ctrl+B, W, L (loop slide off): the bevel topology is in place", geometry_counts(e, BOX), (10, 15, 7))
    e.key("escape", [])
    wait_idle(e)
    expect("Ctrl+B, move, Escape: the box unchanged", geometry_counts(e, BOX), base)
    expect("Ctrl+B, move, Escape: no undo entry", undo_count(e), before_undo)
    restored = vertex_positions(e, BOX, range(base[0]))
    check_true("Ctrl+B, move, Escape: positions back", all(near(restored[v], p[v], 0.0) for v in range(base[0])))

    # Ctrl+B, move, S, wheel, wheel, Enter: three segments, one entry.
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
    e.advance(3)
    e.call("set_mesh_component_mode", {"mode": "edge"})
    select_on(e, BOX, edges=[edge])
    before_undo = undo_count(e)
    e.key("b", ["ctrl"])
    drag_scale(e, 0.1)
    e.key("s", [])
    e.call("mouse_wheel", {"x": x + 30.0, "y": y, "dy": 1.0})
    e.advance(2)
    expect("Ctrl+B, S, wheel: two segments in place", geometry_counts(e, BOX), (12, 18, 8))
    e.call("mouse_wheel", {"x": x + 30.0, "y": y, "dy": 1.0})
    e.advance(2)
    expect("Ctrl+B, S, wheel, wheel: three segments in place", geometry_counts(e, BOX), (14, 21, 9))
    e.key("enter", [])
    wait_idle(e)
    expect("Ctrl+B, S, wheel x2, Enter -> (14, 21, 9)", geometry_counts(e, BOX), (14, 21, 9))
    expect("Ctrl+B, S, wheel x2, Enter: one undo entry", undo_count(e), before_undo + 1)
    expect("Ctrl+B, S, wheel x2, Enter: the undo entry is the bevel", e.call("get_undo_redo_stack")["undo"][-1]["description"], "Bevel")
    moved = [v for v in vertex_positions(e, BOX, range(14)).values() if distance_to_line(v, a, b) > 1e-4]
    check_true("Ctrl+B, S, wheel x2, Enter: the new vertices moved off the edge", len(moved) == 14, str(len(moved)))
    undo_and_check(e, "Ctrl+B, S, wheel x2, Enter", BOX, base)

    e.call("clear_mesh_component_selection")
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": BOX,
                                  "translation": [0.0, 1.0, 0.0], "rotation_xyzw": [0.0, 0.0, 0.0, 1.0]})
    e.advance(2)
    run_bevel_limit(e)
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})


def angle_between(a, b):
    """Degrees between two directions."""
    lengths = math.sqrt(sum(c * c for c in a) * sum(c * c for c in b))
    return math.degrees(math.acos(max(-1.0, min(1.0, sum(p * q for p, q in zip(a, b)) / lengths))))


def shown_frames(e, node_name):
    """(normal style, {facet: {vertex: normal}}) of node_name's first primitive."""
    facets = list(range(geometry_counts(e, node_name)[2]))
    reply = e.call("get_mesh_corner_frames", {"scene_name": e.scene, "node_name": node_name, "facets": facets})
    normals = {}
    for corner in reply["corners"]:
        normals.setdefault(corner["facet"], {})[corner["vertex"]] = corner["normal"]
    return reply["normal_style"], normals


def shading_report(e, node_name, new_facets):
    """Degrees: the largest turn of the normals inside one new facet, over an edge between two new ones, over an edge
    from a new one to a face less than 60 degrees from it, and inside one of the faces that are not new."""
    style, normals = shown_frames(e, node_name)
    steps = {"style": style, "in_new": 0.0, "between_new": 0.0, "to_faces": 0.0, "in_faces": 0.0}
    for facet, by_vertex in normals.items():
        values = list(by_vertex.values())
        key = "in_new" if facet in new_facets else "in_faces"
        steps[key] = max([steps[key]] + [angle_between(values[0], value) for value in values[1:]])
    facets = sorted(normals)
    for i, first in enumerate(facets):
        for second in facets[i + 1:]:
            shared = [vertex for vertex in normals[first] if vertex in normals[second]]
            count = (first in new_facets) + (second in new_facets)
            if (len(shared) != 2) or (count == 0):
                continue
            step = max(angle_between(normals[first][vertex], normals[second][vertex]) for vertex in shared)
            if count == 2:
                steps["between_new"] = max(steps["between_new"], step)
            elif step < 60.0:
                steps["to_faces"] = max(steps["to_faces"], step)
    return steps


def run_bevel_shading(e):
    """Smooth and flat bevels (doc/erhe/geometry.md "Bevel shading") of the flat shaded cube of the default scene and of a
    box with corner normals: the numeric form, and H during the Ctrl+B drag, whose normals the commit keeps."""
    check_bevel_shading(e, "cube", "polygon_normals")
    check_bevel_shading(e, BOX, "corner_normals")
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": BOX, "translation": [0.0, 1.0, 0.0], "rotation_xyzw": [0.0, 0.0, 0.0, 1.0]})
    e.advance(2)


def check_bevel_shading(e, cube, base_style):
    place_in_front_of_camera(e, cube, 4.0 if cube == BOX else 1.0)
    viewport = e.call("get_viewports")["viewports"][0]
    e.call("set_mesh_component_mode", {"mode": "edge"})
    expect(f"bevel shading: the normal style of {cube}", shown_frames(e, cube)[0], base_style)
    first = e.call("get_mesh_attribute_values", {"scene_name": e.scene, "node_name": cube, "domain": "facet", "indices": [0]})["elements"][0]["vertices"]
    corners = vertex_positions(e, cube, first[:2])
    size = distance(corners[first[0]], corners[first[1]])

    def select(edge_count):
        e.call("clear_mesh_component_selection")
        if edge_count == 1:
            select_on(e, cube, edges=[first[:2]])
        else:
            e.call("select_all_mesh_components", {"scene_name": e.scene, "node_name": cube})

    def expect_smooth(label, steps):
        expect(f"{label}: corner normals", steps["style"], "corner_normals")
        check_true(f"{label}: no crease, and the faces flat",
                   (steps["between_new"] < 0.1) and (steps["to_faces"] < 0.1) and (steps["in_faces"] < 0.1) and (steps["in_new"] > 10.0), str(steps))

    def expect_flat(label, steps):
        check_true(f"{label}: every face flat", (steps["in_new"] < 0.1) and (steps["in_faces"] < 0.1) and (steps["to_faces"] > 5.0), str(steps))

    for edge_count in (1, 12):
        for shading in (None, "smooth", "flat"):
            label = f"{cube}: bevel {edge_count} edges, shading {shading}"
            select(edge_count)
            args = {"amount": size * 0.2, "segments": 3}
            if shading:
                args["shading"] = shading
            e.call("bevel_mesh_edges", args)
            wait_idle(e)
            steps = shading_report(e, cube, new_facets_of(e, cube, size * 0.5))
            if shading == "flat":
                expect_flat(label, steps)
                expect(f"{label}: the style stays", steps["style"], base_style)
            else:
                expect_smooth(label, steps)
            undo_and_check(e, label, cube, (8, 12, 6))
            expect(f"{label}: undo gives the normal style back", shown_frames(e, cube)[0], base_style)
    try:
        select(1)
        e.call("bevel_mesh_edges", {"amount": size * 0.2, "shading": "round"})
        check_true("bevel: an unknown shading is refused", False, "no error")
    except RuntimeError as error:
        check_true("bevel: an unknown shading is refused", "shading must be" in str(error), str(error))

    y = viewport["y"] + (viewport["height"] * 0.5)
    for edge_count, end in ((1, "smooth"), (12, "smooth"), (1, "flat"), (12, "flat")):
        label = f"{cube}: Ctrl+B on {edge_count} edges, {end}"
        select(edge_count)
        e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": viewport["x"] + (viewport["width"] * 0.5), "y": y, "frame": 0}]})
        e.advance(3)
        before_undo = undo_count(e)
        e.key("b", ["ctrl"])
        for _ in range(2):
            e.key("page_up", [])
        drag_scale(e, 0.3)
        expect_smooth(f"{label}, drag", shading_report(e, cube, new_facets_of(e, cube, size * 0.5)))
        e.key("h", [])
        expect_flat(f"{label}, H", shading_report(e, cube, new_facets_of(e, cube, size * 0.5)))
        if end == "smooth":
            e.key("h", [])
            expect_smooth(f"{label}, H, H", shading_report(e, cube, new_facets_of(e, cube, size * 0.5)))
        shown = shown_frames(e, cube)[1]
        e.key("enter", [])
        wait_idle(e)
        committed = shown_frames(e, cube)[1]
        turn = max(angle_between(shown[facet][vertex], normal) for facet, by_vertex in committed.items() for vertex, normal in by_vertex.items())
        check_true(f"{label}, Enter: the normals of the drag", turn < 0.01, f"turned by {turn} degrees")
        expect(f"{label}, Enter: one undo entry", undo_count(e), before_undo + 1)
        undo_and_check(e, label, cube, (8, 12, 6))
        e.call("redo")
        wait_idle(e)
        check_true(f"{label}, redo: the same normals", shown_frames(e, cube)[1] == committed, "the normals differ")
        undo_and_check(e, f"{label}, redo", cube, (8, 12, 6))
    e.key("escape", [])
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": cube, "translation": [0.0, -420.0, 0.0], "rotation_xyzw": [0.0, 0.0, 0.0, 1.0]})
    e.advance(2)


def run_bevel_corner(e):
    """Round corners (doc/erhe/geometry.md "Round corners") of the cube of the default scene: the numeric form, and R and
    Ctrl+wheel during the Ctrl+B drag."""
    cube = "cube"
    place_in_front_of_camera(e, cube, 1.0)
    viewport = e.call("get_viewports")["viewports"][0]
    e.call("set_mesh_component_mode", {"mode": "edge"})
    top = e.call("get_mesh_attribute_values", {"scene_name": e.scene, "node_name": cube, "domain": "facet", "indices": [0]})["elements"][0]["vertices"]
    corners = vertex_positions(e, cube, top)
    size = distance(corners[top[0]], corners[top[1]])

    def select(edges):
        e.call("clear_mesh_component_selection")
        if edges == "all":
            e.call("select_all_mesh_components", {"scene_name": e.scene, "node_name": cube})
        else:
            select_on(e, cube, edges=[[top[0], top[1]], [top[1], top[2]]])

    def selected_facet_count():
        return sum(len(entry["facets"]) for entry in e.call("get_mesh_component_selection")["entries"] if entry.get("live", False))

    def numeric(edges, **kwargs):
        select(edges)
        reply = e.call("bevel_mesh_edges", dict({"amount": size * 0.1, "segments": 3}, **kwargs))
        wait_idle(e)
        counts = geometry_counts(e, cube)
        expect(f"bevel {edges} {kwargs}: the faces at the corners are selected too", selected_facet_count(), reply["edge_facets"] + reply["vertex_facets"])
        undo_and_check(e, f"bevel {edges} {kwargs}", cube, (8, 12, 6))
        return reply, counts

    reply, sharp = numeric("two")
    expect("bevel: corners are sharp by default", (reply["corner"], reply["round_corners"], reply["vertex_facets"]), ("sharp", 0, 0))
    check_true("bevel: sharp, two corners of an edge take its whole length", near([reply["amount_limit"]], [size], 1e-4 * size), str(reply["amount_limit"]))
    reply, round_one = numeric("two", corner="round")
    expect("bevel: a round corner of two edges is a patch of 3 x 3", (reply["round_corners"], reply["vertex_facets"], round_one[2]), (1, 9, sharp[2] + 9))
    check_true("bevel: round, the corner takes its spread too", near([reply["amount_limit"]], [size * 0.5], 1e-4 * size), str(reply["amount_limit"]))
    reply, _ = numeric("two", corner="round", spread=3.0)
    check_true("bevel: a wider spread takes more", near([reply["amount_limit"]], [size * 0.25], 1e-4 * size), str(reply["amount_limit"]))
    expect("bevel: a spread of 0 is sharp", numeric("two", corner="round", spread=0.0)[1], sharp)
    reply, _ = numeric("all", corner="round")
    expect("bevel: round corners of three edges", (reply["round_corners"], reply["vertex_facets"]), (8, 8 * 7))
    for wrong, text in (({"corner": "soft"}, "corner must be"), ({"spread": -1.0}, "spread must be")):
        select("two")
        try:
            e.call("bevel_mesh_edges", dict({"amount": size * 0.1}, **wrong))
            check_true(f"bevel: {wrong} is refused", False, "no error")
        except RuntimeError as error:
            check_true(f"bevel: {wrong} is refused", text in str(error), str(error))

    x = viewport["x"] + (viewport["width"] * 0.5)
    y = viewport["y"] + (viewport["height"] * 0.5)
    select("two")
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
    e.advance(3)
    before_undo = undo_count(e)
    e.key("b", ["ctrl"])
    for _ in range(2):
        e.key("page_up", [])
    expect("Ctrl+B: sharp", geometry_counts(e, cube), sharp)
    end_sharp = e.call("get_transform_state")["component_edit"]["limit"]
    e.key("r", [])
    expect("Ctrl+B, R: round", geometry_counts(e, cube), round_one)
    expect("Ctrl+B, R: the corner is selected", selected_facet_count(), 6 + 9)
    end_round = e.call("get_transform_state")["component_edit"]["limit"]
    e.key("r", [])
    expect("Ctrl+B, R, R: sharp", geometry_counts(e, cube), sharp)
    e.call("mouse_wheel", {"x": x, "y": y, "dy": 1.0, "modifiers": ["ctrl"]})
    e.advance(2)
    expect("Ctrl+B, Ctrl+wheel: nothing while the corners are sharp", e.call("get_transform_state")["component_edit"]["limit"], end_sharp)
    e.key("r", [])
    e.call("mouse_wheel", {"x": x, "y": y, "dy": 1.0, "modifiers": ["ctrl"]})
    e.advance(2)
    end_wide = e.call("get_transform_state")["component_edit"]["limit"]
    check_true("Ctrl+B, R, Ctrl+wheel: a wider spread", near([end_round, end_wide], [end_sharp / 2.0, end_sharp / 2.25], 1e-4 * end_sharp), str((end_sharp, end_round, end_wide)))
    drag_scale(e, 0.3)
    places = vertex_positions(e, cube, range(round_one[0]))
    shown = shown_frames(e, cube)[1]
    e.key("enter", [])
    wait_idle(e)
    committed = vertex_positions(e, cube, range(round_one[0]))
    check_true("Ctrl+B, R, Enter: the places of the drag", max(distance(places[v], committed[v]) for v in places) < 1e-6 * size, "moved")
    normals = shown_frames(e, cube)[1]
    turn = max(angle_between(shown[facet][vertex], normal) for facet, by_vertex in normals.items() for vertex, normal in by_vertex.items())
    check_true("Ctrl+B, R, Enter: the normals of the drag", turn < 0.01, f"turned by {turn} degrees")
    expect("Ctrl+B, R, Enter: the corner is selected", selected_facet_count(), 6 + 9)
    expect("Ctrl+B, R, Enter: one undo entry", undo_count(e), before_undo + 1)
    undo_and_check(e, "Ctrl+B, R, Enter", cube, (8, 12, 6))
    e.key("escape", [])
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": cube, "translation": [0.0, -420.0, 0.0], "rotation_xyzw": [0.0, 0.0, 0.0, 1.0]})
    e.advance(2)


def run_gesture_window(e):
    """The window of a gesture (doc/editor/mesh_modeling.md "Gesture window"), driven with the pointer: its sliders, options and
    buttons, its place, and "Hide Overlays". Neither it nor the view ends a bevel, an inset or an edge slide with a click."""
    cube = "cube"
    place_in_front_of_camera(e, cube, 1.0)
    viewport = e.call("get_viewports")["viewports"][0]
    x = viewport["x"] + (viewport["width"] * 0.5)
    y = viewport["y"] + (viewport["height"] * 0.5)
    base = (8, 12, 6)
    facet = e.call("get_mesh_attribute_values", {"scene_name": e.scene, "node_name": cube, "domain": "facet", "indices": [0]})["elements"][0]["vertices"]

    def value():
        edit = component_edit(e)
        return edit["value"] if edit else None

    def window():
        found = [w for w in e.call("get_imgui_windows")["windows"] if ("gesture_window" in w["name"]) and w["active"]]
        return found[0] if found else None

    def start(key, modifiers, share=None):
        pointer_to(e, x, y)
        e.key(key, modifiers)
        e.advance(2)
        if share is not None:
            drag_scale(e, share)
        check_true(f"window: {key} shows it", window() is not None, "no window")

    def click(label):
        e.call("imgui_click", {"window": window()["name"], "label": label})
        e.advance(3)

    def rect_of(label):
        return e.call("get_imgui_item_rect", {"window": window()["name"], "label": label})

    def end(label, name, counts, undo_before):
        click(label)
        wait_idle(e)
        e.advance(2)
        expect(f"{name}: {label} ends it", (component_edit(e), window()), (None, None))
        expect(f"{name}: {label}: the mesh", geometry_counts(e, cube), counts)
        expect(f"{name}: {label}: undo entries", undo_count(e) - undo_before, 1 if label == "Commit" else 0)

    def camera():
        return e.call("get_viewports")["viewports"][0]["camera_world_from_camera"]

    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "edge"})
    two_edges = [[facet[0], facet[1]], [facet[1], facet[2]]]
    for finish in ("Commit", "Cancel"):
        name = f"window: bevel, {finish}"
        select_on(e, cube, edges=two_edges)
        before_undo = undo_count(e)
        start("b", ["ctrl"])
        pointer_to(e, x + 90.0, y + 20.0)
        expect(f"{name}: the pointer over the view changes nothing", value(), 0.0)
        drag_scale(e, 0.2)
        amount = value()
        check_true(f"{name}: a drag on the scale sets the amount", amount > 0.0, str(amount))
        sharp = geometry_counts(e, cube)
        area = window()
        e.call("mouse_click", {"x": area["x"] + area["width"] - 4.0, "y": area["y"] + area["height"] - 4.0})
        e.advance(3)
        expect(f"{name}: a click beside the widgets changes nothing", value(), amount)
        click("Round Corners")
        expect(f"{name}: Round Corners adds a face, and the amount stays", (geometry_counts(e, cube)[2], value()), (sharp[2] + 1, amount))
        click("Round Corners")
        expect(f"{name}: and back", (geometry_counts(e, cube), undo_count(e)), (sharp, before_undo))
        before_camera = camera()
        for button in ("left", "right"):
            e.call("mouse_click", {"x": viewport["x"] + viewport["width"] - 60.0, "y": viewport["y"] + viewport["height"] - 200.0, "button": button})
            e.advance(3)
            expect(f"{name}: a {button} click in the view leaves it running", (value(), geometry_counts(e, cube), window() is not None), (amount, sharp, True))
        e.call("mouse_drag", {"from": [x + 300.0, y + 300.0], "to": [x + 340.0, y + 300.0], "button": "right"})
        e.advance(3)
        check_true(f"{name}: a right drag turns the camera and leaves it running", (camera() != before_camera) and (value() == amount), str(value()))
        e.call("mouse_drag", {"from": [x + 340.0, y + 300.0], "to": [x + 300.0, y + 300.0], "button": "right"})
        e.advance(3)
        field = rect_of("Amount")
        e.call("mouse_drag", {"from": [field["center_x"], field["center_y"]], "to": [field["center_x"] - 40.0, field["center_y"]]})
        e.advance(3)
        check_true(f"{name}: a drag of Amount sets it too", 0.0 < value() < amount, str(value()))
        end(finish, name, sharp if finish == "Commit" else base, before_undo)
        if finish == "Commit":
            undo_and_check(e, name, cube, base)
    place_in_front_of_camera(e, cube, 1.0)

    # The window moves by its title bar, stays in the view, and opens where it was left.
    select_on(e, cube, edges=two_edges)
    start("b", ["ctrl"])
    first = window()
    title = [first["x"] + 40.0, first["y"] + 8.0]
    e.call("mouse_drag", {"from": title, "to": [title[0] + 150.0, title[1] + 90.0]})
    e.advance(3)
    moved = window()
    expect("window: a drag of its title moves it", (round(moved["x"] - first["x"]), round(moved["y"] - first["y"]), value()), (150, 90, 0.0))
    drag_scale(e, 0.2)
    check_true("window: its scale works there", value() > 0.0, str(value()))
    e.key("escape", [])
    wait_idle(e)
    start("b", ["ctrl"])
    again = window()
    expect("window: it opens where it was left", (again["x"], again["y"]), (moved["x"], moved["y"]))
    title = [again["x"] + 40.0, again["y"] + 8.0]
    e.call("mouse_drag", {"from": title, "to": [viewport["x"] - 200.0, viewport["y"] - 200.0]})
    e.advance(3)
    corner = window()
    check_true("window: it stays in its view", (corner["x"] >= viewport["x"] - 1.0) and (corner["y"] >= viewport["y"] - 1.0), str(corner))

    # Hide Overlays: the picture changes, comes back, and stays hidden for the next gesture only while one runs.
    drag_scale(e, 0.2)
    pointer_to(e, viewport["x"] + 30.0, viewport["y"] + viewport["height"] - 30.0)

    def cyan_pixels(tag):
        path = os.path.join("logs", f"mesh_modeling_overlays_{tag}.png")
        e.call("capture_screenshot", {"path": path})
        image = Image.open(os.path.join(run_extrude_along_normals.cwd, path)).convert("RGB")
        box = (int(viewport["x"] + viewport["width"] * 0.55), int(viewport["y"] + 40), int(viewport["x"] + viewport["width"] * 0.9), int(viewport["y"] + viewport["height"] - 120))
        return sum(1 for r, g, b in image.crop(box).getdata() if (r < 90) and (g > 170) and (b > 170))

    shown = cyan_pixels("shown")
    click("Hide Overlays")
    pointer_to(e, viewport["x"] + 30.0, viewport["y"] + viewport["height"] - 30.0)
    hidden = cyan_pixels("hidden")
    check_true("window: Hide Overlays takes the lines from the picture", (shown > 200) and (hidden == 0), f"{shown} / {hidden}")
    check_true("window: the bevel goes on without them", value() > 0.0, str(value()))
    e.key("escape", [])
    wait_idle(e)
    e.advance(2)
    check_true("window: the lines are back after the gesture", cyan_pixels("back") > 200, "none")
    start("b", ["ctrl"])
    pointer_to(e, viewport["x"] + 30.0, viewport["y"] + viewport["height"] - 30.0)
    expect("window: the next gesture hides them again", cyan_pixels("again"), 0)
    click("Hide Overlays")
    e.key("escape", [])
    wait_idle(e)

    select_on(e, cube, mode="face", facets=[0])
    before_undo = undo_count(e)
    start("i", [], 0.1)
    places = sorted(vertex_positions(e, cube, range(geometry_counts(e, cube)[0])).values())
    click("Outset")
    counts = geometry_counts(e, cube)
    check_true("window: inset: Outset changes it while it runs", sorted(vertex_positions(e, cube, range(counts[0])).values()) != places, "the same places")
    drag_scale(e, -0.1, "depth_scale")
    check_true("window: inset: the second scale sets the depth", component_edit(e)["depth"] < 0.0, str(component_edit(e)))
    end("Commit", "window: inset", counts, before_undo)
    undo_and_check(e, "window: inset", cube, base)

    # A loop cut: the pointer picks the edge, the window has the count; then the slide of the new loops.
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "edge"})
    before_undo = undo_count(e)
    start("r", ["ctrl"])
    cuts = rect_of("Cuts")
    e.call("mouse_click", {"x": cuts["center_x"], "y": cuts["center_y"], "modifiers": ["ctrl"]})  # types a number
    e.advance(2)
    e.call("type_text", {"text": "2"})
    e.key("enter", [])
    e.advance(3)
    check_true("window: loop cut: a typed count leaves it running", window() is not None, "ended")
    end("Commit", "window: loop cut", (16, 28, 14), before_undo)
    undo_and_check(e, "window: loop cut", cube, base)

    before_undo = undo_count(e)
    start("r", ["ctrl"])
    e.call("mouse_click", {"x": x, "y": y})
    e.advance(3)
    click("Even")
    drag_scale(e, 0.3)
    slid = e.call("get_transform_state")["amount_scale"]["value"]
    check_true("window: slide: a drag on the scale moves the loop", abs(slid - 0.3) < 0.01, str(slid))
    end("Commit", "window: slide", (12, 20, 10), before_undo)
    undo_and_check(e, "window: slide", cube, base)

    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": cube, "translation": [0.0, -420.0, 0.0], "rotation_xyzw": [0.0, 0.0, 0.0, 1.0]})
    e.advance(2)


def new_facets_of(e, node_name, half):
    """The facets of a bevelled cube about its origin that lie in none of its six planes."""
    facet_count = geometry_counts(e, node_name)[2]
    elements = e.call("get_mesh_attribute_values", {
        "scene_name": e.scene, "node_name": node_name, "domain": "facet", "indices": list(range(facet_count))})["elements"]
    places = vertex_positions(e, node_name, range(geometry_counts(e, node_name)[0]))
    new_facets = set()
    for element in elements:
        on_plane = any(all(abs(places[vertex][axis] - (sign * half)) < (1e-4 * half) for vertex in element["vertices"])
                       for axis in range(3) for sign in (-1.0, 1.0))
        if not on_plane:
            new_facets.add(element["index"])
    return new_facets


BEVEL_BOX = "mm_bevel_box"


def run_bevel_limit(e):
    """The bevel stops at the limit of bevel_edges() and commits with its clamp (doc/editor/transform.md "Limit of a
    drag", doc/editor/mesh_modeling.md "Bevel")."""
    if not scene_has(e, BEVEL_BOX):
        e.call("create_graph_mesh", {"name": BEVEL_BOX + "_graph", "scene_name": e.scene})
        box = graph_node(e, "mesh_box", {"size": [2.0, 2.0, 2.0], "subdivisions": [0, 0, 0]})
        output = graph_node(e, "output")
        graph_link(e, box, output, 0)
        bind_graph_mesh(e, BEVEL_BOX, BEVEL_BOX + "_graph", [0.0, -420.0, 0.0])
    base = geometry_counts(e, BEVEL_BOX)
    p = vertex_positions(e, BEVEL_BOX, range(base[0]))
    uprights = [edge["vertices"] for edge in elements_of(e, BEVEL_BOX, "edge", range(base[1]))
                if near([p[edge["vertices"][0]][0], p[edge["vertices"][0]][2]], [p[edge["vertices"][1]][0], p[edge["vertices"][1]][2]])]
    expect("bevel at its limit: the box has four uprights", (base, len(uprights)), ((8, 12, 6), 4))
    e.call("set_mesh_component_mode", {"mode": "edge"})

    def numeric(**kwargs):
        select_on(e, BEVEL_BOX, mode="edge", edges=uprights)
        reply = e.call("bevel_mesh_edges", kwargs)
        wait_idle(e)
        return reply

    def start():
        viewport = place_in_front_of_camera(e, BEVEL_BOX, 9.0)
        x, y = left_of_centre(viewport)
        pointer_to(e, x, y)
        select_on(e, BEVEL_BOX, mode="edge", edges=uprights)
        before = undo_count(e)
        e.key("b", ["ctrl"])
        return before

    def selected_are_edge_facets(label, count):
        entry = live_entry(e, BEVEL_BOX + " Mesh")
        q = vertex_positions(e, BEVEL_BOX, range(geometry_counts(e, BEVEL_BOX)[0]))
        facets = elements_of(e, BEVEL_BOX, "facet", entry["facets"])
        # An edge facet of an upright at the limit runs from the middle of one side to the middle of the next.
        check_true(f"{label}: the selected facets are the {count} edge facets left", (len(facets) == count)
                   and all((len(facet["vertices"]) == 4) and all(near([min(abs(q[v][0]), abs(q[v][2])), max(abs(q[v][0]), abs(q[v][2]))], [0.0, 1.0], 1e-5) for v in facet["vertices"]) for facet in facets),
                   f"{entry['facets']}: {[[q[v] for v in facet['vertices']] for facet in facets]}")

    # B1. The uprights of a box of 2: at 1 the sides between them are used up.
    label = "bevel at its limit, Ctrl+B"
    before = start()
    expect(f"{label}: at the start the value is 0 and the limit is told",
           [(edit["kind"], edit["value"], round(edit["limit"], 5), edit["cause"], edit["edge_length"], edit["stopped"]) for edit in [component_edit(e)]],
           [("bevel", 0.0, 1.0, "edge", 2.0, False)])
    drag_scale(e, 0.05)
    edit = component_edit(e)
    check_true(f"{label}: below the limit the value follows the scale", (0.0 < edit["value"] < 1.0) and not edit["stopped"], str(edit))
    drag_scale(e, 1.2)
    edit = component_edit(e)
    check_true(f"{label}: dragged past the end, the value stops at 1", edit["stopped"] and (edit["value"] == edit["limit"] == edit["stop"]) and near([edit["value"]], [1.0], 1e-6)
               and (edit["text"] == "Bevel 1, limit 1: an edge 2 long is used up"), str(edit))
    e.advance(2)
    e.call("capture_screenshot", {"path": os.path.join(run_extrude_along_normals.cwd, BEVEL_LIMIT_IMAGE)})
    held = unique_places(e, BEVEL_BOX)
    e.key("enter", [])
    wait_idle(e)
    expect(f"{label}: no component_edit after the commit", component_edit(e), None)
    committed = geometry_counts(e, BEVEL_BOX)
    expect(f"{label}: the commit has the places of the drag", unique_places(e, BEVEL_BOX), held)
    check_true(f"{label}: the commit welded what met", (committed[0] == len(held)) and is_closed(e, BEVEL_BOX), f"{committed}, {len(held)} places")
    stack = e.call("get_undo_redo_stack")["undo"]
    expect(f"{label}: one undo entry Bevel", (len(stack), stack[-1]["description"]), (before + 1, "Bevel"))
    selected_are_edge_facets(label, 4)
    selected = live_entry(e, BEVEL_BOX + " Mesh")
    e.call("undo")
    wait_idle(e)
    expect(f"{label}: undo -> the box and its selection", (geometry_counts(e, BEVEL_BOX), sorted(sorted(edge) for edge in live_entry(e, BEVEL_BOX + " Mesh")["edges"])), (base, sorted(sorted(edge) for edge in uprights)))
    e.call("redo")
    wait_idle(e)
    expect(f"{label}: redo -> the bevel and its selection", (geometry_counts(e, BEVEL_BOX), live_entry(e, BEVEL_BOX + " Mesh")), (committed, selected))
    e.call("undo")
    wait_idle(e)

    label = "bevel at its limit, bevel_mesh_edges"
    before = undo_count(e)
    reply = numeric(amount=3.0)
    expect(f"{label}: the reply tells the amount used, the limit and its cause",
           (reply.get("amount_used"), limit_of(reply, "amount_limit"), reply.get("limited"), reply.get("limit_cause"), reply.get("limit_edge_length")), (edit["value"], 1.0, True, "edge", 2.0))
    expect(f"{label}: the mesh of the drag", (geometry_counts(e, BEVEL_BOX), unique_places(e, BEVEL_BOX)), (committed, held))
    selected_are_edge_facets(label, 4)
    check_true(f"{label}: closed, one undo entry", is_closed(e, BEVEL_BOX) and (undo_count(e) == before + 1), "")
    undo_and_check(e, label, BEVEL_BOX, base)
    reply = numeric(amount=0.3)
    expect(f"{label}: below the limit nothing is limited", (limit_of(reply, "amount_used"), limit_of(reply, "amount_limit"), reply.get("limited")), (0.3, 1.0, False))
    undo_and_check(e, f"{label}, 0.3", BEVEL_BOX, base)

    # B3. The scale is a slider: only a press or a drag on it sets the amount, and small amounts have room.
    label = "bevel, the amount scale"
    viewport = e.call("get_viewports")["viewports"][0]
    x, y = left_of_centre(viewport)
    before = start()
    e.advance(2)
    scale = e.call("get_transform_state")["amount_scale"]
    expect(f"{label}: from 0 to the limit", (scale["label"], scale["kind"], scale["value"], round(scale["end"], 5), scale["least"]), ("Bevel", "amount", 0.0, 1.0, 0.0))
    small_place = place_on_scale(e, 0.01)
    check_true(f"{label}: a hundredth of the limit is 20 pixels or more from 0", (small_place[0] - scale["zero_x"]) >= 20.0, f"{small_place} / {scale}")
    for place in ([x + 50.0, y + 30.0], [x + 200.0, y], small_place):
        pointer_to(e, *place)
        expect(f"{label}: the pointer alone changes nothing, at {place}", component_edit(e)["value"], 0.0)
    e.call("mouse_click", {"x": small_place[0], "y": small_place[1]})
    e.advance(3)
    small_edit = component_edit(e)
    check_true(f"{label}: 0.01 can be picked", near([small_edit["value"]], [0.01], 6e-4), str(small_edit))
    pointer_to(e, *place_on_scale(e, 0.5))
    expect(f"{label}: nor does it after a press", component_edit(e), small_edit)
    e.call("mouse_drag", {"from": small_place, "to": [scale["zero_x"] - 200.0, scale["y"] + 80.0]})
    e.advance(3)
    expect(f"{label}: a drag past the left end is 0", component_edit(e)["value"], 0.0)
    drag_scale(e, 1.2)
    expect(f"{label}: one past the right end is the limit", e.call("get_transform_state")["amount_scale"]["value"], component_edit(e)["stop"])
    drag_scale(e, 0.2)
    e.advance(2)
    e.call("capture_screenshot", {"path": os.path.join(run_extrude_along_normals.cwd, SCALE_IMAGE)})
    e.key("escape", [])
    wait_idle(e)
    expect(f"{label}: no scale after the edit", e.call("get_transform_state")["amount_scale"], None)

    # B2. Segments and profile run the topology step again: the value stays at the limit of the new step.
    label = "bevel options at the limit"
    limits = {}
    for name, options in (("3 segments", {"segments": 3}), ("profile 0.55", {"segments": 3, "profile": 0.55}), ("width", {"segments": 3, "profile": 0.55, "offset_type": "width"}),
                          ("no loop slide", {"segments": 3, "profile": 0.55, "offset_type": "width", "loop_slide": False})):
        reply = numeric(amount=0.01, **options)
        limits[name] = reply.get("amount_limit")
        undo_and_check(e, f"{label}, numeric {name}", BEVEL_BOX, base)
    before = start()
    drag_scale(e, 1.2)
    e.key("s", [])
    for _ in range(2):
        e.call("mouse_wheel", {"x": x, "y": y, "dy": 1.0})
        e.advance(2)
    shown = {"3 segments": component_edit(e)}
    e.key("right bracket", [])
    shown["profile 0.55"] = component_edit(e)
    e.key("w", [])
    shown["width"] = component_edit(e)
    e.key("l", [])
    shown["no loop slide"] = component_edit(e)
    expect(f"{label}: the limit after each is that of bevel_mesh_edges with the same options", {name: edit["limit"] for name, edit in shown.items()}, limits)
    check_true(f"{label}: the value is at the limit, and stays there once the width has raised the limit",
               all(shown[name]["stopped"] and (shown[name]["value"] == shown[name]["limit"]) for name in ("3 segments", "profile 0.55"))
               and all((not shown[name]["stopped"]) and (near([shown[name]["value"]], [1.0], 1e-6) and (shown[name]["value"] < shown[name]["limit"])) for name in ("width", "no loop slide")), str(shown))
    check_true(f"{label}: the width has another limit than the offset", limits["width"] != limits["profile 0.55"], str(limits))
    e.key("left bracket", [])
    held = vertex_positions(e, BEVEL_BOX, range(geometry_counts(e, BEVEL_BOX)[0]))
    held_normals = shown_normals(e, BEVEL_BOX)
    e.key("enter", [])
    wait_idle(e)
    check_true(f"{label}: below the limit the commit has the vertices of the drag to the bit", vertex_positions(e, BEVEL_BOX, range(geometry_counts(e, BEVEL_BOX)[0])) == held, "")
    differing = differing_normals(held_normals, shown_normals(e, BEVEL_BOX))
    check_true(f"{label}: below the limit the commit shows the normals of the drag", differing == "", differing)
    check_true(f"{label}: the commit is closed, one undo entry", is_closed(e, BEVEL_BOX) and (undo_count(e) == before + 1), "")
    undo_and_check(e, label, BEVEL_BOX, base)

    # Enter without a move, and Escape at the limit: nothing to commit.
    label = "bevel, Enter without a move"
    before = start()
    check_true(f"{label}: the topology is in place", geometry_counts(e, BEVEL_BOX) != base, "")
    e.key("enter", [])
    wait_idle(e)
    expect(f"{label}: the box, its selection, no undo entry",
           (geometry_counts(e, BEVEL_BOX), len(live_entry(e, BEVEL_BOX + " Mesh")["edges"]), undo_count(e)), (base, 4, before))
    before = start()
    drag_scale(e, 1.2)
    e.key("escape", [])
    wait_idle(e)
    expect("bevel, Escape at the limit: the box, its selection, no undo entry",
           (geometry_counts(e, BEVEL_BOX), len(live_entry(e, BEVEL_BOX + " Mesh")["edges"]), undo_count(e), component_edit(e)), (base, 4, before, None))
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": BEVEL_BOX, "translation": [0.0, -420.0, 0.0], "rotation_xyzw": [0.0, 0.0, 0.0, 1.0]})
    e.advance(2)


def scene_node_order(e):
    """(parent id, name) of every node, in scene tree walk order."""
    nodes = e.call("get_scene_nodes", {"scene_name": e.scene})["nodes"]
    return [(node.get("parent_id"), node["name"]) for node in nodes]


def run_split_rip_separate(e):
    """Split (Y), rip (V) and separate (P), doc/plans/mesh_modeling.md catalog M9."""
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    base = (8, 12, 6)
    expect("split / rip / separate: plain box at its base counts", geometry_counts(e, BOX), base)

    # Split one face: its 4 vertices and 4 edges duplicate.
    e.call("set_mesh_component_mode", {"mode": "face"})
    select_on(e, BOX, facets=[0])
    e.call("split_mesh_components")
    wait_idle(e)
    expect("split one face -> (12, 16, 6)", geometry_counts(e, BOX), (12, 16, 6))
    expect("split one face: the face stays selected",
           entry_of(e.call("get_mesh_component_selection"), BOX)["facets"], [0])
    undo_and_check(e, "split one face", BOX, base)

    # Edge mode without a complete face: edge split. Each endpoint (a corner
    # of valence 3) tears along one more edge: +2 vertices, +3 edges.
    select_on(e, BOX, facets=[0])
    seed_edge = entry_of(e.call("get_mesh_component_selection"), BOX)["edges"][0]
    e.call("set_mesh_component_mode", {"mode": "edge"})
    select_on(e, BOX, edges=[seed_edge])
    e.call("split_mesh_components")
    wait_idle(e)
    expect("edge split of one edge -> (10, 15, 6)", geometry_counts(e, BOX), (10, 15, 6))
    expect("edge split: one edge selected (the torn side's copy)",
           len(entry_of(e.call("get_mesh_component_selection"), BOX)["edges"]), 1)
    undo_and_check(e, "edge split", BOX, base)

    # Rip one vertex (vertex mode, no selected edge): it tears along its two
    # edges nearest to the direction.
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    select_on(e, BOX, vertices=[0])
    result = e.call("rip_mesh_vertices", {"direction": [1.0, 1.0, 1.0]})
    expect("rip_mesh_vertices echoes the direction", result.get("direction"), [1.0, 1.0, 1.0])
    wait_idle(e)
    expect("rip one vertex along two edges -> (9, 14, 6)", geometry_counts(e, BOX), (9, 14, 6))
    expect("rip one vertex: one ripped vertex selected",
           len(entry_of(e.call("get_mesh_component_selection"), BOX)["vertices"]), 1)
    undo_and_check(e, "rip one vertex", BOX, base)

    # Rip one edge (edge mode): same tear as the edge split.
    e.call("set_mesh_component_mode", {"mode": "edge"})
    select_on(e, BOX, edges=[seed_edge])
    e.call("rip_mesh_vertices")
    wait_idle(e)
    expect("rip one edge -> (10, 15, 6)", geometry_counts(e, BOX), (10, 15, 6))
    undo_and_check(e, "rip one edge", BOX, base)

    # Rip is refused in face mode.
    e.call("set_mesh_component_mode", {"mode": "face"})
    select_on(e, BOX, facets=[0])
    check_refused("rip in face mode is refused",
                  lambda: e.call("rip_mesh_vertices"), "needs a live selection in vertex or edge mode")

    # Separate one face from a mesh whose local transform differs from its world transform.
    e.call("create_node", {"scene_name": e.scene, "name": "Separate Parent", "position": [3.0, 7.0, -4.0]})
    wait_idle(e)
    e.call("reparent_item", {"scene_name": e.scene, "item_name": BOX, "parent_name": "Separate Parent"})
    wait_idle(e)
    def transforms(name):
        details = e.call("get_node_details", {"scene_name": e.scene, "node_name": name})
        return details["local_transform"], details["world_transform"]
    box_transforms = transforms(BOX)
    order_before = scene_node_order(e)
    undo_before = undo_count(e)
    select_on(e, BOX, facets=[0])
    result = e.call("separate_mesh_selection")
    new_name = result.get("node_name", "")
    expect("separate_mesh_selection names the new node", new_name, f"{BOX} separated")
    wait_idle(e)
    expect("separate: one undo entry", undo_count(e), undo_before + 1)
    expect("separate: the original -> (8, 12, 5)", geometry_counts(e, BOX), (8, 12, 5))
    expect("separate: the new node -> (4, 4, 1)", geometry_counts(e, new_name), (4, 4, 1))
    expect("separate: the sibling matches the source's local and world transforms", transforms(new_name), box_transforms)
    order = scene_node_order(e)
    box_entry = next((entry for entry in order if entry[1] == BOX), None)
    new_index = next((i for i, entry in enumerate(order) if entry[1] == new_name), None)
    box_index = order.index(box_entry) if box_entry is not None else None
    check_true("separate: the new node is right after the original, same parent",
               (new_index is not None) and (box_index is not None) and (new_index == box_index + 1)
               and (order[new_index][0] == box_entry[0]), str(order))
    check_true("separate: the other nodes keep their order",
               [entry for entry in order if entry[1] != new_name] == order_before, str(order))
    expect("separate: the original's component selection is empty",
           counts_of(e.call("get_mesh_component_selection"), BOX), (0, 0, 0))
    e.call("undo")
    wait_idle(e)
    expect("separate undo: the original -> (8, 12, 6)", geometry_counts(e, BOX), base)
    expect("separate undo: the new node is gone, the order restored", scene_node_order(e), order_before)
    e.call("redo")
    wait_idle(e)
    expect("separate redo: the original -> (8, 12, 5)", geometry_counts(e, BOX), (8, 12, 5))
    expect("separate redo: the new node -> (4, 4, 1)", geometry_counts(e, new_name), (4, 4, 1))
    expect("separate redo: the new node is back at its place", scene_node_order(e), order)
    expect("separate redo: the sibling keeps its transforms", transforms(new_name), box_transforms)
    e.call("undo")
    wait_idle(e)
    expect("separate undo after redo: the order restored", scene_node_order(e), order_before)

    # The keys, with the pointer over the box in a viewport.
    e.call("clear_mesh_component_selection")
    viewport = place_in_front_of_camera(e, BOX)
    x, y = left_of_centre(viewport)
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
    e.advance(3)
    e.call("set_mesh_component_mode", {"mode": "face"})
    select_on(e, BOX, facets=[0])
    e.key("y", [])
    wait_idle(e)
    expect("Y in face mode splits the face -> (12, 16, 6)", geometry_counts(e, BOX), (12, 16, 6))
    undo_and_check(e, "Y", BOX, base)
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    select_on(e, BOX, vertices=[0])
    e.key("v", [])
    wait_idle(e)
    expect("V in vertex mode rips the vertex -> (9, 14, 6)", geometry_counts(e, BOX), (9, 14, 6))
    undo_and_check(e, "V", BOX, base)
    e.call("set_mesh_component_mode", {"mode": "face"})
    select_on(e, BOX, facets=[0])
    e.key("p", [])
    wait_idle(e)
    expect("P in face mode separates the face -> (8, 12, 5)", geometry_counts(e, BOX), (8, 12, 5))
    undo_and_check(e, "P", BOX, base)
    expect("P undo: the order restored", scene_node_order(e), order_before)

    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": BOX,
                                  "translation": [0.0, 1.0, 0.0], "rotation_xyzw": [0.0, 0.0, 0.0, 1.0]})
    e.advance(2)


def normalize3(v):
    length = math.sqrt(sum(c * c for c in v))
    return [c / length for c in v]


def cross3(a, b):
    return [(a[1] * b[2]) - (a[2] * b[1]), (a[2] * b[0]) - (a[0] * b[2]), (a[0] * b[1]) - (a[1] * b[0])]


def dot3(a, b):
    return sum(x * y for x, y in zip(a, b))


def orthographic_view(center, direction, half_size, size=1000.0):
    """A knife_cut_mesh view object: orthographic along direction, centred
    on center (world), half_size world units to each viewport edge."""
    f = normalize3(direction)
    up = [0.0, 1.0, 0.0]
    if abs(dot3(f, up)) > 0.99:
        up = [0.0, 0.0, -1.0]
    r = normalize3(cross3(f, up))
    u = cross3(r, f)
    rows = [
        [r[0] / half_size, r[1] / half_size, r[2] / half_size, -dot3(r, center) / half_size],
        [u[0] / half_size, u[1] / half_size, u[2] / half_size, -dot3(u, center) / half_size],
        [0.01 * f[0], 0.01 * f[1], 0.01 * f[2], -0.01 * dot3(f, center)],
        [0.0, 0.0, 0.0, 1.0]
    ]
    clip_from_world = [rows[row][column] for column in range(4) for row in range(4)]
    eye = [center[i] - (10.0 * f[i]) for i in range(3)]
    return {"eye": eye, "direction": f, "perspective": False,
            "viewport_width": size, "viewport_height": size, "clip_from_world": clip_from_world}


def find_boundary(e, viewport, inside, outside, node_name, steps=12):
    """The window point where the segment from inside (over node_name) to
    outside (off it) leaves node_name, by bisection with pick_at."""
    def hits(point):
        pick = e.call("pick_at", {"x": point[0] - viewport["x"], "y": point[1] - viewport["y"]})
        return (pick.get("nearest") or {}).get("node") == node_name
    if (not hits(inside)) or hits(outside):
        return None
    for _ in range(steps):
        middle = [0.5 * (inside[0] + outside[0]), 0.5 * (inside[1] + outside[1])]
        if hits(middle):
            inside = middle
        else:
            outside = middle
    return inside


def run_knife(e):
    """Knife (doc/plans/mesh_modeling.md section 4.7,
    doc/editor/mesh_modeling.md): knife_cut_mesh and the K gesture."""
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": BOX,
                                  "translation": [0.0, 1.0, 0.0], "rotation_xyzw": [0.0, 0.0, 0.0, 1.0]})
    e.advance(2)
    base = (8, 12, 6)
    expect("knife: plain box at its base counts", geometry_counts(e, BOX), base)
    p = vertex_positions(e, BOX, range(base[0]))
    y_max = max(v[1] for v in p.values())
    y_min = min(v[1] for v in p.values())
    z_max = max(v[2] for v in p.values())
    z_min = min(v[2] for v in p.values())
    extent = max(max(abs(c) for c in v) for v in p.values())
    top = [v for v in range(base[0]) if abs(p[v][1] - y_max) < 1e-6]
    bottom = [v for v in range(base[0]) if abs(p[v][1] - y_min) < 1e-6]

    def edge_along_x(vertices, z):
        pair = [v for v in vertices if abs(p[v][2] - z) < 1e-6]
        return pair if len(pair) == 2 else None

    top_back = edge_along_x(top, z_min)
    top_front = edge_along_x(top, z_max)
    bottom_front = edge_along_x(bottom, z_max)
    check_true("the box has the top back, top front and bottom front edges",
               (top_back is not None) and (top_front is not None) and (bottom_front is not None))
    if (top_back is None) or (top_front is None) or (bottom_front is None):
        return
    diagonal_end = None
    for v in top:
        if (abs(p[v][0] - p[top[0]][0]) > 1e-6) and (abs(p[v][2] - p[top[0]][2]) > 1e-6):
            diagonal_end = v
    check_true("the box top has a diagonal", diagonal_end is not None)

    centre = [0.0, 1.0, 0.0]
    top_view = orthographic_view(centre, [0.0, -1.0, 0.0], 2.0 * extent)
    slanted_view = orthographic_view(centre, [0.0, -1.0, -2.0], 2.0 * extent)

    def knife(points, view, **kwargs):
        args = {"scene_name": e.scene, "node_name": BOX, "points": points, "view": view}
        args.update(kwargs)
        result = e.call("knife_cut_mesh", args)
        wait_idle(e)
        return result

    e.call("set_mesh_component_mode", {"mode": "face"})
    before_undo = undo_count(e)

    # Two edge midpoints across the top face: one cut edge, the top face in
    # two and its two edges split: (8 + 2, 12 + 3, 6 + 1).
    result = knife([{"snap": "edge", "edge": top_back}, {"snap": "edge", "edge": top_front}], top_view)
    expect("knife_cut_mesh edge to edge across the top: changed, 2 cut vertices, 1 cut edge",
           (result.get("changed"), result.get("cut_vertices"), result.get("cut_edges")), (True, 2, 1))
    expect("knife edge to edge -> (10, 15, 7)", geometry_counts(e, BOX), (10, 15, 7))
    selection = e.call("get_mesh_component_selection")
    expect("knife switches to edge mode", selection.get("mode"), "edge")
    expect("knife edge to edge: the cut edge is the selection", len(entry_of(selection, BOX)["edges"]), 1)
    expect("knife edge to edge: one undo entry", undo_count(e), before_undo + 1)
    expect("knife edge to edge: the undo entry is the knife", e.call("get_undo_redo_stack")["undo"][-1]["description"], "Knife")
    undo_and_check(e, "knife edge to edge", BOX, base)
    expect("knife edge to edge: one undo step removes it", undo_count(e), before_undo)

    # Vertex to vertex across the top diagonal: (8, 12 + 1, 6 + 1).
    if diagonal_end is not None:
        knife([{"snap": "vertex", "vertex": top[0]}, {"snap": "vertex", "vertex": diagonal_end}], top_view)
        expect("knife vertex to vertex across the top diagonal -> (8, 13, 7)", geometry_counts(e, BOX), (8, 13, 7))
        undo_and_check(e, "knife vertex to vertex", BOX, base)

    # Three points over the top and the front face, seen from the front and
    # above: two cut edges, three edge splits: (8 + 3, 12 + 5, 6 + 2). The
    # bottom back edge lies behind the front face under the second segment;
    # without cut through it is not cut.
    three = [{"snap": "edge", "edge": top_back}, {"snap": "edge", "edge": top_front}, {"snap": "edge", "edge": bottom_front}]
    result = knife(three, slanted_view)
    expect("knife three points over two faces: 2 cut edges", result.get("cut_edges"), 2)
    expect("knife three points over two faces -> (11, 17, 8)", geometry_counts(e, BOX), (11, 17, 8))
    undo_and_check(e, "knife three points", BOX, base)
    # Cut through: the bottom back edge is cut too, and the bottom face with
    # it: (8 + 4, 12 + 7, 6 + 3).
    result = knife(three, slanted_view, cut_through=True)
    expect("knife three points, cut through: 3 cut edges", result.get("cut_edges"), 3)
    expect("knife three points, cut through -> (12, 19, 9)", geometry_counts(e, BOX), (12, 19, 9))
    undo_and_check(e, "knife three points, cut through", BOX, base)
    expect("knife_cut_mesh: every cut undone", undo_count(e), before_undo)

    # The K gesture in a viewport: the box faces the camera, scaled to half
    # its size so its sides lie well inside the viewport; the points are 3 px
    # inside its top and bottom edges (within the snap radius), found with
    # pick_at.
    e.call("clear_mesh_component_selection")
    viewport = place_in_front_of_camera(e, BOX)
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": BOX, "scale": [0.5, 0.5, 0.5]})
    e.advance(2)
    # A vertical scan right of the viewport centre (where the pointer
    # hovers the viewport in the headless layout).
    x = viewport["x"] + (viewport["width"] * 0.5) + (viewport["height"] * 0.02)
    centre_y = viewport["y"] + (viewport["height"] * 0.5)
    top = find_boundary(e, viewport, [x, centre_y], [x, viewport["y"] + 1.0], BOX)
    bottom = find_boundary(e, viewport, [x, centre_y], [x, viewport["y"] + viewport["height"] - 1.0], BOX)
    check_true("the box's top and bottom edges found on screen", (top is not None) and (bottom is not None), f"{top}, {bottom}")
    if (top is None) or (bottom is None):
        return
    y0 = top[1] + 3.0
    y1 = bottom[1] - 3.0

    def move(y):
        e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
        e.advance(3)

    # pick_at probes the view without the pointer; leave the viewport and
    # come back so the pointer hovers it again.
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": viewport["x"] - 20.0, "y": centre_y, "frame": 0}]})
    e.advance(3)
    move(y0)
    e.call("set_mesh_component_mode", {"mode": "face"})
    before_undo = undo_count(e)

    # K, click, move, click, Enter: one cut across the front face.
    e.key("k", [])
    e.call("mouse_click", {"x": x, "y": y0})
    e.advance(2)
    try:
        e.call("undo")
        check_true("undo over MCP during the knife is refused", False, "no error")
    except RuntimeError as error:
        check_true("undo over MCP during the knife is refused", "knife" in str(error), str(error))
    move(y1)
    e.call("mouse_click", {"x": x, "y": y1})
    e.advance(2)
    expect("K, click, click: nothing cut before the confirm", geometry_counts(e, BOX), base)
    e.key("enter", [])
    wait_idle(e)
    expect("K, click, move, click, Enter -> (10, 15, 7)", geometry_counts(e, BOX), (10, 15, 7))
    expect("K gesture: one undo entry", undo_count(e), before_undo + 1)
    expect("K gesture: the undo entry is the knife", e.call("get_undo_redo_stack")["undo"][-1]["description"], "Knife")
    selection = e.call("get_mesh_component_selection")
    expect("K gesture: edge mode with the cut edge selected",
           (selection.get("mode"), len(entry_of(selection, BOX)["edges"])), ("edge", 1))
    undo_and_check(e, "K gesture", BOX, base)
    expect("K gesture: one undo step removes it", undo_count(e), before_undo)

    # K, click, Escape: nothing changes, nothing is queued.
    e.call("set_mesh_component_mode", {"mode": "face"})
    move(y0)
    e.key("k", [])
    e.call("mouse_click", {"x": x, "y": y0})
    e.advance(2)
    e.key("escape", [])
    wait_idle(e)
    expect("K, click, Escape: the box unchanged", geometry_counts(e, BOX), base)
    expect("K, click, Escape: no undo entry", undo_count(e), before_undo)
    expect("K, click, Escape: face mode kept", e.call("get_mesh_component_selection").get("mode"), "face")

    # K with a live edge selection, then Y: the knife's axis lock, not a
    # split (mode-dispatching commands decline while a modal gesture runs).
    select_on(e, BOX, facets=[0])
    seed_edge = entry_of(e.call("get_mesh_component_selection"), BOX)["edges"][0]
    e.call("set_mesh_component_mode", {"mode": "edge"})
    select_on(e, BOX, edges=[seed_edge])
    move(y0)
    e.key("k", [])
    e.key("y", [])
    wait_idle(e)
    expect("K, Y with an edge selection: no split", geometry_counts(e, BOX), base)
    expect("K, Y with an edge selection: no undo entry", undo_count(e), before_undo)
    try:
        e.call("undo")
        check_true("K, Y: the knife stays active", False, "undo was accepted")
    except RuntimeError as error:
        check_true("K, Y: the knife stays active", "knife" in str(error), str(error))
    e.key("escape", [])
    wait_idle(e)
    expect("K, Y, Escape: the box unchanged", geometry_counts(e, BOX), base)
    expect("K, Y, Escape: no undo entry", undo_count(e), before_undo)
    e.call("set_mesh_component_mode", {"mode": "face"})

    # K, click, click, Ctrl+Z, Enter: the one point left makes no cut.
    move(y0)
    e.key("k", [])
    e.call("mouse_click", {"x": x, "y": y0})
    e.advance(2)
    move(y1)
    e.call("mouse_click", {"x": x, "y": y1})
    e.advance(2)
    e.key("z", ["ctrl"])
    e.key("enter", [])
    wait_idle(e)
    expect("K, click, click, Ctrl+Z, Enter: the box unchanged", geometry_counts(e, BOX), base)
    expect("K, click, click, Ctrl+Z, Enter: no undo entry", undo_count(e), before_undo)

    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": BOX, "translation": [0.0, 1.0, 0.0],
                                  "rotation_xyzw": [0.0, 0.0, 0.0, 1.0], "scale": [1.0, 1.0, 1.0]})
    e.advance(2)


def run_fill_connect(e):
    """Fill (F) and connect vertex path (J), doc/plans/mesh_modeling.md
    section 4.10 (catalog M15, M16), on the plain box."""
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    base = (8, 12, 6)
    expect("fill / connect: plain box at its base counts", geometry_counts(e, BOX), base)

    # Face 0's vertices, from the face mode flush.
    e.call("set_mesh_component_mode", {"mode": "face"})
    select_on(e, BOX, facets=[0])
    face_vertices = entry_of(e.call("get_mesh_component_selection"), BOX)["vertices"]
    expect("face 0 has four vertices", len(face_vertices), 4)
    p = vertex_positions(e, BOX, range(base[0]))

    def differing_axes(a, b):
        return sum(1 for i in range(3) if abs(p[a][i] - p[b][i]) > 1e-6)

    first = face_vertices[0]
    opposite = next(v for v in face_vertices if differing_axes(first, v) == 2)
    antipode = next(v for v in range(base[0]) if differing_axes(first, v) == 3)

    def delete_face_0():
        e.call("set_mesh_component_mode", {"mode": "face"})
        select_on(e, BOX, facets=[0])
        e.call("delete_mesh_components")
        wait_idle(e)
        expect("delete face 0 -> (8, 12, 5)", geometry_counts(e, BOX), (8, 12, 5))

    # Fill the hole from its four boundary vertices.
    delete_face_0()
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    select_on(e, BOX, vertices=face_vertices)
    e.call("fill_mesh_selection")
    wait_idle(e)
    expect("fill the hole's four vertices -> (8, 12, 6)", geometry_counts(e, BOX), base)
    expect("fill: the new face is selected",
           len(entry_of(e.call("get_mesh_component_selection"), BOX)["facets"]), 1)
    undo_and_check(e, "fill", BOX, (8, 12, 5))
    undo_and_check(e, "delete face 0", BOX, base)

    # Nothing to fill: two opposite corners of the closed box.
    select_on(e, BOX, vertices=[first, antipode])
    e.call("fill_mesh_selection")
    wait_idle(e)
    expect("fill two opposite corners of the closed box: nothing to fill", geometry_counts(e, BOX), base)
    undo_and_check(e, "fill nothing", BOX, base)

    # Connect two opposite vertices of one face: one split.
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    select_on(e, BOX, vertices=[first, opposite])
    e.call("connect_mesh_vertices")
    wait_idle(e)
    expect("connect two opposite vertices of a face -> (8, 13, 7)", geometry_counts(e, BOX), (8, 13, 7))
    expect("connect: the new edge is selected",
           len(entry_of(e.call("get_mesh_component_selection"), BOX)["edges"]), 1)
    undo_and_check(e, "connect", BOX, base)

    # Connect two antipodal vertices (no shared face): their vertex normals
    # cancel, so the cutting plane contains the least aligned axis; it holds
    # four corners, and the shortest path runs along one existing edge and
    # one face diagonal - one face split.
    select_on(e, BOX, vertices=[first, antipode])
    e.call("connect_mesh_vertices")
    wait_idle(e)
    expect("connect antipodal vertices (pair path) -> (8, 13, 7)", geometry_counts(e, BOX), (8, 13, 7))
    undo_and_check(e, "connect pair", BOX, base)

    # Connect is refused in face mode.
    e.call("set_mesh_component_mode", {"mode": "face"})
    select_on(e, BOX, facets=[0])
    check_refused("connect in face mode is refused",
                  lambda: e.call("connect_mesh_vertices"), "needs a live selection in vertex or edge mode")

    # The keys, with the pointer over the box in a viewport.
    e.call("clear_mesh_component_selection")
    viewport = place_in_front_of_camera(e, BOX)
    x, y = left_of_centre(viewport)
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
    e.advance(3)
    delete_face_0()
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    select_on(e, BOX, vertices=face_vertices)
    before_undo = undo_count(e)
    e.key("f", [])
    wait_idle(e)
    expect("F in vertex mode fills the hole -> (8, 12, 6)", geometry_counts(e, BOX), base)
    expect("F: one undo entry", undo_count(e), before_undo + 1)
    undo_and_check(e, "F", BOX, (8, 12, 5))
    undo_and_check(e, "delete face 0 (keys)", BOX, base)
    select_on(e, BOX, vertices=[first, opposite])
    before_undo = undo_count(e)
    e.key("j", [])
    wait_idle(e)
    expect("J in vertex mode connects the two vertices -> (8, 13, 7)", geometry_counts(e, BOX), (8, 13, 7))
    expect("J: one undo entry", undo_count(e), before_undo + 1)
    undo_and_check(e, "J", BOX, base)

    # Object mode: F falls through to the fly camera's frame command.
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    before_undo = undo_count(e)
    e.key("f", [])
    wait_idle(e)
    expect("F in object mode changes no geometry", geometry_counts(e, BOX), base)
    expect("F in object mode queues no operation", undo_count(e), before_undo)

    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": BOX, "translation": [0.0, 1.0, 0.0],
                                  "rotation_xyzw": [0.0, 0.0, 0.0, 1.0], "scale": [1.0, 1.0, 1.0]})
    e.advance(2)


BRIDGE_BOX = "mm_bridge_box"


def top_and_bottom_faces(e, node_name, facet_count):
    """The two facets with the highest and lowest mean vertex y."""
    p = vertex_positions(e, node_name, range(geometry_counts(e, node_name)[0]))
    mean_y = {}
    e.call("set_mesh_component_mode", {"mode": "face"})
    for facet in range(facet_count):
        select_on(e, node_name, facets=[facet])
        vertices = entry_of(e.call("get_mesh_component_selection"), node_name)["vertices"]
        mean_y[facet] = sum(p[v][1] for v in vertices) / len(vertices)
    ordered = sorted(mean_y, key=lambda facet: mean_y[facet])
    return [ordered[0], ordered[-1]]


def run_bridge(e):
    """Bridge edge loops, doc/plans/mesh_modeling.md section 4.10 (catalog
    M14)."""
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    base = (8, 12, 6)
    expect("bridge: plain box at its base counts", geometry_counts(e, BOX), base)

    # The plain box: each bridge quad between the top and bottom rims would
    # repeat a side face, so nothing is bridged and the box stays as it was.
    faces = top_and_bottom_faces(e, BOX, base[2])
    select_on(e, BOX, facets=faces)
    before_undo = undo_count(e)
    e.call("bridge_mesh_loops")
    wait_idle(e)
    expect("bridge the plain box's top and bottom faces: nothing bridged", geometry_counts(e, BOX), base)
    if undo_count(e) > before_undo:
        undo_and_check(e, "bridge nothing", BOX, base)

    # A box with one interior plane along y: 12 vertices, 20 edges, 10 faces.
    e.call("create_shape", {"scene_name": e.scene, "shape": "box", "name": BRIDGE_BOX, "steps": [0, 1, 0], "motion_mode": "none"})
    e.advance(4)
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": BRIDGE_BOX, "translation": [0.0, 400.0, 0.0]})
    e.advance(2)
    tall = (12, 20, 10)
    expect("bridge: box with one interior y plane", geometry_counts(e, BRIDGE_BOX), tall)
    faces = top_and_bottom_faces(e, BRIDGE_BOX, tall[2])

    def bridge(label, expected, arguments, selected_facets):
        e.call("set_mesh_component_mode", {"mode": "face"})
        select_on(e, BRIDGE_BOX, facets=faces)
        before = undo_count(e)
        result = e.call("bridge_mesh_loops", arguments)
        expect(f"{label}: queued", result.get("queued"), True)
        wait_idle(e)
        expect(f"{label} -> {expected}", geometry_counts(e, BRIDGE_BOX), expected)
        expect(f"{label}: one undo entry", undo_count(e), before + 1)
        if selected_facets is not None:
            expect(f"{label}: the bridge faces are selected",
                   len(entry_of(e.call("get_mesh_component_selection"), BRIDGE_BOX)["facets"]), selected_facets)
        undo_and_check(e, label, BRIDGE_BOX, tall)

    # The caps go, their rims are bridged through the inside: 4 rungs, 4 quads.
    bridge("bridge the top and bottom faces", (12, 24, 12), {}, 4)
    # One cut: 4 rung midpoints, each bridge quad split in two.
    bridge("bridge with one cut", (16, 32, 16), {"cuts": 1}, 8)
    # Merge at 0.25: the rims weld (12 - 4 vertices); the upper and lower side
    # quads of each column then share one vertex set and one of each pair goes.
    bridge("bridge with merge at 0.25", (8, 12, 4), {"merge": True, "merge_factor": 0.25}, None)

    # Bad arguments are refused.
    select_on(e, BRIDGE_BOX, facets=faces)
    check_refused("bridge_mesh_loops refuses an unknown connection",
                  lambda: e.call("bridge_mesh_loops", {"connection": "spiral"}), "connection must be")

    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})


def facet_winding(e, node_name, facet):
    """(Newell normal, centre, corner normals) of one facet, read back through
    get_mesh_attribute_values in the facet's corner order."""
    element = e.call("get_mesh_attribute_values", {
        "scene_name": e.scene, "node_name": node_name, "domain": "facet", "indices": [facet]
    })["elements"][0]
    vertices = element["vertices"]
    p = vertex_positions(e, node_name, vertices)
    points = [p[v] for v in vertices]
    normal = [0.0, 0.0, 0.0]
    for i, a in enumerate(points):
        b = points[(i + 1) % len(points)]
        normal[0] += (a[1] - b[1]) * (a[2] + b[2])
        normal[1] += (a[2] - b[2]) * (a[0] + b[0])
        normal[2] += (a[0] - b[0]) * (a[1] + b[1])
    centre = [sum(point[k] for point in points) / len(points) for k in range(3)]
    corners = e.call("get_mesh_attribute_values", {
        "scene_name": e.scene, "node_name": node_name, "domain": "corner", "indices": element["corners"]
    })["elements"]
    corner_normals = []
    for corner in corners:
        value = corner.get("attributes", {}).get("corner_normal")
        if isinstance(value, dict) and value.get("present", False):
            corner_normals.append(list(value["value"]))
    return normalize3(normal), centre, corner_normals


def outward_facets(e, node_name):
    """{facet: True when its winding normal points away from the mesh centre}."""
    vertex_count, _, facet_count = geometry_counts(e, node_name)
    p = vertex_positions(e, node_name, range(vertex_count))
    mesh_centre = [sum(point[k] for point in p.values()) / len(p) for k in range(3)]
    result = {}
    for facet in range(facet_count):
        normal, centre, _ = facet_winding(e, node_name, facet)
        result[facet] = dot3(normal, [centre[k] - mesh_centre[k] for k in range(3)]) > 0.0
    return result


def frame_node_count(e):
    return sum(1 for node in e.call("get_scene_nodes", {"scene_name": e.scene})["nodes"] if node["name"] == "frame node")


def run_normals_smooth(e):
    """Flip, recalculate normals and smooth vertices, doc/plans/mesh_modeling.md
    catalog M10."""
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    base = (8, 12, 6)
    all_out = {facet: True for facet in range(6)}
    expect("normals: plain box at its base counts", geometry_counts(e, BOX), base)
    expect("normals: every face of the plain box faces outward", outward_facets(e, BOX), all_out)

    # Flip one face.
    e.call("set_mesh_component_mode", {"mode": "face"})
    select_on(e, BOX, facets=[0])
    before_normal, _, _ = facet_winding(e, BOX, 0)
    before = undo_count(e)
    expect("flip one face: queued", e.call("flip_mesh_facets").get("queued"), True)
    wait_idle(e)
    after_normal, _, corner_normals = facet_winding(e, BOX, 0)
    expect("flip one face: its normal reverses", round(dot3(before_normal, after_normal), 4), -1.0)
    for i, corner_normal in enumerate(corner_normals):
        check_true(f"flip one face: corner normal {i} follows the new winding", dot3(corner_normal, after_normal) > 0.99, str(corner_normal))
    expect("flip one face: counts kept (one edge per vertex pair)", geometry_counts(e, BOX), base)
    expect("flip one face: one undo entry", undo_count(e), before + 1)
    expect("flip one face: the face stays selected", entry_of(e.call("get_mesh_component_selection"), BOX)["facets"], [0])
    outward = outward_facets(e, BOX)
    expect("flip one face: only face 0 faces inward", outward, {**all_out, 0: False})
    undo_and_check(e, "flip one face", BOX, base)
    expect("flip one face: undo restores the winding", outward_facets(e, BOX), all_out)

    # Recalculate outside on a box with two flipped faces, face mode.
    def flip_two():
        e.call("set_mesh_component_mode", {"mode": "face"})
        select_on(e, BOX, facets=[0, 2])
        e.call("flip_mesh_facets")
        wait_idle(e)
        expect("recalculate: two faces flipped", outward_facets(e, BOX), {**all_out, 0: False, 2: False})

    flip_two()
    select_on(e, BOX, facets=list(range(6)))
    before = undo_count(e)
    expect("recalculate outside (face mode): queued", e.call("recalculate_mesh_normals", {"side": "outside"}).get("queued"), True)
    wait_idle(e)
    expect("recalculate outside (face mode): every face outward", outward_facets(e, BOX), all_out)
    expect("recalculate outside (face mode): one undo entry", undo_count(e), before + 1)
    expect("recalculate outside (face mode): counts kept", geometry_counts(e, BOX), base)
    undo_and_check(e, "recalculate outside (face mode)", BOX, base)

    # Inside, face mode.
    select_on(e, BOX, facets=list(range(6)))
    e.call("recalculate_mesh_normals", {"side": "inside"})
    wait_idle(e)
    expect("recalculate inside: every face inward", outward_facets(e, BOX), {facet: False for facet in range(6)})
    undo_and_check(e, "recalculate inside", BOX, base)

    # Object mode: the whole of the selected mesh.
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    e.call("recalculate_mesh_normals", {"scene_name": e.scene, "node_name": BOX})
    wait_idle(e)
    expect("recalculate outside (object mode, node target): every face outward", outward_facets(e, BOX), all_out)
    undo_and_check(e, "recalculate outside (object mode)", BOX, base)
    expect("recalculate: undo returns to the two flipped faces", outward_facets(e, BOX), {**all_out, 0: False, 2: False})

    # The keys, with the pointer over a viewport.
    hover_viewport(e)
    e.call("set_mesh_component_mode", {"mode": "face"})
    select_on(e, BOX, facets=list(range(6)))
    frames = frame_node_count(e)
    before = undo_count(e)
    e.key("n", ["shift"])
    wait_idle(e)
    expect("Shift+N: every face outward", outward_facets(e, BOX), all_out)
    expect("Shift+N: one undo entry", undo_count(e), before + 1)
    expect("Shift+N: no frame node", frame_node_count(e), frames)
    undo_and_check(e, "Shift+N", BOX, base)

    # Undo the two-face flip.
    undo_and_check(e, "flip two faces", BOX, base)
    expect("normals: undo returns the plain box", outward_facets(e, BOX), all_out)

    # N alone still creates a frame node; the mesh is untouched.
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    frames = frame_node_count(e)
    e.key("n", [])
    wait_idle(e)
    expect("N: a frame node is created", frame_node_count(e), frames + 1)
    expect("N: the box counts are unchanged", geometry_counts(e, BOX), base)
    e.call("undo")
    wait_idle(e)
    expect("N: undo removes the frame node", frame_node_count(e), frames)

    # Smooth one vertex of the Catmull-Clark box with factor 1: it lands on
    # the average of its edge-connected neighbours.
    ensure_cc_box(e)
    vertex_count, _, facet_count = geometry_counts(e, CC_BOX)
    facets = e.call("get_mesh_attribute_values", {
        "scene_name": e.scene, "node_name": CC_BOX, "domain": "facet", "indices": list(range(facet_count))
    })["elements"]
    vertex = 0
    neighbours = set()
    for element in facets:
        vertices = element["vertices"]
        for i, v in enumerate(vertices):
            if v == vertex:
                neighbours.add(vertices[i - 1])
                neighbours.add(vertices[(i + 1) % len(vertices)])
    p = vertex_positions(e, CC_BOX, [vertex] + sorted(neighbours))
    average = [sum(p[n][k] for n in neighbours) / len(neighbours) for k in range(3)]
    base_cc = geometry_counts(e, CC_BOX)
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    select_on(e, CC_BOX, vertices=[vertex])
    before = undo_count(e)
    result = e.call("smooth_mesh_vertices", {"factor": 1.0})
    expect("smooth one vertex: queued", result.get("queued"), True)
    wait_idle(e)
    moved = vertex_position(e, CC_BOX, vertex)
    check_true("smooth one vertex with factor 1 lands on its neighbours' average", near(moved, average), f"{moved} vs {average}")
    expect("smooth one vertex: counts kept", geometry_counts(e, CC_BOX), base_cc)
    expect("smooth one vertex: one undo entry", undo_count(e), before + 1)
    expect("smooth one vertex: the vertex stays selected", entry_of(e.call("get_mesh_component_selection"), CC_BOX)["vertices"], [vertex])
    e.call("undo")
    wait_idle(e)
    check_true("smooth one vertex: undo restores the position", near(vertex_position(e, CC_BOX, vertex), p[vertex]), str(vertex_position(e, CC_BOX, vertex)))

    # Bad arguments are refused.
    select_on(e, CC_BOX, vertices=[vertex])
    check_refused("smooth_mesh_vertices refuses factor 2",
                  lambda: e.call("smooth_mesh_vertices", {"factor": 2.0}), "factor must be")
    check_refused("recalculate_mesh_normals refuses an unknown side",
                  lambda: e.call("recalculate_mesh_normals", {"side": "sideways"}), "side must be")

    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})


def run_select(e):
    # Flush: a facet selects its edges and vertices.
    e.select(mode="face", facets=[0])
    expect("face mode, facet 0 -> 4 vertices, 4 edges, 1 facet", e.counts(), (4, 4, 1))

    # Mode switch (flush): vertex mode keeps the vertices, derives the rest.
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    expect("to vertex mode (flush) -> 4 vertices, 4 edges, 1 facet", e.counts(), (4, 4, 1))

    # Mode switch (expand) going up: every edge touching the one vertex.
    e.select(mode="vertex", vertices=[0])
    expect("vertex mode, vertex 0 -> 1 vertex, 0 edges, 0 facets", e.counts(), (1, 0, 0))
    e.call("set_mesh_component_mode", {"mode": "edge", "conversion": "expand"})
    vertices, edges, facets = e.counts()
    expect("to edge mode (expand) from one vertex -> 3 edges", edges, 3)
    expect("expanded edges select their 4 vertices, no facet", (vertices, facets), (4, 0))

    # Mode switch (expand) going down: only elements surrounded by the selection.
    e.select(mode="face", facets=[0])
    e.call("set_mesh_component_mode", {"mode": "vertex", "conversion": "expand"})
    expect("face -> vertex (expand) keeps no vertex of a lone facet", e.counts(), (0, 0, 0))

    # Invert in face mode.
    e.select(mode="face", facets=[0])
    selection = e.call("invert_mesh_selection")
    expect("invert in face mode -> 5 facets", e.counts(selection)[2], 5)
    expect("inverted facets flush to 8 vertices, 12 edges", e.counts(selection)[0:2], (8, 12))

    # Select all / none.
    selection = e.call("select_all_mesh_components", {"scene_name": e.scene, "node_name": BOX})
    expect("select all (node target) -> 8 vertices, 12 edges, 6 facets", e.counts(selection), (8, 12, 6))
    e.call("clear_mesh_component_selection")
    e.call("select_items", {"scene_name": e.scene, "paths": [BOX]})
    e.advance()
    selection = e.call("select_all_mesh_components")
    expect("select all (object selection target) -> 6 facets", e.counts(selection)[2], 6)
    e.call("clear_mesh_component_selection")
    expect("select none -> nothing selected", e.counts(), (0, 0, 0))

    # Select linked from one vertex.
    e.select(mode="vertex", vertices=[0])
    selection = e.call("select_linked_mesh_components", {"from_selection": True})
    expect("select linked from one vertex -> 8 vertices, 12 edges, 6 facets", e.counts(selection), (8, 12, 6))

    # Select linked from a seed list (the 'under the cursor' form), face mode.
    e.select(mode="face", facets=[])
    selection = e.call("select_linked_mesh_components", {"scene_name": e.scene, "node_name": BOX, "vertices": [0]})
    expect("select linked from a seed vertex in face mode -> 6 facets", e.counts(selection), (8, 12, 6))

    # Select outline: the edges around a face, and around two that share an edge; a whole box has none.
    e.select(mode="face", facets=[0])
    selection = e.call("select_mesh_outline")
    expect("select outline of one face -> edge mode, 4 edges", (selection["mode"], e.counts(selection)[1]), ("edge", 4))
    vertices = [set(facet["vertices"]) for facet in elements_of(e, BOX, "facet", range(6))]
    beside = next(f for f in range(1, 6) if len(vertices[0] & vertices[f]) == 2)
    e.select(mode="face", facets=[0, beside])
    selection = e.call("select_mesh_outline")
    shared = tuple(sorted(vertices[0] & vertices[beside]))
    edges = {tuple(sorted(edge)) for edge in entry_of(selection, BOX)["edges"]}
    expect("select outline of two faces beside each other -> 6 edges without the shared one", (len(edges), shared in edges), (6, False))
    e.select(mode="face", facets=list(range(6)))
    check_refused("select outline of a whole box is refused", lambda: e.call("select_mesh_outline"), "no edge lies between")
    expect("select outline refused: face mode and 6 facets stay", (e.call("get_mesh_component_selection")["mode"], e.counts()[2]), ("face", 6))

    e.call("clear_mesh_component_selection")

    # The keys, with the pointer over a viewport (keyboard commands need it
    # there, and it is where the fly camera's plain A would also match).
    viewport = e.call("get_viewports")["viewports"][0]
    x = viewport["x"] + (viewport["width"] / 2.0)
    y = viewport["y"] + (viewport["height"] / 2.0)
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
    e.advance(3)
    e.call("set_mesh_component_mode", {"mode": "face"})
    e.key("a", ["ctrl"])
    expect("Ctrl+A selects all (not the fly camera's A)", e.counts(), (8, 12, 6))
    e.key("a", ["menu"])
    expect("Alt+A selects none", e.counts(), (0, 0, 0))
    e.select(mode="face", facets=[0])
    e.key("i", ["ctrl"])
    expect("Ctrl+I inverts", e.counts()[2], 5)
    e.select(mode="face", facets=[0])
    e.key("l", ["ctrl"])
    expect("Ctrl+L selects linked from the selection", e.counts(), (8, 12, 6))

    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})


TAGGED_BOX = "mm_tagged_box"
TAGGED_MESH = TAGGED_BOX + " Mesh"  # the child that holds the output of the graph; the selection names it
EXTRUDE_MODES = [("extrude", "Extrude"), ("extrude_group_normal", "Extrude (Group Normal)"), ("extrude_vertex_normal", "Extrude (Vertex Normal)")]


def ensure_tagged_box(e):
    """A box whose faces carry tags (top, bottom, ...): the output of a geometry graph, out of the way of the pointer."""
    nodes = e.call("get_scene_nodes", {"scene_name": e.scene})["nodes"]
    if any(node["name"] == TAGGED_BOX for node in nodes):
        return
    e.call("create_graph_mesh", {"name": "mm_tagged_box_graph", "scene_name": e.scene})
    box = e.call("geometry_graph_add_node", {"type": "mesh_box"})["id"]
    output = e.call("geometry_graph_add_node", {"type": "output"})["id"]
    e.call("geometry_graph_set_parameter", {"node_id": box, "parameters": {"subdivisions": [0, 0, 0]}})
    e.call("geometry_graph_connect", {"source_node_id": box, "source_slot": 0, "sink_node_id": output, "sink_slot": 0})
    e.call("get_geometry_graph")  # evaluated
    e.call("create_node", {"name": TAGGED_BOX, "scene_name": e.scene})
    e.advance(4)
    e.call("set_node_graph_mesh", {"scene_name": e.scene, "node_name": TAGGED_BOX, "graph_mesh": "mm_tagged_box_graph"})
    e.call("get_geometry_graph")
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": TAGGED_BOX, "translation": [0.0, -300.0, 0.0]})
    wait_idle(e)


def elements_of(e, node_name, domain, indices, attributes=None):
    args = {"scene_name": e.scene, "node_name": node_name, "domain": domain, "indices": list(indices)}
    if attributes is not None:
        args["attributes"] = attributes
    return e.call("get_mesh_attribute_values", args)["elements"]


def sharpness_by_edge(e, node_name):
    """{(low vertex, high vertex): sharpness} of the edges that have one."""
    count = geometry_counts(e, node_name)[1]
    return {
        tuple(sorted(element["vertices"])): element["attributes"]["edge_sharpness"]
        for element in elements_of(e, node_name, "edge", range(count)) if "edge_sharpness" in element["attributes"]
    }


def drag_component_selection(e, offset, end_edit, **more):
    """Moves the gizmo of the component selection by offset (world) from where the edit started."""
    args = {"space": "global", "translation": [a + b for a, b in zip(drag_component_selection.anchor, offset)], "end_edit": end_edit}
    args.update(more)
    e.call("transform_selection", args)
    if end_edit:
        wait_idle(e)
    else:
        e.advance(2)


def begin_component_drag(e):
    e.advance(2)
    state = e.call("get_transform_state")
    drag_component_selection.anchor = state["anchor_frame"]["translation"]
    return state


def live_entry(e, node_name):
    return entry_of(e.call("get_mesh_component_selection"), node_name)


def check_extrude_walls(e, label, top, walls, node_name=TAGGED_BOX):
    """The walls of a committed face extrude of the facet `top`: tag, normal, texture."""
    facets = elements_of(e, node_name, "facet", [top] + list(walls), ["facet_normal"])
    if node_name == TAGGED_BOX:
        expect(f"{label}: the moved face keeps its tag", facets[0].get("tags"), ["top"])
        expect(f"{label}: every wall has the tag side alone", [facet.get("tags") for facet in facets[1:]], [["side"]] * len(walls))
    else:
        expect(f"{label}: a mesh without tags gets none", [facet.get("tags") for facet in facets], [None] * len(facets))
    top_texcoords = {}
    for corner in elements_of(e, node_name, "corner", facets[0]["corners"], ["corner_texcoord_0"]):
        top_texcoords[corner["vertex"]] = corner["attributes"]["corner_texcoord_0"].get("value")
    vertices = sorted({vertex for facet in facets[1:] for vertex in facet["vertices"]})
    p = vertex_positions(e, node_name, vertices)
    normals_right = True
    textures_right = True
    detail = ""
    for facet in facets[1:]:
        corners = elements_of(e, node_name, "corner", facet["corners"], ["corner_normal", "corner_texcoord_0", "corner_tangent"])
        # Newell
        q = [p[vertex] for vertex in facet["vertices"]]
        area = [0.0, 0.0, 0.0]
        for i in range(len(q)):
            area = [a + b for a, b in zip(area, cross3(q[i], q[(i + 1) % len(q)]))]
        # A wall that crosses itself can have a vector area of 0: it has no normal.
        normal = normalize3(area) if (math.sqrt(dot3(area, area)) > 1e-5) else None
        texcoords = []
        for corner in corners:
            stored = corner["attributes"]["corner_normal"]
            if (stored.get("present", False) != (normal is not None)) or ((normal is not None) and not near(stored["value"], normal)):
                normals_right = False
                detail = f"facet {facet['index']}: {stored} against {normal}"
            texcoord = corner["attributes"]["corner_texcoord_0"]
            textures_right = textures_right and texcoord.get("present", False)
            texcoords.append(texcoord.get("value"))
        if textures_right:
            # Corners 2 and 3 are on the moved edge, 0 and 1 on the edge that stays.
            textures_right = (
                near(texcoords[2], top_texcoords.get(facet["vertices"][2], [9.0, 9.0])) and
                near(texcoords[3], top_texcoords.get(facet["vertices"][3], [9.0, 9.0])) and
                (distance(texcoords[0], texcoords[3]) > 0.01) and (distance(texcoords[1], texcoords[2]) > 0.01)
            )
            if not textures_right:
                detail = f"facet {facet['index']}: {texcoords} against {top_texcoords}"
    check_true(f"{label}: every wall corner has the normal of its wall, or none where the wall has no area", normals_right, detail)
    check_true(f"{label}: the texture of every wall goes on from the moved edge", textures_right, detail)


def run_extrude(e):
    """The extrude transform modes (doc/editor/transform.md "Live vertex writes") on a box with tagged faces."""
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    ensure_tagged_box(e)
    base = (8, 12, 6)
    expect("extrude: the tagged box at its base counts", geometry_counts(e, TAGGED_BOX), base)
    facets = elements_of(e, TAGGED_BOX, "facet", range(6), ["facet_normal"])
    top = next(facet["index"] for facet in facets if facet.get("tags") == ["top"])
    top_vertices = facets[top]["vertices"]
    sharp_edge = tuple(sorted(top_vertices[0:2]))
    e.call("set_edge_sharpness", {"scene_name": e.scene, "node_name": TAGGED_BOX, "edges": [list(sharp_edge)], "sharpness": 2.0})
    wait_idle(e)
    expect("extrude: a top edge has sharpness 2", sharpness_by_edge(e, TAGGED_BOX), {sharp_edge: 2.0})
    up = [0.0, 0.5, 0.0]

    for mode, description in EXTRUDE_MODES:
        label = f"extrude face, {mode}"
        e.call("set_mesh_component_mode", {"mode": "face"})
        select_on(e, TAGGED_BOX, mode="face", facets=[top])
        e.call("set_transform_mode", {"mode": mode})
        state = begin_component_drag(e)
        expect(f"{label}: the face selection drives the gizmo in this mode", (state["component_mode"], state["transform_mode"]), (True, mode))
        before = undo_count(e)

        # Escape mid-drag.
        drag_component_selection(e, up, False)
        expect(f"{label}: mid-drag the mesh has four walls", geometry_counts(e, TAGGED_BOX), (12, 20, 10))
        expect(f"{label}: mid-drag the face is selected", live_entry(e, TAGGED_MESH)["facets"], [top])
        expect(f"{label}: cancel_component_edit cancels", e.call("cancel_component_edit").get("cancelled"), True)
        e.advance(2)
        expect(f"{label}: cancelled -> the counts are back", geometry_counts(e, TAGGED_BOX), base)
        expect(f"{label}: cancelled -> no undo entry", undo_count(e), before)
        entry = live_entry(e, TAGGED_MESH)
        expect(f"{label}: cancelled -> the selection is back", (entry["facets"], sorted(entry["vertices"])), ([top], sorted(top_vertices)))

        # Dragged out and back to the start, then released: nothing to commit.
        begin_component_drag(e)
        drag_component_selection(e, up, False)
        drag_component_selection(e, [0.0, 0.0, 0.0], False)
        expect(f"{label}: dragged back -> the walls are still there mid-drag", geometry_counts(e, TAGGED_BOX), (12, 20, 10))
        drag_component_selection(e, [0.0, 0.0, 0.0], True)
        expect(f"{label}: released at the start -> the counts are back", geometry_counts(e, TAGGED_BOX), base)
        expect(f"{label}: released at the start -> no undo entry", undo_count(e), before)
        expect(f"{label}: released at the start -> the selection is back", live_entry(e, TAGGED_MESH)["facets"], [top])

        # Committed.
        begin_component_drag(e)
        drag_component_selection(e, up, False)
        held = vertex_positions(e, TAGGED_BOX, range(12))
        drag_component_selection(e, up, True)
        expect(f"{label}: committed -> four walls", geometry_counts(e, TAGGED_BOX), (12, 20, 10))
        committed = vertex_positions(e, TAGGED_BOX, range(12))
        check_true(f"{label}: the commit has the vertices of the drag", all(committed[v] == held[v] for v in range(12)), f"{held} / {committed}")
        stack = e.call("get_undo_redo_stack")["undo"]
        expect(f"{label}: one undo entry with the label of the mode", (len(stack), stack[-1]["description"]), (before + 1, description))
        expect(f"{label}: the face stays selected", live_entry(e, TAGGED_MESH)["facets"], [top])
        check_extrude_walls(e, label, top, range(6, 10))
        moved_edge = tuple(sorted(elements_of(e, TAGGED_BOX, "facet", [top], ["facet_normal"])[0]["vertices"][0:2]))
        check_true(f"{label}: the face has new vertices", all(vertex >= 8 for vertex in moved_edge), str(moved_edge))
        expect(f"{label}: the sharpness is on the moved edge and on the edge that stays", sharpness_by_edge(e, TAGGED_BOX), {sharp_edge: 2.0, moved_edge: 2.0})

        e.call("undo")
        wait_idle(e)
        expect(f"{label}: undo -> the counts are back", geometry_counts(e, TAGGED_BOX), base)
        expect(f"{label}: undo -> the sharpness of the box", sharpness_by_edge(e, TAGGED_BOX), {sharp_edge: 2.0})
        expect(f"{label}: undo -> the selection is back", live_entry(e, TAGGED_MESH)["facets"], [top])
        e.call("redo")
        wait_idle(e)
        expect(f"{label}: redo -> four walls", geometry_counts(e, TAGGED_BOX), (12, 20, 10))
        check_extrude_walls(e, f"{label}, redone", top, range(6, 10))
        e.call("undo")
        wait_idle(e)
        expect(f"{label}: the second undo -> the counts are back", (geometry_counts(e, TAGGED_BOX), undo_count(e)), (base, before))

    # Edge and vertex mode: a quad on the edge, a two-cornered face on the vertex.
    for component_mode, selection, grown in (("edge", {"edges": [list(sharp_edge)]}, (10, 15, 7)), ("vertex", {"vertices": [top_vertices[0]]}, (9, 13, 7))):
        for mode, description in EXTRUDE_MODES:
            label = f"extrude {component_mode}, {mode}"
            e.call("set_mesh_component_mode", {"mode": component_mode})
            select_on(e, TAGGED_BOX, mode=component_mode, **selection)
            e.call("set_transform_mode", {"mode": mode})
            begin_component_drag(e)
            before = undo_count(e)
            drag_component_selection(e, up, False)
            expect(f"{label}: mid-drag counts", geometry_counts(e, TAGGED_BOX), grown)
            drag_component_selection(e, up, True)
            expect(f"{label}: committed counts", geometry_counts(e, TAGGED_BOX), grown)
            stack = e.call("get_undo_redo_stack")["undo"]
            expect(f"{label}: one undo entry with the label of the mode", (len(stack), stack[-1]["description"]), (before + 1, description))
            expect(f"{label}: the new face has the tag side", elements_of(e, TAGGED_BOX, "facet", [6], ["facet_normal"])[0].get("tags"), ["side"])
            undo_and_check(e, label, TAGGED_BOX, base)

    # The free drag of two meshes at once, one under a node scale that is not uniform: moved off the normal, turned
    # (the walls are skew quads) and scaled. The numeric edit takes one of the three at a time.
    pair = ["mm_extrude_a", "mm_extrude_b"]
    for index, name in enumerate(pair):
        e.call("create_shape", {"scene_name": e.scene, "shape": "box", "name": name, "steps": [0, 0, 0], "motion_mode": "none"})
        e.advance(4)
        e.call("set_node_transform", {
            "scene_name": e.scene, "node_name": name, "translation": [(4.0 * index) - 2.0, -320.0, 0.0], "scale": [1.0, 1.0, 1.0] if (index == 0) else [2.0, 1.0, 0.5]
        })
    e.advance(2)
    e.call("set_mesh_component_mode", {"mode": "face"})
    tops = []
    for index, name in enumerate(pair):
        facets = elements_of(e, name, "facet", range(6), ["facet_normal"])
        tops.append(next(facet["index"] for facet in facets if facet["attributes"]["facet_normal"]["value"][1] > 0.9))
    e.call("set_transform_mode", {"mode": "extrude"})
    start = [vertex_positions(e, name, range(8)) for name in pair]
    for kind, edit in (
        ("moved", {"translation": [0.3, -319.0, 0.2]}),
        ("turned", {"rotation_xyzw": [math.sin(0.2), 0.0, 0.0, math.cos(0.2)]}),
        ("scaled", {"scale": [0.5, 1.0, 0.75]})
    ):
        label = f"extrude face of two meshes, {kind}"
        for index, name in enumerate(pair):
            select_on(e, name, mode="face", facets=[tops[index]], extend=(index > 0))
        e.advance(2)
        before = undo_count(e)
        e.call("transform_selection", dict(edit, space="global", end_edit=False))
        e.advance(2)
        held = [vertex_positions(e, name, range(12)) for name in pair]
        e.call("transform_selection", dict(edit, space="global", end_edit=True))
        wait_idle(e)
        expect(f"{label}: both have four walls", [geometry_counts(e, name) for name in pair], [(12, 20, 10), (12, 20, 10)])
        committed = [vertex_positions(e, name, range(12)) for name in pair]
        check_true(f"{label}: the commit has the vertices of the drag", committed == held, f"{held} / {committed}")
        check_true(
            f"{label}: the faces of both moved and nothing else did",
            all((committed[i][v] == start[i][v]) for i in range(2) for v in range(8)) and all(distance(committed[i][v], start[i][w]) > 0.01 for i in range(2) for v in range(8, 12) for w in range(8)),
            str(committed)
        )
        expect(f"{label}: one undo entry", undo_count(e), before + 1)
        for index, name in enumerate(pair):
            check_extrude_walls(e, f"{label}, {name}", tops[index], range(6, 10), name)
        e.call("undo")
        wait_idle(e)
        expect(f"{label}: undo -> the counts of both are back", [geometry_counts(e, name) for name in pair], [base, base])
        expect(f"{label}: undo -> both faces are selected", [entry_of(e.call("get_mesh_component_selection"), name)["facets"] for name in pair], [[tops[0]], [tops[1]]])

    run_extrude_along_normals(e, pair, tops, top)

    e.call("set_transform_mode", {"mode": "move"})
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})


PANEL_BOX = "mm_panel_box"
L_PRISM = "mm_l_prism"
LIMIT_IMAGE = os.path.join("logs", "mesh_modeling_extrude_limit.png")
GROUP_NORMAL = "Extrude (Group Normal)"


class Gizmo_editor:
    """What the gizmo helpers of level_tools_verify.py ask of an editor."""
    def __init__(self, e):
        self.e = e

    def call(self, tool, args=None):
        return self.e.call(tool, args)

    def wait_idle(self):
        wait_idle(self.e)


def graph_node(e, type_name, parameters=None):
    node_id = e.call("geometry_graph_add_node", {"type": type_name})["id"]
    if parameters is not None:
        e.call("geometry_graph_set_parameter", {"node_id": node_id, "parameters": parameters})
    return node_id


def graph_link(e, source, sink, sink_slot):
    e.call("geometry_graph_connect", {"source_node_id": source, "source_slot": 0, "sink_node_id": sink, "sink_slot": sink_slot})


def bind_graph_mesh(e, node_name, graph_name, translation):
    e.call("create_node", {"name": node_name, "scene_name": e.scene})
    e.advance(4)
    e.call("set_node_graph_mesh", {"scene_name": e.scene, "node_name": node_name, "graph_mesh": graph_name})
    e.call("get_geometry_graph")
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": node_name, "translation": translation})
    wait_idle(e)


def ensure_panel_box(e):
    """A box of 2 whose top has a panel of 1 in its middle (an inset of 0.5). Returns the facet of the panel."""
    if not any(node["name"] == PANEL_BOX for node in e.call("get_scene_nodes", {"scene_name": e.scene})["nodes"]):
        e.call("create_graph_mesh", {"name": PANEL_BOX + "_graph", "scene_name": e.scene})
        box = graph_node(e, "mesh_box", {"size": [2.0, 2.0, 2.0], "subdivisions": [0, 0, 0]})
        top = graph_node(e, "select_tag", {"tag": "top"})
        inset = graph_node(e, "inset_faces", {"thickness": 0.5})
        output = graph_node(e, "output")
        graph_link(e, box, inset, 0)
        graph_link(e, top, inset, 1)
        graph_link(e, inset, output, 0)
        bind_graph_mesh(e, PANEL_BOX, PANEL_BOX + "_graph", [0.0, -340.0, 0.0])
    facets = elements_of(e, PANEL_BOX, "facet", range(geometry_counts(e, PANEL_BOX)[2]), ["facet_normal"])
    p = vertex_positions(e, PANEL_BOX, range(geometry_counts(e, PANEL_BOX)[0]))
    return next(facet["index"] for facet in facets if all(near(p[v], [p[v][0], 1.0, p[v][2]]) and (abs(p[v][0]) < 0.6) and (abs(p[v][2]) < 0.6) for v in facet["vertices"]))


def ensure_l_prism(e):
    """An L of arms 1 whose two ends are slanted, so that normals alone name its inner sides (facets 2 and 3) and its
    long side (facet 0), and the Extrude Faces node of those three at 1.5 beside it. Returns the report of that node."""
    e.call("create_graph_mesh", {"name": L_PRISM + "_graph", "scene_name": e.scene})
    outline = graph_node(e, "formula_profile", {"rows": ["0; 0", "2.5; 0", "2; 1", "1; 1", "1; 2", "0; 2.5"]})
    extrusion = graph_node(e, "extrusion", {"back": -1.0, "front": 1.0, "pieces": [["0", "1", "2", "3"], ["0", "3", "4", "5"]], "piece_count": 1})
    mesh = graph_node(e, "part_to_geometry")
    extrude = graph_node(e, "extrude_faces", {"distance": 1.5})
    output = graph_node(e, "output")
    graph_link(e, outline, extrusion, 1)
    graph_link(e, extrusion, mesh, 0)
    graph_link(e, mesh, output, 0)
    graph_link(e, mesh, extrude, 0)
    for direction in ([0.0, 1.0, 0.0], [1.0, 0.0, 0.0], [0.0, -1.0, 0.0]):
        graph_link(e, graph_node(e, "select_normal", {"direction": direction}), extrude, 1)
    bind_graph_mesh(e, L_PRISM, L_PRISM + "_graph", [0.0, -360.0, 0.0])
    node = next(n for n in e.call("get_geometry_graph", {"mesh_report": True})["nodes"] if n["id"] == extrude)
    return node["output_payloads"][0], node.get("warnings", [])


def component_edit(e):
    return e.call("get_transform_state")["component_edit"]


def is_closed(e, node_name):
    """Every edge of the mesh is run once each way."""
    runs = {}
    for facet in elements_of(e, node_name, "facet", range(geometry_counts(e, node_name)[2]), ["facet_normal"]):
        vertices = facet["vertices"]
        for i in range(len(vertices)):
            run = (vertices[i], vertices[(i + 1) % len(vertices)])
            runs[run] = runs.get(run, 0) + 1
    return all((count == 1) and (runs.get((b, a)) == 1) for (a, b), count in runs.items())


def shown_normals(e, node_name):
    """The normal every corner shows: its own, else that of its facet, else that of its vertex."""
    vertex_count, _, facet_count = geometry_counts(e, node_name)
    vertices = elements_of(e, node_name, "vertex", range(vertex_count), ["vertex_normal", "vertex_normal_smooth"])
    shown = []
    for facet in elements_of(e, node_name, "facet", range(facet_count), ["facet_normal"]):
        for corner in elements_of(e, node_name, "corner", facet["corners"], ["corner_normal"]):
            of_vertex = vertices[corner["vertex"]]["attributes"]
            for value in (corner["attributes"]["corner_normal"], facet["attributes"]["facet_normal"], of_vertex["vertex_normal"], of_vertex["vertex_normal_smooth"]):
                if value.get("present", False):
                    shown.append(value["value"])
                    break
            else:
                shown.append(None)
    return shown


def differing_normals(a, b):
    """The corners whose shown normals differ, as text; empty when none does."""
    if len(a) != len(b):
        return f"{len(a)} corners against {len(b)}"
    return ", ".join(f"corner {i}: {a[i]} / {b[i]}" for i in range(len(a)) if ((a[i] is None) != (b[i] is None)) or ((a[i] is not None) and not near(a[i], b[i], 1e-6)))


def bounds_of(e, node_name):
    p = list(vertex_positions(e, node_name, range(geometry_counts(e, node_name)[0])).values())
    return [[min(q[i] for q in p) for i in range(3)], [max(q[i] for q in p) for i in range(3)]]


def run_extrude_along_normals(e, pair, tops, tagged_top):
    """Face mode, extrude_group_normal: the mesh and the limit of erhe::geometry::operation::extrude_faces()
    (doc/editor/transform.md "Extrude along normals", "Limit of a drag")."""
    base = (8, 12, 6)
    e.call("set_mesh_component_mode", {"mode": "face"})
    e.call("set_transform_mode", {"mode": "extrude_group_normal"})

    def start(node_name, facets, more=None):
        select_on(e, node_name, mode="face", facets=facets)
        for other, other_facets in (more or []):
            select_on(e, other, mode="face", facets=other_facets, extend=True)
        begin_component_drag(e)
        return undo_count(e)

    def committed_entry(label, before):
        stack = e.call("get_undo_redo_stack")["undo"]
        expect(f"{label}: one undo entry with the label of the mode", (len(stack), stack[-1]["description"]), (before + 1, GROUP_NORMAL))

    # The modes without a limit tell none.
    for mode in ("extrude", "extrude_vertex_normal"):
        e.call("set_transform_mode", {"mode": mode})
        start(TAGGED_BOX, [tagged_top])
        drag_component_selection(e, [0.0, 0.5, 0.0], False)
        expect(f"{mode}: no component_edit mid-drag", component_edit(e), None)
        e.call("cancel_component_edit")
        e.advance(2)
    e.call("set_transform_mode", {"mode": "extrude_group_normal"})
    expect("extrude_group_normal: no component_edit before a drag", component_edit(e), None)

    # E2. Top and one side of a box: each plane moves by the distance; the drag shows the commit, places and normals.
    box = pair[0]
    label = "extrude along normals, top and side"
    facets = elements_of(e, box, "facet", range(6), ["facet_normal"])
    side = next(facet["index"] for facet in facets if facet["attributes"]["facet_normal"]["value"][0] > 0.9)
    before = start(box, [tops[0], side])
    along = 0.5 / math.sqrt(2.0)
    drag_component_selection(e, [along, along, 0.0], False)
    edit = component_edit(e)
    check_true(f"{label}: component_edit tells the value and no limit", (edit is not None) and (edit["kind"] == "extrude_group_normal") and near([edit["value"]], [0.5], 1e-5)
               and (edit["limit"] is None) and (edit["cause"] == "none") and not edit["stopped"] and (edit["turned_walls"] == 0), str(edit))
    held = vertex_positions(e, box, range(geometry_counts(e, box)[0]))
    held_facets = elements_of(e, box, "facet", [tops[0], side], ["facet_normal"])
    check_true(f"{label}: mid-drag both planes are 0.5 out",
               all(near([held[v][1]], [1.0], 1e-5) for v in held_facets[0]["vertices"]) and all(near([held[v][0]], [1.0], 1e-5) for v in held_facets[1]["vertices"]), str(held))
    held_normals = shown_normals(e, box)
    drag_component_selection(e, [along, along, 0.0], True)
    committed = vertex_positions(e, box, range(geometry_counts(e, box)[0]))
    check_true(f"{label}: the commit has the vertices of the drag to the bit", committed == held, f"{held} / {committed}")
    differing = differing_normals(held_normals, shown_normals(e, box))
    check_true(f"{label}: the commit shows the normals of the drag", differing == "", differing)
    check_true(f"{label}: the commit is closed", is_closed(e, box), "")
    committed_entry(label, before)
    grown = geometry_counts(e, box)
    expect(f"{label}: both faces stay selected", live_entry(e, box)["facets"], sorted([tops[0], side]))
    walls = [facet for facet in elements_of(e, box, "facet", range(6, grown[2]), ["facet_normal"])]
    texcoords = elements_of(e, box, "corner", [corner for facet in walls for corner in facet["corners"]], ["corner_texcoord_0"])
    check_true(f"{label}: every wall has texture coordinates", all(corner["attributes"]["corner_texcoord_0"].get("present", False) for corner in texcoords), str(len(texcoords)))
    e.call("undo")
    wait_idle(e)
    expect(f"{label}: undo -> the box and its selection", (geometry_counts(e, box), live_entry(e, box)["facets"]), (base, sorted([tops[0], side])))
    e.call("redo")
    wait_idle(e)
    expect(f"{label}: redo -> the extrusion and its selection", (geometry_counts(e, box), live_entry(e, box)["facets"]), (grown, sorted([tops[0], side])))
    check_true(f"{label}: redo -> the vertices of the commit", vertex_positions(e, box, range(grown[0])) == committed, "")
    e.call("undo")
    wait_idle(e)

    # E5. The whole top sunk: its walls lie on the sides, which is told and stops nothing.
    label = "extrude along normals, whole top sunk"
    before = start(TAGGED_BOX, [tagged_top])
    drag_component_selection(e, [0.0, -0.5, 0.0], False)
    edit = component_edit(e)
    check_true(f"{label}: 4 turned walls are told and the value is not stopped", (edit is not None) and (edit["turned_walls"] == 4) and not edit["stopped"] and near([edit["value"]], [-0.5], 1e-5)
               and (edit["cause"] == "reach") and near([edit["limit"], edit["stop"]], [1.0, 0.999], 1e-5) and ("4 side faces lie on the faces beside them" in edit["text"]), str(edit))
    drag_component_selection(e, [0.0, -0.5, 0.0], True)
    committed_entry(label, before)
    expect(f"{label}: committed counts", geometry_counts(e, TAGGED_BOX), (12, 20, 10))
    undo_and_check(e, label, TAGGED_BOX, base)

    # E4. A panel of the top: out there is no limit, in it stops just short of the bottom, in one step from far away.
    label = "extrude along normals, panel sunk"
    panel = ensure_panel_box(e)
    panel_base = geometry_counts(e, PANEL_BOX)
    before = start(PANEL_BOX, [panel])
    drag_component_selection(e, [0.0, 0.5, 0.0], False)
    edit = component_edit(e)
    check_true(f"{label}: out it has no limit", (edit is not None) and (edit["limit"] is None) and near([edit["value"]], [0.5], 1e-5), str(edit))
    drag_component_selection(e, [0.0, -3.0, 0.0], False)
    edit = component_edit(e)
    check_true(f"{label}: at -3 the value is -1.998 and the cause a reach", (edit is not None) and near([edit["value"], edit["limit"], edit["stop"]], [-1.998, 2.0, 1.998], 1e-5)
               and (edit["cause"] == "reach") and edit["stopped"] and edit["text"].startswith(f"{GROUP_NORMAL} -1.998, limit -1.998: face ") and edit["text"].endswith(" is reached"), str(edit))
    anchor = e.call("get_transform_state")["anchor_frame"]["translation"]
    check_true(f"{label}: the gizmo stops with the face", near(anchor, [a + b for a, b in zip(drag_component_selection.anchor, [0.0, -1.998, 0.0])], 1e-4), str(anchor))
    held = vertex_positions(e, PANEL_BOX, range(geometry_counts(e, PANEL_BOX)[0]))
    held_normals = shown_normals(e, PANEL_BOX)
    panel_vertices = elements_of(e, PANEL_BOX, "facet", [panel], ["facet_normal"])[0]["vertices"]
    check_true(f"{label}: mid-drag the panel is 1.998 down", all(near([held[v][1]], [1.0 - 1.998], 1e-5) for v in panel_vertices), str([held[v] for v in panel_vertices]))
    reply = e.call("transform_selection", {"space": "global", "translation": [a + b for a, b in zip(drag_component_selection.anchor, [0.0, -3.0, 0.0])], "end_edit": True})
    wait_idle(e)
    check_true(f"{label}: the reply of the committing call tells the edit", (reply.get("component_edit") or {}).get("stopped") is True, str(reply.get("component_edit")))
    committed = vertex_positions(e, PANEL_BOX, range(geometry_counts(e, PANEL_BOX)[0]))
    check_true(f"{label}: the commit has the vertices of the drag to the bit", committed == held, f"{held} / {committed}")
    differing = differing_normals(held_normals, shown_normals(e, PANEL_BOX))
    check_true(f"{label}: the commit shows the normals of the drag", differing == "", differing)
    check_true(f"{label}: the commit is closed", is_closed(e, PANEL_BOX), "")
    committed_entry(label, before)
    expect(f"{label}: the panel stays selected", live_entry(e, PANEL_BOX + " Mesh")["facets"], [panel])
    undo_and_check(e, label, PANEL_BOX, panel_base)
    expect(f"{label}: undo -> the selection is back", live_entry(e, PANEL_BOX + " Mesh")["facets"], [panel])

    # E6. Through 0 and back to it, then released: nothing is committed.
    label = "extrude along normals, back to 0"
    before = start(PANEL_BOX, [panel])
    for offset in (0.4, -0.4, 0.0):
        drag_component_selection(e, [0.0, offset, 0.0], False)
    edit = component_edit(e)
    check_true(f"{label}: the value is 0", (edit is not None) and (edit["value"] == 0.0), str(edit))
    drag_component_selection(e, [0.0, 0.0, 0.0], True)
    expect(f"{label}: no undo entry, the mesh and the selection of before", (undo_count(e), geometry_counts(e, PANEL_BOX), live_entry(e, PANEL_BOX + " Mesh")["facets"]), (before, panel_base, [panel]))

    # E3. The inner sides of an L with its long side: the inner sides are used up at 1, where the commit welds.
    label = "extrude along normals, inner sides of an L"
    node_report, node_warnings = ensure_l_prism(e)
    expect(f"{label}: the node at 1.5 is limited in the same words", node_warnings, ["The distance 1.5 is limited to 1, where an edge 1 long is used up"])
    l_base = geometry_counts(e, L_PRISM)
    before = start(L_PRISM, [0, 2, 3])
    drag_component_selection(e, [3.0, 0.0, 0.0], False)
    edit = component_edit(e)
    check_true(f"{label}: the value stops at 1 with the cause edge", (edit is not None) and (edit["value"] == 1.0) and (edit["limit"] == 1.0) and (edit["stop"] == 1.0) and (edit["cause"] == "edge")
               and edit["stopped"] and (edit["text"] == f"{GROUP_NORMAL} 1, limit 1: an edge 1 long is used up"), str(edit))
    held_bounds = bounds_of(e, L_PRISM)
    drag_component_selection(e, [3.0, 0.0, 0.0], True)
    committed_entry(label, before)
    welded = geometry_counts(e, L_PRISM)
    expect(f"{label}: the commit has the counts of the node", (welded[0], welded[2]), (node_report["vertex_count"], node_report["facet_count"]))
    local_bounds = bounds_of(e, L_PRISM)
    check_true(f"{label}: the commit has the bounds of the node and of the drag",
               near(local_bounds[0], node_report["mesh_report"]["bounds_min"]) and near(local_bounds[1], node_report["mesh_report"]["bounds_max"]) and (local_bounds == held_bounds),
               f"{local_bounds} / {node_report['mesh_report']} / {held_bounds}")
    check_true(f"{label}: the commit is closed, as the node's mesh", is_closed(e, L_PRISM) and node_report["mesh_report"]["closed"], "")
    selected = live_entry(e, L_PRISM + " Mesh")["facets"]
    p = vertex_positions(e, L_PRISM, range(welded[0]))
    selected_facets = elements_of(e, L_PRISM, "facet", selected, ["facet_normal"]) if selected else []
    check_true(f"{label}: the long side, 1 out, is what is left of the selection",
               (len(selected_facets) == 1) and all(near([p[v][1]], [-1.0], 1e-5) for v in selected_facets[0]["vertices"]), f"{selected} {selected_facets}")
    e.call("undo")
    wait_idle(e)
    expect(f"{label}: undo -> the L and its selection", (geometry_counts(e, L_PRISM), live_entry(e, L_PRISM + " Mesh")["facets"]), (l_base, [0, 2, 3]))
    e.call("redo")
    wait_idle(e)
    expect(f"{label}: redo -> the welded mesh and its selection", (geometry_counts(e, L_PRISM), live_entry(e, L_PRISM + " Mesh")["facets"]), (welded, selected))
    e.call("undo")
    wait_idle(e)

    # E7. Node scales: the distance is the gizmo travel over the mean scale, in mesh space; a mirrored node moves outward.
    scaled = pair[1]
    for scale, facet_of, offset, axis, expected in (
        ([2.0, 1.0, 1.0], tops[1], [0.0, 0.5, 0.0], 1, 0.5 / (2.0 ** (1.0 / 3.0))),
        ([-1.0, 1.0, 1.0], None, [-0.5, 0.0, 0.0], 0, 0.5)
    ):
        label = f"extrude along normals, node scale {scale}"
        e.call("set_node_transform", {"scene_name": e.scene, "node_name": scaled, "scale": scale})
        e.advance(2)
        facets = elements_of(e, scaled, "facet", range(6), ["facet_normal"])
        facet = facet_of if (facet_of is not None) else next(f["index"] for f in facets if f["attributes"]["facet_normal"]["value"][0] > 0.9)
        before = start(scaled, [facet])
        drag_component_selection(e, offset, False)
        edit = component_edit(e)
        check_true(f"{label}: the value is the travel over the mean scale", (edit is not None) and near([edit["value"]], [expected], 1e-5), str(edit))
        held = vertex_positions(e, scaled, range(12))
        moved = elements_of(e, scaled, "facet", [facet], ["facet_normal"])[0]["vertices"]
        check_true(f"{label}: the face is that far out in mesh space", all(near([held[v][axis]], [0.5 + expected], 1e-5) for v in moved), str([held[v] for v in moved]))
        drag_component_selection(e, offset, True)
        check_true(f"{label}: the commit has the vertices of the drag to the bit", vertex_positions(e, scaled, range(12)) == held, "")
        check_true(f"{label}: the commit is closed", is_closed(e, scaled), "")
        committed_entry(label, before)
        undo_and_check(e, label, scaled, base)

    # Two meshes in one drag: the least limit in world units stops both, and the text names its mesh.
    label = "extrude along normals, two meshes"
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": scaled, "scale": [2.0, 2.0, 2.0]})
    e.advance(2)
    before = start(pair[0], [tops[0]], [(scaled, [tops[1]])])
    drag_component_selection(e, [0.0, -5.0, 0.0], False)
    edit = component_edit(e)
    check_true(f"{label}: the smaller box stops both at its reach", (edit is not None) and (edit["mesh"] == pair[0]) and near([edit["value"], edit["stop"]], [-0.999, 0.999], 1e-5) and edit["stopped"]
               and (f" of {pair[0]} is reached" in edit["text"]), str(edit))
    held = [vertex_positions(e, name, range(12)) for name in pair]
    top_of = [elements_of(e, name, "facet", [tops[i]], ["facet_normal"])[0]["vertices"] for i, name in enumerate(pair)]
    check_true(f"{label}: both tops are 0.999 down in the world", all(near([held[0][v][1]], [0.5 - 0.999], 1e-5) for v in top_of[0]) and all(near([held[1][v][1]], [0.5 - 0.4995], 1e-5) for v in top_of[1]),
               f"{[held[0][v] for v in top_of[0]]} {[held[1][v] for v in top_of[1]]}")
    drag_component_selection(e, [0.0, -5.0, 0.0], True)
    check_true(f"{label}: the commit has the vertices of the drag to the bit", [vertex_positions(e, name, range(12)) for name in pair] == held, "")
    expect(f"{label}: one undo entry for both", undo_count(e), before + 1)
    e.call("undo")
    wait_idle(e)
    expect(f"{label}: undo -> the counts and selections of both", [(geometry_counts(e, name), live_entry(e, name)["facets"]) for name in pair], [(base, [tops[0]]), (base, [tops[1]])])
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": scaled, "scale": [1.0, 1.0, 1.0]})
    e.advance(2)

    # A pointer drag of the gizmo: the readout names the limit, and with Ctrl the travel is snapped.
    import level_tools_verify as ltv  # the gizmo helpers
    label = "extrude along normals, gizmo drag"
    gizmo_editor = Gizmo_editor(e)
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": PANEL_BOX, "translation": [0.0, -1.5, -6.0]})
    e.advance(2)
    hover_viewport(e)
    viewport = e.call("get_viewports")["viewports"][0]
    before = start(PANEL_BOX, [panel])
    ltv.gizmo_drag(gizmo_editor, viewport, ltv.TRANSLATE_Y, [0.0, -3.0, 0.0], hold=True)
    edit = component_edit(e)
    check_true(f"{label}: held far below, the value is -1.998", (edit is not None) and near([edit["value"]], [-1.998], 1e-5) and edit["stopped"], str(edit))
    image = os.path.join(run_extrude_along_normals.cwd, LIMIT_IMAGE)
    e.call("capture_screenshot", {"path": image})
    print(f"extrude limit image: {image}", flush=True)
    held = vertex_positions(e, PANEL_BOX, range(geometry_counts(e, PANEL_BOX)[0]))
    e.call("mouse_release", {})
    wait_idle(e)
    check_true(f"{label}: the release commits the drag", vertex_positions(e, PANEL_BOX, range(geometry_counts(e, PANEL_BOX)[0])) == held, "")
    committed_entry(label, before)
    undo_and_check(e, label, PANEL_BOX, panel_base)

    label = "extrude along normals, snapped gizmo drag"
    before = start(PANEL_BOX, [panel])
    ltv.gizmo_drag(gizmo_editor, viewport, ltv.TRANSLATE_Y, [0.0, -0.37, 0.0], modifiers=["ctrl"])
    wait_idle(e)
    committed = vertex_positions(e, PANEL_BOX, range(geometry_counts(e, PANEL_BOX)[0]))
    steps = (1.0 - committed[panel_vertices[0]][1]) / 0.1
    check_true(f"{label}: with Ctrl the panel is sunk by whole steps of 0.1", (abs(steps - round(steps)) < 1e-3) and (round(steps) in (3, 4)), f"{steps} steps: {[committed[v] for v in panel_vertices]}")
    committed_entry(label, before)
    undo_and_check(e, label, PANEL_BOX, panel_base)
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": PANEL_BOX, "translation": [0.0, -340.0, 0.0]})
    e.advance(2)


DECIMATE_BALL = "mm_decimate_ball"
DECIMATE_BOX = "mm_decimate_box"
DECIMATE_CAP = "mm_decimate_cap"
DECIMATE_IMAGE = os.path.join("logs", "mesh_modeling_decimate_{}.png")


def mesh_content(e, node_name):
    """Per facet, in order: the places of its vertices, its tags, and the texture coordinate and normal of each corner."""
    vertex_count, _, facet_count = geometry_counts(e, node_name)
    vertices = elements_of(e, node_name, "vertex", range(vertex_count), ["vertex_texcoord_0"])
    facets = elements_of(e, node_name, "facet", range(facet_count), ["facet_normal"])
    corner_count = sum(len(facet["corners"]) for facet in facets)
    corners = elements_of(e, node_name, "corner", range(corner_count), ["corner_normal", "corner_texcoord_0"])

    def texcoord(corner):
        own = corner["attributes"]["corner_texcoord_0"]
        return (own if own.get("present", False) else vertices[corner["vertex"]]["attributes"]["vertex_texcoord_0"]).get("value")

    return [
        ([list(vertices[v]["position"]) for v in facet["vertices"]], facet.get("tags"),
         [(texcoord(corners[c]), corners[c]["attributes"]["corner_normal"].get("value")) for c in facet["corners"]])
        for facet in facets
    ]


def triangle_count(content):
    return sum(len(places) - 2 for places, _, _ in content)


def run_decimate(e):
    """Decimate of the Operations window and the MCP tool decimate are the decimate node (doc/editor/geometry_nodes.md
    "Modifiers"): a scene mesh of a graph against the same graph with the node, bound to a second scene node."""
    print("\n[decimate] the button and the tool give the mesh of the decimate node")
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})

    def make_pair(name, source_type, source_parameters, translation, more=None):
        """The source as a scene mesh, and beside it the scene mesh of source -> decimate. Returns the decimate node."""
        for graph, with_node in ((name + "_graph", False), (name + "_node_graph", True)):
            e.call("create_graph_mesh", {"name": graph, "scene_name": e.scene})
            last = graph_node(e, source_type, source_parameters)
            if more is not None:
                last = more(last)
            decimate = graph_node(e, "decimate") if with_node else None
            output = graph_node(e, "output")
            if with_node:
                graph_link(e, last, decimate, 0)
                last = decimate
            graph_link(e, last, output, 0)
            offset = [translation[0] + (4.0 if with_node else 0.0), translation[1], translation[2]]
            bind_graph_mesh(e, name + ("_node" if with_node else ""), graph, offset)
        return decimate  # its graph is the open one

    def of_node(name, decimate, ratio):
        e.call("geometry_graph_set_parameter", {"node_id": decimate, "parameters": {"ratio": ratio}})
        node = next(n for n in e.call("get_geometry_graph")["nodes"] if n["id"] == decimate)
        wait_idle(e)
        return mesh_content(e, name + "_node"), node.get("warnings", [])

    def decimated(label, name, run, decimate, ratio, base):
        """Runs Decimate on the scene mesh and compares with the node at the ratio; undoes. Returns the notice."""
        expected, warnings = of_node(name, decimate, ratio)
        e.call("select_items", {"scene_name": e.scene, "paths": [name]})
        e.advance()
        before, earlier = undo_count(e), e.call("get_async_status").get("refusal_notice")  # a notice stays until the next press
        run()
        wait_idle(e)
        notice = e.call("get_async_status").get("refusal_notice")
        stack = e.call("get_undo_redo_stack")["undo"]
        check_true(f"{label}: one undo entry Decimate", (len(stack) == before + 1) and stack[-1]["description"].startswith("Decimate"), str(stack[-1:]))
        content = mesh_content(e, name)
        triangles, asked = triangle_count(content), int(triangle_count(base) * ratio)
        check_true(f"{label}: triangles alone, {asked} asked", all(len(places) == 3 for places, _, _ in content) and (triangles < triangle_count(base))
                   and ((triangles <= asked + 2) or bool(warnings)), f"{triangles} triangles, warnings {warnings}")
        check_true(f"{label}: closed", is_closed(e, name), "")
        check_true(f"{label}: every corner has a normal and a texture coordinate", all((uv is not None) and (normal is not None) for _, _, of_corners in content for uv, normal in of_corners),
                   str(next((of_corners for _, _, of_corners in content if any((uv is None) or (normal is None) for uv, normal in of_corners)), "")))
        check_true(f"{label}: the mesh is that of the node (places, tags, texture coordinates, normals)", content == expected,
                   f"{len(content)} facets against {len(expected)}; first difference {next((pair for pair in zip(content, expected) if pair[0] != pair[1]), None)}")
        expect(f"{label}: bounds of the node", bounds_of(e, name), bounds_of(e, name + "_node"))
        expect(f"{label}: the status line tells what the node warns of", notice, f"Decimate: mesh '{name} Mesh': {warnings[0]}" if warnings else earlier)
        if ratio in decimated.images:
            e.call("render_scene_image", {"camera": decimated.images[ratio], "width": 800, "height": 800, "path": os.path.join(run_extrude_along_normals.cwd, DECIMATE_IMAGE.format(ratio))})
        e.call("undo")
        wait_idle(e)
        check_true(f"{label}: undo gives the mesh back", mesh_content(e, name) == base, "")
        e.call("redo")
        wait_idle(e)
        check_true(f"{label}: redo gives the result again", mesh_content(e, name) == content, "")
        e.call("undo")
        wait_idle(e)
        return notice

    def by_tool(name, ratio):
        return lambda: e.call("decimate", {"scene_name": e.scene, "node_name": name, "ratio": ratio})

    # A sphere: at 0.5 by the button (its slider starts at the ratio of the node) and by the tool, and at a ratio its poles do not allow.
    ball_node = make_pair(DECIMATE_BALL, "mesh_sphere", None, [0.0, -480.0, 0.0])
    ball = mesh_content(e, DECIMATE_BALL)
    camera = {"eye": [1.4, -478.6, 3.2], "target": [0.0, -480.0, 0.0]}
    decimated.images = {0.5: camera, 0.02: camera}
    e.call("render_scene_image", {"camera": camera, "width": 800, "height": 800, "path": os.path.join(run_extrude_along_normals.cwd, DECIMATE_IMAGE.format("before"))})
    def by_button():
        e.call("imgui_scroll_to_item", {"window": "Operations", "label": "Decimate"})  # below the edge of the window
        e.advance(2)
        e.call("imgui_click", {"window": "Operations", "label": "Decimate"})

    decimated("Decimate button on a sphere", DECIMATE_BALL, by_button, ball_node, 0.5, ball)
    hover_viewport(e)
    decimated.images = {}
    decimated("decimate 0.5 on a sphere", DECIMATE_BALL, by_tool(DECIMATE_BALL, 0.5), ball_node, 0.5, ball)
    decimated.images = {0.02: camera}
    notice = decimated("decimate 0.02 on a sphere", DECIMATE_BALL, by_tool(DECIMATE_BALL, 0.02), ball_node, 0.02, ball)
    check_true("decimate 0.02 on a sphere: the ratio is not reached, and the notice says so", "the mesh keeps" in str(notice), str(notice))
    decimated.images = {}
    plain = of_node(DECIMATE_BALL, ball_node, 0.1)[0]

    # A box of 4 x 4 faces a side with its tags, a material slot for the top and the texture seams of its edges.
    def with_slot(box):
        slot = graph_node(e, "set_material", {"slot": 1})
        graph_link(e, box, slot, 0)
        graph_link(e, graph_node(e, "select_tag", {"tag": "top"}), slot, 1)
        return slot

    box_node = make_pair(DECIMATE_BOX, "mesh_box", {"size": [2.0, 2.0, 2.0], "subdivisions": [3, 3, 3]}, [0.0, -500.0, 0.0], with_slot)
    box, expected = mesh_content(e, DECIMATE_BOX), of_node(DECIMATE_BOX, box_node, 0.25)[0]
    e.call("select_items", {"scene_name": e.scene, "paths": [DECIMATE_BOX]})
    e.advance()
    before = undo_count(e)
    e.call("decimate", {"scene_name": e.scene, "node_name": DECIMATE_BOX, "ratio": 0.25})
    wait_idle(e)
    content = mesh_content(e, DECIMATE_BOX)
    label = "decimate 0.25 on a box with tags, a slot and seams"
    check_true(f"{label}: one entry, fewer triangles, closed", (undo_count(e) == before + 1) and (triangle_count(content) < triangle_count(box)) and is_closed(e, DECIMATE_BOX),
               f"{triangle_count(content)} of {triangle_count(box)}, entries {undo_count(e) - before}, closed {is_closed(e, DECIMATE_BOX)}")
    tops = [places for places, tags, _ in content if tags == ["top"]]
    check_true(f"{label}: the faces with the tag top are the top", bool(tops) and all(place[1] == 1.0 for places in tops for place in places)
               and all(tags == ["top"] for places, tags, _ in content if all(place[1] == 1.0 for place in places)), str(len(tops)))
    expect(f"{label}: every side keeps its tag", sorted({tags[0] for _, tags, _ in content if tags}), ["back", "bottom", "front", "left", "right", "top"])
    corner_places = {}
    for places, _, of_corners in content:
        for place, (uv, _) in zip(places, of_corners):
            corner_places.setdefault(tuple(place), set()).add(tuple(uv))
    check_true(f"{label}: a corner of the box keeps the texture coordinates of its three sides", len(corner_places.get((1.0, 1.0, 1.0), ())) == 3, str(corner_places.get((1.0, 1.0, 1.0))))
    check_true(f"{label}: the mesh is that of the node", content == expected,
               f"{len(content)} facets against {len(expected)}; first difference {next((pair for pair in zip(content, expected) if pair[0] != pair[1]), None)}")
    undo_and_check(e, label, DECIMATE_BOX, (98, 192, 96))

    # A sphere whose cap has a material slot of its own: the boundary of the slot stays, so the result is another than without.
    def with_cap(sphere):
        slot = graph_node(e, "set_material", {"slot": 1})
        graph_link(e, sphere, slot, 0)
        graph_link(e, graph_node(e, "select_normal", {"direction": [0.3, 1.0, 0.2]}), slot, 1)
        return slot

    cap_node = make_pair(DECIMATE_CAP, "mesh_sphere", None, [0.0, -520.0, 0.0], with_cap)
    cap = mesh_content(e, DECIMATE_CAP)
    check_true("decimate 0.1 on a sphere with a slot: the node keeps the boundary of the slot", (cap == ball) and (of_node(DECIMATE_CAP, cap_node, 0.1)[0] != plain), "")
    decimated("decimate 0.1 on a sphere with a slot", DECIMATE_CAP, by_tool(DECIMATE_CAP, 0.1), cap_node, 0.1, cap)

    # Refusals: the arguments of the clustering, and ratios that leave nothing to do or are out of range.
    before = undo_count(e)
    for args, reason in (({"bins": 8}, "'bins' is not an argument"), ({"regenerate_attributes": True}, "'regenerate_attributes' is not an argument"),
                         ({"ratio": 1.0}, "a ratio of 1 keeps every triangle"), ({"ratio": 0.0}, "The ratio is 0; it takes more than 0 and at most 1")):
        check_refused(f"decimate {args} is refused", lambda: e.call("decimate", dict(args, scene_name=e.scene, node_name=DECIMATE_BOX)), reason)
    wait_idle(e)
    expect("refused calls leave no undo entry", undo_count(e), before)
    e.call("select_items", {"scene_name": e.scene, "paths": [BOX]})
    e.advance(2)


STOP_BOX = "mm_stop_box"
STOP_CC = "mm_stop_cc"
STOP_BALL = "mm_stop_ball"
STOP_SLAB = "mm_stop_slab"


def shown_by_place(e, node_name):
    """{(place, shown normal)} of the corners of the facets with area: what a mesh shows, whatever its indices."""
    vertex_count, _, facet_count = geometry_counts(e, node_name)
    p = vertex_positions(e, node_name, range(vertex_count))
    vertices = elements_of(e, node_name, "vertex", range(vertex_count), ["vertex_normal", "vertex_normal_smooth"])
    shown = set()
    for facet in elements_of(e, node_name, "facet", range(facet_count), ["facet_normal"]):
        q = [p[v] for v in facet["vertices"]]
        area = [sum((q[i][(k + 1) % 3] - q[(i + 1) % len(q)][(k + 1) % 3]) * (q[i][(k + 2) % 3] + q[(i + 1) % len(q)][(k + 2) % 3]) for i in range(len(q))) for k in range(3)]
        if math.sqrt(sum(x * x for x in area)) < 1e-5:
            continue
        for corner in elements_of(e, node_name, "corner", facet["corners"], ["corner_normal"]):
            of_vertex = vertices[corner["vertex"]]["attributes"]
            for value in (corner["attributes"]["corner_normal"], facet["attributes"]["facet_normal"], of_vertex["vertex_normal"], of_vertex["vertex_normal_smooth"]):
                if value.get("present", False):
                    shown.add((tuple(round(x, 4) + 0.0 for x in p[corner["vertex"]]), tuple(round(x, 3) + 0.0 for x in value["value"])))
                    break
    return shown


def facets_at(e, node_name, where):
    """The facets whose centre, in mesh space, where() takes."""
    vertex_count, _, facet_count = geometry_counts(e, node_name)
    p = vertex_positions(e, node_name, range(vertex_count))
    taken = []
    for facet in elements_of(e, node_name, "facet", range(facet_count)):
        if where([sum(p[v][k] for v in facet["vertices"]) / len(facet["vertices"]) for k in range(3)]):
            taken.append(facet["index"])
    return taken


def run_stops(e):
    """Where the weld at a limit leaves no sound mesh, and what a drag shows at a stop (doc/editor/transform.md "Limit
    of a drag", "Extrude along normals"; doc/erhe/geometry.md "Bevel limit", "Inset limit")."""
    def shape(name, translation, **kwargs):
        if not scene_has(e, name):
            e.call("create_shape", dict(kwargs, scene_name=e.scene, name=name, motion_mode="none"))
            e.advance(4)
            wait_idle(e)
        e.call("set_node_transform", {"scene_name": e.scene, "node_name": name, "translation": translation, "rotation_xyzw": [0.0, 0.0, 0.0, 1.0], "scale": [1.0, 1.0, 1.0]})
        e.advance(2)

    shape(STOP_BOX, [0.0, -540.0, 0.0], shape="box", steps=[0, 0, 0])
    base = geometry_counts(e, STOP_BOX)
    p = vertex_positions(e, STOP_BOX, range(base[0]))
    edges = [edge["vertices"] for edge in elements_of(e, STOP_BOX, "edge", range(base[1]))]

    def bevel(taken, amount):
        e.call("set_mesh_component_mode", {"mode": "edge"})
        select_on(e, STOP_BOX, mode="edge", edges=taken)
        before = undo_count(e)
        reply = e.call("bevel_mesh_edges", {"amount": amount})
        wait_idle(e)
        return reply, before

    # Every edge of a box: at the limit the weld uses up every edge facet and leaves an octahedron.
    label = "bevel of all edges of a box to their limit"
    reply, before = bevel(edges, 1.0)
    check_true(f"{label}: it changes the mesh and is queued", bool(reply.get("changed")) and bool(reply.get("limited")) and (reply.get("amount_used") == reply.get("amount_limit")) and (undo_count(e) == before + 1), str(reply))
    check_true(f"{label}: an octahedron, closed", (geometry_counts(e, STOP_BOX) == (6, 12, 8)) and is_closed(e, STOP_BOX), str(geometry_counts(e, STOP_BOX)))
    while undo_count(e) > before:
        e.call("undo")
        wait_idle(e)
    expect(f"{label}: undo -> the box", geometry_counts(e, STOP_BOX), base)

    # Two opposite uprights: the weld at the limit would leave one quad, so the bevel stops just short of it.
    label = "bevel of two opposite edges of a box"
    opposite = [edge for edge in edges if near([p[edge[0]][0], p[edge[0]][2]], [p[edge[1]][0], p[edge[1]][2]]) and ((p[edge[0]][0] * p[edge[0]][2]) > 0.0)]
    expect(f"{label}: two edges", len(opposite), 2)
    reply, before = bevel(opposite, 5.0)
    check_true(f"{label}: numeric, it stops at 0.999 of the limit", bool(reply.get("limited")) and near([reply.get("amount_used", 0.0)], [0.999 * (reply.get("amount_limit") or 0.0)], 1e-6), str(reply))
    check_true(f"{label}: numeric, the mesh is closed", is_closed(e, STOP_BOX), str(geometry_counts(e, STOP_BOX)))
    short_of_limit = unique_places(e, STOP_BOX)
    while undo_count(e) > before:
        e.call("undo")
        wait_idle(e)
    expect(f"{label}: undo -> the box", geometry_counts(e, STOP_BOX), base)
    viewport = place_in_front_of_camera(e, STOP_BOX, 9.0)
    x, y = left_of_centre(viewport)
    pointer_to(e, x, y)
    select_on(e, STOP_BOX, mode="edge", edges=opposite)
    before = undo_count(e)
    e.key("b", ["ctrl"])
    drag_scale(e, 1.2)
    edit = component_edit(e)
    check_true(f"{label}: the drag stops where the commit ends, just short of the limit",
               (edit is not None) and edit["stopped"] and (edit["value"] == edit["stop"]) and near([edit["stop"]], [0.999 * edit["limit"]], 1e-6), str(edit))
    held = unique_places(e, STOP_BOX)
    e.key("enter", [])
    wait_idle(e)
    check_true(f"{label}: the commit has the places of the drag and of the numeric form, closed, one undo entry",
               (unique_places(e, STOP_BOX) == held == short_of_limit) and is_closed(e, STOP_BOX) and (undo_count(e) == before + 1), f"{undo_count(e) - before} entries")
    while undo_count(e) > before:
        e.call("undo")
        wait_idle(e)
    expect(f"{label}: undo of the drag -> the box", geometry_counts(e, STOP_BOX), base)

    # MCP transform_selection during the inset mode is refused; the mode goes on.
    label = "transform_selection during the inset mode"
    e.call("set_mesh_component_mode", {"mode": "face"})
    select_on(e, STOP_BOX, mode="face", facets=[0])
    before = undo_count(e)
    e.key("i", [])
    drag_scale(e, 0.05)
    held_edit = component_edit(e)
    check_refused(f"{label}: refused", lambda: e.call("transform_selection", {"space": "global", "translation": [0.0, 0.0, 0.0], "end_edit": True}), "Inset is held")
    e.advance(2)
    check_true(f"{label}: the mode and its value stay", (held_edit is not None) and (component_edit(e) == held_edit) and (undo_count(e) == before), f"{held_edit} / {component_edit(e)}")
    e.key("escape", [])
    wait_idle(e)
    expect(f"{label}: Escape ends it with the box", (geometry_counts(e, STOP_BOX), undo_count(e), component_edit(e)), (base, before, None))

    # A turned node far from the origin: an extrude released where it started queues nothing, in every mode.
    turn = [0.18257419, 0.36514837, 0.54772256, 0.73029674]
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": STOP_BOX, "translation": [37.3, -540.7, 21.9], "rotation_xyzw": turn})
    e.advance(2)
    for mode in ("extrude", "extrude_group_normal", "extrude_vertex_normal"):
        label = f"{mode} released at its start on a turned node"
        e.call("set_transform_mode", {"mode": mode})
        select_on(e, STOP_BOX, mode="face", facets=[0])
        begin_component_drag(e)
        before = undo_count(e)
        for offset in ([0.21, 0.33, -0.17], [-0.4, 0.1, 0.3], [0.0, 0.0, 0.0]):
            drag_component_selection(e, offset, False)
        drag_component_selection(e, [0.0, 0.0, 0.0], True)
        expect(f"{label}: no undo entry, the box", (undo_count(e) - before, geometry_counts(e, STOP_BOX)), (0, base))
        while undo_count(e) > before:
            e.call("undo")
            wait_idle(e)

    # A node scaled to nothing along an axis has no distance: the extrude along normals is refused with a reason.
    label = "extrude along normals on a node of scale 0"
    e.call("set_transform_mode", {"mode": "extrude_group_normal"})
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": STOP_BOX, "translation": [0.0, -540.0, 0.0], "rotation_xyzw": [0.0, 0.0, 0.0, 1.0], "scale": [1.0, 0.0, 1.0]})
    e.advance(2)
    select_on(e, STOP_BOX, mode="face", facets=[0])
    begin_component_drag(e)
    before = undo_count(e)
    drag_component_selection(e, [0.3, 0.2, 0.1], False)
    e.advance(2)
    notice = e.call("get_async_status").get("refusal_notice")
    check_true(f"{label}: refused with the reason", (notice is not None) and ("scale of 0" in notice), str(notice))
    expect(f"{label}: no edit is left, the box, no undo entry", (component_edit(e), geometry_counts(e, STOP_BOX), undo_count(e)), (None, base, before))
    e.call("set_node_transform", {"scene_name": e.scene, "node_name": STOP_BOX, "scale": [1.0, 1.0, 1.0]})
    e.advance(2)

    # A quadrant of the top of a box subdivided twice, each facet inset by itself: the weld at the limit would leave
    # edges of four facets.
    label = "individual inset of a subdivided quadrant"
    if not scene_has(e, STOP_CC):
        shape(STOP_CC, [0.0, -560.0, 0.0], shape="box", steps=[0, 0, 0])
        e.call("set_mesh_component_mode", {"mode": "object"})  # the whole mesh
        for _ in range(2):
            e.call("catmull_clark", {"scene_name": e.scene, "node_name": STOP_CC})
            wait_idle(e)
        e.call("set_mesh_component_mode", {"mode": "face"})
    cc_base = geometry_counts(e, STOP_CC)
    quadrant = facets_at(e, STOP_CC, lambda c: (c[1] > 0.2) and (c[0] > 0.0))
    select_on(e, STOP_CC, mode="face", facets=quadrant)
    before = undo_count(e)
    reply = e.call("inset_mesh_faces", {"thickness": 0.5, "individual": True})
    wait_idle(e)
    check_true(f"{label}: it stops at 0.999 of the limit", (len(quadrant) >= 8) and bool(reply.get("limited")) and near([reply.get("thickness_used", 0.0)], [0.999 * (reply.get("thickness_limit") or 0.0)], 1e-7),
               f"{len(quadrant)} facets, {reply}")
    check_true(f"{label}: the mesh is closed", is_closed(e, STOP_CC), str(geometry_counts(e, STOP_CC)))
    while undo_count(e) > before:
        e.call("undo")
        wait_idle(e)
    expect(f"{label}: undo -> the subdivided box", geometry_counts(e, STOP_CC), cc_base)

    # A band of a ball sunk to its stop, where the commit welds: the release changes no normal that was shown.
    label = "extrude along normals, a band of a ball"
    shape(STOP_BALL, [0.0, -580.0, 0.0], shape="uv_sphere", radius=1.0, slice_count=8, stack_count=4)
    ball_base = geometry_counts(e, STOP_BALL)
    band = facets_at(e, STOP_BALL, lambda c: 0.0 < c[1] < 0.6)
    expect(f"{label}: eight quads", len(band), 8)
    for offset, is_stop in (([0.0, -0.05, 0.0], False), ([0.0, -60.0, 0.0], True)):
        where = "at the stop" if is_stop else "below the limit"
        select_on(e, STOP_BALL, mode="face", facets=band)
        begin_component_drag(e)
        before = undo_count(e)
        drag_component_selection(e, offset, False)
        edit = component_edit(e)
        check_true(f"{label}: {where}, the value", (edit is not None) and (edit["stopped"] == is_stop) and (edit["value"] < 0.0), str(edit))
        held, held_normals = shown_by_place(e, STOP_BALL), shown_normals(e, STOP_BALL)
        drag_component_selection(e, offset, True)
        committed = shown_by_place(e, STOP_BALL)
        check_true(f"{label}: {where} the commit shows the normals of the drag, place by place", held == committed,
                   f"{len(held - committed)} only held, {len(committed - held)} only committed, e.g. {sorted(held - committed)[:2]} / {sorted(committed - held)[:2]}")
        if not is_stop:
            differing = differing_normals(held_normals, shown_normals(e, STOP_BALL))
            check_true(f"{label}: {where} corner by corner", differing == "", differing[:300])
        check_true(f"{label}: {where}, one undo entry", undo_count(e) == before + 1, "")
        undo_and_check(e, f"{label}, {where}", STOP_BALL, ball_base)

    # A stopped value is told as its limit is, not rounded above it.
    label = "extrude along normals, a stop of more than four digits"
    if not scene_has(e, STOP_SLAB):
        e.call("create_graph_mesh", {"name": STOP_SLAB + "_graph", "scene_name": e.scene})
        slab = graph_node(e, "mesh_box", {"size": [1.0, 0.1234, 1.0], "subdivisions": [0, 0, 0]})
        output = graph_node(e, "output")
        graph_link(e, slab, output, 0)
        bind_graph_mesh(e, STOP_SLAB, STOP_SLAB + "_graph", [0.0, -600.0, 0.0])
    top = facets_at(e, STOP_SLAB, lambda c: c[1] > 0.06)
    select_on(e, STOP_SLAB, mode="face", facets=top)
    begin_component_drag(e)
    drag_component_selection(e, [0.0, -5.0, 0.0], False)
    edit = component_edit(e)
    check_true(f"{label}: the value and the limit are told alike", (edit is not None) and edit["stopped"] and near([edit["value"]], [-0.1232766], 1e-6)
               and edit["text"].startswith(f"{GROUP_NORMAL} -0.1232, limit -0.1232: face "), str(edit))
    e.call("cancel_component_edit")
    e.advance(2)
    e.call("set_transform_mode", {"mode": "move"})


# In the order of the whole run: region_select first, while nothing is object-selected (it moves the box).
SECTIONS = {
    "region_select":   run_region_select,
    "select":          run_select,
    "loop_select_mcp": run_loop_select_mcp,
    "loop_select":     run_loop_select_clicks,
    "transform":       run_transform_in_component_mode,  # moves the box
    "delete_dissolve": run_delete_dissolve,
    "merge":           run_merge,
    "subdivide_edges": run_subdivide_edges,
    "slide":           run_slide,
    "loop_cut":        run_loop_cut,
    "inset":           run_inset,
    "bevel":           run_bevel,
    "bevel_shading":   run_bevel_shading,
    "bevel_corner":    run_bevel_corner,
    "gesture_window":  run_gesture_window,
    "split":           run_split_rip_separate,
    "knife":           run_knife,
    "fill_connect":    run_fill_connect,
    "bridge":          run_bridge,
    "normals_smooth":  run_normals_smooth,
    "empty_results":   run_empty_results,
    "extrude":         run_extrude,
    "decimate":        run_decimate,
    "stops":           run_stops  # leaves a refusal in the status line
}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=DEFAULT_EDITOR)
    parser.add_argument("--cwd", default=REPO_ROOT, help="working directory of the editor (default: the repository root)")
    parser.add_argument("--only", help="comma separated sections to run alone: " + ", ".join(SECTIONS))
    args = parser.parse_args()
    names = args.only.split(",") if args.only else list(SECTIONS)
    unknown = [name for name in names if name not in SECTIONS]
    if unknown:
        parser.error(f"no section {', '.join(unknown)}; the sections are {', '.join(SECTIONS)}")

    process, port = launch_editor(args.editor, os.path.abspath(args.cwd))
    try:
        client = McpClient(port)
        scene = client.call("list_scenes")["scenes"][0]["name"]
        e = Editor(client, scene, process)
        run_extrude_along_normals.cwd = os.path.abspath(args.cwd)
        e.call("create_shape", {"scene_name": scene, "shape": "box", "name": BOX, "steps": [0, 0, 0], "motion_mode": "none"})
        e.advance(4)
        hover_viewport(e)
        for name in names:
            SECTIONS[name](e)
    finally:
        editor_build.stop_editor(process, port)
    return report()


if __name__ == "__main__":
    sys.exit(main())
