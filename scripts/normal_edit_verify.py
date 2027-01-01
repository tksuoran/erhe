#!/usr/bin/env python3
"""Verify mesh normal and tangent frame editing (doc/editor/operations.md "Corner frame edits") over MCP.

Launches a headless editor, makes a scene with a box (corner_normals) and two instances of a sphere brush
(point_normals) and checks what an edit leaves in the Geometry, in the GPU vertex buffers and in the undo stack.

Groups (--only <group>, repeatable; default: all):
    numeric   set_mesh_corner_frames / get_mesh_corner_frames: values, GPU bytes, undo / redo, addressing,
              normal style change, shared geometry, refused input, glTF scene save and open
    move      vertex moves (doc/editor/transform.md "Live vertex writes"): the bytes of every GPU vertex copy held in a
              drag against the committed ones, undo / redo / cancel, hard edges, a tilted normal, smooth, point_normals
              and polygon_normals primitives, a face turned about its normal, extrude, slide, edits queued in one frame, two
              instances of one Geometry edited together
    curvature the Normal Curvature shader debug mode (doc/erhe/shader_variants.md "Normal curvature"): linear images
              of spheres, a plane, a box and an inward-facing sphere, the range argument, an edit and its undo
    corner    the mode buttons and corner selection (doc/editor/mesh_component_selection.md): clicks, conversions, select
              commands, box select, the Geometry Spreadsheet, declined topology edits and moves, edits under a selection
    weld      weld_mesh_normals / unweld_mesh_normals (doc/editor/operations.md "Weld and unweld"): every mode on a box and a
              sphere, instances of a brush, moves after them, the buttons and commands, markers and hard edges, the toolbar's
              width, the reply of a refused geometry operation
    display   the frame vectors (doc/editor/mesh_component_selection.md "Frame vectors"): which are drawn in every mode, their
              directions, lengths and starts against the corner frames, settings, what makes the lists again and what does
              not, a held drag, the marks (round, behind the vectors, none while an edit is held), a fork, the limit, the
              hard edges beyond theirs, images
    gizmo     Rotate Normals and Rotate Frames (doc/editor/transform.md "Frame rotation"): held bytes against committed ones,
              undo / redo / cancel, the vectors on the screen on stretched and mirrored nodes, every component mode,
              point_normals, several meshes, Shared and Fork, the single instance of a brush, what ends a held rotation, a
              pointer drag on a ring, the Normal Curvature image and screenshots while held
    held      what happens to a held edit (rotation, move, extrude) when a kit piece, a geometry graph or an operation gives
              the mesh another Geometry, what the operation reads, and frames, attributes and vertex channels written over MCP
              while it is held
    tip       dragging the tip of a drawn vector (doc/editor/transform.md "Tip drag"), of unselected normals and of tangents: the
              tip under the pointer in every mode,
              held against committed, undo and Escape, what turns, twists, stretched and mirrored nodes, the silhouette of the
              sphere, clicks, the Box gesture, an instance in Fork mode, images
    frame_gizmo the rotation gizmos on the selected normals (doc/editor/transform.md "Frame gizmos"): each ring found by pixel and
              dragged on a box corner, a face, a sphere point, stretched and mirrored nodes, held against committed, undo, redo
              and Escape, Shift, snapping, their pixels beside the lines, one for the normals of a point, beside the move
              gizmo, the limit, clicks, a locked mesh, a ring seen edge on, Escape during a press that has not moved, images
    frame_sphere the size and the sphere of the frame gizmos (the same section): when one grows and shrinks, as long as the line of its
              normal at rest, large and in a drag, a sphere larger than the view, one large at a time, not
              stuck, the sphere covers what is behind it; its drags on a sphere point, a box point and corner, scaled and
              mirrored nodes, the silhouette, a normal that points away, the cross, Shift, snapping; several corners of a point; which of transform
              gizmo, frame gizmos and lines each mode shows; the round root of a tapered line; the colors of the corner marks
    hotbar    the Hotbar covers the frame gizmos, the transform gizmo and the elements behind it, and a drag goes on over it
    properties the "Selected Elements" rows of the Properties window (doc/editor/properties_window.md "Selected elements"):
              shown with the selection, equal and mixed values, typed and dragged values against the Geometry and the GPU,
              one undo entry, Escape, refused input, two meshes, a brush instance in Fork mode, an image
    commands  the normal commands (doc/editor/operations.md "Normal commands"): each against frames computed here from the
              positions, several meshes, turned, unevenly scaled and mirrored nodes, Fork and Shared, undo and redo, one
              undo entry, nothing to change, refusals, a button of the Operations window

Usage:
    py -3 scripts/normal_edit_verify.py [--editor <path to editor>] [--only numeric] [--only move] [--only curvature] [--only corner] [--only weld] [--only display] [--only gizmo] [--only held] [--only tip] [--only frame_gizmo] [--only frame_sphere] [--only properties] [--only commands]

Exit code 0 when every check passes.
"""

import argparse
import array
import base64
import math
import os
import statistics
import struct
import sys
import time

from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from erhe_mcp import IMGUI_CTRL, check_close, check_true, report, wait_for_save  # noqa: E402
from prepared_asset_verify import add_editor_arguments, editor_client  # noqa: E402

BOX    = "ne_box"
SPHERE = "ne_sphere"
TWIN   = "ne_sphere_twin"  # second instance of the sphere brush: the same Geometry
SMOOTH  = "ne_smooth"   # a sphere whose corners store the smooth normals
SHARED  = "ne_shared"   # as SMOOTH, with a second instance
SHARED_TWIN = "ne_shared_twin"
POLYGON = "ne_polygon"  # polygon_normals
OUTPUT = os.path.join("logs", "normal_edit_verify")

MARK_SIZE    = 0.003  # the radius of a selected mark, of the distance to the eye (Mesh_component_style::mark_size)
MARK_INSET   = 0.036  # how far a separate corner's mark is from its point, the same
SQUARE_SIZE  = 0.012  # half the side of the square marks the discs replaced
UNSELECTED_MARK, HOVERED_MARK = 0.7, 1.3  # of the size of a selected one

EDGE_LINE_ATTRIBUTES = [
    {"usage": "position", "usage_index": 0, "offset": 0, "size": 16},
    {"usage": "normal", "usage_index": 1, "offset": 16, "size": 16}
]

NORMAL_CURVATURE = 44    # erhe::scene_renderer::Shader_debug::normal_curvature
IMAGE_SIZE       = 256
DISC_FRACTION    = 0.9   # of the disc radius: the outer ring, the silhouette, is left out of sphere readings
FLAT_TOLERANCE   = 1e-3  # |t| that counts as 0

WAIT_TIMEOUT_S = 120.0  # only a hung editor or a condition that never holds reaches it


DEFAULT_SHAPES = {"tetrahedron", "octahedron", "icosahedron", "dodecahedron", "cuboctahedron", "cube"}  # they stand between the camera and the box
TOOLBAR_TOOLS = {"set_mesh_component_mode", "select_mesh_components", "clear_mesh_component_selection", "set_transform_mode", "undo", "redo", "key_press", "imgui_click"}


class Editor:
    """One scene of the editor the script drives."""

    def __init__(self, client):
        self.c = client
        self.scene = ""
        self.toolbar_changes = 0  # the toolbar above the viewport image can have more or fewer rows after each

    def call(self, tool, args=None):
        if tool in TOOLBAR_TOOLS:
            self.toolbar_changes += 1
        return self.c.call(tool, args or {})

    def scene_call(self, tool, args=None):
        return self.call(tool, dict({"scene_name": self.scene}, **(args or {})))

    def wait_for(self, description, condition, frames=1):
        """Reads condition() once per `frames` editor frames until it returns a true value."""
        deadline = time.monotonic() + WAIT_TIMEOUT_S
        while True:
            result = condition()
            if result:
                return result
            if time.monotonic() > deadline:
                raise RuntimeError(f"timed out after {WAIT_TIMEOUT_S} s waiting for {description}")
            self.call("wait_frames", {"frames": frames})

    def settle(self):
        """Returns once queued operations, their rebuilds and the shader variants they need are done."""
        keys = ("pending", "running", "queued_operations", "pending_scene_commits", "asset_loads")

        def idle():
            status = self.call("get_async_status")
            # Generic and specialized shaders agree only within a tolerance: images wait for the published variants.
            variants = status.get("background", {}).get("shader_variants", {})
            return all(int(status.get(key, 0)) == 0 for key in keys) and all(int(variants.get(key, 0)) == 0 for key in ("queued", "running", "ready"))

        self.call("wait_frames", {"frames": 3})
        self.wait_for("the editor to be idle", idle, 3)

    def scene_names(self):
        return [scene["name"] for scene in self.call("list_scenes")["scenes"]]

    def wait_new_scene(self, before):
        return self.wait_for("a new scene", lambda: [name for name in self.scene_names() if name not in before])[0]

    # Reads

    def counts(self, node):
        return self.scene_call("get_mesh_geometry_info", {"node_name": node})["counts"]

    def frames(self, node, **address):
        return self.scene_call("get_mesh_corner_frames", dict({"node_name": node}, **address))

    def all_frames(self, node):
        return self.frames(node, corners=list(range(self.counts(node)["corners"])))

    def attributes(self, node):
        """Every stored corner and vertex attribute with its present flag."""
        counts = self.counts(node)
        return [
            self.scene_call("get_mesh_attribute_values", {"node_name": node, "domain": domain, "indices": list(range(counts[total]))})["elements"]
            for domain, total in (("corner", "corners"), ("vertex", "vertices"))
        ]

    def gpu(self, node):
        """Every vertex stream of the node's base build: (layout, bytes) per stream."""
        return self.gpu_copies(node, ("vertex",))["vertex"]

    def gpu_copies(self, node, copies=("vertex", "expanded_vertex", "edge_line")):
        """The base build's streams, by copy: fill vertices, the solid wireframe vertices, the edge line endpoints."""
        info = self.scene_call("get_mesh_buffer_info", {"node_name": node, "variant": "original"})
        layouts = {
            "vertex":          info["vertex_streams"],
            "expanded_vertex": info["expanded_vertex_streams"],
            "edge_line":       [dict(info["edge_line_range"], stream=0, attributes=EDGE_LINE_ATTRIBUTES, stride=32)]
        }
        return {copy: [
            (stream, base64.b64decode(self.scene_call("get_mesh_buffer_data", {
                "node_name": node, "variant": "original", "buffer": copy,
                "stream": stream["stream"], "element_count": stream["count"]
            })["data"])) for stream in layouts[copy]
        ] for copy in copies}

    def positions(self, node, vertices=None):
        """{vertex: position} of the Geometry."""
        indices = list(range(self.counts(node)["vertices"])) if vertices is None else vertices
        elements = self.scene_call("get_mesh_attribute_values", {"node_name": node, "domain": "vertex", "indices": indices, "attributes": ["position"]})["elements"]
        return {element["index"]: element["position"] for element in elements}

    def undo_entries(self):
        return [entry["description"] for entry in self.call("get_undo_redo_stack")["undo"]]

    # Writes

    def set_frames(self, node, **args):
        reply = self.scene_call("set_mesh_corner_frames", dict({"node_name": node}, **args))
        self.settle()
        return reply

    def set_frames_in_one_frame(self, *sets):
        """Each (node, arguments) queued with no frame in between, each its own undo entry."""
        calls = [
            {"tool": "set_mesh_corner_frames", "arguments": dict({"scene_name": self.scene, "node_name": node}, **args)}
            for node, args in sets
        ]
        reply = self.call("batch", {"calls": calls, "entries": "each"})
        self.settle()
        return reply

    def undo(self):
        self.call("undo")
        self.settle()

    def redo(self):
        self.call("redo")
        self.settle()


def normalized(v):
    length = math.sqrt(sum(x * x for x in v))
    return [x / length for x in v]


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def gpu_vertex(streams, usage, vertex):
    """The floats of one GPU vertex's attribute; the fill vertex of corner i is vertex i."""
    for layout, data in streams:
        for attribute in layout["attributes"]:
            if (attribute["usage"] == usage) and (attribute["usage_index"] == 0):
                count = attribute["size"] // 4
                return list(struct.unpack_from(f"<{count}f", data, vertex * layout["stride"] + attribute["offset"]))
    raise RuntimeError(f"no {usage} attribute in the vertex streams")


def changed_gpu_values(before, after):
    """(vertex, usage, usage_index) of every attribute whose bytes differ."""
    changed = set()
    for (layout, old), (_, new) in zip(before, after):
        if len(old) != len(new):
            return {("size", layout["stream"], len(new))}
        for vertex in range(layout["count"]):
            for attribute in layout["attributes"]:
                start = vertex * layout["stride"] + attribute["offset"]
                end = start + attribute["size"]
                if old[start:end] != new[start:end]:
                    changed.add((vertex, attribute["usage"], attribute["usage_index"]))
    return changed


def gpu_bytes(streams):
    return [data for _, data in streams]


def frame_entries(reply):
    return {entry["corner"]: entry for entry in reply["corners"]}


def check_frame(label, editor, node, corner, normal, tangent, handedness):
    """The frame reaches the Geometry and the GPU vertex of the corner."""
    entry = frame_entries(editor.frames(node, corners=[corner]))[corner]
    streams = editor.gpu(node)
    check_close(f"{label}: geometry normal", entry["normal"], normal)
    check_close(f"{label}: geometry tangent", entry["tangent"], tangent)
    check_true(f"{label}: geometry handedness", entry["handedness"] == handedness, str(entry["handedness"]))
    check_true(f"{label}: all three values stored on the corner", all(entry["stored"].values()), str(entry["stored"]))
    check_close(f"{label}: GPU normal", gpu_vertex(streams, "normal", corner), normal)
    check_close(f"{label}: GPU tangent", gpu_vertex(streams, "tangent", corner), tangent + [handedness])


def group_values(e):
    print("\n[numeric] values, GPU bytes, undo")
    old_entry = frame_entries(e.frames(BOX, corners=[0]))[0]
    gpu_before, attributes_before, entries = e.gpu(BOX), e.attributes(BOX), e.undo_entries()

    reply = e.set_frames(BOX, corners=[0], normal=[1.0, 2.0, 3.0])
    check_true("set normal: queued", reply["queued"] and (reply["corners"] == 1), str(reply))
    check_true("set normal: one undo entry", e.undo_entries() == entries + [reply["operation"]], str(e.undo_entries()[len(entries):]))
    normal = normalized([1.0, 2.0, 3.0])
    old_tangent = old_entry["tangent"]
    tangent = normalized([t - dot(old_tangent, normal) * n for t, n in zip(old_tangent, normal)])
    check_frame("set normal (tangent made square)", e, BOX, 0, normal, tangent, old_entry["handedness"])
    changed = changed_gpu_values(gpu_before, e.gpu(BOX))
    check_true("set normal: only corner 0 changes on the GPU", changed == {(0, "normal", 0), (0, "tangent", 0)}, str(sorted(changed)[:6]))
    attributes_after = e.attributes(BOX)
    check_true("set normal: the other corners and the vertices keep their values",
               (attributes_after[0][1:] == attributes_before[0][1:]) and (attributes_after[1] == attributes_before[1]))
    gpu_after = e.gpu(BOX)

    e.undo()
    check_true("undo: GPU bytes restored exactly", gpu_bytes(e.gpu(BOX)) == gpu_bytes(gpu_before))
    check_true("undo: attribute values restored exactly", e.attributes(BOX) == attributes_before)
    check_true("undo: entry gone", e.undo_entries() == entries)
    e.redo()
    check_true("redo: GPU bytes reapplied exactly", gpu_bytes(e.gpu(BOX)) == gpu_bytes(gpu_after))
    check_true("redo: attribute values reapplied exactly", e.attributes(BOX) == attributes_after)

    # A whole frame, one value for two corners, then one per corner.
    entries = e.undo_entries()
    e.set_frames(BOX, corners=[4, 5], normal=[0.0, 0.0, 2.0], tangent=[0.0, 3.0, 0.0], handedness=-1)
    for corner in (4, 5):
        check_frame(f"set frame, corner {corner}", e, BOX, corner, [0.0, 0.0, 1.0], [0.0, 1.0, 0.0], -1.0)
    e.set_frames(BOX, corners=[6, 7], frames=[
        {"normal": [1.0, 0.0, 0.0], "tangent": [0.0, 0.0, 1.0], "handedness": 1},
        {"normal": [0.0, 0.0, 1.0], "tangent": [1.0, 0.0, 1.0], "handedness": -1}
    ])
    check_frame("set frames, first corner", e, BOX, 6, [1.0, 0.0, 0.0], [0.0, 0.0, 1.0], 1.0)
    check_frame("set frames, second corner (tangent made square)", e, BOX, 7, [0.0, 0.0, 1.0], [1.0, 0.0, 0.0], -1.0)
    check_true("two edits: two undo entries", len(e.undo_entries()) == len(entries) + 2)


def group_addressing(e):
    print("\n[numeric] addressing")
    counts = e.counts(BOX)
    facets = e.scene_call("get_mesh_attribute_values", {
        "node_name": BOX, "domain": "facet", "indices": list(range(counts["facets"])), "attributes": ["none"]
    })["elements"]
    edge = e.scene_call("get_mesh_attribute_values", {"node_name": BOX, "domain": "edge", "indices": [5]})["elements"][0]
    corner_vertex = {corner: vertex for facet in facets for corner, vertex in zip(facet["corners"], facet["vertices"])}
    vertex = edge["vertices"][0]
    of_edge = sorted(corner for index in edge["facets"] for corner, v in zip(facets[index]["corners"], facets[index]["vertices"]) if v in edge["vertices"])
    of_vertex = sorted(corner for corner, v in corner_vertex.items() if v == vertex)

    def addressed(**address):
        return sorted(entry["corner"] for entry in e.frames(BOX, **address)["corners"])

    check_true("facet addresses its corners", addressed(facets=[3]) == sorted(facets[3]["corners"]))
    check_true("vertex addresses its corners", addressed(vertices=[vertex]) == of_vertex, str(of_vertex))
    check_true("edge addresses the corners at its ends in its facets",
               (len(of_edge) == 4) and (addressed(edges=[edge["vertices"]]) == of_edge), str(of_edge))
    check_true("two facets list each corner once", addressed(facets=[3, 3]) == sorted(facets[3]["corners"]))

    before = e.all_frames(BOX)
    e.set_frames(BOX, edges=[edge["vertices"]], normal=[1.0, 1.0, 1.0])
    after = e.all_frames(BOX)
    changed = sorted(a["corner"] for a, b in zip(after["corners"], before["corners"]) if a != b)
    check_true("edge set changes exactly its corners", changed == of_edge, str(changed))
    e.undo()
    check_true("edge set: undo", e.all_frames(BOX) == before)


def group_normal_style(e):
    print("\n[numeric] other normal style, shared geometry")
    before = e.all_frames(SPHERE)
    check_true("sphere shows point normals", before["normal_style"] == "point_normals", before["normal_style"])
    gpu_before, twin_before, attributes_before = e.gpu(SPHERE), e.gpu(TWIN), e.attributes(SPHERE)
    entries = e.undo_entries()

    addressed = sorted(entry["corner"] for entry in e.frames(SPHERE, vertices=[10])["corners"])
    e.set_frames(SPHERE, vertices=[10], normal=[0.0, 0.0, 1.0])
    after = e.all_frames(SPHERE)
    check_true("style becomes corner_normals", after["normal_style"] == "corner_normals", after["normal_style"])
    check_true("style change: one undo entry", len(e.undo_entries()) == len(entries) + 1)
    changed = changed_gpu_values(gpu_before, e.gpu(SPHERE))
    expected = {(corner, usage, 0) for corner in addressed for usage in ("normal", "tangent")}
    check_true("on the GPU only the edited corners change", bool(changed) and (changed <= expected)
               and {(corner, "normal", 0) for corner in addressed} <= changed, str(sorted(changed - expected)[:6]))
    check_close("edited normal on the GPU", gpu_vertex(e.gpu(SPHERE), "normal", addressed[0]), [0.0, 0.0, 1.0])
    check_true("the other instance changes the same way", gpu_bytes(e.gpu(TWIN)) == gpu_bytes(e.gpu(SPHERE)))
    gpu_after = e.gpu(SPHERE)

    e.undo()
    check_true("undo: style restored", e.all_frames(SPHERE) == before)
    check_true("undo: values and present flags restored exactly", e.attributes(SPHERE) == attributes_before)
    check_true("undo: GPU bytes restored exactly, both instances",
               (gpu_bytes(e.gpu(SPHERE)) == gpu_bytes(gpu_before)) and (gpu_bytes(e.gpu(TWIN)) == gpu_bytes(twin_before)))
    e.redo()
    check_true("redo: GPU bytes reapplied, both instances",
               (gpu_bytes(e.gpu(SPHERE)) == gpu_bytes(gpu_after)) and (gpu_bytes(e.gpu(TWIN)) == gpu_bytes(gpu_after)))


def group_queued(e):
    print("\n[numeric] edits queued within one frame")
    # The sphere is back to point_normals: the first edit changes the style, the second must build on it.
    e.undo()
    before = e.all_frames(SPHERE)
    check_true("sphere is point_normals again", before["normal_style"] == "point_normals", before["normal_style"])
    gpu_before, entries = e.gpu(SPHERE), e.undo_entries()
    first = sorted(entry["corner"] for entry in e.frames(SPHERE, vertices=[20])["corners"])
    second = sorted(entry["corner"] for entry in e.frames(SPHERE, vertices=[30])["corners"])
    e.set_frames_in_one_frame(
        (SPHERE, {"vertices": [20], "normal": [0.0, 0.0, 1.0]}),
        (SPHERE, {"vertices": [30], "normal": [1.0, 0.0, 0.0]})
    )
    check_true("two queued sets: two undo entries", len(e.undo_entries()) == len(entries) + 2)
    streams = e.gpu(SPHERE)
    check_close("two queued sets: the first edit is present", gpu_vertex(streams, "normal", first[0]), [0.0, 0.0, 1.0])
    check_close("two queued sets: the second edit is present", gpu_vertex(streams, "normal", second[0]), [1.0, 0.0, 0.0])
    e.undo()
    e.undo()
    check_true("two queued sets: two undos restore the start bytes", gpu_bytes(e.gpu(SPHERE)) == gpu_bytes(gpu_before))
    check_true("two queued sets: two undos restore the frames", e.all_frames(SPHERE) == before)
    e.redo()
    e.redo()
    check_true("two queued sets: two redos reapply exactly", gpu_bytes(e.gpu(SPHERE)) == gpu_bytes(streams))

    # A normal alone keeps the tangent the corner has when the edit runs.
    e.set_frames_in_one_frame(
        (BOX, {"corners": [20], "normal": [0.0, 0.0, 1.0], "tangent": [0.0, 1.0, 0.0], "handedness": -1}),
        (BOX, {"corners": [20], "normal": [1.0, 0.0, 1.0]})
    )
    check_frame("normal alone after a queued frame", e, BOX, 20, normalized([1.0, 0.0, 1.0]), [0.0, 1.0, 0.0], -1.0)


def group_refusals(e):
    print("\n[numeric] refused input")
    gpu_before, attributes_before, entries = e.gpu(BOX), e.attributes(BOX), e.undo_entries()
    good = {"normal": [0.0, 1.0, 0.0], "tangent": [1.0, 0.0, 0.0], "handedness": 1}
    cases = [
        ("zero normal",                 {"corners": [0], "normal": [0, 0, 0]},                                   "non-zero"),
        ("overflowing normal",          {"corners": [0], "normal": [1e39, 0, 0]},                                "finite"),
        ("zero tangent",                dict(good, corners=[0], tangent=[0, 0, 0]),                              "tangent"),
        ("parallel normal and tangent", dict(good, corners=[0], tangent=[0, 2, 0]),                              "parallel"),
        ("handedness 0.5",              dict(good, corners=[0], handedness=0.5),                                 "handedness"),
        ("tangent without handedness",  {"corners": [0], "normal": [0, 1, 0], "tangent": [1, 0, 0]},             "both"),
        ("corner out of range",         dict(good, corners=[1000000]),                                           "out of range"),
        ("negative vertex",             dict(good, vertices=[-1]),                                               "out of range"),
        ("facet out of range",          dict(good, facets=[1000000]),                                            "out of range"),
        ("no such edge",                dict(good, edges=[[0, 0]]),                                              "no such edge"),
        ("two address kinds",           dict(good, corners=[0], facets=[0]),                                     "exactly one"),
        ("corner twice",                dict(good, corners=[1, 1]),                                              "twice"),
        ("frame count",                 {"corners": [0, 1], "frames": [good]},                                   "one entry per"),
        ("bad entry of frames",         {"corners": [0, 1], "frames": [good, {"normal": [0, 0, 0]}]},            "frames[1]"),
    ]

    def refused(label, args, text):
        try:
            e.set_frames(BOX, **args)
        except RuntimeError as error:
            check_true(f"refused: {label}", text in str(error), str(error).split("failed: ", 1)[-1])
            return
        check_true(f"refused: {label}", False, "accepted")

    for label, args, text in cases:
        refused(label, args, text)
    check_true("refused input adds no undo entry", e.undo_entries() == entries, str(e.undo_entries()[len(entries):]))
    box_id = e.scene_call("get_node_details", {"node_name": BOX})["id"]
    e.scene_call("lock_items", {"ids": [box_id]})
    e.settle()
    locked_entries = e.undo_entries()
    refused("locked mesh", dict(good, corners=[0]), "locked")
    check_true("locked mesh: no undo entry", e.undo_entries() == locked_entries)
    e.scene_call("unlock_items", {"ids": [box_id]})
    e.settle()
    check_true("refused input leaves values and GPU bytes",
               (e.attributes(BOX) == attributes_before) and (gpu_bytes(e.gpu(BOX)) == gpu_bytes(gpu_before)))

def group_save_open(e):
    print("\n[numeric] glTF scene save and open")
    nodes = (BOX, SPHERE, TWIN)
    frames = {node: e.all_frames(node) for node in nodes}
    attributes = {node: e.attributes(node) for node in nodes}
    gpu = {node: e.gpu(node) for node in nodes}
    path = os.path.abspath(os.path.join(OUTPUT, "normal_edit.glb"))
    saved = wait_for_save(e.call, e.scene_call("save_scene", {"path": path}))
    check_true("scene saved", bool(saved.get("saved")), str(saved.get("error", "")))
    closed = e.scene
    e.call("close_scene", {"scene_name": closed})
    e.wait_for(f"scene '{closed}' to close", lambda: closed not in e.scene_names())
    before = e.scene_names()
    e.call("load_scene", {"path": path})
    e.scene = e.wait_new_scene(before)
    e.settle()
    for node in nodes:
        loaded = e.all_frames(node)
        check_true(f"{node}: corner frames bit for bit", loaded["corners"] == frames[node]["corners"] and bool(loaded["corners"]))
        check_true(f"{node}: stored values bit for bit", e.attributes(node) == attributes[node])
        streams = e.gpu(node)
        corners = range(len(loaded["corners"]))
        check_true(f"{node}: GPU normals and tangents bit for bit", all(
            gpu_vertex(streams, usage, corner) == gpu_vertex(gpu[node], usage, corner)
            for corner in corners for usage in ("normal", "tangent")
        ))


def group_copies(e):
    print("\n[numeric] a paste and the next brush instance after an edit")
    edit  = {"facets": [0], "normal": [0.0, 0.6, 0.8]}
    names = iter(range(100))

    def paste():
        before = {n["id"] for n in e.scene_call("get_scene_nodes")["nodes"]}
        e.scene_call("clipboard_paste")
        e.settle()
        return next(n["name"] for n in e.scene_call("get_scene_nodes")["nodes"] if (n["id"] not in before) and n["name"].startswith(BOX))

    def place():
        name = f"nn_placed_{next(names)}"
        e.scene_call("place_brush", {"brush_name": SPHERE, "name": name, "position": [9.0, 0.0, 0.0]})
        e.settle()
        return e.gpu_copies(name)

    start, stored = e.gpu_copies(BOX), e.attributes(BOX)
    e.scene_call("clipboard_copy_nodes", {"node_ids": [e.frames(BOX, corners=[0])["node_id"]]})
    e.scene_call("set_mesh_corner_frames", dict(edit, node_name=BOX))
    e.settle()
    pasted = paste()
    check_true("Fork: a paste gives what was copied, the edited mesh keeps its edit", not changed_by_copy(start, e.gpu_copies(pasted)) and (e.attributes(pasted) == stored) and bool(changed_by_copy(start, e.gpu_copies(BOX))) and (e.attributes(BOX) != stored), f"{pasted} {changed_by_copy(start, e.gpu_copies(pasted))}"[:300])

    e.call("set_transform_mode", {"geometry_edit_mode": "shared"})
    before = place()
    e.scene_call("set_mesh_corner_frames", dict(edit, node_name=SPHERE))
    e.settle()
    edited, twin = e.gpu_copies(SPHERE), e.gpu_copies(TWIN)
    placed = place()
    check_true("Shared: the next instance of the brush shows the edit as the others do", bool(changed_by_copy(before, edited)) and not changed_by_copy(edited, twin) and not changed_by_copy(edited, placed), str(changed_by_copy(edited, placed))[:300])
    e.undo()  # the placing
    e.undo()
    after = place()
    check_true("Shared: after the undo it is as before", not changed_by_copy(before, after), str(changed_by_copy(before, after))[:300])
    e.call("set_transform_mode", {"geometry_edit_mode": "fork"})


def group_brush_scales(e):
    print("\n[numeric] the scales and the body of a brush after an edit in Shared mode")
    names = iter(range(100))

    def place(scale, **args):
        name = f"nn_scaled_{next(names)}"
        e.scene_call("place_brush", dict({"brush_name": SPHERE, "name": name, "position": [12.0, 50.0, 0.0], "scale": scale, "motion_mode": "dynamic"}, **args))
        e.settle()
        return name

    def mass(node):
        return e.scene_call("get_node_details", {"node_name": node})["physics"]["mass"]

    def near(a, b):
        return abs(a - b) <= 1e-3 * abs(b)

    def placed(scale):
        """The render data and the mass of a new instance, which is removed again."""
        name   = place(scale)
        result = e.gpu_copies(name), mass(name)
        e.undo()
        return result

    e.call("set_transform_mode", {"geometry_edit_mode": "shared"})
    body   = place(1.0)
    before = {scale: placed(scale) for scale in (1.0, 2.0)}
    check_true("a scale of 2 has 8 times the mass", near(before[2.0][1], 8.0 * before[1.0][1]), f"{before[1.0][1]} {before[2.0][1]}")
    edits  = {
        "normals":     ("set_mesh_corner_frames", {"node_name": body, "facets": [0], "normal": [0.0, 0.6, 0.8]}),
        "vertex move": ("set_mesh_attribute_values", {"node_name": body, "attribute": "position", "elements": [0], "values": [[0.0, 4.0, 0.0]]})}
    for label, (tool, args) in edits.items():
        e.scene_call(tool, args)
        e.settle()
        shown, edited_mass = e.gpu_copies(body), mass(body)
        after = {scale: placed(scale) for scale in (1.0, 2.0)}
        check_true(f"{label}: a new instance is as the edited one", not changed_by_copy(shown, after[1.0][0]) and near(after[1.0][1], edited_mass), f"{changed_by_copy(shown, after[1.0][0])} mass {edited_mass} {after[1.0][1]}"[:300])
        check_true(f"{label}: a new instance of the scale made before has the edit too", changed_by_copy(before[2.0][0], after[2.0][0]) == changed_by_copy(before[1.0][0], after[1.0][0]) and bool(changed_by_copy(before[2.0][0], after[2.0][0])), f"{changed_by_copy(before[2.0][0], after[2.0][0])}"[:300])
        check_true(f"{label}: its mass is 8 times the edited one", near(after[2.0][1], 8.0 * edited_mass) and (near(edited_mass, before[1.0][1]) == (label == "normals")), f"{before[1.0][1]} then {edited_mass} {after[2.0][1]}")
        e.undo()
        undone = {scale: placed(scale) for scale in (1.0, 2.0)}
        check_true(f"{label}: after the undo both scales are as before", all(not changed_by_copy(before[k][0], undone[k][0]) and (before[k][1] == undone[k][1]) for k in before), str([(before[k][1], undone[k][1]) for k in before]))
    e.undo()  # the placing of the body
    e.call("set_transform_mode", {"geometry_edit_mode": "fork"})


def run_numeric(e):
    before = e.scene_names()
    e.call("create_scene")
    e.scene = e.wait_new_scene(before)
    e.scene_call("create_shape", {"shape": "box", "name": BOX})
    e.scene_call("create_shape", {"shape": "uv_sphere", "name": SPHERE, "add_brush": True, "position": [3.0, 0.0, 0.0]})
    e.settle()
    e.scene_call("place_brush", {"brush_name": SPHERE, "name": TWIN, "position": [6.0, 0.0, 0.0]})
    e.settle()
    group_values(e)
    group_addressing(e)
    e.call("set_transform_mode", {"geometry_edit_mode": "shared"})
    group_normal_style(e)
    group_queued(e)
    e.call("set_transform_mode", {"geometry_edit_mode": "fork"})
    group_refusals(e)
    group_copies(e)
    group_brush_scales(e)
    group_save_open(e)


class Mesh_view:
    """Topology of a node's mesh, and its normals recomputed here from the positions."""

    def __init__(self, editor, node):
        self.e, self.node = editor, node
        self.vertex_count = editor.counts(node)["vertices"]
        self.facets = editor.scene_call("get_mesh_attribute_values", {
            "node_name": node, "domain": "facet", "indices": list(range(editor.counts(node)["facets"])), "attributes": ["none"]
        })["elements"]
        self.corner_vertex = {c: v for facet in self.facets for c, v in zip(facet["corners"], facet["vertices"])}
        self.corner_facet = {c: facet["index"] for facet in self.facets for c in facet["corners"]}

    def positions(self, streams):
        return {vertex: gpu_vertex(streams, "position", corner) for corner, vertex in self.corner_vertex.items()}

    def facet_normals(self, streams):
        """Unit Newell normals."""
        p = self.positions(streams)
        result = {}
        for facet in self.facets:
            ring = [p[v] for v in facet["vertices"]]
            n = [0.0, 0.0, 0.0]
            for a, b in zip(ring, ring[1:] + ring[:1]):
                n = [x + y for x, y in zip(n, (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]))]
            result[facet["index"]] = normalized(n)
        return result

    def smooth_normals(self, streams):
        """Per vertex, the direction of the sum of the unit normals of its facets."""
        sums = {}
        flat = self.facet_normals(streams)
        for corner, vertex in self.corner_vertex.items():
            sums[vertex] = [x + y for x, y in zip(sums.get(vertex, (0.0, 0.0, 0.0)), flat[self.corner_facet[corner]])]
        return {vertex: normalized(total) for vertex, total in sums.items()}

    def flat_error(self, streams):
        flat = self.facet_normals(streams)
        return max(angle(gpu_vertex(streams, "normal", c), flat[f]) for c, f in self.corner_facet.items())

    def smooth_error(self, streams):
        smooth = self.smooth_normals(streams)
        return max(angle(gpu_vertex(streams, "normal", c), smooth[v]) for c, v in self.corner_vertex.items())

    def tangent_error(self, streams):
        """The largest cosine between a corner's normal and tangent."""
        return max(abs(dot(gpu_vertex(streams, "normal", c), gpu_vertex(streams, "tangent", c)[:3])) for c in self.corner_vertex)


def angle(a, b):
    """Degrees, exact also for small angles."""
    a, b = normalized(a), normalized(b)
    return math.degrees(2.0 * math.asin(min(1.0, 0.5 * math.sqrt(sum((x - y) ** 2 for x, y in zip(a, b))))))


def check_refused(label, act, text):
    try:
        reply = act()
    except RuntimeError as error:
        check_true(f"refused: {label}", text in str(error), str(error).split("failed: ", 1)[-1])
        return
    check_true(f"refused: {label}", False, str(reply))


class Component_drag:
    """A mesh component move held over MCP, as a drag holds it: transform_selection with end_edit false. A step is a
    translation, or a turn (rotation_xyzw) about the selection's center."""

    def __init__(self, editor, node, mode, transform_mode="move", **components):
        self.e = editor
        editor.scene_call("select_mesh_components", dict({"node_name": node, "mode": mode}, **components))
        editor.call("set_transform_mode", {"mode": transform_mode})  # of the mode just set
        editor.call("wait_frames", {"frames": 2})
        anchor = editor.call("get_transform_state")["anchor_frame"]
        self.start, self.rotation = anchor["translation"], anchor["rotation_xyzw"]

    def edit(self, offset):
        """The arguments of transform_selection for a step."""
        return {"rotation_xyzw": offset} if len(offset) == 4 else {"translation": [a + b for a, b in zip(self.start, offset)]}

    def step(self, offset, **args):
        self.e.call("transform_selection", dict(dict(self.edit(offset), end_edit=False), **args))
        self.e.call("wait_frames", {"frames": 2})

    def commit(self, offset, **args):
        self.step(offset, **dict(args, end_edit=True))
        self.e.settle()

    def cancel(self):
        self.e.call("cancel_component_edit")
        self.e.settle()


def changed_by_copy(before, after):
    """{copy: attributes whose bytes differ}, without the copies that agree."""
    changed = {copy: sorted({entry[1:] for entry in changed_gpu_values(before[copy], after[copy])}) for copy in before}
    return {copy: usages for copy, usages in changed.items() if usages}


def check_drag(e, label, node, mode, offsets, transform_mode="move", in_place=True, commit_only=(), **components):
    """Holds, commits, undoes, redoes and cancels one drag; returns the committed copies."""
    start, attributes, entries = e.gpu_copies(node), e.attributes(node), e.undo_entries()
    drag = Component_drag(e, node, mode, transform_mode, **components)
    for offset in offsets:
        drag.step(offset)
    held = e.gpu_copies(node)
    if in_place:
        changed = changed_by_copy(start, held)
        check_true(f"{label}: the held step changes the normals of every copy",
                   all(any(usage == "normal" for usage, _ in changed.get(copy, ())) for copy in held), str(changed))
    drag.commit(offsets[-1])
    committed, committed_attributes = e.gpu_copies(node), e.attributes(node)
    differs = {copy: [usage for usage in usages if usage[0] not in commit_only] for copy, usages in changed_by_copy(held, committed).items()}
    differs = {copy: usages for copy, usages in differs.items() if usages}
    check_true(f"{label}: held bytes equal committed bytes (fill, solid wireframe, edge lines)", not differs, str(differs))
    check_true(f"{label}: one undo entry", len(e.undo_entries()) == len(entries) + 1)
    e.undo()
    check_true(f"{label}: undo restores bytes and attributes", not changed_by_copy(start, e.gpu_copies(node)) and (e.attributes(node) == attributes))
    e.redo()
    check_true(f"{label}: redo reapplies them", not changed_by_copy(committed, e.gpu_copies(node)) and (e.attributes(node) == committed_attributes))
    e.undo()
    drag = Component_drag(e, node, mode, transform_mode, **components)
    drag.step(offsets[0])
    drag.cancel()
    check_true(f"{label}: cancel restores bytes and attributes", not changed_by_copy(start, e.gpu_copies(node)) and (e.attributes(node) == attributes))
    check_true(f"{label}: cancel adds no undo entry", e.undo_entries() == entries)
    e.redo()
    return committed


MOVE       = [0.3, 0.45, 0.2]
MOVE_STEPS = [[-0.6, 0.1, 0.7], [0.0, 0.0, 0.0], MOVE]  # away, back to the start, to the end: a step must not build on another


def move_box(e):
    print("\n[move] box: hard edges, tangents, undo, cancel")
    view = Mesh_view(e, BOX)
    committed = check_drag(e, "box vertex", BOX, "vertex", MOVE_STEPS, vertices=[7])["vertex"]
    check_true("box vertex: every corner has its facet's normal", view.flat_error(committed) < 0.01, f"{view.flat_error(committed):.4f} degrees")
    normals = {}
    for corner, vertex in view.corner_vertex.items():
        normals.setdefault(vertex, []).append(gpu_vertex(committed, "normal", corner))
    closest = min(angle(a, b) for corners in normals.values() for i, a in enumerate(corners) for b in corners[:i])
    check_true("box vertex: hard edges stay split", closest > 20.0, f"closest two corners of a vertex {closest:.1f} degrees")
    check_true("box vertex: tangents square to the normals", view.tangent_error(committed) < 1e-5, f"{view.tangent_error(committed):.1e}")
    e.undo()

    print("\n[move] box: a tilted normal keeps its angle")
    corner = next(c for c, v in view.corner_vertex.items() if v == 7)
    flat = view.facet_normals(e.gpu(BOX))[view.corner_facet[corner]]
    e.set_frames(BOX, corners=[corner], normal=normalized([n + t for n, t in zip(flat, (0.31, 0.23, 0.17))]))

    def tilt(streams):
        return angle(gpu_vertex(streams, "normal", corner), view.facet_normals(streams)[view.corner_facet[corner]])

    before = tilt(e.gpu(BOX))
    committed = check_drag(e, "tilted corner", BOX, "vertex", MOVE_STEPS, vertices=[7])["vertex"]
    check_true("tilted corner: same angle to the surface", (before > 5.0) and (abs(tilt(committed) - before) < 0.01), f"{before:.3f} -> {tilt(committed):.3f} degrees")
    check_true("tilted corner: tangents square to the normals", view.tangent_error(committed) < 1e-5, f"{view.tangent_error(committed):.1e}")
    e.undo()
    e.undo()


def quaternion(axis, degrees):
    half = math.radians(degrees) / 2.0
    return [math.sin(half) * a for a in axis] + [math.cos(half)]


def rotated(q, v):
    x, y, z, w = q
    t = [2.0 * c for c in (y * v[2] - z * v[1], z * v[0] - x * v[2], x * v[1] - y * v[0])]
    return [v[0] + w * t[0] + y * t[2] - z * t[1], v[1] + w * t[1] + z * t[0] - x * t[2], v[2] + w * t[2] + x * t[1] - y * t[0]]


def move_face_turn(e):
    print("\n[move] box: a face turned about its normal")
    view = Mesh_view(e, BOX)
    before = e.gpu(BOX)
    facet, axis = 2, view.facet_normals(before)[2]
    corners = [c for c, f in view.corner_facet.items() if f == facet]
    committed = check_drag(e, "face turn", BOX, "face", [quaternion(axis, 80.0), quaternion(axis, 0.0), quaternion(axis, 45.0)], facets=[facet])["vertex"]
    turn = quaternion(axis, 45.0)
    for usage in ("normal", "tangent"):
        largest = max(angle(gpu_vertex(committed, usage, c)[:3], rotated(turn, gpu_vertex(before, usage, c)[:3])) for c in corners)
        check_true(f"face turn: the {usage}s of the face turn 45 degrees with it", largest < 0.01, f"off by {largest:.4f} degrees")
    e.undo()


def move_shared(e):
    print("\n[move] two instances of one Geometry, different vertices of one face")
    mode = e.call("set_transform_mode", {"mode": "move", "geometry_edit_mode": "shared"})
    check_true("shared: edit mode set", mode["geometry_edit_mode"] == "shared", str(mode))
    try:
        for node, normals in ((SPHERE, "point"), (SHARED, "corner")):
            twin = TWIN if node == SPHERE else SHARED_TWIN
            view = Mesh_view(e, node)
            ring = next(f["vertices"] for f in view.facets if len(f["vertices"]) == 4)
            start = {n: (e.gpu_copies(n), e.attributes(n), e.positions(n)) for n in (node, twin)}
            entries = e.undo_entries()

            def is_state(state):
                return all(not changed_by_copy(state[n][0], e.gpu_copies(n)) and (state[n][1] == e.attributes(n)) and (state[n][2] == e.positions(n))
                           for n in (node, twin))

            def hold():
                e.scene_call("select_mesh_components", {"node_name": twin, "mode": "vertex", "vertices": ring[2:]})
                # One anchor for both: the second selection extends the first.
                drag = Component_drag(e, node, "vertex", vertices=ring[:2], extend=True)
                drag.step([-0.2, 0.1, 0.3])
                drag.step(MOVE)
                return drag

            drag = hold()
            held = {n: (e.gpu_copies(n), e.attributes(n), e.positions(n)) for n in (node, twin)}
            moved = sorted(v for v, p in held[node][2].items() if p != start[node][2][v])
            check_true(f"shared {normals} normals: both selections move the one Geometry",
                       (moved == sorted(ring)) and (held[node][2] == held[twin][2]), str(moved))
            check_true(f"shared {normals} normals: smooth from all moved vertices", view.smooth_error(held[node][0]["vertex"]) < 0.05,
                       f"{view.smooth_error(held[node][0]['vertex']):.4f} degrees")
            drag.commit(MOVE)
            check_true(f"shared {normals} normals: held equals committed, both instances", is_state(held),
                       str({n: changed_by_copy(held[n][0], e.gpu_copies(n)) for n in (node, twin)}))
            check_true(f"shared {normals} normals: one undo entry", len(e.undo_entries()) == len(entries) + 1)
            e.undo()
            check_true(f"shared {normals} normals: undo restores both", is_state(start))
            e.redo()
            check_true(f"shared {normals} normals: redo reapplies both", is_state(held))
            e.undo()
            hold().cancel()
            check_true(f"shared {normals} normals: cancel restores both", is_state(start))
    finally:
        e.call("set_transform_mode", {"mode": "move", "geometry_edit_mode": "fork"})


def move_styles(e):
    print("\n[move] smooth, point_normals, polygon_normals")
    vertices = [10, 11, 12, 20]
    for node, style in ((SMOOTH, "corner_normals"), (SPHERE, "point_normals")):
        view = Mesh_view(e, node)
        check_true(f"{style} sphere: style", e.frames(node, corners=[0])["normal_style"] == style)
        before = view.smooth_error(e.gpu(node))
        committed = check_drag(e, f"{style} sphere", node, "vertex", MOVE_STEPS, vertices=vertices)["vertex"]
        check_true(f"{style} sphere: smooth normals before and after", (before < 0.05) and (view.smooth_error(committed) < 0.05),
                   f"{before:.4f} -> {view.smooth_error(committed):.4f} degrees")
        e.undo()
    view = Mesh_view(e, POLYGON)
    check_true("polygon_normals: style", e.frames(POLYGON, corners=[0])["normal_style"] == "polygon_normals")
    committed = check_drag(e, "polygon_normals", POLYGON, "vertex", MOVE_STEPS, vertices=[0])["vertex"]
    check_true("polygon_normals: every corner has its facet's normal", view.flat_error(committed) < 0.01, f"{view.flat_error(committed):.4f} degrees")
    e.undo()


def move_extrude_and_slide(e):
    print("\n[move] extrude, slide")
    # The walls get their texture at the commit (doc/editor/transform.md "Live vertex writes").
    check_drag(e, "box face extrude", BOX, "face", MOVE_STEPS, "extrude", in_place=False, commit_only=("tex_coord",), facets=[2])
    view = Mesh_view(e, BOX)
    check_true("box face extrude: flat walls and cap", view.flat_error(e.gpu(BOX)) < 0.01)
    e.undo()
    for node in (SMOOTH, SPHERE):
        check_drag(e, f"{node} face extrude", node, "face", MOVE_STEPS, "extrude_group_normal", in_place=False, facets=[12, 13])
        e.undo()
    check_drag(e, "box vertex slide", BOX, "vertex", [[0.2, 0.0, 0.0], [0.0, 0.3, 0.0]], "vertex_slide", commit_only=("tex_coord",), vertices=[7])
    e.undo()
    e.call("set_transform_mode", {"mode": "move"})


def move_queued(e):
    print("\n[move] edits queued in one frame")

    def position(node, vertex, value):
        return "set_mesh_attribute_values", {"node_name": node, "attribute": "position", "elements": [vertex], "values": [value]}

    def frame(node, corner, normal):
        return "set_mesh_corner_frames", {"node_name": node, "corners": [corner], "normal": normal}

    far_corner = max(e.positions(BOX, [7]).values())
    a, b = position(BOX, 7, [x + y for x, y in zip(far_corner, MOVE)]), position(BOX, 5, [0.9, -0.8, 0.7])
    cases = [
        ("two positions", BOX, (a, b)),
        ("position, then frame", BOX, (a, frame(BOX, 0, [0.3, 0.4, 1.0]))),
        ("frame, then position", BOX, (frame(BOX, 0, [0.3, 0.4, 1.0]), a)),
        ("frame that changes the style, then position", SPHERE, (frame(SPHERE, 40, [0.0, 0.0, 1.0]), position(SPHERE, 10, [0.4, 1.3, 0.2]))),
    ]
    for label, node, edits in cases:
        start, attributes, positions = e.gpu_copies(node), e.attributes(node), e.positions(node)
        for tool, args in edits:
            e.scene_call(tool, args)
            e.settle()
        expected, expected_attributes, expected_positions = e.gpu_copies(node), e.attributes(node), e.positions(node)
        e.undo()
        e.undo()
        e.call("batch", {"entries": "each", "calls": [{"tool": tool, "arguments": dict(args, scene_name=e.scene)} for tool, args in edits]})
        e.settle()

        def is_expected():
            return not changed_by_copy(expected, e.gpu_copies(node)) and (e.attributes(node) == expected_attributes) and (e.positions(node) == expected_positions)

        check_true(f"{label}: queued together equals one after the other", is_expected(), str(changed_by_copy(expected, e.gpu_copies(node))))
        e.undo()
        e.undo()
        check_true(f"{label}: two undos restore the start",
                   not changed_by_copy(start, e.gpu_copies(node)) and (e.attributes(node) == attributes) and (e.positions(node) == positions))
        e.redo()
        e.redo()
        check_true(f"{label}: two redos reapply both", is_expected())
        e.undo()
        e.undo()


def make_smooth(e):
    """SPHERE stores the smooth normals on its vertices, SMOOTH on its corners."""
    view = Mesh_view(e, SPHERE)
    normals = view.smooth_normals(e.gpu(SPHERE))
    e.scene_call("set_mesh_attribute_values", {
        "node_name": SPHERE, "attribute": "vertex_normal", "elements": sorted(normals), "values": [normals[v] for v in sorted(normals)]
    })
    corners = sorted(view.corner_vertex)
    e.call("set_transform_mode", {"geometry_edit_mode": "shared"})  # SHARED keeps the Geometry of its twin
    for node in (SMOOTH, SHARED):
        e.set_frames(node, corners=corners, frames=[{"normal": normals[view.corner_vertex[c]]} for c in corners])
    e.call("set_transform_mode", {"geometry_edit_mode": "fork"})


def run_move(e):
    before = e.scene_names()
    e.call("create_scene")
    e.scene = e.wait_new_scene(before)
    ball = {"shape": "uv_sphere", "slice_count": 12, "stack_count": 8, "motion_mode": "none"}
    e.scene_call("create_shape", {"shape": "box", "name": BOX, "steps": [0, 0, 0], "motion_mode": "none"})
    e.scene_call("create_shape", dict(ball, name=SPHERE, add_brush=True, position=[3.0, 0.0, 0.0]))
    e.scene_call("create_shape", dict(ball, name=SHARED, add_brush=True, position=[3.0, 0.0, 4.0]))
    e.settle()
    e.scene_call("place_brush", {"brush_name": SPHERE, "name": TWIN, "position": [6.0, 0.0, 4.0]})
    e.scene_call("place_brush", {"brush_name": SHARED, "name": SHARED_TWIN, "position": [9.0, 0.0, 4.0]})
    e.scene_call("create_shape", dict(ball, name=SMOOTH, position=[6.0, 0.0, 0.0]))
    e.scene_call("place_brush", {"brush_name": "dodecahedron", "name": POLYGON, "position": [9.0, 0.0, 0.0], "motion_mode": "none"})
    e.settle()
    make_smooth(e)
    move_box(e)
    move_face_turn(e)
    move_styles(e)
    move_extrude_and_slide(e)
    # A position edit names the Geometry the mesh has when it is queued, so a fork made before it runs refuses it.
    e.call("set_transform_mode", {"geometry_edit_mode": "shared"})
    move_queued(e)
    move_shared(e)


def read_curvature(path):
    """The covered pixels of a linear Normal Curvature image: {(x, y): t}, where t = red - blue (NaN: no surface)."""
    with open(path, "rb") as handle:
        magic, size, scale, data = handle.read().split(b"\n", 3)
    if (magic != b"PF") or (float(scale) >= 0.0):
        raise RuntimeError(f"{path} is not a little-endian RGB PFM")
    width, height = (int(value) for value in size.split())
    floats = array.array("f", data[:width * height * 12])
    if sys.byteorder == "big":
        floats.byteswap()
    return {(i % width, i // width): floats[3 * i] - floats[(3 * i) + 2]
            for i in range(width * height) if not math.isnan(floats[3 * i])}


def disc_values(pixels):
    """The values inside DISC_FRACTION of the radius of the disc the pixels cover."""
    xs, ys = [x for x, _ in pixels], [y for _, y in pixels]
    center_x, center_y = (min(xs) + max(xs)) / 2.0, (min(ys) + max(ys)) / 2.0
    radius = DISC_FRACTION * (max(xs) - min(xs) + 1) / 2.0
    return [t for (x, y), t in pixels.items() if math.hypot(x - center_x, y - center_y) <= radius]


class Curvature_images:
    def __init__(self, editor):
        self.e = editor

    def render(self, name, center, offset, output="linear", **options):
        """Renders toward center from center + offset; returns the file path."""
        path = os.path.abspath(os.path.join(OUTPUT, f"curvature_{name}.{'png' if output == 'png' else 'pfm'}"))
        self.e.call("render_scene_image", dict({
            "scene": self.e.scene, "width": IMAGE_SIZE, "height": IMAGE_SIZE, "output": output, "path": path,
            "shader_debug": NORMAL_CURVATURE, "msaa_samples": 0,
            "camera": {"eye": [c + o for c, o in zip(center, offset)], "target": center, "fov_y_degrees": 35.0}
        }, **options))
        return path

    def pixels(self, name, center, offset, **options):
        return read_curvature(self.render(name, center, offset, **options))

    def check_sphere(self, label, name, center, offset, expected, **options):
        """The median over the disc is within 5 % of expected; prints the 5th and 95th percentiles."""
        values = sorted(disc_values(self.pixels(name, center, offset, **options)))
        median, count = statistics.median(values), len(values)
        spread = f"median {median:.4f}, 5..95 % {values[count // 20]:.4f}..{values[(count * 19) // 20]:.4f}, {count} pixels"
        check_true(f"{label}: t = {expected}", (count > 1000) and (abs(median - expected) <= 0.05 * abs(expected)), spread)
        return median


def run_curvature(e):
    before = e.scene_names()
    e.call("create_scene")
    e.scene = e.wait_new_scene(before)
    ball    = {"shape": "uv_sphere", "radius": 2.0, "slice_count": 64, "stack_count": 32, "motion_mode": "none"}
    centers = {
        "ball":   [0.0, 0.0, 0.0],
        "scaled": [30.0, 0.0, 0.0],
        "inward": [60.0, 0.0, 0.0],
        "plane":  [90.0, 0.0, 0.0],
        "box":    [120.0, 0.0, 0.0],
        "remote": [20000.0, 0.0, 0.0],
        "two":    [150.0, 0.0, 0.0],
    }
    e.scene_call("create_material", {"name": "nc_double_sided", "double_sided": True})
    e.settle()
    for name in ("ball", "scaled", "inward", "remote"):
        e.scene_call("create_shape", dict(ball, name=f"nc_{name}", position=centers[name]))
    e.scene_call("create_shape", dict(ball, name="nc_two", position=centers["two"], material_name="nc_double_sided"))
    e.scene_call("create_shape", {"shape": "rectangle", "width": 6.0, "height": 6.0, "name": "nc_plane", "position": centers["plane"], "motion_mode": "none"})
    e.scene_call("create_shape", {"shape": "box", "size": [3.0, 3.0, 3.0], "name": "nc_box", "position": centers["box"], "motion_mode": "none"})
    e.settle()
    e.scene_call("set_node_transform", {"node_name": "nc_scaled", "scale": [2.0, 2.0, 2.0]})
    e.scene_call("select_mesh_components", {
        "node_name": "nc_inward", "mode": "face", "facets": list(range(e.counts("nc_inward")["facets"]))
    })
    e.call("flip_mesh_facets")
    e.settle()
    e.call("set_mesh_component_mode", {"mode": "object"})
    images  = Curvature_images(e)
    front   = [0.0, 0.0, 9.0]
    oblique = [3.0, 4.0, 7.5]

    print("\n[curvature] value, scale, distance")
    ball_path = images.render("ball", centers["ball"], front)
    images.check_sphere("radius 2 at range 1", "ball", centers["ball"], front, 0.5)
    images.check_sphere("oblique view", "oblique", centers["ball"], oblique, 0.5)
    images.check_sphere("twice the camera distance", "distant", centers["ball"], [0.0, 0.0, 18.0], 0.5)
    images.check_sphere("scaled by 2", "scaled", centers["scaled"], [0.0, 0.0, 18.0], 0.25)
    images.check_sphere("20 km from the origin", "remote", centers["remote"], front, 0.5)
    images.check_sphere("4 MSAA samples", "msaa", centers["ball"], front, 0.5, msaa_samples=4)
    images.check_sphere("faces turned inward (concave)", "inward", centers["inward"], front, -0.5)
    inside = list(images.pixels("back_faces", centers["two"], [0.0, 0.0, 0.5]).values())
    check_true("back faces of a double-sided material keep the sign of the stored normal",
               (len(inside) == IMAGE_SIZE * IMAGE_SIZE) and (abs(statistics.median(inside) - 0.5) <= 0.025), f"median {statistics.median(inside):.4f}")
    for name in ("plane", "box"):
        values = images.pixels(name, centers[name], oblique).values()
        largest = max(abs(t) for t in values)
        check_true(f"{name}: 0 at every covered pixel, edges included", (len(values) > 1000) and (largest <= FLAT_TOLERANCE), f"largest {largest:.2e}")

    print("\n[curvature] range")
    images.check_sphere("range 2", "range_2", centers["ball"], front, 0.25, shader_debug_range=2.0)
    clamped = disc_values(images.pixels("range_low", centers["ball"], front, shader_debug_range=0.25))
    check_true("range 0.25: clamped to 1", min(clamped) == 1.0, f"smallest {min(clamped):.4f}")

    def refused(tool, args, value):
        try:
            e.call(tool, dict(args, shader_debug=NORMAL_CURVATURE, shader_debug_range=value))
        except RuntimeError as error:
            return "shader_debug_range" in str(error)
        return False

    camera = {"scene": e.scene, "width": 16, "height": 16, "camera": {"eye": front, "target": centers["ball"]}}
    for value in (0.0, -1.0, 1e39, "1"):
        check_true(f"range {value!r}: refused by both tools", refused("render_scene_image", camera, value) and refused("push_shader_debug", {}, value))
    start = e.call("push_shader_debug", {"shader_debug": NORMAL_CURVATURE})["views"]
    kept  = [view["shader_debug_range"] for view in start]
    e.call("push_shader_debug", {"shader_debug": NORMAL_CURVATURE, "shader_debug_range": 4.0})
    held  = e.call("push_shader_debug", {"shader_debug": NORMAL_CURVATURE})["views"]
    check_true("a viewport holds the pushed range", bool(held) and all(view["shader_debug_range"] == 4.0 for view in held), str(held))
    e.call("pop_shader_debug")
    e.call("pop_shader_debug")
    after = e.call("push_shader_debug", {"shader_debug": NORMAL_CURVATURE})["views"]
    check_true("pop restores the range", [view["shader_debug_range"] for view in after] == kept, str(after))
    e.call("pop_shader_debug")
    e.call("pop_shader_debug")

    print("\n[curvature] normal edit")

    def file_bytes(path):
        with open(path, "rb") as handle:
            return handle.read()

    original = file_bytes(ball_path)
    facets   = list(range(e.counts("nc_ball")["facets"]))
    e.set_frames("nc_ball", facets=facets, normal=[0.0, 0.0, 1.0])
    flat = images.pixels("edited", centers["ball"], front).values()
    check_true("one normal for every corner reads 0", max(abs(t) for t in flat) <= FLAT_TOLERANCE, f"largest {max(abs(t) for t in flat):.2e}")
    e.undo()
    check_true("undo restores the image exactly", file_bytes(images.render("undone", centers["ball"], front)) == original)


class Topology:
    """The corners, points, edges and faces of a node's mesh, and what a selection of one kind stands for in the others
    (doc/editor/mesh_component_selection.md "Flush and mode conversion")."""

    KINDS = {"vertex": "vertices", "corner": "corners", "edge": "edges", "face": "facets"}

    def __init__(self, editor, node):
        self.facets = [(f["corners"], f["vertices"]) for f in editor.scene_call("get_mesh_attribute_values", {
            "node_name": node, "domain": "facet", "indices": list(range(editor.counts(node)["facets"])), "attributes": ["none"]
        })["elements"]]
        self.corner_vertex = {c: v for corners, vertices in self.facets for c, v in zip(corners, vertices)}
        self.corner_facet  = {c: f for f, (corners, _) in enumerate(self.facets) for c in corners}
        self.edge_corners  = {}  # edge: the corners at its ends in its faces
        self.corner_edges  = {c: set() for c in self.corner_vertex}
        for corners, vertices in self.facets:
            for i, c in enumerate(corners):
                j    = (i + 1) % len(corners)
                edge = tuple(sorted((vertices[i], vertices[j])))
                self.edge_corners.setdefault(edge, set()).update((c, corners[j]))
                self.corner_edges[c].add(edge)
                self.corner_edges[corners[j]].add(edge)
        self.all = {"vertex": set(self.corner_vertex.values()), "corner": set(self.corner_vertex), "edge": set(self.edge_corners), "face": set(range(len(self.facets)))}

    def corners_of(self, mode, element):
        if mode == "corner":
            return {element}
        if mode == "vertex":
            return {c for c, v in self.corner_vertex.items() if v == element}
        return self.edge_corners[element] if mode == "edge" else set(self.facets[element][0])

    def named(self, mode, elements):
        return {c for element in elements for c in self.corners_of(mode, element)}

    def flushed(self, corners, mode):
        """A corner selection in another kind: every point it touches, the edges and faces it covers."""
        if mode == "vertex":
            return {self.corner_vertex[c] for c in corners}
        return {element for element in self.all[mode] if self.corners_of(mode, element) <= corners}

    def touched(self, corners, mode):
        return {element for element in self.all[mode] if self.corners_of(mode, element) & corners}

    def surrounded(self, mode, elements):
        """The corners that are part of no unselected element."""
        if mode == "edge":
            return {c for c, edges in self.corner_edges.items() if edges <= set(elements)}
        return self.named(mode, elements)


class Corner_view:
    """A box in front of the viewport camera, turned so that three faces show; clicks at points of its surface."""

    def __init__(self, editor, node):
        self.e, self.node = editor, node
        self.read_viewport()
        editor.call("set_window_visibility", {"title": self.viewport["title"], "visible": True, "focus": True})
        editor.call("wait_frames", {"frames": 3})
        self.read_viewport()
        m = self.viewport["camera_world_from_camera"]
        self.eye, self.axes = m[12:15], [normalized(m[0:3]), normalized(m[4:7]), normalized(m[8:11])]
        self.positions = editor.positions(node)
        self.place([-2.6 * a for a in self.axes[2]])

    def read_viewport(self):
        self.measured_viewport = self.e.call("get_viewports")["viewports"][0]
        self.toolbar_changes   = self.e.toolbar_changes

    @property
    def viewport(self):
        if self.toolbar_changes != self.e.toolbar_changes:
            self.e.call("wait_frames", {"frames": 2})
            self.read_viewport()
        return self.measured_viewport

    def place(self, offset):
        self.translation = [a + b for a, b in zip(self.eye, offset)]
        turn = multiplied(quaternion(self.axes[0], 32.0), quaternion(self.axes[1], 38.0))
        self.rotation = turn
        self.e.scene_call("set_node_transform", {"node_name": self.node, "translation": self.translation, "rotation_xyzw": turn})
        self.e.call("wait_frames", {"frames": 3})

    def world(self, local):
        return [a + b for a, b in zip(rotated(self.rotation, local), self.translation)]

    def window(self, local):
        """Window pixel of a point of the box."""
        return self.window_of(self.world(local))

    def window_of(self, point):
        """Window pixel of a point in the world."""
        d = [a - b for a, b in zip(point, self.eye)]
        x, y, z = (dot(d, axis) for axis in self.axes)
        view   = self.viewport
        height = view["height"] / (2.0 * math.tan(0.5 * view["camera_fov_y"]))
        return view["x"] + 0.5 * view["width"] + height * x / -z, view["y"] + 0.5 * view["height"] - height * y / -z

    def center(self, topology, facet):
        vertices = topology.facets[facet][1]
        return [sum(self.positions[v][axis] for v in vertices) / len(vertices) for axis in range(3)]

    def facing(self, topology, facet):
        """How much the face of a convex body about its origin looks at the eye; below 0 it is hidden."""
        center = self.center(topology, facet)
        normal = rotated(self.rotation, normalized(center))
        return dot(normal, normalized([a - b for a, b in zip(self.eye, self.world(center))]))

    def near_corner(self, topology, corner, amount=0.25):
        """The window pixel `amount` of the way from a corner's point to its face's center."""
        point, center = self.positions[topology.corner_vertex[corner]], self.center(topology, topology.corner_facet[corner])
        return self.window([a + amount * (b - a) for a, b in zip(point, center)])

    def mark_amount(self, topology, corner):
        """How far along near_corner() the corner's mark is drawn."""
        point = self.world(self.positions[topology.corner_vertex[corner]])
        return min(0.35, MARK_INSET * math.dist(self.eye, point) / math.dist(point, self.world(self.center(topology, topology.corner_facet[corner]))))

    def is_clear(self, pixel):
        """Whether a window pixel is inside the image and above the HUD, which is at the bottom."""
        view = self.viewport
        return (10.0 < pixel[0] - view["x"] < view["width"] - 10.0) and (10.0 < pixel[1] - view["y"] < view["height"] - 120.0)

    def pixels(self, size):
        """The pixels of a length given as a fraction of the distance to the eye."""
        return size * self.viewport["height"] / (2.0 * math.tan(0.5 * self.viewport["camera_fov_y"]))

    def leave(self):
        """Moves the pointer to a corner of the view, off every mesh."""
        self.e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": self.viewport["x"] + 20, "y": self.viewport["y"] + self.viewport["height"] - 20, "frame": 0}]})
        self.e.call("wait_frames", {"frames": 3})

    def shot(self, name):
        path = os.path.abspath(os.path.join(OUTPUT, f"{name}.png"))
        self.e.call("wait_frames", {"frames": 3})
        self.e.call("capture_screenshot", {"path": path})
        with Image.open(path) as image:
            return image.convert("RGB")

    def click(self, pixel, *modifiers):
        self.e.call("mouse_click", {"x": pixel[0], "y": pixel[1], "modifiers": list(modifiers)})
        self.e.call("wait_frames", {"frames": 2})


def multiplied(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return [aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx, aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz]


CORNER_BOX  = "nm_box"
CORNER_OPEN = "nm_open"  # a box without one face: a boundary
SPREADSHEET = "Geometry Spreadsheet"


def selection_of(e, node):
    """{kind: set} of the node's live entry, "named" the corners the selection names, and the mode."""
    selection = e.call("get_mesh_component_selection")
    entry = next((x for x in selection["entries"] if x["live"] and (x["node_name"] == node)), {})
    result = {mode: {tuple(x) if mode == "edge" else x for x in entry.get(kind, [])} for mode, kind in Topology.KINDS.items()}
    return dict(result, named=set(entry.get("selected_corners", [])), mode=selection["mode"])


def select(e, node, mode, elements, **args):
    e.scene_call("select_mesh_components", dict({"node_name": node, "mode": mode, Topology.KINDS[mode]: [list(x) if mode == "edge" else x for x in sorted(elements)]}, **args))


def corner_toolbar(e, view):
    print("\n[corner] mode buttons")
    window = view.viewport["title"]
    labels = {"Object": "object", "Point": "vertex", "Corner": "corner", "Edge": "edge", "Face": "face", "Bone": "bone"}

    def colors(name):
        """Per button, the background pixel just inside its left edge."""
        path   = os.path.join(OUTPUT, f"toolbar_{name}.png")
        view.e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": view.viewport["x"] + 5, "y": view.viewport["y"] + view.viewport["height"] - 5, "frame": 0}]})
        e.call("wait_frames", {"frames": 3})
        rects  = {}
        for label in labels:
            item = e.call("get_imgui_item_rect", {"window": window, "label": label})
            rects[label] = item.get("rect", item)
        e.call("capture_screenshot", {"path": path})
        with Image.open(path) as image:
            image = image.convert("RGB")
            return {label: image.getpixel((int(r["x"]) + 1, int(r["y"] + 0.5 * r["height"]))) for label, r in rects.items()}

    e.call("clear_mesh_component_selection")
    for label, mode in labels.items():
        e.call("imgui_click", {"window": window, "label": label})
        e.call("wait_frames", {"frames": 2})
        shown = e.call("get_mesh_component_selection")["mode"]
        check_true(f"button {label} switches the mode", shown == mode, shown)
        pixels = colors(mode)
        others = {color for other, color in pixels.items() if other != label}
        check_true(f"button {label} alone is highlighted", (len(others) == 1) and (pixels[label] not in others), str(pixels))
    items = e.call("get_imgui_items", {"window": window, "limit": 500})["items"]
    check_true("the mode combo is gone", not any("mesh_component_mode" in (item.get("label") or "") for item in items))
    select(e, CORNER_BOX, "vertex", [0])
    e.call("imgui_click", {"window": window, "label": "Face", "modifiers": IMGUI_CTRL})
    e.call("wait_frames", {"frames": 2})
    check_true("Ctrl+click on Face expands to the 3 faces of the point", len(selection_of(e, CORNER_BOX)["face"]) == 3)


def corner_clicks(e, view, box):
    print("\n[corner] picking")
    visible = [f for f in range(len(box.facets)) if view.facing(box, f) > 0.2]
    vertex  = next(v for v in box.all["vertex"] if all(v in box.facets[f][1] for f in visible))
    a, b, c = (next(corner for corner in box.facets[f][0] if box.corner_vertex[corner] == vertex) for f in visible)
    e.call("set_mesh_component_mode", {"mode": "corner"})
    e.call("clear_mesh_component_selection")

    def at(corner):
        return view.near_corner(box, corner, 0.5)  # outside the rings of the gizmo on the point

    def corners():
        return selection_of(e, CORNER_BOX)["corner"]

    view.click(at(a))
    first = corners()
    view.click(at(b))
    second = corners()
    check_true("clicks on two faces beside one point pick that point's two corners", (first == {a}) and (second == {b}) and (a != b), f"point {vertex}: {first} {second}, expected {a} {b}")
    view.click(at(c), "ctrl")
    check_true("Ctrl+click adds", corners() == {b, c}, str(corners()))
    view.click(at(a), "shift")
    check_true("Shift+click adds", corners() == {a, b, c}, str(corners()))
    view.click(at(b), "ctrl")
    check_true("Ctrl+click on a selected corner removes it", corners() == {a, c}, str(corners()))
    view.click(at(b))
    check_true("a plain click replaces", corners() == {b}, str(corners()))
    return a, b, c


def corner_images(e, view, box):
    """corner_mode.png and point_mode.png of OUTPUT: one point's three corners against its point, and another corner."""
    shown = view_corner(view, box)
    other = next(c for c in box.facets[box.corner_facet[shown]][0] if c != shown)
    away  = (view.viewport["x"] + 20, view.viewport["y"] + view.viewport["height"] - 20)
    images = {}
    set_vectors(e, normals=False)  # they start in the marks
    for name, mode, elements in (("none", "corner", set()), ("corner_mode", "corner", {shown, other}), ("point_mode", "vertex", {box.corner_vertex[shown], box.corner_vertex[other]})):
        select(e, CORNER_BOX, mode, elements)
        e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": away[0], "y": away[1], "frame": 0}]})
        e.call("wait_frames", {"frames": 3})
        path = os.path.join(OUTPUT, f"{name}.png")
        e.call("capture_screenshot", {"path": path})
        with Image.open(path) as image:
            images[name] = image.convert("RGB")
    marks = [view.near_corner(box, c, view.mark_amount(box, c)) for c in sorted(box.named("vertex", [box.corner_vertex[shown]]))]
    colors = [images["corner_mode"].getpixel((int(x), int(y))) for x, y in marks]
    check_true("a point's three corners are three marks, the selected one in another color",
               (len(set(colors)) == 2) and (sum(colors[0] == color for color in colors) in (1, 2)), str(colors))
    set_vectors(e, normals=True)


def corner_conversions(e, node, topology):
    print(f"\n[corner] conversions on {node}")
    facet   = len(topology.facets) - 1
    corner  = topology.facets[facet][0][0]
    shared  = [c for c in topology.corner_vertex if topology.corner_vertex[c] == topology.corner_vertex[corner]]
    samples = {
        "vertex": [{topology.corner_vertex[corner]}, set(topology.facets[facet][1])],
        "edge":   [{edge} for edge in sorted(topology.edge_corners, key=lambda x: len(topology.edge_corners[x]))[::len(topology.edge_corners) - 1]]
                  + [topology.touched(set(topology.facets[facet][0]), "edge")],
        "face":   [{facet}, topology.all["face"] - {0}],
        "corner": [{corner}, set(shared), set(topology.facets[facet][0]), topology.edge_corners[min(topology.corner_edges[corner])],
                   topology.all["corner"] - {corner}, set(topology.all["corner"])]
    }
    for mode in ("vertex", "edge", "face"):
        for elements in samples[mode]:
            expected = topology.named(mode, elements)
            select(e, node, mode, elements)
            start = selection_of(e, node)
            e.call("set_mesh_component_mode", {"mode": "corner"})
            flush = selection_of(e, node)
            select(e, node, mode, elements)
            e.call("set_mesh_component_mode", {"mode": "corner", "conversion": "expand"})
            expand = selection_of(e, node)["corner"]
            check_true(f"{mode} {len(elements)} -> corner: named, flush, expand",
                       (start["named"] == expected) and (start["corner"] == expected) and (flush["corner"] == expected) and (flush["named"] == expected)
                       and (expand == topology.surrounded(mode, elements)), f"{len(expected)} corners, expand {len(expand)}")
    for corners in samples["corner"]:
        select(e, node, "corner", corners)
        start = selection_of(e, node)
        wrong = [kind for kind in ("vertex", "edge", "face") if start[kind] != topology.flushed(corners, kind)]
        for mode in ("vertex", "edge", "face"):
            select(e, node, "corner", corners)
            e.call("set_mesh_component_mode", {"mode": mode})
            if selection_of(e, node)[mode] != topology.flushed(corners, mode):
                wrong.append(f"{mode} flush")
            select(e, node, "corner", corners)
            e.call("set_mesh_component_mode", {"mode": mode, "conversion": "expand"})
            if selection_of(e, node)[mode] != topology.touched(corners, mode):
                wrong.append(f"{mode} expand")
        check_true(f"corner {len(corners)} -> vertex, edge, face: flush, expand", (start["named"] == corners) and not wrong, str(wrong))


def corner_commands(e, view, box, open_box):
    print("\n[corner] select all, none, invert, linked, grow, loop, box")
    corner = box.facets[2][0][1]
    select(e, CORNER_BOX, "corner", [corner])
    e.call("invert_mesh_selection")
    check_true("invert", selection_of(e, CORNER_BOX)["corner"] == box.all["corner"] - {corner})
    e.call("invert_mesh_selection")
    e.call("grow_mesh_selection")
    grown = selection_of(e, CORNER_BOX)["corner"]
    corners, i = box.facets[2][0], 1
    expected = {corners[i - 1], corner, corners[(i + 1) % len(corners)]} | box.named("vertex", [box.corner_vertex[corner]])
    check_true("grow: the corners beside it and at its point", grown == expected, f"{len(grown)}")
    e.call("shrink_mesh_selection")
    check_true("shrink: back to the corner", selection_of(e, CORNER_BOX)["corner"] == {corner})
    e.call("select_linked_mesh_components", {"from_selection": True})
    check_true("linked: every corner", selection_of(e, CORNER_BOX)["corner"] == box.all["corner"])
    e.scene_call("select_all_mesh_components", {"node_name": CORNER_OPEN})
    check_true("select all", selection_of(e, CORNER_OPEN)["corner"] == open_box.all["corner"])
    view.click(view.near_corner(box, view_corner(view, box)))
    e.call("key_press", {"key": "a", "modifiers": ["menu"]})
    check_true("Alt+A selects none", not selection_of(e, CORNER_BOX)["corner"])
    edge = min(box.edge_corners)
    check_refused("loop select in corner mode", lambda: e.scene_call("select_mesh_loop", {"node_name": CORNER_BOX, "edge": list(edge), "kind": "edge_ring"}), "edge or face mode")

    def box_select(center, size, **args):
        x, y = center[0] - view.viewport["x"], center[1] - view.viewport["y"]
        e.call("debug_region_select", dict({"mode": "corner", "x": int(x - size), "y": int(y - size), "width": int(2 * size), "height": int(2 * size)}, **args))
        e.call("wait_frames", {"frames": 3})
        return selection_of(e, CORNER_BOX)["corner"]

    shown  = view_corner(view, box)
    vertex = box.corner_vertex[shown]
    pixel  = view.window(view.positions[vertex])
    whole  = box_select(pixel, 65)
    check_true("a box around a point selects its corners", whole == box.named("vertex", [vertex]), f"{whole}")
    mark = view.near_corner(box, shown, view.mark_amount(box, shown))
    alone = box_select(mark, 8)
    check_true("a box around one mark selects that corner", alone == {shown}, f"{alone}, expected {shown}")
    box_select(pixel, 65)
    rest = box_select(mark, 8, replace=False, subtract=True)
    check_true("a Ctrl box takes it away", rest == whole - {shown}, str(rest))


def view_corner(view, topology):
    """A corner of the point where the three shown faces meet."""
    visible = [f for f in range(len(topology.facets)) if view.facing(topology, f) > 0.2]
    vertex  = next(v for v in topology.all["vertex"] if all(v in topology.facets[f][1] for f in visible))
    return next(c for c in topology.facets[visible[0]][0] if topology.corner_vertex[c] == vertex)


def corner_spreadsheet(e, box):
    print("\n[corner] Geometry Spreadsheet")
    e.scene_call("select_items", {"paths": [CORNER_BOX]})
    e.call("set_window_visibility", {"title": SPREADSHEET, "visible": True, "focus": True})
    e.call("wait_frames", {"frames": 3})
    e.call("imgui_click", {"window": SPREADSHEET, "label": "Corner"})

    def selected_rows():
        e.call("wait_frames", {"frames": 3})
        return {row["element"] for row in e.call("get_geometry_spreadsheet", {"first_row": 0, "row_count": 24})["rows"] if row["selected"]}

    def click_row(element, *modifiers):
        item = e.call("get_imgui_item_rect", {"window": SPREADSHEET, "label": f"row {element}"})
        rect = item.get("rect", item)
        e.call("mouse_click", {"x": rect["x"] + 8.0, "y": rect["y"] + 0.5 * rect["height"], "modifiers": list(modifiers)})
        e.call("wait_frames", {"frames": 3})
        return selection_of(e, CORNER_BOX)

    select(e, CORNER_BOX, "corner", [1, 5])
    rows = selected_rows()
    check_true("a corner selection shows as rows", rows == {1, 5}, str(rows))
    select(e, CORNER_BOX, "face", [1])
    check_true("a face selection shows its corners", selected_rows() == set(box.facets[1][0]))
    clicked = click_row(2)
    check_true("a row click selects the corner in corner mode", (clicked["corner"] == {2}) and (clicked["named"] == {2}) and (clicked["mode"] == "corner"), str(clicked["corner"]))
    check_true("Ctrl adds, Shift adds the range", (click_row(4, *IMGUI_CTRL)["corner"] == {2, 4}) and (click_row(6, "shift")["corner"] == {2, 4, 5, 6}))
    e.call("set_window_visibility", {"title": SPREADSHEET, "visible": False})


def corner_declines(e, view, box):
    print("\n[corner] topology edits and gizmo moves change nothing")
    corner = view_corner(view, box)
    e.scene_call("select_items", {"paths": [CORNER_BOX]})
    select(e, CORNER_BOX, "corner", box.facets[box.corner_facet[corner]][0])
    e.settle()

    def state():
        return e.counts(CORNER_BOX), e.positions(CORNER_BOX), e.undo_entries(), selection_of(e, CORNER_BOX), \
            [node for node in e.scene_call("get_scene_nodes")["nodes"] if node["name"] == CORNER_BOX]

    before = state()
    edge   = list(min(box.edge_corners))
    named  = {"scene_name": e.scene, "node_name": CORNER_BOX}
    tools  = [
        ("delete_mesh_components", {}), ("dissolve_mesh_components", {}), ("dissolve_limited", {}), ("merge_mesh_vertices", {}),
        ("merge_mesh_by_distance", {"threshold": 10.0}), ("subdivide_mesh_edges", {}), ("slide_mesh_components", {"factor": 0.5}),
        ("loop_cut_mesh", dict(named, edge=edge)), ("knife_cut_mesh", dict(named, points=[{"edge": edge, "t": 0.5}, {"facet": 0}])),
        ("inset_mesh_faces", {}), ("bevel_mesh_edges", {}), ("split_mesh_components", {}), ("rip_mesh_vertices", {}), ("separate_mesh_selection", {}),
        ("fill_mesh_selection", {}), ("connect_mesh_vertices", {}), ("bridge_mesh_loops", {}), ("flip_mesh_facets", {}),
        ("recalculate_mesh_normals", {"side": "inside"}), ("smooth_mesh_vertices", {}), ("catmull_clark", {})
    ]
    accepted = []
    for tool, args in tools:
        try:
            if e.call(tool, args).get("queued", False):
                accepted.append(tool)
        except RuntimeError:
            pass
    e.settle()
    check_true(f"{len(tools)} topology tools", state() == before, f"replied queued: {accepted}")
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": view.near_corner(box, corner)[0], "y": view.near_corner(box, corner)[1], "frame": 0}]})
    e.call("wait_frames", {"frames": 3})
    for key, modifiers in (("delete", []), ("x", ["ctrl"]), ("m", []), ("y", []), ("v", []), ("p", []), ("j", []), ("g", []), ("i", []), ("k", []), ("r", ["ctrl"]), ("b", ["ctrl"])):
        e.call("key_press", {"key": key, "modifiers": modifiers})
    e.settle()
    check_true("the topology keys", state() == before)
    gizmo = e.call("get_transform_state")
    check_true("the gizmo rotates normals", gizmo["component_mode"] and (gizmo["transform_mode"] == "rotate_normals"), str(gizmo))
    for tool, args in [("set_transform_mode", {"mode": mode}) for mode in ("move", "extrude", "vertex_slide")] + \
                      [("transform_selection", {key: [0.5, 0.5, 0.5]}) for key in ("translation", "scale", "skew")]:
        check_refused(f"{tool} {list(args.values())[0]}", lambda: e.call(tool, args), "rotate_normals and rotate_frames")
        e.settle()
    check_true("nothing moves", state() == before)


def corner_edits(e, box):
    print("\n[corner] frame edit, vertex move, topology change")
    corners = {box.facets[0][0][0], box.facets[3][0][2]}
    select(e, CORNER_BOX, "corner", corners)
    before = e.all_frames(CORNER_BOX)["corners"]
    e.set_frames(CORNER_BOX, corners=sorted(selection_of(e, CORNER_BOX)["named"]), normal=[1.0, 2.0, 3.0])
    after = e.all_frames(CORNER_BOX)["corners"]
    check_true("a frame edit changes exactly the selected corners", {a["corner"] for a, b in zip(after, before) if a != b} == corners)
    check_true("the selection survives the frame edit", selection_of(e, CORNER_BOX)["corner"] == corners)
    e.scene_call("set_mesh_attribute_values", {"node_name": CORNER_BOX, "attribute": "position", "elements": [0], "value": [0.1, 0.2, 0.3]})
    e.settle()
    check_true("and a vertex move", selection_of(e, CORNER_BOX)["corner"] == corners)
    e.undo()
    e.undo()
    check_true("and their undo", (selection_of(e, CORNER_BOX)["corner"] == corners) and (e.all_frames(CORNER_BOX)["corners"] == before))
    e.call("set_mesh_component_mode", {"mode": "object"})  # corner mode declines it
    e.scene_call("catmull_clark", {"node_name": CORNER_BOX})
    e.settle()
    e.call("set_mesh_component_mode", {"mode": "corner"})
    cleared = selection_of(e, CORNER_BOX)
    check_true("a topology change clears it", (e.counts(CORNER_BOX)["facets"] == 24) and not cleared["corner"], f"{e.counts(CORNER_BOX)} {cleared['corner']}")
    e.undo()
    check_true("its undo brings it back", selection_of(e, CORNER_BOX)["corner"] == corners)


def run_corner(e):
    e.scene = e.scene_names()[0]  # the scene the first viewport shows
    for name in (CORNER_BOX, CORNER_OPEN):
        e.scene_call("create_shape", {"shape": "box", "name": name, "steps": [0, 0, 0], "motion_mode": "none"})
    e.settle()
    e.scene_call("set_node_transform", {"node_name": CORNER_OPEN, "translation": [0.0, 200.0, 0.0]})
    select(e, CORNER_OPEN, "face", [2])
    e.call("delete_mesh_components")
    e.settle()
    box, open_box = Topology(e, CORNER_BOX), Topology(e, CORNER_OPEN)
    check_true("the open box has a boundary", sorted(len(c) for c in open_box.edge_corners.values()) == [2] * 4 + [4] * 8)
    view = Corner_view(e, CORNER_BOX)
    corner_toolbar(e, view)
    corner_clicks(e, view, box)
    corner_images(e, view, box)
    corner_conversions(e, CORNER_BOX, box)
    corner_conversions(e, CORNER_OPEN, open_box)
    corner_commands(e, view, box, open_box)
    corner_spreadsheet(e, box)
    corner_declines(e, view, box)
    corner_edits(e, box)
    e.call("clear_mesh_component_selection")
    e.scene_call("set_node_transform", {"node_name": CORNER_BOX, "translation": [0.0, 210.0, 0.0]})  # out of the view of the next group
    e.call("set_mesh_component_mode", {"mode": "object"})


WELD_BOX    = "nw_box"
WELD_SPHERE = "nw_sphere"  # stores the smooth normals on its corners
WELD_BRUSH  = "nw_brush"   # as WELD_SPHERE, with a second instance
WELD_TWIN   = "nw_brush_twin"


def weld_state(e, node, **address):
    """({point: its groups of corners}, hard edges) as the viewport draws them."""
    state = e.scene_call("get_mesh_weld_state", dict({"node_name": node}, **address))
    return {p["vertex"]: sorted(sorted(g) for g in p["groups"]) for p in state["points"]}, {tuple(x) for x in state["hard_edges"]}


class Weld_mesh:
    """What the normals of a node's mesh say, read from the GPU bytes here."""

    def __init__(self, e, node):
        self.e, self.node, self.view, self.topology = e, node, Mesh_view(e, node), Topology(e, node)
        self.point_corners = {}
        for corner, vertex in sorted(self.view.corner_vertex.items()):
            self.point_corners.setdefault(vertex, []).append(corner)

    def normals(self, streams):
        return {c: gpu_vertex(streams, "normal", c) for c in self.view.corner_vertex}

    def smooth(self, flat, corners):
        """The normal of welded corners: the direction of the sum of their faces' unit normals."""
        return normalized([sum(flat[self.view.corner_facet[c]][axis] for c in corners) for axis in range(3)])

    def check_state(self, label, streams):
        """The groups and hard edges read over MCP against those of the normals."""
        normals = self.normals(streams)

        def groups(corners):
            result = []
            for c in corners:
                for group in result:
                    if angle(normals[group[0]], normals[c]) < 0.1:
                        group.append(c)
                        break
                else:
                    result.append([c])
            return sorted(result)

        def is_hard(edge):
            return any(len(groups([c for c in self.topology.edge_corners[edge] if self.view.corner_vertex[c] == end])) > 1 for end in edge)

        points, hard = weld_state(self.e, self.node)
        expected_points, expected_hard = {v: groups(c) for v, c in self.point_corners.items()}, {edge for edge in self.topology.edge_corners if is_hard(edge)}
        check_true(f"{label}: markers and hard edges follow the normals", (points == expected_points) and (hard == expected_hard),
                   f"{sum(len(g) for g in points.values())} markers on {len(points)} points, {len(hard)} hard edges")

    def edit(self, label, mode, elements, tool, groups, run=None):
        """Runs weld or unweld on a selection: each group of corners gets the smooth normal of its faces, no other corner changes."""
        e, node = self.e, self.node
        select(e, node, mode, elements)
        selection = selection_of(e, node)
        start, attributes, entries = e.gpu_copies(node), e.attributes(node), e.undo_entries()
        reply = run() if run else e.call(tool)
        e.settle()
        after, after_attributes = e.gpu_copies(node), e.attributes(node)
        flat      = self.view.facet_normals(start["vertex"])
        expected  = {c: self.smooth(flat, group) for group in groups for c in group}
        before_normals, normals = self.normals(start["vertex"]), self.normals(after["vertex"])
        largest   = max(angle(normals[c], n) for c, n in expected.items())
        untouched = all(normals[c] == before_normals[c] for c in normals if c not in expected)
        if not run:
            changed = sum(angle(before_normals[c], n) > 0.01 for c, n in expected.items())
            check_true(f"{label}: queued for the corners that change", reply["queued"] and (reply["changed_corners"] == changed) and (reply["changed_meshes"] == 1), str(reply))
        check_true(f"{label}: GPU normals, other corners untouched", (largest < 0.01) and untouched, f"{len(expected)} corners, off by {largest:.4f} degrees")
        check_true(f"{label}: tangents square to the normals", self.view.tangent_error(after["vertex"]) < 1e-5)
        # The edge line copy carries the points' smooth normals, which a frame edit leaves alone.
        check_true(f"{label}: the fill and the solid wireframe copy changed", set(changed_by_copy(start, after)) == {"vertex", "expanded_vertex"}, str(changed_by_copy(start, after)))
        name = "Weld Normals" if tool == "weld_mesh_normals" else "Unweld Normals"
        check_true(f"{label}: one undo entry, selection kept", (len(e.undo_entries()) == len(entries) + 1) and (name in e.undo_entries()[-1])
                   and (selection_of(e, node) == selection), str(e.undo_entries()[-1:]))
        self.check_state(label, after["vertex"])
        e.undo()
        check_true(f"{label}: undo restores bytes and attributes", not changed_by_copy(start, e.gpu_copies(node)) and (e.attributes(node) == attributes))
        self.check_state(f"{label}, undone", start["vertex"])
        e.redo()
        check_true(f"{label}: redo reapplies them", not changed_by_copy(after, e.gpu_copies(node)) and (e.attributes(node) == after_attributes))

    def unchanged(self, label, mode, elements, tool, text):
        """Nothing to change: no undo entry, and a reply that says why."""
        entries = self.e.undo_entries()
        select(self.e, self.node, mode, elements)
        reply = self.e.call(tool)
        self.e.settle()
        check_true(f"{label}: nothing queued, the reason named", (not reply["queued"]) and (text in reply["reason"]) and (self.e.undo_entries() == entries), str(reply))


def weld_box(e, box):
    print("\n[weld] box: every mode")
    t, start, entries = box.topology, e.gpu(WELD_BOX), len(e.undo_entries())
    edge = min(t.edge_corners)
    faces = {t.corner_facet[c] for c in t.edge_corners[edge]}
    sides = [[c for c in sorted(t.edge_corners[edge]) if t.corner_vertex[c] == end] for end in edge]
    corners = box.point_corners[0]
    cases = [("vertex", {0}, [corners]), ("corner", set(corners[:2]), [corners[:2]]), ("edge", {edge}, sides), ("face", faces, sides)]
    for mode, elements, groups in cases:
        box.edit(f"box {mode} weld", mode, elements, "weld_mesh_normals", groups)
        # A face apart from its neighbours changes the corners of the edge only: the others are separate already.
        box.edit(f"box {mode} unweld", mode, elements if mode != "face" else {min(faces)}, "unweld_mesh_normals", [[c] for group in groups for c in group])
        check_true(f"box {mode}: weld and unweld end where they started", all(angle(a, b) < 0.01 for a, b in zip(box.normals(start).values(), box.normals(e.gpu(WELD_BOX)).values())))
        e.undo()
        e.undo()
    box.unchanged("one corner alone", "corner", {corners[0]}, "weld_mesh_normals", "alone at their point")
    box.unchanged("a flat point", "vertex", {0}, "unweld_mesh_normals", "its own face")
    box.unchanged("a hard edge", "edge", {edge}, "unweld_mesh_normals", "nothing to change")
    box.unchanged("two faces apart", "face", {0}, "weld_mesh_normals", "nothing to change")
    check_true("box: nothing left behind", (gpu_bytes(e.gpu(WELD_BOX)) == gpu_bytes(start)) and (len(e.undo_entries()) == entries))


def equator(e, sphere):
    """The edges of the ring of the sphere's points that lie halfway between the poles, and which corners are above it."""
    p = e.positions(WELD_SPHERE)
    ring = {edge for edge in sphere.topology.edge_corners if all(abs(p[v][1]) < 1e-4 for v in edge)}
    above = {c for c, f in sphere.topology.corner_facet.items() if sum(p[v][1] for v in sphere.topology.facets[f][1]) > 0.0}
    return ring, above


def weld_sphere(e, sphere):
    print("\n[weld] smooth sphere: every mode")
    t, start, entries = sphere.topology, e.gpu(WELD_SPHERE), len(e.undo_entries())
    ring, above = equator(e, sphere)
    ring_points = sorted({v for edge in ring for v in edge})
    halves      = [[c for c in sphere.point_corners[v] if (c in above) == side] for v in ring_points for side in (True, False)]
    face        = next(f for f, (corners, vertices) in enumerate(t.facets) if (len(corners) == 4) and (set(vertices) & set(ring_points)))
    around      = [group for c in t.facets[face][0] for group in ([c], [x for x in sphere.point_corners[t.corner_vertex[c]] if x != c])]
    point       = sphere.point_corners[ring_points[0]]
    cases = [("vertex", {ring_points[0]}, [[c] for c in point]), ("corner", set(point[:2]), [[c] for c in point[:2]]), ("edge", ring, halves), ("face", {face}, around)]
    for mode, elements, groups in cases:
        sphere.edit(f"sphere {mode} unweld", mode, elements, "unweld_mesh_normals", groups)
        # Two corners welded to each other only are not back in their point; weld the point.
        whole = {t.corner_vertex[c] for group in groups for c in group}
        if mode in ("vertex", "edge"):
            sphere.edit(f"sphere {mode} weld", mode, elements, "weld_mesh_normals", [sphere.point_corners[v] for v in whole])
        else:
            sphere.edit(f"sphere {mode} weld", mode, set(point) if mode == "corner" else t.all["face"], "weld_mesh_normals", [sphere.point_corners[v] for v in whole])
        check_true(f"sphere {mode}: smooth again", sphere.view.smooth_error(e.gpu(WELD_SPHERE)) < 0.01, f"{sphere.view.smooth_error(e.gpu(WELD_SPHERE)):.4f} degrees")
        e.undo()
        e.undo()
    sphere.unchanged("one edge in a smooth surface", "edge", {min(ring)}, "unweld_mesh_normals", "select a chain")
    check_true("sphere: nothing left behind", (gpu_bytes(e.gpu(WELD_SPHERE)) == gpu_bytes(start)) and (len(e.undo_entries()) == entries))


def weld_moves(e, box, sphere):
    print("\n[weld] a vertex move keeps welded and hard edges")
    ring, _ = equator(e, sphere)
    for mesh, mode, elements, tool, vertices in (
        (box, "vertex", {0}, "weld_mesh_normals", [0, 3]), (sphere, "edge", ring, "unweld_mesh_normals", sorted(min(ring)))
    ):
        select(e, mesh.node, mode, elements)
        e.call(tool)
        e.settle()
        before = weld_state(e, mesh.node)
        start  = e.gpu(mesh.node)
        drag   = Component_drag(e, mesh.node, "vertex", vertices=vertices)
        drag.step([-0.1, 0.15, 0.1])
        drag.commit([0.12, 0.2, 0.05])
        moved  = e.gpu(mesh.node)
        flat, normals = mesh.view.facet_normals(moved), mesh.normals(moved)
        largest = max(angle(normals[c], mesh.smooth(flat, group)) for groups in before[0].values() for group in groups for c in group)
        check_true(f"{mesh.node} {mode}: the same welded corners and hard edges after the move", (weld_state(e, mesh.node) == before) and (gpu_bytes(moved) != gpu_bytes(start)),
                   f"{len(before[1])} hard edges")
        check_true(f"{mesh.node} {mode}: every group is smooth over its own faces", largest < 0.05, f"{largest:.4f} degrees")
        mesh.check_state(f"{mesh.node} {mode}, moved", moved)
        e.undo()
        e.undo()


def weld_instances(e):
    print("\n[weld] instances of a brush: Shared and Fork")
    mesh  = Weld_mesh(e, WELD_BRUSH)
    face  = {next(f for f, (corners, _) in enumerate(mesh.topology.facets) if len(corners) == 4)}
    start = {n: e.gpu_copies(n) for n in (WELD_BRUSH, WELD_TWIN)}
    entries = e.undo_entries()
    try:
        for edit_mode in ("shared", "fork"):
            e.call("set_transform_mode", {"geometry_edit_mode": edit_mode, "mode": "move"})
            select(e, WELD_BRUSH, "face", face)
            selection = selection_of(e, WELD_BRUSH)
            reply = e.call("unweld_mesh_normals")
            e.settle()
            after = {n: e.gpu_copies(n) for n in start}
            check_true(f"{edit_mode}: the edited instance changes", changed_by_copy(start[WELD_BRUSH], after[WELD_BRUSH]) != {}, str(reply))
            twin = changed_by_copy(after[WELD_BRUSH], after[WELD_TWIN]) if edit_mode == "shared" else changed_by_copy(start[WELD_TWIN], after[WELD_TWIN])
            check_true(f"{edit_mode}: the twin {'changes with it' if edit_mode == 'shared' else 'keeps its bytes'}", not twin, str(twin))
            hard = [len(weld_state(e, n)[1]) for n in (WELD_BRUSH, WELD_TWIN)]
            check_true(f"{edit_mode}: hard edges of both", hard == ([4, 4] if edit_mode == "shared" else [4, 0]), str(hard))
            check_true(f"{edit_mode}: one undo entry, selection kept", (len(e.undo_entries()) == len(entries) + 1) and (selection_of(e, WELD_BRUSH) == selection))
            e.undo()
            check_true(f"{edit_mode}: undo restores both", all(not changed_by_copy(start[n], e.gpu_copies(n)) for n in start) and (selection_of(e, WELD_BRUSH) == selection))
            e.redo()
            check_true(f"{edit_mode}: redo reapplies both", all(not changed_by_copy(after[n], e.gpu_copies(n)) for n in start) and (selection_of(e, WELD_BRUSH) == selection))
            e.undo()
        e.call("set_transform_mode", {"geometry_edit_mode": "shared", "mode": "move"})
        # Neighbour faces on two instances of one Geometry, and a second mesh: the faces count as one selection.
        edge  = next(x for x, c in sorted(mesh.topology.edge_corners.items()) if all(len(mesh.topology.facets[mesh.topology.corner_facet[y]][0]) == 4 for y in c))
        pair  = sorted({mesh.topology.corner_facet[c] for c in mesh.topology.edge_corners[edge]})
        select(e, WELD_BRUSH, "face", {pair[0]})
        select(e, WELD_TWIN, "face", {pair[1]}, extend=True)
        select(e, WELD_SPHERE, "face", {pair[0]}, extend=True)
        reply = e.call("unweld_mesh_normals")
        e.settle()
        check_true("three meshes, two geometries: one undo entry", (reply["changed_meshes"] == 2) and (len(e.undo_entries()) == len(entries) + 1), str(reply))
        check_true("the faces of both instances separate together", (edge not in weld_state(e, WELD_BRUSH)[1]) and (len(weld_state(e, WELD_TWIN)[1]) == 6) and (len(weld_state(e, WELD_SPHERE)[1]) == 4),
                   str([len(weld_state(e, n)[1]) for n in (WELD_BRUSH, WELD_TWIN, WELD_SPHERE)]))
        e.undo()
        check_true("its undo restores all", all(not changed_by_copy(start[n], e.gpu_copies(n)) for n in start) and not weld_state(e, WELD_SPHERE)[1])
    finally:
        e.call("set_transform_mode", {"mode": "move", "geometry_edit_mode": "fork"})


def weld_controls(e, view, box):
    print("\n[weld] toolbar, Operations window, command, declines")
    window  = view.viewport["title"]
    corners = box.point_corners[0]
    single  = [[c] for c in corners]
    unweld  = "Geometry.Normals.Unweld"

    def click(where, label):
        e.call("imgui_click", {"window": where, "label": label})
        e.call("wait_frames", {"frames": 2})

    def press():
        e.call("key_press", {"key": "u", "modifiers": ["ctrl", "shift"]})
        e.call("wait_frames", {"frames": 2})

    e.call("set_command_bindings", {"command": unweld, "bindings": ["key:ctrl+shift+u"]})
    e.call("wait_frames", {"frames": 2})
    try:
        box.edit("toolbar button Weld", "corner", set(corners), "weld_mesh_normals", [corners], lambda: click(window, "Weld"))
        box.edit(f"command {unweld}", "vertex", {0}, "unweld_mesh_normals", single, press)
        e.undo()
        e.call("set_window_visibility", {"title": "Operations", "visible": True, "focus": True})
        e.call("wait_frames", {"frames": 3})
        e.call("imgui_scroll_to_item", {"window": "Operations", "label": "Unweld Normals"})
        e.call("wait_frames", {"frames": 3})
        box.edit("Operations button Unweld Normals", "vertex", {0}, "unweld_mesh_normals", single, lambda: click("Operations", "Unweld Normals"))
        e.undo()
        e.undo()
        entries = e.undo_entries()
        e.call("clear_mesh_component_selection")
        for run in (lambda: click(window, "Weld"), press):
            run()
        try:
            e.call("weld_mesh_normals")
            check_true("weld without a selection is an error", False)
        except RuntimeError as error:
            check_true("weld without a selection is an error", "live selection" in str(error), str(error))
        e.settle()
        check_true("button and command decline without a selection", e.undo_entries() == entries)
    finally:
        e.call("reset_command_bindings", {"command": unweld})

    print("\n[weld] toolbar menus")
    edge = min(box.topology.edge_corners)
    select(e, WELD_BOX, "edge", {edge})
    for menu, item in (("Select", "Invert"), ("Select", "Invert"), ("Crease", "Set Crease")):
        click(window, menu)
        e.call("imgui_click", {"label": item})
        e.settle()
        if menu == "Select":
            count = len(selection_of(e, WELD_BOX)["edge"])
            check_true("Select > Invert", count in (1, 11), f"{count} edges")
    check_true("Invert twice is the edge again", selection_of(e, WELD_BOX)["edge"] == {edge})
    check_true("Crease > Set Crease sets the edge's sharpness", "sharpness" in e.undo_entries()[-1].lower(), e.undo_entries()[-1])
    e.undo()

    print("\n[weld] a refused operation says so")
    select(e, WELD_BOX, "corner", corners)
    facets, entries = e.counts(WELD_BOX)["facets"], e.undo_entries()
    e.scene_call("select_items", {"paths": [WELD_BOX]})
    e.call("set_mesh_component_mode", {"mode": "corner"})
    tools = [("catmull_clark", {}), ("remesh", {}), ("decimate", {}), ("smooth", {}), ("chamfer", {}), ("merge_faces", {}), ("generate_texture_coordinates", {}),
             ("project_texcoords", {}), ("lattice_deform", {"offsets": [[0, 0, 0, 0.1, 0.0, 0.0]]}), ("catmull_clark", {"scene_name": e.scene, "node_name": WELD_BOX}),
             ("csg", {"scene_name": e.scene, "operation": "union", "node_name": WELD_BOX, "tool_node_name": WELD_SPHERE})]
    for tool, args in tools:
        try:
            reply = str(e.call(tool, args))
            refused = False
        except RuntimeError as error:
            reply, refused = str(error), ("Corner mode" in str(error)) or ("component selection is active" in str(error))
        check_true(f"{tool}{' with a node' if args else ''}: an error that names the reason", refused, reply)
    e.settle()
    check_true("and changes nothing", (e.counts(WELD_BOX)["facets"] == facets) and (e.undo_entries() == entries))

    print("\n[weld] the toolbar fits")
    for mode in ("object", "vertex", "corner", "edge", "face", "bone"):
        e.call("set_mesh_component_mode", {"mode": mode})
        e.call("set_transform_mode", {"mode": "rotate_normals" if mode == "corner" else "extrude_vertex_normal"})  # the widest one
        e.call("wait_frames", {"frames": 3})
        items = {item.get("label", ""): item for item in e.call("get_imgui_items", {"window": window, "limit": 500})["items"]}
        last  = next(item for label, item in items.items() if "##physics_play" in label)
        right = last["x"] + last["width"] - view.viewport["x"]
        check_true(f"{mode}: the last control is inside the viewport", right <= view.viewport["width"], f"{right:.0f} of {view.viewport['width']} pixels")
    e.call("set_transform_mode", {"mode": "move"})


def weld_images(e, view, box, sphere):
    print("\n[weld] markers and hard edges")
    corner = view_corner(view, box.topology)
    vertex = box.topology.corner_vertex[corner]
    group  = box.point_corners[vertex]
    away   = {"x": view.viewport["x"] + 20, "y": view.viewport["y"] + view.viewport["height"] - 20}
    size   = view.pixels(MARK_SIZE)
    set_vectors(e, normals=False)  # they start in the marks

    def shot(name):
        e.call("inject_input_events", {"events": [dict(away, type="mouse_move", frame=0)]})
        e.call("wait_frames", {"frames": 3})
        path = os.path.join(OUTPUT, f"weld_{name}.png")
        e.call("capture_screenshot", {"path": path})
        with Image.open(path) as image:
            return image.convert("RGB")

    def is_mark(image, pixel):
        """Orange when selected (2), half cyan when not (1), else the surface or a hard edge (0)."""
        kind = mark_color(image.getpixel((int(pixel[0]), int(pixel[1]))))
        return {SELECTED: 2, UNSELECTED: 1}.get(kind, 0)

    def marks(image):
        point = view.window(view.positions[vertex])
        return is_mark(image, point), [is_mark(image, view.near_corner(box.topology, c, view.mark_amount(box.topology, c))) for c in group]

    def box_select(pixel):
        e.call("debug_region_select", {"mode": "corner", "x": int(pixel[0] - view.viewport["x"] - size), "y": int(pixel[1] - view.viewport["y"] - size), "width": int(2 * size), "height": int(2 * size)})
        e.call("wait_frames", {"frames": 3})
        return selection_of(e, WELD_BOX)["corner"]

    other = next(c for c in box.topology.corner_vertex if box.topology.corner_vertex[c] != vertex and view.facing(box.topology, box.topology.corner_facet[c]) > 0.2)
    select(e, WELD_BOX, "corner", {other})
    before = marks(shot("box_before"))
    check_true("separate corners: a mark each, none on the point", before == (0, [1, 1, 1]), str(before))
    select(e, WELD_BOX, "vertex", {vertex})
    e.call("weld_mesh_normals")
    e.settle()
    select(e, WELD_BOX, "corner", {other})
    after = marks(shot("box_after"))
    check_true("welded corners: one mark, on the point", after == (1, [0, 0, 0]), str(after))
    select(e, WELD_BOX, "corner", {corner})
    single = marks(shot("box_one_selected"))
    check_true("one selected corner of them: the shared mark and its own", single == (1, [2 if c == corner else 0 for c in group]), str(single))
    select(e, WELD_BOX, "corner", set(group))
    whole = marks(shot("box_all_selected"))
    check_true("all of them selected: the shared mark in the selection color", whole == (2, [0, 0, 0]), str(whole))
    select(e, WELD_BOX, "corner", {other})  # the gizmo goes there
    e.call("wait_frames", {"frames": 2})
    view.click(view.near_corner(box.topology, corner, 0.1))
    check_true("a click beside the shared mark selects the corner of the face under the pointer", selection_of(e, WELD_BOX)["corner"] == {corner})
    boxed = box_select(view.window(view.positions[vertex]))
    check_true("a box around the shared mark selects all three", boxed == set(group), str(boxed))
    e.call("clear_mesh_component_selection")
    select(e, WELD_BOX, "corner", set(group[:2]))
    e.call("undo")
    e.settle()
    e.call("weld_mesh_normals")
    e.settle()
    select(e, WELD_BOX, "corner", {other})
    pair = marks(shot("box_two_welded"))
    check_true("two of three welded: two marks", (pair[1].count(1) == 1) and (len(weld_state(e, WELD_BOX, vertices=[vertex])[0][vertex]) == 2), str(pair))
    e.undo()
    set_vectors(e, normals=True)

    ring, _ = equator(e, sphere)
    e.scene_call("set_node_transform", {"node_name": WELD_BOX, "translation": [0.0, 300.0, 0.0]})
    turn   = quaternion(view.axes[2], 15.0)
    center = [a - 4.0 * b + 0.6 * c for a, b, c in zip(view.eye, view.axes[2], view.axes[1])]  # above the floor
    e.scene_call("set_node_transform", {"node_name": WELD_SPHERE, "translation": center, "rotation_xyzw": turn})
    select(e, WELD_SPHERE, "edge", ring)
    e.call("unweld_mesh_normals")
    e.settle()
    p = e.positions(WELD_SPHERE)

    def distance(edge):
        """From the eye to the middle of an edge."""
        return math.dist(view.eye, [a + b for a, b in zip(center, rotated(turn, [0.5 * (x + y) for x, y in zip(p[edge[0]], p[edge[1]])]))])

    nearest = sorted(ring, key=distance)
    upper   = min((edge for edge in sphere.topology.edge_corners if all(p[v][1] > 0.3 for v in edge)), key=distance)
    select(e, WELD_SPHERE, "edge", {upper})
    image = shot("sphere_hard_edges")
    cyan  = sum(1 for r, g, b in image.crop((view.viewport["x"], view.viewport["y"], view.viewport["x"] + view.viewport["width"], view.viewport["y"] + view.viewport["height"])).getdata()
                if (b > 200) and (g > 150) and (r < 90))
    check_true("the hard ring of the sphere is drawn", cyan > 300, f"{cyan} pixels of the hard edge color")
    select(e, WELD_SPHERE, "edge", set(nearest[:2]) | {upper})
    shot("sphere_hard_and_selected")
    e.undo()


def run_weld(e):
    e.scene = e.scene_names()[0]  # the scene the first viewport shows
    ball = {"shape": "uv_sphere", "slice_count": 12, "stack_count": 8, "motion_mode": "none"}
    e.scene_call("create_shape", {"shape": "box", "name": WELD_BOX, "steps": [0, 0, 0], "motion_mode": "none"})
    e.scene_call("create_shape", dict(ball, name=WELD_SPHERE, position=[0.0, 100.0, 0.0]))
    e.scene_call("create_shape", dict(ball, name=WELD_BRUSH, add_brush=True, position=[3.0, 100.0, 0.0]))
    e.settle()
    e.scene_call("place_brush", {"brush_name": WELD_BRUSH, "name": WELD_TWIN, "position": [6.0, 100.0, 0.0], "motion_mode": "none"})
    e.settle()
    view = Corner_view(e, WELD_BOX)
    box, sphere = Weld_mesh(e, WELD_BOX), Weld_mesh(e, WELD_SPHERE)
    # Corner values on every corner, so that a reading before and after is of one style.
    e.call("set_transform_mode", {"mode": "move", "geometry_edit_mode": "shared"})
    for node in (WELD_SPHERE, WELD_BRUSH):
        select(e, node, "vertex", sphere.topology.all["vertex"])
        e.call("weld_mesh_normals")
        e.settle()
    e.call("set_transform_mode", {"mode": "move", "geometry_edit_mode": "fork"})
    check_true("weld of every point equals the smooth normals", max(sphere.view.smooth_error(e.gpu(node)) for node in (WELD_SPHERE, WELD_BRUSH, WELD_TWIN)) < 0.01)
    weld_box(e, box)
    weld_sphere(e, sphere)
    weld_moves(e, box, sphere)
    weld_instances(e)
    weld_controls(e, view, box)
    weld_images(e, view, box, sphere)
    e.call("clear_mesh_component_selection")
    e.scene_call("set_node_transform", {"node_name": WELD_SPHERE, "translation": [0.0, 310.0, 0.0]})  # out of the view of the next group
    e.call("set_mesh_component_mode", {"mode": "object"})


VECTOR_BOX   = "nv_box"
VECTOR_BALL  = "nv_ball"
VECTOR_DENSE = "nv_dense"  # more vectors than the limit
VECTOR_BRUSH = "nv_brush"  # with a second instance
VECTOR_TWIN  = "nv_brush_twin"
KINDS        = ("normal", "tangent", "bitangent")
NON_UNIFORM  = [1.0, 0.5, 1.6]
MIRRORED     = [-1.0, 0.5, 1.6]


def inverted(m):
    """Of a 3 x 3 matrix, a list of rows."""
    a, b, c = m
    crossed = [[a2 * b3 - a3 * b2, a3 * b1 - a1 * b3, a1 * b2 - a2 * b1] for (a1, a2, a3), (b1, b2, b3) in ((b, c), (c, a), (a, b))]
    determinant = dot(a, crossed[0])
    return [[crossed[column][row] / determinant for column in range(3)] for row in range(3)]


def cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


class Vector_mesh:
    """The vectors a node should show, made here from the corner frames, the positions and the node's transform."""

    def __init__(self, e, node):
        self.e, self.node, self.topology = e, node, Topology(e, node)
        self.node_id = e.frames(node, corners=[0])["node_id"]
        self.place([0.0, 0.0, 0.0])

    def place(self, translation, rotation=(0.0, 0.0, 0.0, 1.0), scale=(1.0, 1.0, 1.0)):
        self.translation = list(translation)
        columns     = [[s * x for x in rotated(list(rotation), axis)] for s, axis in zip(scale, ([1, 0, 0], [0, 1, 0], [0, 0, 1]))]
        self.matrix = [list(row) for row in zip(*columns)]
        self.scale  = sum(math.hypot(*column) for column in columns) / 3.0
        self.e.scene_call("set_node_transform", {"node_name": self.node, "translation": self.translation, "rotation_xyzw": list(rotation), "scale": list(scale)})
        self.e.call("wait_frames", {"frames": 3})

    def read(self):
        self.frames    = frame_entries(self.e.all_frames(self.node))
        self.positions = self.e.positions(self.node)
        self.groups    = [group for groups in weld_state(self.e, self.node)[0].values() for group in groups]
        self.normal_matrix = [list(row) for row in zip(*inverted(self.matrix))]

    def world(self, local):
        return [dot(row, local) + t for row, t in zip(self.matrix, self.translation)]

    def side(self):
        """The length of a mean edge in the world, as the display settings count it."""
        lengths = [math.dist(self.positions[a], self.positions[b]) for _, ring in self.topology.facets for a, b in zip(ring, ring[1:] + ring[:1])]
        return self.scale * sum(lengths) / len(lengths)

    def direction(self, corner, kind):
        """As res/shaders/standard.vert makes them."""
        frame   = self.frames[corner]
        normal  = normalized([dot(row, frame["normal"]) for row in self.normal_matrix])
        tangent = normalized([dot(row, frame["tangent"]) for row in self.matrix])
        return {"normal": normal, "tangent": tangent, "bitangent": [frame["handedness"] * x for x in cross(normal, tangent)]}[kind]

    def classes(self, group):
        """The corners of a group by equal tangent."""
        result = []
        for c in group:
            a = self.frames[c]
            same = next((x for x in result if (angle(self.frames[x[0]]["tangent"], a["tangent"]) < 0.1) and (self.frames[x[0]]["handedness"] == a["handedness"])), None)
            if same is None:
                result.append([c])
            else:
                same.append(c)
        return result

    def expected(self, mode, elements, kinds, others):
        """{(strength, kind, corners)}"""
        named, result = self.topology.named(mode, elements), set()
        for group in self.groups:
            members = [("normal", group)] + [(kind, x) for x in self.classes(group) for kind in KINDS[1:]]
            if (mode == "corner") and not (set(group) <= named):
                result |= {("selected", kind, (c,)) for c in group if c in named for kind in KINDS}
                result |= {("other", kind, tuple(corners)) for kind, corners in members}
            else:
                result |= {("selected" if set(corners) & named else "other", kind, tuple(corners)) for kind, corners in members}
        return {x for x in result if (x[1] in kinds) and (others or (x[0] == "selected"))}

    def expected_gizmos(self, mode, elements, want):
        """{corners: the group whose normal it stands for} of the gizmos: with a frame transform mode and for one point. In Point
        mode one for a point, with the frame of the lowest selected corner."""
        normals = [corners for strength, kind, corners in want if (strength, kind) == ("selected", "normal")]
        if (self.e.call("get_transform_state")["transform_mode"] not in ("rotate_normals", "rotate_frames")) and not ((mode == "vertex") and (len(elements) == 1)):
            return {}
        if mode != "vertex":
            return {corners: corners for corners in normals}
        points = {}
        for corners in normals:
            points.setdefault(self.topology.corner_vertex[corners[0]], []).append(corners)
        return {tuple(sorted(sum(groups, ()))): min(groups) for groups in points.values()}

    def check(self, label, mode, elements, kinds=("normal",), others=False, length=0.5, hovered=0):
        """The drawn vectors against the expected ones: which, their directions, lengths and starts, and the gizmos."""
        self.read()
        reply   = vector_state(self.e, vector_limit=100000, gizmo_limit=100)
        drawn   = {(v["strength"], v["kind"], tuple(v["corners"])): v for v in reply["vectors"] if (v["node_id"] == self.node_id) and (v["strength"] != "hovered")}
        gizmos  = {("selected", "normal", tuple(g["corners"])): g for g in reply["gizmos"] if g["node_id"] == self.node_id}
        want    = self.expected(mode, elements, kinds, others)
        rings   = self.expected_gizmos(mode, elements, want)
        counted = sum(sum(counts.values()) for counts in reply["counts"].values())
        check_true(f"{label}: the vectors drawn, and the gizmos on selected normals",
                   (set(drawn) == want) and ({key[2] for key, v in drawn.items() if v["has_gizmo"]} == set(rings.values())) and ({x[2] for x in gizmos} == set(rings)) and
                   (counted == reply["vector_count"] == len(want) + hovered) and (reply["gizmo_count"] == len(gizmos)),
                   f"{len(drawn)} of {len(want)} lines, {len(gizmos)} of {len(rings)} gizmos, counts {reply['counts']}")
        named = self.topology.named(mode, elements)
        off   = max([angle(g[kind], self.direction(g["corner"], kind)) for g in gizmos.values() for kind in KINDS], default=0.0)
        apart = max([math.dist(g["center"], self.world(self.positions[self.topology.corner_vertex[g["corner"]]])) for g in gizmos.values()], default=0.0)
        check_true(f"{label}: the gizmos are on their points and have the frame of a named corner", (off < 0.05) and (apart < 1e-4) and all(g["corner"] == min(set(g["corners"]) & named) for g in gizmos.values()), f"{off:.4f} degrees, {apart:.1e}")
        reach, turn, size, start = length * self.side(), 0.0, 0.0, 0.0
        for (_, kind, corners), v in drawn.items():
            along = [b - a for a, b in zip(v["start"], v["tip"])]
            point = self.positions[self.topology.corner_vertex[corners[0]]]
            turn  = max(turn, angle(along, self.direction(corners[0], kind)))
            size  = max(size, abs(math.hypot(*along) - reach) / reach)
            start = max(start, math.dist(v["start"], self.world(point)))
        # The directions are read back as the difference of two float positions.
        check_true(f"{label}: directions, lengths and starts", (turn < 0.05) and (size < 1e-3) and (start < 1e-4), f"{turn:.4f} degrees, length {size:.1e}, start {start:.1e}")
        return reply


def vector_state(e, **args):
    e.call("wait_frames", {"frames": 2})
    return e.call("get_mesh_frame_vectors", args)


def rebuilds(state):
    return state["list_rebuilds"], state["hover_rebuilds"], state["corner_updates"]


def set_vectors(e, **args):
    e.call("set_mesh_frame_vector_display", args)


def vector_modes(e, view, box, ball):
    print("\n[display] which vectors, by mode")
    state = vector_state(e)
    check_true("defaults: normals of all elements", state["display"] == {"normals": True, "tangents": False, "bitangents": False, "elements": "all", "length": 0.5, "thickness": -6.0}, str(state["display"]))
    select(e, VECTOR_BOX, "face", {2})
    box.check("by default", "face", {2}, others=True)
    set_vectors(e, elements="selected")
    edge  = min(box.topology.edge_corners)
    cases = [("vertex", {0, 5}), ("corner", {0, 9}), ("edge", {edge}), ("face", {2})]
    for mode, elements in cases:
        select(e, VECTOR_BOX, mode, elements)
        box.check(f"box {mode}", mode, elements)
    select(e, VECTOR_BOX, "vertex", {3})
    e.call("weld_mesh_normals")
    e.settle()
    corners = sorted(box.topology.named("vertex", {3}))
    # Two of three welded: the third apart.
    e.set_frames(VECTOR_BOX, corners=corners[2:], normal=[0.6, 0.0, 0.8])
    set_vectors(e, tangents=True, bitangents=True, elements="all")
    for mode, elements in (("vertex", {3}), ("corner", {corners[0]}), ("corner", set(corners[:2])), ("edge", {edge}), ("face", {1})):
        select(e, VECTOR_BOX, mode, elements)
        box.check(f"half-welded point, {mode}, all vectors", mode, elements, KINDS, True)
    e.undo()
    e.undo()
    for mode, elements in (("vertex", {8, 20}), ("face", {30})):
        select(e, VECTOR_BALL, mode, elements)
        ball.check(f"sphere {mode}, all vectors", mode, elements, KINDS, True)
    set_vectors(e, elements="selected")
    e.call("clear_mesh_component_selection")
    check_true("no selection: nothing drawn", vector_state(e, vector_limit=1)["vector_count"] == 0)

    print("\n[display] transforms")
    select(e, VECTOR_BOX, "face", {0, 3})
    turn, home = view.rotation, view.translation
    e.set_frames(VECTOR_BOX, corners=[0], normal=[0.3, 0.5, 0.9], tangent=[1.0, 0.2, 0.0], handedness=-1)
    for name, scale in (("turned", [1.0, 1.0, 1.0]), ("scaled", NON_UNIFORM), ("mirrored", MIRRORED)):
        box.place(home, turn, scale)
        box.check(f"{name} box", "face", {0, 3}, KINDS)
    e.undo()
    box.place(home, turn)
    set_vectors(e, tangents=False, bitangents=False)


def vector_settings(e, view, box):
    print("\n[display] settings")
    select(e, VECTOR_BOX, "face", {0})
    for kinds in (("tangent",), ("bitangent", "normal"), ()):
        set_vectors(e, **{f"{kind}s": kind in kinds for kind in KINDS})
        reply = vector_state(e, vector_limit=1000)
        shown = {v["kind"] for v in reply["vectors"]} | ({"normal"} if reply["gizmo_count"] else set())
        check_true(f"kinds {kinds}", (shown == set(kinds)) and (len(reply["vectors"]) + reply["gizmo_count"] == 4 * len(kinds)), str(shown))
    set_vectors(e, normals=True, tangents=False, bitangents=False, length=1.25)
    box.check("length 1.25", "face", {0}, length=1.25)
    for args in ({"elements": "some"}, {"length": 0.0}):
        try:
            set_vectors(e, **args)
            check_true(f"{args} is refused", False)
        except RuntimeError as error:
            check_true(f"{args} is refused", "Invalid" in str(error), str(error))
    set_vectors(e, length=0.5)
    window = view.viewport["title"]
    set_vectors(e, elements="selected")
    for label, key, value in (("Tangents", "tangents", True), ("Unselected Too", "elements", "all")):
        e.call("imgui_click", {"window": window, "label": "Vectors"})
        e.call("wait_frames", {"frames": 2})
        e.call("imgui_click", {"label": label})
        e.call("key_press", {"key": "escape"})
        check_true(f"menu Vectors > {label}", vector_state(e)["display"][key] == value)
    set_vectors(e, tangents=False, elements="selected")


def vector_updates(e, view, box):
    print("\n[display] what makes the lists again")
    away = {"type": "mouse_move", "x": view.viewport["x"] + 20, "y": view.viewport["y"] + view.viewport["height"] - 20, "frame": 0}
    e.call("inject_input_events", {"events": [away]})
    home, turn = view.translation, view.rotation
    select(e, VECTOR_BOX, "vertex", {1, 2})
    before = vector_state(e)
    e.call("wait_frames", {"frames": 20})
    check_true("20 idle frames: nothing", rebuilds(vector_state(e)) == rebuilds(before))
    box.place([a + 0.1 for a in home], turn)
    check_true("a node move: nothing", rebuilds(vector_state(e)) == rebuilds(before))
    box.check("and the vectors follow", "vertex", {1, 2})
    box.place(home, turn)
    camera = e.call("get_viewports")["viewports"][0]
    pose   = camera["camera_world_from_camera"]
    name   = camera["camera_path"].split("/")[-1]
    e.scene_call("set_node_transform", {"node_name": name, "space": "world", "translation": [pose[12] + 0.05, pose[13], pose[14]]})
    moved = vector_state(e, vector_limit=100)
    check_true("a camera move: nothing", rebuilds(moved) == rebuilds(before))
    e.scene_call("set_node_transform", {"node_name": name, "space": "world", "translation": pose[12:15]})
    e.call("wait_frames", {"frames": 2})

    def changes(label, act, mode, elements):
        start = vector_state(e)["list_rebuilds"]
        act()
        e.settle()
        count = vector_state(e)["list_rebuilds"] - start
        check_true(f"{label}: made again", 1 <= count <= 3, f"{count} times")
        box.check(label, mode, elements)

    changes("selection", lambda: select(e, VECTOR_BOX, "vertex", {4}), "vertex", {4})
    changes("weld", lambda: e.call("weld_mesh_normals"), "vertex", {4})
    changes("undo of the weld", e.undo, "vertex", {4})
    changes("redo", e.redo, "vertex", {4})
    changes("set frames", lambda: e.set_frames(VECTOR_BOX, corners=[c for c in box.topology.named("vertex", {4})][:1], normal=[0.1, 0.9, 0.5]), "vertex", {4})
    e.undo()
    e.undo()
    changes("mode", lambda: e.call("set_mesh_component_mode", {"mode": "corner"}), "corner", box.topology.named("vertex", {4}))

    print("\n[display] a held vertex drag")
    set_vectors(e, elements="all", tangents=True)
    drag  = Component_drag(e, VECTOR_BOX, "vertex", vertices=[4])
    drag.step([0.0, 0.0, 0.0])
    start = vector_state(e)
    for step, offset in enumerate(([0.1, 0.2, 0.0], [0.25, 0.1, 0.15])):
        drag.step(offset)
        held = box.check(f"held step {step}", "vertex", {4}, KINDS[:2], True)
    check_true("the steps rewrite the corners only", (held["list_rebuilds"] == start["list_rebuilds"]) and (held["corner_updates"] == start["corner_updates"] + 2), f"{rebuilds(start)} {rebuilds(held)}")
    drag.commit([0.25, 0.1, 0.15])
    committed = box.check("committed", "vertex", {4}, KINDS[:2], True)
    order     = lambda reply: sorted(reply["vectors"], key=lambda v: (v["kind"], v["corners"]))
    largest   = max(math.dist(a[end], b[end]) for a, b in zip(order(held), order(committed)) for end in ("start", "tip"))
    check_true("the held vectors equal the committed ones", largest < 1e-4, f"{largest:.1e}")
    e.undo()
    box.check("undone", "vertex", {4}, KINDS[:2], True)
    drag = Component_drag(e, VECTOR_BOX, "vertex", vertices=[4])
    drag.step([0.1, 0.2, 0.0])
    drag.cancel()
    box.check("cancelled", "vertex", {4}, KINDS[:2], True)
    set_vectors(e, elements="selected", tangents=False)

    print("\n[display] hover")
    e.call("set_mesh_component_mode", {"mode": "corner"})
    e.call("clear_mesh_component_selection")
    corner = view_corner(view, box.topology)
    other  = next(c for c in box.topology.facets[box.topology.corner_facet[corner]][0] if c != corner)

    def hover(c):
        x, y = view.near_corner(box.topology, c)
        e.call("inject_input_events", {"events": [dict(away, x=x, y=y)]})
        reply = vector_state(e, vector_limit=100, gizmo_limit=100)
        return reply, [(v["strength"], v["corners"]) for v in reply["vectors"]] + [("gizmo", g["corners"]) for g in reply["gizmos"]]

    first, shown = hover(corner)
    check_true("the corner under the pointer shows its normal", shown == [("hovered", [corner])], str(shown))
    second, shown = hover(other)
    check_true("the next one in its place, without the lists", (shown == [("hovered", [other])]) and (second["list_rebuilds"] == first["list_rebuilds"]), str(shown))
    select(e, VECTOR_BOX, "corner", {other})
    _, shown = hover(other)
    check_true("a selected one is drawn once, with its gizmo", shown == [("selected", [other]), ("gizmo", [other])], str(shown))
    e.call("inject_input_events", {"events": [away]})


NO_MARK, UNSELECTED, SELECTED, HOVERED = 0, 1, 2, 3


def mark_color(pixel):
    """Which mark a pixel is of: half cyan (0, 188, 188), orange or white. A hard edge is (0, 231, 255)."""
    r, g, b = pixel
    if min(r, g, b) > 220:  # the hover color is translucent, 229 on black; a lit face is up to about 210
        return HOVERED
    if (r < 60) and (abs(g - 188) < 25) and (abs(b - 188) < 25):
        return UNSELECTED
    return SELECTED if (r > 180) and (r >= 2 * b + 20) and (r >= g) and (g >= 0.5 * r) else NO_MARK


def mark_at(image, center, radius):
    """The kind of mark the disc around a pixel shows; a vector may cover its middle, and a white one is no hovered mark."""
    found = [0, 0, 0, 0]
    reach = int(radius)
    for dy in range(-reach, reach + 1):
        for dx in range(-reach, reach + 1):
            if math.hypot(dx, dy) <= 0.8 * radius:
                found[mark_color(image.getpixel((int(center[0]) + dx, int(center[1]) + dy)))] += 1
    best = max((UNSELECTED, SELECTED, HOVERED), key=lambda kind: found[kind])
    return best if found[best] >= (0.6 * sum(found) if best == HOVERED else 3) else NO_MARK


def mark_radii(image, center, kind):
    """How far the color of a mark goes from its center, in 24 directions."""
    radii = []
    for i in range(24):
        a, reach = math.radians(15.0 * i), 0.0
        while (reach < 60.0) and (mark_color(image.getpixel((int(center[0] + reach * math.cos(a)), int(center[1] + reach * math.sin(a))))) == kind):
            reach += 0.25
        radii.append(reach)
    return radii


def shown_marks(e, view, topology, name, points):
    """{element: kind of mark} of a screenshot: of each point given, or of each corner of the shown faces."""
    view.positions = e.positions(view.node)
    image = view.shot(name)
    if points is not None:
        return {v: mark_at(image, view.window(view.positions[v]), view.pixels(MARK_SIZE)) for v in points}
    centers = {c: view.near_corner(topology, c, view.mark_amount(topology, c)) for c in topology.corner_vertex if view.facing(topology, topology.corner_facet[c]) > 0.2}
    return {c: mark_at(image, center, view.pixels(UNSELECTED_MARK * MARK_SIZE)) for c, center in centers.items() if view.is_clear(center)}


def vector_marks(e, view, box):
    print("\n[display] the marks: round, small, behind the vectors")
    gizmo = e.call("set_gizmo_visibility", {})
    e.call("set_gizmo_visibility", {"translate": False, "rotate": False, "scale": False})
    corner = view_corner(view, box.topology)
    vertex = box.topology.corner_vertex[corner]
    other  = next(c for c in box.topology.facets[box.topology.corner_facet[corner]][0] if c != corner)
    group  = sorted(box.topology.named("vertex", {vertex}))
    set_vectors(e, normals=False)
    view.leave()

    def check_round(label, name, center, kind, scale):
        radii  = mark_radii(view.shot(name), center, kind)
        mean   = sum(radii) / len(radii)
        wanted = view.pixels(scale * MARK_SIZE)
        # A square's corner is 1.41 times as far from its center as its side.
        check_true(f"{label}: a disc of its size", (max(radii) - min(radii) <= 1.5) and (abs(mean - wanted) <= 1.0) and (mean < 0.6 * view.pixels(scale * SQUARE_SIZE)),
                   f"radius {min(radii):.2f} to {max(radii):.2f}, wanted {wanted:.2f}, the square's half side {view.pixels(scale * SQUARE_SIZE):.2f} pixels")

    def corner_center(c):
        return view.near_corner(box.topology, c, view.mark_amount(box.topology, c))

    point = view.window(view.positions[vertex])
    select(e, VECTOR_BOX, "vertex", {vertex})
    check_round("a selected point", "marks_point", point, SELECTED, 1.0)
    select(e, VECTOR_BOX, "corner", {corner})
    check_round("a selected corner", "marks_corner", corner_center(corner), SELECTED, 1.0)
    check_round("an unselected corner", "marks_corner", corner_center(other), UNSELECTED, UNSELECTED_MARK)

    def hover(c):
        x, y = view.near_corner(box.topology, c, 0.4)
        e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y, "frame": 0}]})
        e.call("wait_frames", {"frames": 3})

    e.call("clear_mesh_component_selection")
    hover(corner)
    check_round("a hovered corner", "marks_corner_hovered", corner_center(corner), HOVERED, HOVERED_MARK)
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    check_round("a hovered point", "marks_point_hovered", point, HOVERED, HOVERED_MARK)
    view.leave()
    select(e, VECTOR_BOX, "vertex", {vertex})
    e.call("weld_mesh_normals")
    e.settle()
    select(e, VECTOR_BOX, "corner", set(group))
    check_round("a selected shared mark", "marks_shared", point, SELECTED, 1.0)
    select(e, VECTOR_BOX, "corner", {other})
    check_round("an unselected shared mark", "marks_shared_unselected", point, UNSELECTED, UNSELECTED_MARK)

    def check_in_front(label, name, strength):
        """The pixels of the vector inside the mark at its start, with the vectors and without. The rings of a selected normal are clear of it."""
        lines = {"normals": False, "tangents": True} if strength == "selected" else {"normals": True}
        set_vectors(e, elements="all", **lines)
        vectors = [v for v in vector_state(e, vector_limit=1000)["vectors"] if (v["node_id"] == box.node_id) and (v["strength"] == strength) and set(v["corners"]) & set(group)]
        shown   = view.shot(name)
        set_vectors(e, normals=False, tangents=False, elements="selected")
        bare    = view.shot(f"{name}_bare")
        colored = []
        for v in vectors:
            a, b   = view.window_of(v["start"]), v["tip_in_window"]
            length = math.dist(a, b)
            radius = view.pixels(MARK_SIZE * (UNSELECTED_MARK if strength == "other" else 1.0))
            for reach in (0.35 * radius, 0.6 * radius):
                pixel = (int(a[0] + reach * (b[0] - a[0]) / length), int(a[1] + reach * (b[1] - a[1]) / length))
                colored.append((mark_color(bare.getpixel(pixel)), shown.getpixel(pixel)))
        is_line = (lambda r, g, b: r > g + 100) if strength == "selected" else (lambda r, g, b: b > r + 40)  # the mark has less than 100 between
        check_true(f"{label}: over the mark", bool(colored) and all((kind != NO_MARK) and is_line(*color) for kind, color in colored), str(colored))

    check_in_front("a dimmed vector", "marks_vector_other", "other")
    e.call("set_mesh_component_mode", {"mode": "corner"})
    select(e, VECTOR_BOX, "corner", set(group))
    check_in_front("a selected vector of welded corners", "marks_vector_shared", "selected")
    e.undo()
    select(e, VECTOR_BOX, "vertex", {vertex})
    check_in_front("the selected vectors of a point", "marks_vector_point", "selected")
    e.call("clear_mesh_component_selection")
    hover(corner)
    check_in_front("the hovered vectors of a point", "marks_vector_hovered", "hovered")
    view.leave()

    print("\n[display] no marks while an edit is held")
    set_vectors(e, normals=True)
    across_view = [0.12 * x for x in view.axes[0]]
    turned      = quaternion(view.axes[2], 12.0)
    ring        = box.topology.facets[box.topology.corner_facet[corner]][1]
    across_face = ring[(ring.index(vertex) + 2) % len(ring)]  # no edge joins the two, which would be selected with them
    for label, transform_mode, mode, elements, step in (
        ("a point move",       "move",           "vertex", {vertex}, across_view),
        ("a turn of points",   "move",           "vertex", {vertex, across_face}, turned),
        ("a corner rotation",  "rotate_normals", "corner", {corner}, turned),
        ("a point's rotation", "rotate_frames",  "vertex", {vertex}, turned),
    ):
        points = None if mode == "corner" else elements
        wanted = {c: SELECTED if c == corner else UNSELECTED for c in shown_marks(e, view, box.topology, "marks_setup", None)} if mode == "corner" else {v: SELECTED for v in elements}
        name   = label.replace(" ", "_").replace("'", "")
        for end in ("release", "cancel"):
            drag   = (Frame_drag if transform_mode != "move" else Component_drag)(e, VECTOR_BOX, mode, transform_mode, **{Topology.KINDS[mode]: sorted(elements)})
            before = shown_marks(e, view, box.topology, f"marks_{name}_before", points)
            drag.step(step)
            held   = shown_marks(e, view, box.topology, f"marks_{name}_held", points)
            hover(other)
            hovered = shown_marks(e, view, box.topology, f"marks_{name}_held_hover", {box.topology.corner_vertex[other]} if points else None)
            view.leave()
            if end == "release":
                drag.commit(step)
            else:
                drag.cancel()
            after = shown_marks(e, view, box.topology, f"marks_{name}_{end}", points)
            check_true(f"{label}: marks before it, none while held, the hovered one included", (before == wanted) and not any(held.values()) and not any(hovered.values()), f"{before} {held} {hovered}")
            check_true(f"{label}: they are back at their places after the {end}", after == wanted, str(after))
            if end == "release":
                e.undo()
    view.positions = e.positions(view.node)
    e.call("set_transform_mode", {"mode": "move"})
    e.call("set_gizmo_visibility", {key: gizmo[key] for key in ("translate", "rotate", "scale") if key in gizmo})


def vector_forks(e, view, box):
    print("\n[display] a fork: the vectors in the frame it is made")
    home = box.translation
    box.place([0.0, 510.0, 0.0])
    ball = Vector_mesh(e, VECTOR_BRUSH)
    ball.place(view.translation, view.rotation)
    middle = {"type": "mouse_move", "x": view.window_of(view.translation)[0], "y": view.window_of(view.translation)[1], "frame": 0}
    e.call("set_transform_mode", {"geometry_edit_mode": "fork"})

    def drawn(reply):
        """Which, by their points: a rotation splits welded corners and an extrude moves the selection to new ones."""
        gizmos = [dict(g, strength="selected", kind="gizmo", start=g["center"]) for g in reply["gizmos"]]
        return sorted((v["strength"], v["kind"], tuple(round(x, 4) for x in v["start"]) if exact else ()) for v in reply["vectors"] + gizmos if v["node_id"] == ball.node_id)

    limits  = {"vector_limit": 1000, "gizmo_limit": 100}
    vectors = {"tool": "get_mesh_frame_vectors", "arguments": limits}
    for label, mode, transform_mode, step in (("a move", "face", "move", {"translation": [0.0, 0.1, 0.0]}), ("a rotation", "face", "rotate_normals", {"rotation_xyzw": TURN}), ("an extrude", "face", "extrude", {"translation": [0.0, 0.1, 0.0]})):
        e.call("inject_input_events", {"events": [middle]})
        exact   = "translation" not in step
        drag    = Component_drag(e, VECTOR_BRUSH, mode, transform_mode, facets=[0])
        anchor  = drag.start
        edit    = {"translation": [a + b for a, b in zip(anchor, step["translation"])]} if "translation" in step else {"rotation_xyzw": multiplied(step["rotation_xyzw"], drag.rotation)}
        before  = drawn(vector_state(e, **limits))
        strengths = {strength for strength, _, _ in before}
        first   = drawn(e.call("batch", {"calls": [{"tool": "transform_selection", "arguments": dict(edit, end_edit=False)}, vectors]})["results"][1]["result"])
        later   = []
        for _ in range(6):
            e.call("wait_frames", {"frames": 1})
            later.append(drawn(e.call("get_mesh_frame_vectors", limits)))
        check_true(f"{label}: the selected and the hovered vectors in the frame of the fork", (strengths == {"selected", "hovered"}) and (first == before), f"{len(first)} of {len(before)}")
        check_true(f"{label}: and in the frames after it", all(x == before for x in later), str([len(x) for x in later]))
        cancelled = drawn(e.call("batch", {"calls": [{"tool": "cancel_component_edit", "arguments": {}}, vectors]})["results"][1]["result"])
        later     = []
        for _ in range(6):
            e.call("wait_frames", {"frames": 1})
            later.append(drawn(e.call("get_mesh_frame_vectors", limits)))
        check_true(f"{label}: and from the frame of the cancel on", (cancelled == before) and all(x == before for x in later), str([len(cancelled)] + [len(x) for x in later]))
        e.settle()
    view.leave()
    e.call("clear_mesh_component_selection")
    e.call("set_transform_mode", {"mode": "move", "geometry_edit_mode": "shared"})
    ball.place([0.0, 520.0, 0.0])
    box.place(home, view.rotation)


def vector_limit(e, view, dense):
    print("\n[display] the limit")
    counts = e.counts(VECTOR_DENSE)
    set_vectors(e, elements="all")
    center = [a - 3.0 * b for a, b in zip(view.eye, view.axes[2])]
    e.scene_call("set_node_transform", {"node_name": VECTOR_DENSE, "translation": center})
    chosen = counts["vertices"] // 2
    select(e, VECTOR_DENSE, "vertex", {chosen})
    state = vector_state(e, vector_limit=100000)
    limit = state["limit"]
    total = sum(len(p["groups"]) for p in e.scene_call("get_mesh_weld_state", {"node_name": VECTOR_DENSE, "vertices": [chosen]})["points"])
    check_true("more points than the limit", counts["vertices"] > limit, f"{counts['vertices']} points, limit {limit}")
    drawn = state["counts"]["selected"]["normal"] + state["counts"]["other"]["normal"]
    check_true("the limit is filled, the selected one is among them, with a gizmo", (drawn == state["vector_count"] == limit) and (state["gizmo_count"] == total == 1) and (state["counts"]["selected"]["normal"] == 1), str(state["counts"]))
    check_true("the reply says how many are left out", state["left_out"] == {"selected": 0, "other": counts["vertices"] - limit}, str(state["left_out"]))
    p     = e.positions(VECTOR_DENSE, [chosen])[chosen]
    point = [a + b for a, b in zip(center, p)]
    far   = max(math.dist(v["start"], point) for v in state["vectors"])
    check_true("the drawn ones are around the selected one", far < 2.0 * math.hypot(*p) - 1e-3, f"at most {far:.3f} away, the mesh is {2.0 * math.hypot(*p):.3f}")
    label = next((i["label"] for i in e.call("get_imgui_items", {"window": view.viewport["title"], "limit": 500})["items"] if "###vectors" in (i.get("label") or "")), "")
    check_true("the toolbar marks it", label.startswith("Vectors*"), label)
    middle = (view.viewport["x"] + 0.5 * view.viewport["width"], view.viewport["y"] + 0.5 * view.viewport["height"])
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": middle[0], "y": middle[1], "frame": 0}]})
    hovered = vector_state(e, vector_limit=100000)
    front   = [a + math.hypot(*p) * b for a, b in zip(center, view.axes[2])]
    nearest = lambda reply: max(math.dist(v["start"], front) for v in reply["vectors"] if v["strength"] == "other")
    check_true("with the pointer on the mesh, those around it", (nearest(hovered) < nearest(state)) and (hovered["gizmo_count"] == 1), f"{nearest(hovered):.3f} < {nearest(state):.3f}")
    e.call("select_all_mesh_components", {"scene_name": e.scene, "node_name": VECTOR_DENSE})
    state = vector_state(e)
    check_true("all selected: selected ones only, up to the limit", (state["counts"]["selected"]["normal"] == limit) and (state["gizmo_count"] == state["gizmos_left_out"] == 0) and (state["left_out"] == {"selected": counts["vertices"] - limit, "other": 0}), str(state["left_out"]))
    e.call("set_transform_mode", {"mode": "rotate_normals"})
    state = vector_state(e)
    e.call("set_transform_mode", {"mode": "move"})
    check_true("with Rotate Normals some of them have gizmos", (state["counts"]["selected"]["normal"] == limit) and (state["gizmos_left_out"] == limit - state["gizmo_limit"]) and (state["left_out"] == {"selected": counts["vertices"] - limit, "other": 0}), str(state["left_out"]))
    set_vectors(e, elements="selected")

    print("\n[display] hard edges beyond their limit")
    e.call("unweld_mesh_normals")
    e.settle()
    e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": view.viewport["x"] + 20, "y": view.viewport["y"] + view.viewport["height"] - 20, "frame": 0}]})
    e.call("clear_mesh_component_selection")
    front_vertex = min((dot(q, view.axes[2]) * -1.0, v) for v, q in dense_positions(e, counts["vertices"]).items())[1]
    select(e, VECTOR_DENSE, "vertex", {front_vertex})
    set_vectors(e, normals=False)
    e.call("set_mesh_component_mode", {"mode": "edge", "conversion": "expand"})
    e.call("wait_frames", {"frames": 3})
    path = os.path.join(OUTPUT, "display_hard_edges.png")
    e.call("capture_screenshot", {"path": path})
    with Image.open(path) as image:
        image = image.convert("RGB")
        cyan  = sum(1 for r, g, b in image.crop((int(middle[0]) - 40, int(middle[1]) - 40, int(middle[0]) + 40, int(middle[1]) + 40)).getdata() if (b > 150) and (g > 110) and (r < 110))
    check_true("those around the hovered or selected point are drawn", cyan > 300, f"{cyan} pixels of the hard edge color")
    set_vectors(e, normals=True)


def dense_positions(e, count):
    result = {}
    for first in range(0, count, 4096):
        result.update(e.positions(VECTOR_DENSE, list(range(first, min(count, first + 4096)))))
    return result


def run_display(e):
    e.scene = e.scene_names()[0]  # the scene the first viewport shows
    still = {"motion_mode": "none"}
    e.scene_call("create_shape", dict(still, shape="box", name=VECTOR_BOX, steps=[0, 0, 0]))
    e.scene_call("create_shape", dict(still, shape="uv_sphere", name=VECTOR_BALL, slice_count=12, stack_count=8, position=[0.0, 500.0, 0.0]))
    e.scene_call("create_shape", dict(still, shape="uv_sphere", name=VECTOR_DENSE, slice_count=192, stack_count=96, position=[0.0, 600.0, 0.0]))
    e.scene_call("create_shape", dict(still, shape="uv_sphere", name=VECTOR_BRUSH, slice_count=12, stack_count=8, add_brush=True, position=[0.0, 520.0, 0.0]))
    e.settle()
    e.scene_call("place_brush", {"brush_name": VECTOR_BRUSH, "name": VECTOR_TWIN, "position": [0.0, 530.0, 0.0], "motion_mode": "none"})
    e.settle()
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    e.call("set_transform_mode", {"mode": "move", "geometry_edit_mode": "shared"})
    view = Corner_view(e, VECTOR_BOX)
    box, ball = Vector_mesh(e, VECTOR_BOX), Vector_mesh(e, VECTOR_BALL)
    ball.place([0.0, 500.0, 0.0])
    box.place(view.translation, view.rotation)
    view.leave()  # another group may have left the pointer over the box, whose hovered vectors are drawn too
    vector_modes(e, view, box, ball)
    vector_settings(e, view, box)
    vector_updates(e, view, box)
    vector_marks(e, view, box)
    vector_forks(e, view, box)
    e.call("clear_mesh_component_selection")
    box.place([0.0, 510.0, 0.0])
    vector_limit(e, view, VECTOR_DENSE)
    e.call("clear_mesh_component_selection")
    e.scene_call("set_node_transform", {"node_name": VECTOR_DENSE, "translation": [0.0, 600.0, 0.0]})
    e.call("set_mesh_component_mode", {"mode": "object"})


GIZMO_BOX    = "ng_box"
GIZMO_SMOOTH = "ng_smooth"  # stores the smooth normals on its corners
GIZMO_POINT  = "ng_point"   # point_normals
GIZMO_BRUSH  = "ng_brush"   # corner_normals, with a second instance
GIZMO_TWIN   = "ng_brush_twin"
FRAME_MODES  = ("rotate_normals", "rotate_frames")
PLACES       = {  # rotation, scale of the node
    "plain":    ([0.0, 0.0, 0.0, 1.0], (1.0, 1.0, 1.0)),
    "stretched": (quaternion(normalized([1.0, 2.0, 0.5]), 50.0), (1.0, 2.5, 0.6)),
    "mirrored": (quaternion(normalized([0.3, -1.0, 0.8]), 110.0), (-1.4, 0.7, 1.0))
}
TURN         = quaternion(normalized([0.4, 1.0, -0.7]), 35.0)
NO_TURN      = [0.0, 0.0, 0.0, 1.0]


class Frame_drag(Component_drag):
    """A frame rotation held over MCP: a step is the turn from the start, in the world."""

    def edit(self, turn):
        return super().edit(self.rotation if turn == NO_TURN else multiplied(turn, self.rotation))


class Frame_state:
    """What an edit may change of some nodes, for exact comparison."""

    def __init__(self, e, nodes):
        self.e, self.nodes = e, nodes
        self.gpu        = {n: e.gpu_copies(n) for n in nodes}
        self.attributes = {n: e.attributes(n) for n in nodes}
        self.style      = {n: e.frames(n, corners=[0])["normal_style"] for n in nodes}

    def differences(self, other):
        result = {n: changed_by_copy(self.gpu[n], other.gpu[n]) for n in self.nodes}
        result.update({f"{n} attributes": True for n in self.nodes if self.attributes[n] != other.attributes[n]})
        result.update({f"{n} style": True for n in self.nodes if self.style[n] != other.style[n]})
        return {key: value for key, value in result.items() if value}


def shown_vectors(mesh, corners):
    mesh.read()
    return {(c, kind): mesh.direction(c, kind) for c in corners for kind in KINDS}


def turned_vector(mesh, named, before, after, corner, kind, turn, frames):
    """What a vector shown before is after a turn in the world of the named corners, of whole frames or of the normals."""
    if corner not in named:
        return before[corner, kind]
    if (kind == "normal") or frames:
        return rotated(turn, before[corner, kind])
    # Square to the new normal in the mesh, which is square on the screen too; the bitangent follows from both.
    n = normalized([dot(row, after[corner, "normal"]) for row in zip(*mesh.matrix)])
    t = normalized([dot(row, before[corner, "tangent"]) for row in inverted(mesh.matrix)])
    tangent = normalized([dot(row, [a - dot(t, n) * b for a, b in zip(t, n)]) for row in mesh.matrix])
    if kind == "tangent":
        return tangent
    return [mesh.frames[corner]["handedness"] * x for x in cross(after[corner, "normal"], tangent)]


def check_turn(e, label, mesh, mode, elements, transform_mode, turn=TURN, style="corner_normals"):
    """One frame rotation of one mesh: what is shown while held, held against committed, undo, redo, cancel."""
    node, others = mesh.node, sorted(mesh.topology.corner_vertex)
    named = mesh.topology.named(mode, elements)
    components = {Topology.KINDS[mode]: [list(x) if mode == "edge" else x for x in sorted(elements)]}
    start, entries = Frame_state(e, [node]), e.undo_entries()
    before = shown_vectors(mesh, others)
    drag   = Frame_drag(e, node, mode, transform_mode, **components)
    selection = selection_of(e, node)
    for step in (quaternion([1.0, 0.0, 0.0], -80.0), NO_TURN, turn):
        drag.step(step)
    held_shown = mesh.check(f"{label}, held", mode, elements, KINDS, True)
    after      = shown_vectors(mesh, others)
    mesh.weld.check_state(f"{label}, held", e.gpu(node))
    held    = Frame_state(e, [node])
    largest = max(angle(after[key], turned_vector(mesh, named, before, after, *key, turn, transform_mode == "rotate_frames")) for key in after)
    square  = max(abs(dot(after[c, "normal"], after[c, "tangent"])) for c in named)
    check_true(f"{label}: the vectors on the screen turn by the dragged rotation, others stay", (largest < 0.01) and (square < 1e-5),
               f"{len(named)} of {len(others)} corners, off by {largest:.4f} degrees, tangent off square {square:.1e}")
    changed = changed_by_copy(start.gpu[node], held.gpu[node])
    check_true(f"{label}: the fill and the solid wireframe copy change", set(changed) == {"vertex", "expanded_vertex"}, str(changed))
    drag.commit(turn)
    committed = Frame_state(e, [node])
    check_true(f"{label}: held equals committed", not held.differences(committed) and (committed.style[node] == style), str(held.differences(committed)))
    name = "Rotate Normals" if transform_mode == "rotate_normals" else "Rotate Frames"
    check_true(f"{label}: one undo entry, selection kept", (e.undo_entries() == entries + [name]) and (selection_of(e, node) == selection), str(e.undo_entries()[len(entries):]))
    e.undo()
    check_true(f"{label}: undo is exact", not start.differences(Frame_state(e, [node])))
    e.redo()
    check_true(f"{label}: redo is exact", not committed.differences(Frame_state(e, [node])))
    e.undo()
    drag = Frame_drag(e, node, mode, transform_mode, **components)
    drag.step(turn)
    drag.cancel()
    check_true(f"{label}: cancel is exact and adds nothing", not start.differences(Frame_state(e, [node])) and (e.undo_entries() == entries))
    mesh.weld.check_state(f"{label}, cancelled", start.gpu[node]["vertex"])
    return held_shown


def gizmo_modes(e, box, smooth, point):
    print("\n[gizmo] each component mode, both rotations, three kinds of node")
    edge  = min(box.topology.edge_corners)
    ring  = next(f for f, (corners, _) in enumerate(smooth.topology.facets) if len(corners) == 4)
    cases = [
        ("point",  box,    "vertex", {7},                                        "rotate_normals", "plain"),
        ("point",  box,    "vertex", {7, 2},                                     "rotate_frames",  "stretched"),
        ("corner", box,    "corner", {5, 9},                                     "rotate_normals", "mirrored"),
        ("corner", smooth, "corner", {smooth.topology.facets[ring][0][1]},       "rotate_frames",  "plain"),
        ("edge",   box,    "edge",   {edge},                                     "rotate_normals", "stretched"),
        ("edge",   smooth, "edge",   {min(smooth.topology.edge_corners)},        "rotate_frames",  "mirrored"),
        ("face",   box,    "face",   {2},                                        "rotate_frames",  "stretched"),
        ("face",   smooth, "face",   {ring, ring + 1},                           "rotate_normals", "mirrored"),
        ("point_normals face",  point, "face",   {ring},                         "rotate_normals", "stretched"),
        ("point_normals point", point, "vertex", {10},                           "rotate_frames",  "mirrored"),
    ]
    for label, mesh, mode, elements, transform_mode, place in cases:
        rotation, scale = PLACES[place]
        mesh.place(mesh.home, rotation, scale)
        check_turn(e, f"{label} ({mesh.node}), {transform_mode}, {place}", mesh, mode, elements, transform_mode)
        mesh.place(mesh.home)

    print("\n[gizmo] splits stay, no turn adds nothing")
    corners = [c for c, v in box.topology.corner_vertex.items() if v == 7]
    apart   = lambda shown: [angle(shown[a, "normal"], shown[b, "normal"]) for i, a in enumerate(corners) for b in corners[:i]]
    before  = apart(shown_vectors(box, corners))
    drag    = Frame_drag(e, GIZMO_BOX, "vertex", "rotate_normals", vertices=[7])
    drag.step(TURN)
    after = apart(shown_vectors(box, corners))
    check_true("the normals of a box point stay 90 degrees apart", all(abs(a - 90.0) < 0.01 for a in before + after), str(after))
    drag.cancel()
    entries = e.undo_entries()
    start = Frame_state(e, [GIZMO_BOX, GIZMO_POINT])
    for label, node, steps in (("no turn", GIZMO_BOX, [NO_TURN]), ("back to the start", GIZMO_BOX, [TURN, NO_TURN]), ("back to the start, point_normals", GIZMO_POINT, [TURN, NO_TURN])):
        drag = Frame_drag(e, node, "vertex", "rotate_frames", vertices=[7])
        for step in steps:
            drag.step(step)
        drag.commit(steps[-1])
        check_true(f"{label}: no undo entry, nothing changes", (e.undo_entries() == entries) and not start.differences(Frame_state(e, start.nodes)))
    axis = shown_vectors(box, corners[:1])[corners[0], "normal"]
    drag = Frame_drag(e, GIZMO_BOX, "corner", "rotate_normals", corners=corners[:1])
    drag.commit(quaternion(axis, 60.0))
    check_true("a normal turned about itself: no undo entry", (e.undo_entries() == entries) and not start.differences(Frame_state(e, start.nodes)))


def gizmo_unturned(e, box, smooth, point, brush):
    print("\n[gizmo] a corner whose frame does not turn is not part of the edit")
    # The turn is about the normal of the first corner.
    corners   = [c for c, v in box.topology.corner_vertex.items() if v == 7]
    pole      = next(v for v, p in point.positions.items() if abs(p[1]) > 0.99 * max(abs(q[1]) for q in point.positions.values()))
    ring      = next(f for f, (_, ring) in enumerate(point.topology.facets) if pole in ring)
    of_ring   = sorted(point.topology.facets[ring][0], key=lambda c: point.topology.corner_vertex[c] != pole)
    cases     = [
        ("box point",          [(GIZMO_BOX,   "corner", corners)]),
        ("point_normals face", [(GIZMO_POINT, "corner", of_ring)]),
        ("two meshes, one of them unturned", [(GIZMO_SMOOTH, "corner", sorted(smooth.topology.facets[ring][0])), (GIZMO_POINT, "corner", of_ring[:1])]),
        ("the unturned one shares its Geometry", [(GIZMO_SMOOTH, "corner", sorted(smooth.topology.facets[ring][0])), (GIZMO_BRUSH, "corner", of_ring[:1])]),
    ]
    meshes = {GIZMO_BOX: box, GIZMO_POINT: point, GIZMO_SMOOTH: smooth, GIZMO_BRUSH: brush}
    for label, parts in cases:
        nodes = [node for node, _, _ in parts]
        still, unturned = parts[-1][0], parts[-1][2][0]
        start, entries  = Frame_state(e, nodes), e.undo_entries()
        axis  = shown_vectors(meshes[still], [unturned])[unturned, "normal"]
        for i, (node, mode, named) in enumerate(parts[:-1]):
            select(e, node, mode, set(named), extend=i > 0)
        drag = Frame_drag(e, still, "corner", "rotate_normals", corners=parts[-1][2], extend=len(parts) > 1)
        drag.step(quaternion(axis, 60.0))
        held = Frame_state(e, nodes)
        drag.commit(quaternion(axis, 60.0))
        committed = Frame_state(e, nodes)

        def stored(state):
            element = next(x for x in state.attributes[still][0] if x["index"] == unturned)
            return element["attributes"]

        if len(parts) > 1:
            own = [{key: value for key, value in start.differences(state).items() if key.startswith(still)} for state in (held, committed)]
            check_true(f"{label}: the unturned mesh stays as it was, held and committed", not any(own), str(own))
        else:
            expected = dict(stored(start))
            if start.style[still] != "corner_normals":
                expected["corner_normal"] = stored(committed)["corner_normal"]  # the style changes: every corner stores the normal it shows
            check_true(f"{label}: the corner keeps what it stores, held and committed", (stored(held) == expected) and (stored(committed) == expected), f"{expected} {stored(held)} {stored(committed)}"[:400])
        if still == GIZMO_BRUSH:
            e.call("set_transform_mode", {"geometry_edit_mode": "shared"})
            shared = Frame_drag(e, GIZMO_TWIN, "corner", "rotate_normals", corners=[40])
            shared.step(TURN)
            check_true(f"{label}: and shares it still", bool(changed_by_copy(start.gpu[still], e.gpu_copies(still))))
            shared.cancel()
            e.call("set_transform_mode", {"geometry_edit_mode": "fork"})
        check_true(f"{label}: held equals committed, one undo entry", not held.differences(committed) and bool(start.differences(committed)) and (len(e.undo_entries()) == len(entries) + 1), str(held.differences(committed)))
        e.undo()
        check_true(f"{label}: undo is exact", not start.differences(Frame_state(e, nodes)))


def gizmo_locked(e):
    print("\n[gizmo] a mesh locked after its selection, normals off")
    set_vectors(e, normals=False)
    node_id = e.frames(GIZMO_BOX, corners=[0])["node_id"]
    select(e, GIZMO_BOX, "corner", {5})
    shown = []
    for enabled in (None, True, False):
        if enabled is not None:
            e.scene_call("set_item_flags", {"ids": [node_id], "flags": ["lock_edit"], "enabled": enabled})
        e.call("wait_frames", {"frames": 3})
        shown.append(bool(e.call("get_transform_handles")["handles"]))
    check_true("the lock hides the gizmo and its end shows it", shown == [True, False, True], str(shown))
    set_vectors(e, normals=True)
    e.call("wait_frames", {"frames": 3})
    check_true("with the normals on their gizmos take its place", e.call("get_transform_handles")["handles"] == [] and vector_state(e)["gizmo_count"] == 1)


def gizmo_several(e, box, smooth):
    print("\n[gizmo] several meshes")
    nodes = [GIZMO_BOX, GIZMO_SMOOTH]
    box.place(box.home, *PLACES["stretched"])
    smooth.place(smooth.home, *PLACES["mirrored"])
    start, entries = Frame_state(e, nodes), e.undo_entries()
    before = [shown_vectors(mesh, [c for c, v in mesh.topology.corner_vertex.items() if v == 7]) for mesh in (box, smooth)]

    def hold():
        select(e, GIZMO_SMOOTH, "vertex", {7})
        drag = Frame_drag(e, GIZMO_BOX, "vertex", "rotate_frames", vertices=[7], extend=True)
        drag.step(TURN)
        return drag

    drag  = hold()
    after = [shown_vectors(mesh, [c for c, v in mesh.topology.corner_vertex.items() if v == 7]) for mesh in (box, smooth)]
    off   = max(angle(b[key], rotated(TURN, a[key])) for a, b in zip(before, after) for key in a)
    held  = Frame_state(e, nodes)
    drag.commit(TURN)
    check_true("two meshes turn together", off < 0.01, f"off by {off:.4f} degrees")
    check_true("held equals committed, one undo entry", not held.differences(Frame_state(e, nodes)) and (e.undo_entries() == entries + ["Rotate Frames"]), f"{held.differences(Frame_state(e, nodes))} {e.undo_entries()[len(entries):]}")
    e.undo()
    check_true("one undo restores both", not start.differences(Frame_state(e, nodes)))
    e.redo()
    check_true("redo is exact", not held.differences(Frame_state(e, nodes)))
    e.undo()
    hold().cancel()
    check_true("cancel restores both", not start.differences(Frame_state(e, nodes)) and (e.undo_entries() == entries))
    for mesh in (box, smooth):
        mesh.place(mesh.home)


def gizmo_instances(e):
    print("\n[gizmo] instances of a brush: Shared and Fork")
    nodes, entries = [GIZMO_BRUSH, GIZMO_TWIN], e.undo_entries()
    start = Frame_state(e, nodes)
    for edit_mode in ("shared", "fork"):
        e.call("set_transform_mode", {"geometry_edit_mode": edit_mode})
        drag = Frame_drag(e, GIZMO_BRUSH, "face", "rotate_normals", facets=[14])
        selection = selection_of(e, GIZMO_BRUSH)
        drag.step(TURN)
        held = Frame_state(e, nodes)

        def twin_is_right(state):
            return not (changed_by_copy(state.gpu[GIZMO_BRUSH], state.gpu[GIZMO_TWIN]) if edit_mode == "shared" else changed_by_copy(start.gpu[GIZMO_TWIN], state.gpu[GIZMO_TWIN]))

        check_true(f"{edit_mode}: held, the twin {'turns with it' if edit_mode == 'shared' else 'keeps its bytes'}", twin_is_right(held) and changed_by_copy(start.gpu[GIZMO_BRUSH], held.gpu[GIZMO_BRUSH]))
        drag.commit(TURN)
        after = Frame_state(e, nodes)
        check_true(f"{edit_mode}: held equals committed, both instances", not held.differences(after), str(held.differences(after)))
        check_true(f"{edit_mode}: one undo entry, selection kept", (len(e.undo_entries()) == len(entries) + 1) and (selection_of(e, GIZMO_BRUSH) == selection))
        select(e, GIZMO_BRUSH, "face", {3})
        selection = selection_of(e, GIZMO_BRUSH)
        e.undo()
        check_true(f"{edit_mode}: undo is exact, a selection made after the edit stays", not start.differences(Frame_state(e, nodes)) and (selection_of(e, GIZMO_BRUSH) == selection))
        e.redo()
        check_true(f"{edit_mode}: and through the redo", selection_of(e, GIZMO_BRUSH) == selection)
        check_true(f"{edit_mode}: redo is exact", not after.differences(Frame_state(e, nodes)))
        e.undo()
        drag = Frame_drag(e, GIZMO_BRUSH, "face", "rotate_normals", facets=[14])
        selection = selection_of(e, GIZMO_BRUSH)
        drag.step(TURN)
        drag.cancel()
        check_true(f"{edit_mode}: cancel is exact", not start.differences(Frame_state(e, nodes)) and (e.undo_entries() == entries) and (selection_of(e, GIZMO_BRUSH) == selection))
    e.set_frames(GIZMO_BRUSH, corners=[40], normal=[0.0, 0.0, 1.0])
    forked = Frame_state(e, nodes)
    check_true("fork: set_mesh_corner_frames leaves the twin", changed_by_copy(start.gpu[GIZMO_BRUSH], forked.gpu[GIZMO_BRUSH]) and not changed_by_copy(start.gpu[GIZMO_TWIN], forked.gpu[GIZMO_TWIN]))
    e.undo()
    e.set_frames_in_one_frame((GIZMO_BRUSH, {"corners": [40], "normal": [0.0, 0.0, 1.0]}), (GIZMO_BRUSH, {"corners": [60], "normal": [1.0, 0.0, 0.0]}))
    streams = e.gpu(GIZMO_BRUSH)
    check_close("fork: two sets queued in one frame, the first", gpu_vertex(streams, "normal", 40), [0.0, 0.0, 1.0])
    check_close("fork: two sets queued in one frame, the second", gpu_vertex(streams, "normal", 60), [1.0, 0.0, 0.0])
    e.undo()
    e.undo()
    check_true("fork: their undo is exact", not start.differences(Frame_state(e, nodes)))

    print("\n[gizmo] the single instance of a brush, Fork")
    single, second = "ng_single", "ng_second"
    e.scene_call("create_shape", {"shape": "uv_sphere", "slice_count": 12, "stack_count": 8, "motion_mode": "none", "name": single, "add_brush": True, "position": [0.0, 0.0, 30.0]})
    e.settle()
    pristine = e.gpu_copies(single)
    edits = {
        "normal rotation": lambda: Frame_drag(e, single, "vertex", "rotate_normals", vertices=[20]).commit(TURN),
        "vertex move":     lambda: Component_drag(e, single, "vertex", vertices=[20]).commit(MOVE),
        "vertex slide":    lambda: Component_drag(e, single, "vertex", "vertex_slide", vertices=[20]).commit([0.0, 0.3, 0.0]),
        "unweld":          lambda: (select(e, single, "vertex", {20}), e.call("unweld_mesh_normals"), e.settle()),
    }
    for label, edit in edits.items():
        edit()
        edited = e.gpu_copies(single)
        e.scene_call("place_brush", {"brush_name": single, "name": second, "position": [4.0, 0.0, 30.0], "motion_mode": "none"})
        e.settle()
        frames_of = lambda node: [(x["corner"], x["normal"], x["tangent"]) for x in e.all_frames(node)["corners"]]
        placed, shown = e.gpu_copies(second), frames_of(second)
        check_true(f"{label}: a second instance has the shape of the brush", changed_by_copy(pristine, edited) and not changed_by_copy(pristine, placed), str(changed_by_copy(pristine, placed)))
        off = max(angle(n, gpu_vertex(placed["vertex"], "normal", c)) for c, n, _ in shown)
        check_true(f"{label}: its Geometry agrees with its vertices", off < 0.01, f"{off:.4f} degrees")
        e.undo()
        e.undo()
        check_true(f"{label}: undone", not changed_by_copy(pristine, e.gpu_copies(single)))


def gizmo_ends(e, box):
    print("\n[gizmo] settings, refusals, what ends a held rotation")
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    e.call("set_transform_mode", {"mode": "extrude"})
    modes = []
    for mode in ("corner", "face", "corner"):
        e.call("set_mesh_component_mode", {"mode": mode})
        modes.append(e.call("get_transform_state")["transform_mode"])
        if len(modes) == 1:
            e.call("set_transform_mode", {"mode": "rotate_frames"})
    check_true("corner mode keeps a transform mode of its own", modes[1:] == ["extrude", "rotate_frames"] and (modes[0] in FRAME_MODES), str(modes))
    e.call("set_transform_mode", {"mode": "rotate_normals"})
    start, entries = Frame_state(e, [GIZMO_BOX]), e.undo_entries()
    for mode in ("vertex", "corner"):
        drag = Frame_drag(e, GIZMO_BOX, mode, "rotate_normals", **{Topology.KINDS[mode]: [5]})
        for key in ("translation", "scale", "skew"):
            check_refused(f"{key} in {mode} mode", lambda: e.call("transform_selection", {key: [1.5, 1.0, 1.0]}), "rotation_xyzw only")
    drag.step(TURN)
    check_refused("undo while held", lambda: e.call("undo"), "in progress")
    check_refused("weld while held", lambda: e.call("weld_mesh_normals"), "no running component edit")
    drag.cancel()
    ends = {
        "component mode change":  lambda: e.call("set_mesh_component_mode", {"mode": "edge"}),
        "transform mode change":  lambda: e.call("set_transform_mode", {"mode": "rotate_normals"}),
        "selection change":       lambda: select(e, GIZMO_BOX, "vertex", {3}),
    }
    for label, act in ends.items():
        Frame_drag(e, GIZMO_BOX, "vertex", "rotate_frames", vertices=[5]).step(TURN)
        act()
        e.settle()
        cancelled = e.call("cancel_component_edit")["cancelled"]
        named = selection_of(e, GIZMO_BOX)["vertex"]
        # One point makes no edge, so edge mode keeps nothing of it.
        wanted = {"component mode change": set(), "selection change": {3}}.get(label, {5})
        check_true(f"{label}: the selection is what the user made it", named == wanted, str(named))
        check_true(f"{label}: cancels exactly", (not cancelled) and not start.differences(Frame_state(e, [GIZMO_BOX])) and (e.undo_entries() == entries), str(cancelled))
    for label, hold in (("rotation", lambda: Frame_drag(e, GIZMO_BRUSH, "vertex", "rotate_frames", vertices=[5]).step(TURN)),
                        ("move",     lambda: Component_drag(e, GIZMO_BRUSH, "vertex", vertices=[5]).step(MOVE))):
        brush = Frame_state(e, [GIZMO_BRUSH])
        hold()
        e.scene_call("delete_nodes", {"ids": [e.frames(GIZMO_BRUSH, corners=[0])["node_id"]]})
        e.settle()
        cancelled = e.call("cancel_component_edit")["cancelled"]
        e.undo()
        check_true(f"the node deleted during a {label}: cancels, its undo brings it back as it was", (not cancelled) and not brush.differences(Frame_state(e, [GIZMO_BRUSH])), str(cancelled))
    before, scene = e.scene_names(), e.scene
    e.call("create_scene")
    e.scene = e.wait_new_scene(before)
    e.scene_call("create_shape", {"shape": "box", "name": "ng_closing", "motion_mode": "none"})
    e.settle()
    Frame_drag(e, "ng_closing", "vertex", "rotate_normals", vertices=[0]).step(TURN)
    closing, e.scene = e.scene, scene
    e.call("close_scene", {"scene_name": closing})
    e.wait_for("the scene to close", lambda: closing not in e.scene_names())
    check_true("scene close: ends it", not e.call("cancel_component_edit")["cancelled"])


def gizmo_pointer(e, view, box):
    print("\n[gizmo] a pointer drag on a rotate handle, snapped, and Escape; normals off")
    set_vectors(e, normals=False)
    corner = view_corner(view, box.topology)
    e.call("set_mesh_component_mode", {"mode": "corner"})
    select(e, GIZMO_BOX, "corner", {corner})
    e.call("wait_frames", {"frames": 3})
    start, entries = Frame_state(e, [GIZMO_BOX]), e.undo_entries()
    before  = shown_vectors(box, [corner])
    handles = e.call("get_transform_handles")
    names   = sorted({h["handle"] for h in handles["handles"]})
    check_true("the gizmo has rotate handles only", bool(names) and all(name.startswith("Rotate") for name in names), str(names))
    ring    = max(handles["handles"], key=lambda h: abs(dot(h["ring_axis"], view.axes[2])))  # seen from the front
    center  = (handles["anchor"]["x"], handles["anchor"]["y"])
    dx, dy  = ring["x"] - center[0], ring["y"] - center[1]
    a       = math.radians(50.0)
    to      = [center[0] + 1.3 * (dx * math.cos(a) - dy * math.sin(a)), center[1] + 1.3 * (dx * math.sin(a) + dy * math.cos(a))]

    def turn_of():
        return angle(before[corner, "normal"], shown_vectors(box, [corner])[corner, "normal"])

    def across(degrees):
        """How far the normal goes when it turns by degrees about the ring's axis."""
        return angle(before[corner, "normal"], rotated(quaternion(ring["ring_axis"], degrees), before[corner, "normal"]))

    marks_before = shown_marks(e, view, box.topology, "gizmo_pointer_before", None)
    e.call("mouse_drag", {"from": [ring["x"], ring["y"]], "to": to, "frames": 8, "hold": True})
    held, turn = Frame_state(e, [GIZMO_BOX]), turn_of()
    marks_held = shown_marks(e, view, box.topology, "gizmo_pointer_held", None)
    e.call("mouse_release", {"button": "left"})
    e.settle()
    view.leave()
    marks_after = shown_marks(e, view, box.topology, "gizmo_pointer_after", None)
    check_true("no marks during the pointer drag, all of them before and after", all(marks_before.values()) and not any(marks_held.values()) and (marks_after == marks_before), f"{marks_before} {marks_held} {marks_after}")
    check_true(f"dragging {ring['handle']} turns the normal", (0.5 * across(50.0) < turn < across(75.0)), f"{turn:.2f} degrees")
    check_true("release: held equals committed, one undo entry", not held.differences(Frame_state(e, [GIZMO_BOX])) and (e.undo_entries() == entries + ["Rotate Normals"]), str(e.undo_entries()[len(entries):]))
    e.undo()
    check_true("undo is exact", not start.differences(Frame_state(e, [GIZMO_BOX])))
    e.call("mouse_drag", {"from": [ring["x"], ring["y"]], "to": to, "frames": 8, "hold": True, "modifiers": ["ctrl"]})
    snapped = turn_of()
    check_true("Ctrl snaps the rotation", snapped != turn, f"{snapped:.3f}, free {turn:.3f}")
    e.call("key_press", {"key": "escape"})
    e.call("wait_frames", {"frames": 2})
    check_true("Escape: cancels exactly", not start.differences(Frame_state(e, [GIZMO_BOX])))
    e.call("mouse_release", {"button": "left"})
    e.settle()
    check_true("and the release adds nothing", not start.differences(Frame_state(e, [GIZMO_BOX])) and (e.undo_entries() == entries))
    set_vectors(e, normals=True)


def ring_places(gizmo, kind, count=48):
    """Points around the ring that turns about an axis of a frame gizmo."""
    a, b = (gizmo[other] for other in KINDS if other != kind)
    return [[c + gizmo["radius"] * (math.cos(x) * u + math.sin(x) * v) for c, u, v in zip(gizmo["center"], a, b)] for x in (2.0 * math.pi * i / count for i in range(count))]


def is_ring_color(kind, color):
    r, g, b = color
    return {"normal": b > max(r, g) + 60, "tangent": r > max(g, b) + 60, "bitangent": g > max(r, b) + 40}[kind]


def ring_pixels(view, image, gizmo, kind):
    """At how many of 48 places around a ring the image has its color; the arcs behind the other rings are not drawn."""
    count = 0
    for x, y in (view.window_of(place) for place in ring_places(gizmo, kind)):
        count += any(is_ring_color(kind, image.getpixel((round(x) + dx, round(y) + dy))) for dx in (-1, 0, 1) for dy in (-1, 0, 1))
    return count


def gizmo_images(e, view, box, smooth):
    print("\n[gizmo] images before, held and after; the curvature view while held")
    home, turn = view.translation, view.rotation
    smooth.place([a - 1.6 * b + 0.5 * c for a, b, c in zip(home, view.axes[2], view.axes[1])], turn)
    box.place([0.0, 520.0, 0.0])
    away = {"type": "mouse_move", "x": view.viewport["x"] + 20, "y": view.viewport["y"] + view.viewport["height"] - 20, "frame": 0}
    e.call("inject_input_events", {"events": [away]})
    set_vectors(e, elements="selected", tangents=True)
    facing = max(range(len(smooth.topology.facets)), key=lambda f: dot(
        rotated(turn, [sum(smooth.positions[v][i] for v in smooth.topology.facets[f][1]) for i in range(3)]), view.axes[2]))
    images = Curvature_images(e)
    for transform_mode in FRAME_MODES:
        def shot(name):
            e.call("wait_frames", {"frames": 3})
            path = os.path.abspath(os.path.join(OUTPUT, f"gizmo_{transform_mode}_{name}.png"))
            e.call("capture_screenshot", {"path": path})
            curvature = images.pixels(f"{transform_mode}_{name}", smooth.translation, [3.0 * a for a in view.axes[2]])
            with Image.open(path) as image:
                box_of = (view.viewport["x"], view.viewport["y"] + 40, view.viewport["x"] + view.viewport["width"], view.viewport["y"] + view.viewport["height"])
                return image.convert("RGB").crop(tuple(int(x) for x in box_of)).tobytes(), curvature

        entries = e.undo_entries()
        drag    = Frame_drag(e, GIZMO_SMOOTH, "face", transform_mode, facets=[facing])
        before  = shot("before")
        drag.step(quaternion(view.axes[1], -40.0))
        held = shot("held")
        gizmos = vector_state(e, gizmo_limit=100)["gizmos"]
        with Image.open(os.path.join(OUTPUT, f"gizmo_{transform_mode}_held.png")) as image:
            drawn = [ring_pixels(view, image.convert("RGB"), g, "normal") for g in gizmos]
        check_true(f"{transform_mode}: the gizmos of the held normals are drawn with their frames", (len(drawn) == 4) and min(drawn) >= 12, f"{drawn} of 48 places of the rings about the normals")
        drag.commit(quaternion(view.axes[1], -40.0))
        after   = shot("after")
        changed = sum(1 for x, t in before[1].items() if abs(held[1].get(x, t) - t) > 0.01)
        check_true(f"{transform_mode}: a held step changes the viewport and the curvature image", (before[0] != held[0]) and (changed > 200), f"{changed} pixels of the curvature image")
        off = max(abs(after[1].get(x, t) - t) for x, t in held[1].items())
        check_true(f"{transform_mode}: the curvature image of the committed edit is that of the held one", off < 0.05, f"off by {off:.4f}")
        check_true(f"{transform_mode}: one undo entry", len(e.undo_entries()) == len(entries) + 1)
        e.undo()
    set_vectors(e, tangents=False)
    smooth.place(smooth.home)
    box.place(home, turn)


def run_gizmo(e):
    e.scene = e.scene_names()[0]  # the scene the first viewport shows
    ball  = {"shape": "uv_sphere", "slice_count": 12, "stack_count": 8, "motion_mode": "none"}
    homes = {GIZMO_BOX: [0.0, 700.0, 0.0], GIZMO_SMOOTH: [5.0, 700.0, 0.0], GIZMO_POINT: [10.0, 700.0, 0.0], GIZMO_BRUSH: [15.0, 700.0, 0.0]}
    e.scene_call("create_shape", {"shape": "box", "name": GIZMO_BOX, "steps": [0, 0, 0], "motion_mode": "none"})
    for name in (GIZMO_SMOOTH, GIZMO_POINT, GIZMO_BRUSH):
        e.scene_call("create_shape", dict(ball, name=name, add_brush=name == GIZMO_BRUSH))
    e.settle()
    e.scene_call("place_brush", {"brush_name": GIZMO_BRUSH, "name": GIZMO_TWIN, "position": [20.0, 700.0, 0.0], "motion_mode": "none"})
    e.settle()
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    e.call("set_transform_mode", {"mode": "move", "geometry_edit_mode": "shared"})
    weld = Weld_mesh(e, GIZMO_SMOOTH)
    flat = weld.view.facet_normals(e.gpu(GIZMO_SMOOTH))
    corners = sorted(weld.view.corner_vertex)
    smooth_frames = [{"normal": weld.smooth(flat, weld.point_corners[weld.view.corner_vertex[c]])} for c in corners]
    for node in (GIZMO_SMOOTH, GIZMO_BRUSH):
        e.set_frames(node, corners=corners, frames=smooth_frames)
    e.call("set_transform_mode", {"geometry_edit_mode": "fork"})
    meshes = {name: Vector_mesh(e, name) for name in (GIZMO_BOX, GIZMO_SMOOTH, GIZMO_POINT, GIZMO_BRUSH)}
    for name, mesh in meshes.items():
        mesh.home, mesh.weld = homes[name], Weld_mesh(e, name)
        mesh.place(mesh.home)
    set_vectors(e, elements="all", normals=True, tangents=True, bitangents=True)
    box, smooth, point, brush = meshes.values()
    check_true("the point sphere shows point_normals", e.frames(GIZMO_POINT, corners=[0])["normal_style"] == "point_normals")
    gizmo_modes(e, box, smooth, point)
    gizmo_unturned(e, box, smooth, point, brush)
    gizmo_several(e, box, smooth)
    gizmo_instances(e)
    gizmo_ends(e, box)
    set_vectors(e, elements="selected", tangents=False, bitangents=False)
    view = Corner_view(e, GIZMO_BOX)
    box.place(view.translation, view.rotation)
    gizmo_locked(e)
    gizmo_pointer(e, view, box)
    gizmo_images(e, view, box, smooth)
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    e.call("set_transform_mode", {"mode": "move", "geometry_edit_mode": "fork"})
    e.call("clear_mesh_component_selection")
    box.place(box.home)
    e.call("set_mesh_component_mode", {"mode": "object"})


HELD_BOX    = "nh_box"
HELD_BRUSH  = "nh_brush"   # with a second instance
HELD_TWIN   = "nh_brush_twin"
HELD_PIECE  = "nh_piece"   # a kit piece
HELD_GRAPH  = "nh_graph"   # shows the output of a geometry graph
HOLDS = {  # what is held: (the class, the transform mode, the step)
    "rotation": (Frame_drag,     "rotate_normals", TURN),
    "move":     (Component_drag, "move",           [0.2, 0.3, 0.1]),
    "extrude":  (Component_drag, "extrude",        [0.2, 0.3, 0.1]),
}
EDIT_ENTRIES = ("Rotate", "Move", "Extrude", "Fork", "Set")  # how the undo entries of these edits begin


def hold(e, name, node, **args):
    kind, transform_mode, step = HOLDS[name]
    drag = kind(e, node, "face", transform_mode, facets=[2], **args)
    drag.step(step)
    return drag


def is_held(e):
    """Whether a component edit was still held; it is not afterwards."""
    held = e.call("cancel_component_edit")["cancelled"]
    e.settle()
    return held


def held_replaced(e, sources):
    print("\n[held] a held edit ends when a mesh gets another Geometry")
    for source, (node, change, back) in sources.items():
        def run(call):
            e.call(*call)
            if source == "geometry graph":
                e.call("get_geometry_graph")  # answers when the graph is evaluated
            e.settle()

        run(change)
        changed = Frame_state(e, [node])
        run(back)
        start = Frame_state(e, [node, HELD_BOX])
        check_true(f"{source}: the change gives it another mesh", bool(changed.differences(Frame_state(e, [node]))))
        for name, (_, _, step) in HOLDS.items():
            for edit_mode in ("fork", "shared"):
                e.call("set_transform_mode", {"geometry_edit_mode": edit_mode})
                for case in ("still held", "released in that frame", "with a second mesh"):
                    if (case == "released in that frame") and (source != "kit piece"):
                        continue  # the graph shows its result in a later frame
                    label   = f"{source}, {name}, {edit_mode}, {case}"
                    entries = e.undo_entries()
                    if case == "with a second mesh":
                        select(e, HELD_BOX, "face", {2})
                        hold(e, name, node, extend=True)
                    else:
                        drag = hold(e, name, node)
                    if case == "released in that frame":
                        e.call("batch", {"entries": "each", "calls": [
                            {"tool": change[0], "arguments": change[1]}, {"tool": "transform_selection", "arguments": dict(drag.edit(step), end_edit=True)}]})
                        e.settle()
                    else:
                        run(change)
                    check_true(f"{label}: it is not held any more", not is_held(e))
                    after = Frame_state(e, [node])
                    check_true(f"{label}: the new mesh as without the edit", not changed.differences(after), str(changed.differences(after))[:300])
                    added = e.undo_entries()[len(entries):]
                    check_true(f"{label}: no undo entry of the edit", not any(x.startswith(EDIT_ENTRIES) for x in added), str(added))
                    if (source == "kit piece") and (name != "extrude"):
                        e.undo()
                        check_true(f"{label}: undo of the change shows the start", not start.differences(Frame_state(e, start.nodes)), str(start.differences(Frame_state(e, start.nodes)))[:300])
                    run(back)
                    after = Frame_state(e, start.nodes)
                    check_true(f"{label}: and back, every mesh as at the start", not start.differences(after), str(start.differences(after))[:300])
    e.call("set_transform_mode", {"geometry_edit_mode": "fork"})


def held_operation(e):
    print("\n[held] an operation of the undo stack replaces the Geometry")
    for node, twins in ((HELD_BOX, []), (HELD_BRUSH, [HELD_TWIN])):
        start = Frame_state(e, [node] + twins)
        for name in ("rotation", "move"):
            entries = e.undo_entries()
            hold(e, name, node)
            e.scene_call("catmull_clark", {"node_name": node})
            e.settle()
            check_true(f"{node}, {name}: the subdivision ends it", (not is_held(e)) and (len(e.undo_entries()) == len(entries) + 1), str(e.undo_entries()[len(entries):]))
            e.undo()
            after = Frame_state(e, start.nodes)
            check_true(f"{node}, {name}: its undo shows the start", not start.differences(after), str(start.differences(after))[:300])


def held_operation_source(e):
    print("\n[held] an operation reads the committed state, not the held one")
    def subdivide(node):
        e.scene_call("catmull_clark", {"node_name": node})
        e.settle()
    for node, twins in ((HELD_BOX, []), (HELD_BRUSH, [HELD_TWIN])):
        start, entries = Frame_state(e, [node] + twins), e.undo_entries()
        select(e, node, "face", {2})  # what hold() selects is what is subdivided
        subdivide(node)
        plain = Frame_state(e, start.nodes)
        e.undo()
        for name, (kind, transform_mode, step) in HOLDS.items():
            hold(e, name, node)
            subdivide(node)
            check_true(f"{node}, {name}: subdivided while held as without it", not plain.differences(Frame_state(e, start.nodes)), str(plain.differences(Frame_state(e, start.nodes)))[:300])
            e.undo()
            drag = kind(e, node, "face", transform_mode, facets=[2])
            e.call("batch", {"entries": "each", "calls": [
                {"tool": "catmull_clark", "arguments": {"node_name": node, "scene_name": e.scene}},
                {"tool": "transform_selection", "arguments": dict(drag.edit(step), end_edit=False)}]})
            e.settle()
            held = is_held(e)
            check_true(f"{node}, {name}: none begins on a mesh that is being subdivided", not held and not plain.differences(Frame_state(e, start.nodes)), f"held {held}, {plain.differences(Frame_state(e, start.nodes))}"[:300])
            e.undo()
            check_true(f"{node}, {name}: back at the start", not start.differences(Frame_state(e, start.nodes)) and (e.undo_entries() == entries), str(e.undo_entries()[len(entries):]))


def held_paint(e):
    print("\n[held] vertex channels painted over MCP while an edit is held, and queued before it")
    paint = {"node_name": HELD_BOX, "channel": "r", "centers": [[0.0, 900.0, 0.0]], "radius": 5.0, "target": 0.25}
    calls = {"paint_vertex_channel": paint,
             "fill_vertex_channel": {"node_names": [HELD_BOX], "channel": "r", "value": 0.5},
             "invert_vertex_channel": {"node_names": [HELD_BOX], "channel": "r"}}
    e.scene_call("fill_vertex_channel", calls["fill_vertex_channel"])
    e.settle()
    e.undo()  # leaves the colors stored
    start, entries = Frame_state(e, [HELD_BOX]), e.undo_entries()
    for name, (kind, transform_mode, step) in HOLDS.items():
        for tool, args in calls.items():
            hold(e, name, HELD_BOX)
            held = Frame_state(e, [HELD_BOX])
            check_refused(f"{tool} while a {name} is held", lambda: e.scene_call(tool, args), "in progress")
            e.settle()
            check_true(f"{tool}, {name}: the edit is held as before", not held.differences(Frame_state(e, [HELD_BOX])))
            check_true(f"{tool}, {name}: its cancel is exact", is_held(e) and not start.differences(Frame_state(e, [HELD_BOX])) and (e.undo_entries() == entries), str(e.undo_entries()[len(entries):]))
        e.scene_call("fill_vertex_channel", calls["fill_vertex_channel"])
        e.settle()
        filled = Frame_state(e, [HELD_BOX])
        e.undo()
        drag = kind(e, HELD_BOX, "face", transform_mode, facets=[2])
        e.call("batch", {"entries": "each", "calls": [
            {"tool": "fill_vertex_channel", "arguments": dict(calls["fill_vertex_channel"], scene_name=e.scene)},
            {"tool": "transform_selection", "arguments": dict(drag.edit(step), end_edit=False)}]})
        e.settle()
        held = is_held(e)
        check_true(f"a fill, then a {name} begun in the same frame: the fill is whole", not filled.differences(Frame_state(e, [HELD_BOX])), f"held {held}, {filled.differences(Frame_state(e, [HELD_BOX]))}"[:300])
        e.undo()


def held_paint_tools(e):
    print("\n[held] a press of the Paint and Weight Paint tools on a mesh with a held edit")
    view, pointer, box, ball, bare = ring_scene(e)
    e.call("set_mesh_component_mode", {"mode": "face"})
    tool  = e.call("get_input_state")["active_tool"]
    facet = max(range(6), key=lambda f: view.facing(box.topology, f))
    pixel = [round(v) for v in view.window(view.center(box.topology, facet))]
    bone  = "held bone"
    near  = view.near_corner(box.topology, box.topology.facets[facet][0][0], 0.1)

    def press(at):
        e.call("mouse_drag", {"from": [round(v) for v in at], "to": [round(at[0]) + 6, round(at[1])], "frames": 3})
        e.settle()

    def presses(paint_tool, at, edited):
        e.call("set_active_tool", {"tool": paint_tool})
        entries = e.undo_entries()
        press(at)
        check_true(f"{paint_tool}: without a held edit the press paints", len(e.undo_entries()) == len(entries) + 1, str(e.undo_entries()[len(entries):]))
        e.undo()
        start, entries = Frame_state(e, [box.node, edited]), e.undo_entries()
        for name in HOLDS:
            hold(e, name, edited)
            e.call("set_active_tool", {"tool": paint_tool})
            held = Frame_state(e, [box.node, edited])
            press(at)
            check_true(f"{paint_tool}, {name}: the press changes nothing", not held.differences(Frame_state(e, [box.node, edited])) and (e.undo_entries() == entries), str(e.undo_entries()[len(entries):]))
            check_true(f"{paint_tool}, {name}: the edit was still held and its cancel is exact", is_held(e) and not start.differences(Frame_state(e, [box.node, edited])))

    presses("paint", pixel, box.node)
    e.scene_call("create_bone", {"name": bone, "position": view.translation})
    e.scene_call("extrude_bones", {"bones": [bone]})
    e.settle()
    e.scene_call("bind_mesh_to_bones", {"mesh": box.node, "bones": [bone, f"{bone}.001"]})
    e.settle()
    e.call("set_active_tool", {"tool": "weight_paint"})
    for name in (bone, f"{bone}.001"):  # the nearest bone has the whole weight already, which a press leaves as it is
        e.scene_call("select_items", {"ids": [e.scene_call("get_node_details", {"node_name": name})["id"]]})
        e.settle()
        entries = e.undo_entries()
        press(near)
        if len(e.undo_entries()) > len(entries):
            e.undo()
            break
    presses("weight_paint", near, ball.node)  # a skinned mesh has no component edits
    e.call("set_active_tool", {"tool": tool})
    end_ring_scene(e, pointer)


def held_writes(e):
    print("\n[held] frames and attributes written over MCP while an edit is held, and in the frame it begins")
    frame = {"node_name": HELD_BOX, "corners": [4], "normal": [0.3, 0.4, 1.0]}
    value = {"node_name": HELD_BOX, "attribute": "corner_normal", "elements": [4], "values": [[0.0, 0.6, 0.8]]}
    point = {"node_name": HELD_BOX, "attribute": "position", "elements": [7], "values": [[1.5, 1.4, 1.3]]}
    writes = {"set_mesh_corner_frames": ("set_mesh_corner_frames", frame), "set_mesh_attribute_values": ("set_mesh_attribute_values", value), "set_mesh_attribute_values of a position": ("set_mesh_attribute_values", point)}
    start, entries = Frame_state(e, [HELD_BOX]), e.undo_entries()
    for name, (_, transform_mode, step) in HOLDS.items():
        for label, (tool, args) in writes.items():
            hold(e, name, HELD_BOX)
            held = Frame_state(e, [HELD_BOX])
            check_refused(f"{label} while a {name} is held", lambda: e.scene_call(tool, args), "in progress")
            e.settle()
            check_true(f"{label}, {name}: the edit is held as before", not held.differences(Frame_state(e, [HELD_BOX])))
            check_true(f"{label}, {name}: its cancel is exact", is_held(e) and not start.differences(Frame_state(e, [HELD_BOX])) and (e.undo_entries() == entries), str(e.undo_entries()[len(entries):]))
    for name, (kind, transform_mode, step) in HOLDS.items():
        for label, (tool, args) in writes.items():
            e.scene_call(tool, args)
            e.settle()
            written = Frame_state(e, [HELD_BOX])
            e.undo()
            drag = kind(e, HELD_BOX, "face", transform_mode, facets=[2])
            e.call("batch", {"entries": "each", "calls": [
                {"tool": tool, "arguments": dict(args, scene_name=e.scene)}, {"tool": "transform_selection", "arguments": dict(drag.edit(step), end_edit=False)}]})
            e.settle()
            held = is_held(e)
            after = Frame_state(e, [HELD_BOX])
            check_true(f"{label}, then a {name} begun in the same frame: the write is whole", not written.differences(after) and (len(e.undo_entries()) == len(entries) + 1), f"held {held}, {written.differences(after)}"[:300])
            e.undo()
            check_true(f"{label}, then a {name}: its undo is exact", not start.differences(Frame_state(e, [HELD_BOX])), str(start.differences(Frame_state(e, [HELD_BOX])))[:300])


def held_builds(e):
    print("\n[held] a write while the background build of the write before it reads the same geometry")
    first = {"node_name": HELD_BOX, "corners": [4], "normal": [0.3, 0.4, 1.0]}
    writes = {
        "set_mesh_corner_frames": ("set_mesh_corner_frames", dict(first, normal=[0.0, 0.6, 0.8])),
        "set_mesh_attribute_values of a position": ("set_mesh_attribute_values", {"node_name": HELD_BOX, "attribute": "position", "elements": [7], "values": [[1.5, 1.4, 1.3]]})}
    # The first write forks a shared Geometry, and refuses the second its old one: the box gets its own here.
    e.scene_call("set_mesh_corner_frames", dict(first, normal=[0.1, 0.2, 1.0]))
    e.settle()
    start, entries = Frame_state(e, [HELD_BOX]), e.undo_entries()
    e.scene_call("set_mesh_corner_frames", first)
    e.settle()
    one = Frame_state(e, [HELD_BOX])
    e.undo()
    for label, (tool, args) in writes.items():
        wrong = []
        for _ in range(10):
            e.call("batch", {"entries": "each", "calls": [
                {"tool": "set_mesh_corner_frames", "arguments": dict(first, scene_name=e.scene)}, {"tool": tool, "arguments": dict(args, scene_name=e.scene)}]})
            e.settle()
            count = len(e.undo_entries()) - len(entries)
            e.undo()
            after_one = one.differences(Frame_state(e, [HELD_BOX]))
            e.undo()
            if after_one or start.differences(Frame_state(e, [HELD_BOX])) or (count != 2):
                wrong.append((count, after_one))
        check_true(f"{label} right after a write: each undo is exact, 10 times", not wrong, f"{len(wrong)} wrong, {wrong[:1]}"[:300])


def run_held(e):
    e.scene = e.scene_names()[0]
    ball = {"shape": "uv_sphere", "slice_count": 12, "stack_count": 8, "motion_mode": "none"}
    e.scene_call("create_shape", {"shape": "box", "name": HELD_BOX, "steps": [0, 0, 0], "motion_mode": "none", "position": [0.0, 900.0, 0.0]})
    e.scene_call("create_shape", dict(ball, name=HELD_BRUSH, add_brush=True, position=[5.0, 900.0, 0.0]))
    e.settle()
    e.scene_call("place_brush", {"brush_name": HELD_BRUSH, "name": HELD_TWIN, "position": [10.0, 900.0, 0.0], "motion_mode": "none"})
    piece = e.scene_call("level_place_pieces", {"pieces": [{"shape": "basic.block", "position": [15.0, 900.0, 0.0], "name": HELD_PIECE}]})["pieces"][0]
    e.scene_call("create_graph_mesh", {"name": "held graph"})
    ids = [e.call("geometry_graph_add_node", {"type": kind})["id"] for kind in ("mesh_box", "output")]
    e.call("geometry_graph_connect", {"source_node_id": ids[0], "source_slot": 0, "sink_node_id": ids[1], "sink_slot": 0})
    e.scene_call("create_node", {"name": HELD_GRAPH, "position": [20.0, 900.0, 0.0]})
    e.settle()
    e.scene_call("set_node_graph_mesh", {"node_name": HELD_GRAPH, "graph_mesh": "held graph"})
    graph_node = f"{HELD_GRAPH} Mesh"
    e.settle()
    e.call("get_geometry_graph")  # answers when the graph is evaluated
    e.settle()
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "face"})
    e.call("set_transform_mode", {"mode": "move", "geometry_edit_mode": "fork"})
    held_replaced(e, {
        "kit piece": (HELD_PIECE,
                      ("level_set_piece_parameters", {"scene_name": e.scene, "node_id": piece["id"], "parameters": {"width": 2.0}}),
                      ("level_set_piece_parameters", {"scene_name": e.scene, "node_id": piece["id"], "parameters": {"width": 1.0}})),
        "geometry graph": (graph_node,
                           ("geometry_graph_set_parameter", {"node_id": ids[0], "parameters": {"size": [1.0, 2.0, 1.0]}}),
                           ("geometry_graph_set_parameter", {"node_id": ids[0], "parameters": {"size": [1.0, 1.0, 1.0]}}))
    })
    held_operation(e)
    held_operation_source(e)
    held_paint(e)
    held_writes(e)
    held_builds(e)
    held_paint_tools(e)
    e.call("set_transform_mode", {"mode": "move", "geometry_edit_mode": "fork"})
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})


TIP_BOX    = "nt_box"
TIP_SMOOTH = "nt_smooth"  # stores the smooth normals on its corners
TIP_BRUSH  = "nt_brush"   # with a second instance
TIP_TWIN   = "nt_brush_twin"
TIP_PIXELS = 1.0          # how far a dragged tip may be from the pointer


def arc(a, b):
    """The shortest turn from one unit vector to another."""
    return quaternion(normalized(cross(a, b)), angle(a, b))


class Tip_pointer:
    """Finds, hovers and drags the tips of the vectors drawn in the viewport."""

    def __init__(self, e, view):
        self.e, self.view = e, view
        self.away = [view.viewport["x"] + 20, view.viewport["y"] + view.viewport["height"] - 20]

    def move(self, pixel, d=(0.0, 0.0)):
        """A mouse motion, which goes on with a held drag when d is not zero."""
        self.e.call("inject_input_events", {"events": [{"type": "mouse_move", "x": pixel[0], "y": pixel[1], "dx": d[0], "dy": d[1], "frame": 0}]})

    def state(self, **args):
        return vector_state(self.e, **args)

    def vectors(self, mesh, **match):
        drawn = self.state(vector_limit=10000)["vectors"]
        return [v for v in drawn if (v["node_id"] == mesh.node_id) and all(v[key] == value for key, value in match.items())]

    def gizmos(self, mesh):
        return [g for g in self.state(gizmo_limit=100)["gizmos"] if g["node_id"] == mesh.node_id]

    def enter(self, gizmo):
        """Onto the center of a gizmo, which makes it large."""
        self.move(gizmo["center_in_window"])
        self.e.call("wait_frames", {"frames": 2})

    def hover(self, vector):
        if "gizmo" in vector:
            self.enter(vector["gizmo"])
        self.move(vector["tip_in_window"])
        return self.state()["tip"]

    def drag(self, start, to, *modifiers, frames=4):
        self.e.call("mouse_drag", {"from": list(start), "to": list(to), "frames": frames, "hold": True, "modifiers": list(modifiers)})
        self.e.call("wait_frames", {"frames": 2})
        return self.state()["tip"]

    def in_view(self, mesh, group_size=1, **match):
        """The vector nearest to the middle of the view that points across it as well as out of it."""
        view   = self.view.viewport
        middle = [view["x"] + 0.5 * view["width"], view["y"] + 0.5 * view["height"]]
        return min((v for v in self.vectors(mesh, **match) if (len(v["corners"]) == group_size) and (0.4 < dot(along(v), self.view.axes[2]) < 0.9)),
                   key=lambda v: math.dist(v["tip_in_window"], middle))

    def release(self):
        self.e.call("mouse_release", {"button": "left"})
        self.e.settle()

    def off(self, tip, pixel):
        """Pixels from a tip to the pointer, by the editor's projection and by the camera's pose here."""
        return max(math.dist(tip["tip_in_window"], pixel), math.dist(self.view.window_of(tip["tip"]), pixel))


def along(vector):
    return normalized([b - a for a, b in zip(vector["start"], vector["tip"])])


def across(pointer, vector, pixels):
    """A motion square to the vector on the screen."""
    a, b = pointer.view.window_of(vector["start"]), vector["tip_in_window"]
    return [pixels * (a[1] - b[1]) / math.dist(a, b), pixels * (b[0] - a[0]) / math.dist(a, b)]


def screen_point(vector, by):
    return [a + b for a, b in zip(vector["tip_in_window"], by)]


def unselected(e, pointer, mesh, mode, elements, corner):
    """Selects another element, so that the elements' normals are lines with a tip, and gives the one of the corner. A selected
    normal has a gizmo in place of the tip (group frame_gizmo)."""
    vertices = {mesh.topology.corner_vertex[c] for c in mesh.topology.named(mode, elements)}
    other    = next(x for x in sorted(mesh.topology.all[mode]) if not vertices & {mesh.topology.corner_vertex[c] for c in mesh.topology.named(mode, {x})})
    set_vectors(e, elements="all")
    select(e, mesh.node, mode, {other})
    pointer.move(pointer.away)
    return next(v for v in pointer.vectors(mesh, kind="normal", strength="other") if corner in v["corners"]), {mode: {other}}


def check_swing(e, label, pointer, mesh, vector, by, turns, named, selection, *modifiers, name="Rotate Normals", image=None, under_pointer=True, before_selection=None):
    """One tip drag: the hover, what is shown while held, held against committed, one undo entry, undo, Escape.
    turns(before, tip) gives the wanted {(corner, kind): direction} of the named corners, selection the wanted one and
    before_selection the one a drag that selects starts from."""
    node, corners = mesh.node, sorted(mesh.topology.corner_vertex)
    before, start, entries = shown_vectors(mesh, corners), Frame_state(e, [node]), e.undo_entries()
    hovered = pointer.hover(vector)
    same    = hovered and (hovered["corners"], hovered["kind"], hovered["dragged"]) == (vector["corners"], vector["kind"], False)
    check_true(f"{label}: the hover reports the tip", bool(same), str(hovered)[:200])
    if same and ("gizmo" in vector):
        vector["tip"] = hovered["tip"]  # the place on the sphere at the pixel
    if image:
        e.call("capture_screenshot", {"path": os.path.abspath(os.path.join(OUTPUT, f"tip_{image}_hovered.png"))})
    to  = screen_point(vector, by)
    tip = pointer.drag(vector["tip_in_window"], to, *modifiers)
    if not (tip and tip["dragged"] and (tip["sphere"] == ("gizmo" in vector))):
        check_true(f"{label}: the drag runs", False, str(tip)[:200])
        pointer.release()
        return None
    if image:
        e.call("capture_screenshot", {"path": os.path.abspath(os.path.join(OUTPUT, f"tip_{image}_held.png"))})
    if under_pointer:
        off = pointer.off(tip, to)
        check_true(f"{label}: the tip is under the pointer", off < TIP_PIXELS, f"off by {off:.3f} pixels, turned {tip['angle']:.1f} degrees")
    after = shown_vectors(mesh, corners)
    want  = turns(before, tip)
    off   = max(angle(after[key], direction) for key, direction in want.items())
    rest  = max([angle(after[key], before[key]) for key in after if key[0] not in named], default=0.0)
    # A normal that the drag selected has a gizmo, which turns with it.
    drawn = [v for v in pointer.vectors(mesh, kind=vector["kind"]) if set(v["corners"]) & named and math.dist(v["tip"], tip["tip"]) < 1e-3]
    drawn += [g for g in pointer.gizmos(mesh) if (vector["kind"] == "normal") and set(g["corners"]) & named and angle(g["normal"], rotated(arc(along(vector), along(tip)), vector["gizmo"]["normal"] if "gizmo" in vector else along(vector))) < 0.05]
    check_true(f"{label}: its corners turn as they should, no other", (off < 0.05) and (rest == 0.0) and bool(drawn), f"{len(named)} corners, off by {off:.4f} degrees, others {rest:.4f}, drawn at the tip: {len(drawn)}")
    mesh.weld.check_state(f"{label}, held", e.gpu(node))
    length = math.dist(vector["start"], vector["tip"])
    check_true(f"{label}: the start and the length stay", math.dist(tip["start"], vector["start"]) < 1e-5 and abs(math.dist(tip["start"], tip["tip"]) - length) < 1e-4 * length)
    held, held_tip = Frame_state(e, [node]), tip
    pointer.release()
    committed = Frame_state(e, [node])
    check_true(f"{label}: held equals committed, one undo entry", not held.differences(committed) and (e.undo_entries() == entries + [name]), f"{held.differences(committed)} {e.undo_entries()[len(entries):]}")
    selected = selection_of(e, node)
    check_true(f"{label}: the selection", all(selected[kind] == value for kind, value in selection.items()), str({kind: selected[kind] for kind in selection}))
    e.undo()
    check_true(f"{label}: undo is exact", not start.differences(Frame_state(e, [node])))
    if "gizmo" in vector:
        e.redo()
        check_true(f"{label}: redo is exact", not committed.differences(Frame_state(e, [node])))
        e.undo()
        pointer.enter(vector["gizmo"])
    for mode, elements in (before_selection or {}).items():
        select(e, node, mode, elements)
        pointer.move(pointer.away)
        e.call("wait_frames", {"frames": 2})
    pointer.drag(vector["tip_in_window"], to, *modifiers)
    e.call("key_press", {"key": "escape"})
    e.call("wait_frames", {"frames": 2})
    cancelled = start.differences(Frame_state(e, [node]))
    pointer.move(vector["tip_in_window"], [-x for x in by])
    pointer.release()
    check_true(f"{label}: Escape is exact, and the rest of the motion does nothing", not cancelled and not start.differences(Frame_state(e, [node])) and (e.undo_entries() == entries), str(cancelled))
    return held_tip


def world_turn(mesh, named, vector, frames=False):
    """Every named corner by the turn of the dragged vector."""
    kinds = KINDS if frames else ("normal",)
    return lambda before, tip: {(c, kind): rotated(arc(along(vector), along(tip)), before[c, kind]) for c in named for kind in kinds}


def twist(named, vector, axis):
    """Every named corner about its own normal, by the angle the dragged vector turns about its."""
    def turns(before, tip):
        a, b    = along(vector), along(tip)
        degrees = math.degrees(math.atan2(dot(axis, cross(a, b)), dot(a, b)))
        result  = {(c, "normal"): before[c, "normal"] for c in named}
        result.update({(c, kind): rotated(quaternion(before[c, "normal"], degrees), before[c, kind]) for c in named for kind in KINDS[1:]})
        return result
    return turns


def click_gesture(e, view, label="Click"):
    """A gesture of the combo right of Unweld, which reports no label."""
    item = e.call("get_imgui_item_rect", {"window": view.viewport["title"], "label": "Unweld"})
    rect = item.get("rect", item)
    view.click([rect["x"] + rect["width"] + 25, rect["y"] + 0.5 * rect["height"]])
    e.call("wait_frames", {"frames": 3})
    e.call("imgui_click", {"label": label})
    e.call("wait_frames", {"frames": 3})


def tip_modes(e, pointer, view, box, smooth):
    print("\n[tip] a normal's tip in every mode")
    corner = view_corner(view, box.topology)
    vertex = box.topology.corner_vertex[corner]
    facet  = box.topology.corner_facet[corner]
    ring   = box.topology.facets[facet][1]
    edge   = tuple(sorted((vertex, ring[(ring.index(vertex) + 1) % len(ring)])))  # the drag of an unselected vector selects the one that begins there
    for mode, elements in (("vertex", {vertex}), ("corner", {corner}), ("edge", {edge}), ("face", {facet})):
        named  = box.topology.named(mode, elements)
        vector, other = unselected(e, pointer, box, mode, elements, corner)
        check_swing(e, f"{mode} mode", pointer, box, vector, (150.0, 110.0), world_turn(box, named, vector), named, {mode: elements}, image="point" if mode == "vertex" else None, before_selection=other)

    print("\n[tip] no marks during a tip drag, nor the name of the hovered thing over its readout")
    set_vectors(e, elements="selected", normals=False, tangents=True)
    for mode, elements, points in (("corner", {corner}, None), ("vertex", {vertex}, {vertex})):
        select(e, box.node, mode, elements)
        view.leave()
        vector = next(v for v in pointer.vectors(box, kind="tangent", strength="selected") if corner in v["corners"])
        before = shown_marks(e, view, box.topology, f"tip_marks_{mode}_before", points)
        for end in ("release", "cancel"):
            to   = screen_point(vector, across(pointer, vector, 60.0))
            pointer.drag(vector["tip_in_window"], to)
            held = shown_marks(e, view, box.topology, f"tip_marks_{mode}_held", points)
            with Image.open(os.path.join(OUTPUT, f"tip_marks_{mode}_held.png")) as image:
                # Hover_tool writes the name in white, 3.5 font sizes (of 14 pixels) right of the pointer.
                name = image.convert("RGB").crop((int(to[0]) + 45, int(to[1]) - 14, int(to[0]) + 110, int(to[1]) + 8))
                text = sum(1 for color in name.getdata() if min(color) > 250)
            check_true(f"{mode} mode: no name beside the dragged tip", text == 0, f"{text} white pixels")
            if end == "cancel":
                e.call("key_press", {"key": "escape"})
            pointer.release()
            view.leave()
            after = shown_marks(e, view, box.topology, f"tip_marks_{mode}_{end}", points)
            check_true(f"{mode} mode: marks before the drag, none while held, back after the {end}", all(before.values()) and not any(held.values()) and (after == before), f"{before} {held} {after}")
            if end == "release":
                e.undo()

    print("\n[tip] welded corners")
    set_vectors(e, elements="all", normals=True, tangents=False)
    place = [a - 0.9 * b for a, b in zip(view.translation, view.axes[2])]
    box.place(box.home)
    smooth.place(place, view.rotation)
    select(e, smooth.node, "vertex", {0})
    pointer.move(pointer.away)
    group  = pointer.in_view(smooth, 4, kind="normal")["corners"]
    vertex = smooth.topology.corner_vertex[group[0]]
    welded = lambda: len(weld_state(e, smooth.node)[0][vertex])
    for mode, elements, groups in (("vertex", {vertex}, 1), ("corner", set(group), 1), ("face", {smooth.topology.corner_facet[group[0]]}, 2)):
        named  = smooth.topology.named(mode, elements)
        vector, other = unselected(e, pointer, smooth, mode, elements, group[0])
        seen   = []

        def turns(before, tip, vector=vector, named=named, seen=seen):
            seen.append(welded())
            return world_turn(smooth, named, vector)(before, tip)

        check_swing(e, f"welded, {mode} mode", pointer, smooth, vector, (-30.0, -30.0), turns, named, {mode: elements}, before_selection=other)
        check_true(f"welded, {mode} mode: {'stays welded' if groups == 1 else 'splits'}", seen == [groups], f"{seen} normals")
    set_vectors(e, elements="selected")
    smooth.place(smooth.home)
    box.place(view.translation, view.rotation)


def tip_tapers(e, pointer, view, box):
    print("\n[tip] a vector narrows from its point to nothing at the tip, with no mark there")
    corner = view_corner(view, box.topology)
    root   = -vector_state(e)["display"]["thickness"]
    for label, kind, width in (("a selected tangent", "tangent", root), ("a hovered normal", "normal", root + 1.0)):
        set_vectors(e, elements="selected", normals=kind == "normal", tangents=kind == "tangent")
        e.call("set_mesh_component_mode", {"mode": "corner"})
        if kind == "tangent":
            select(e, box.node, "corner", {corner})
            pointer.move(pointer.away)
        else:
            e.call("clear_mesh_component_selection")
            pointer.move(view.near_corner(box.topology, corner, 0.4))
        vector = next(v for v in pointer.vectors(box, kind=kind) if corner in v["corners"])
        start, tip = view.window_of(vector["start"]), vector["tip_in_window"]
        length = math.dist(start, tip)
        axis   = [(b - a) / length for a, b in zip(start, tip)]
        image  = view.shot(f"tip_taper_{kind}")

        def width_at(along):
            """The pixels of the vector's color across it, `along` pixels from its point."""
            count = 0
            for i in range(-80, 81):
                pixel = [round(p + along * a + 0.25 * i * side - 0.5) for p, a, side in zip(start, axis, (-axis[1], axis[0]))]
                count += is_ring_color(kind, image.getpixel(tuple(pixel)))
            return 0.25 * count

        def mean_width(share):
            return statistics.mean(width_at(share * length + i) for i in range(-6, 7))

        widths = {share: mean_width(share) for share in (0.3, 0.5, 0.7)}
        check_true(f"{label}: the width falls linearly from the point", all(abs(got - (1.0 - share) * width) <= 1.2 for share, got in widths.items()) and (widths[0.3] > widths[0.5] > widths[0.7]),
                   f"{width:.0f} pixels at the point, {widths}")
        around = [width_at(length + i) for i in range(-6, 13)]
        check_true(f"{label}: no mark at the tip", max(around) <= 1.0, str(around))
    pointer.move(pointer.away)
    set_vectors(e, elements="selected", normals=True, tangents=False)


def tip_what_turns(e, pointer, view, box):
    print("\n[tip] what turns: an unselected vector, Shift, Rotate Frames")
    corner = view_corner(view, box.topology)
    vertex = box.topology.corner_vertex[corner]
    facet  = box.topology.corner_facet[corner]
    set_vectors(e, elements="all")
    for mode, elements in (("vertex", {vertex}), ("corner", {corner}), ("face", {facet})):
        other = next(x for x in sorted(box.topology.all[mode]) if x not in elements)
        for shift in (False, True):
            select(e, box.node, mode, {other})
            pointer.move(pointer.away)
            vector = next(v for v in pointer.vectors(box, kind="normal", strength="other") if corner in v["corners"])
            named  = {corner} if shift else box.topology.named(mode, elements)
            check_swing(e, f"unselected, {mode} mode{', Shift' if shift else ''}", pointer, box, vector, (150.0, 110.0), world_turn(box, named, vector), named,
                        {mode: {other} if shift else elements}, *(["shift"] if shift else []), before_selection={mode: {other}})
    e.call("set_transform_mode", {"mode": "rotate_frames"})
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    named = box.topology.named("vertex", {vertex})
    vector, other = unselected(e, pointer, box, "vertex", {vertex}, corner)
    check_swing(e, "Rotate Frames", pointer, box, vector, (150.0, 110.0), world_turn(box, named, vector, True), named, {"vertex": {vertex}}, name="Rotate Frames", before_selection=other)
    e.call("set_transform_mode", {"mode": "move"})
    set_vectors(e, elements="selected")


def tip_selection_back(e, pointer, view, box, smooth):
    print("\n[tip] a drag of an unselected vector that ends without an edit gives the selection back")
    corner = view_corner(view, box.topology)
    vertex = box.topology.corner_vertex[corner]
    node_id = e.frames(box.node, corners=[0])["node_id"]
    set_vectors(e, elements="all")
    e.call("set_transform_mode", {"mode": "rotate_normals"})
    for mode, element in (("vertex", vertex), ("corner", corner), ("face", box.topology.corner_facet[corner])):
        other = next(x for x in sorted(box.topology.all[mode]) if x != element)

        def state():
            pointer.move(pointer.away)
            e.call("wait_frames", {"frames": 3})
            selection = [selection_of(e, node) for node in (box.node, smooth.node)]
            return selection, e.call("get_transform_state")["anchor_frame"], e.undo_entries(), len(pointer.vectors(box, strength="selected"))

        select(e, box.node, mode, {other})
        select(e, smooth.node, mode, {3}, extend=True)
        start, before = Frame_state(e, [box.node, smooth.node]), state()
        vector = next(v for v in pointer.vectors(box, kind="normal", strength="other") if corner in v["corners"])
        pointer.hover(vector)
        tip  = pointer.drag(vector["tip_in_window"], screen_point(vector, (150.0, 110.0)))
        held = selection_of(e, box.node)[mode]
        e.call("key_press", {"key": "escape"})
        e.call("wait_frames", {"frames": 2})
        pointer.release()
        after = state()
        check_true(f"{mode} mode: the drag selects its element", bool(tip) and tip["dragged"] and (held == {element}), str(held))
        check_true(f"{mode} mode: Escape gives the selection of both meshes back, with its gizmo and vectors", after == before, f"{after} {before}"[:400])
        check_true(f"{mode} mode: and is exact", not start.differences(Frame_state(e, start.nodes)))

        select(e, smooth.node, mode, {3})
        before = state()
        pointer.hover(vector)
        e.scene_call("set_item_flags", {"ids": [node_id], "flags": ["lock_edit"], "enabled": True})
        tip = pointer.drag(vector["tip_in_window"], screen_point(vector, (150.0, 110.0)))
        pointer.release()
        e.scene_call("set_item_flags", {"ids": [node_id], "flags": ["lock_edit"], "enabled": False})
        after = state()
        check_true(f"{mode} mode: a refused start (the mesh is locked) leaves the selection", not (tip and tip["dragged"]) and (after == before), f"{after} {before}"[:400])
        e.call("clear_mesh_component_selection")
    e.call("set_transform_mode", {"mode": "move"})
    set_vectors(e, elements="selected")


def tip_twist(e, pointer, view, box):
    print("\n[tip] a tangent's and a bitangent's tip")
    corner = view_corner(view, box.topology)
    facet  = box.topology.corner_facet[corner]
    named  = box.topology.named("face", {facet})
    set_vectors(e, normals=False, tangents=True, bitangents=True)
    select(e, box.node, "face", {facet})
    for kind in KINDS[1:]:
        for modifiers, turning in (((), named), (("shift",), {corner})):
            pointer.move(pointer.away)
            vector = next(v for v in pointer.vectors(box, kind=kind, strength="selected") if corner in v["corners"])
            box.read()
            axis = box.direction(corner, "normal")
            by   = across(pointer, vector, 120.0)
            tip  = check_swing(e, f"{kind}{', Shift' if modifiers else ''}", pointer, box, vector, by, twist(turning, vector, axis), turning, {"face": {facet}}, *modifiers,
                               name="Rotate Frames", image=kind if not modifiers else None, under_pointer=False)
            if tip:
                a, b, c = pointer.view.window_of(tip["start"]), tip["tip_in_window"], screen_point(vector, by)
                off = abs(math.degrees(math.atan2((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]), (b[0] - a[0]) * (c[0] - a[0]) + (b[1] - a[1]) * (c[1] - a[1]))))
                check_true(f"{kind}: it points at the pointer", (off < 0.2) and abs(tip["angle"]) > 5.0, f"off by {off:.3f} degrees on the screen, turned {tip['angle']:.1f}")
    set_vectors(e, normals=True, tangents=False, bitangents=False)


def tip_places(e, pointer, view, box):
    print("\n[tip] mirrored and stretched nodes, snapping")
    for label, scale in (("stretched", (0.8, 1.3, 0.6)), ("mirrored", (-1.1, 0.7, 0.9))):
        box.place([a - 0.6 * b for a, b in zip(view.translation, view.axes[2])], view.rotation, scale)
        set_vectors(e, elements="all")
        select(e, box.node, "face", {0})
        pointer.move(pointer.away)
        corner = pointer.in_view(box, kind="normal", strength="other")["corners"][0]
        facet  = box.topology.corner_facet[corner]
        named  = box.topology.named("face", {facet})
        vector, other = unselected(e, pointer, box, "face", {facet}, corner)
        check_swing(e, label, pointer, box, vector, (-70.0, 60.0), world_turn(box, named, vector), named, {"face": {facet}}, before_selection=other)
        select(e, box.node, "face", {facet})
        pointer.move(pointer.away)
        set_vectors(e, elements="selected", normals=False, tangents=True)
        vector = next(v for v in pointer.vectors(box, kind="tangent") if v["corners"][0] == corner)
        box.read()
        axis = box.direction(vector["corners"][0], "normal")
        check_swing(e, f"{label}, tangent", pointer, box, vector, across(pointer, vector, 80.0), twist(named, vector, axis), named, {"face": {facet}}, name="Rotate Frames", under_pointer=False)
        set_vectors(e, normals=True, tangents=False)
    box.place(view.translation, view.rotation)
    corner = view_corner(view, box.topology)
    e.call("set_mesh_component_mode", {"mode": "corner"})
    vector, _ = unselected(e, pointer, box, "corner", {corner}, corner)
    free   = pointer.drag(vector["tip_in_window"], screen_point(vector, (200.0, 150.0)))
    e.call("key_press", {"key": "escape"})
    pointer.release()
    snapped = pointer.drag(vector["tip_in_window"], screen_point(vector, (200.0, 150.0)), "ctrl")
    e.call("key_press", {"key": "escape"})
    pointer.release()
    turned = angle(along(vector), along(snapped))
    check_true("Ctrl snaps the angle", abs(snapped["angle"] - 5.0 * round(snapped["angle"] / 5.0)) < 1e-3 and (snapped["angle"] >= 5.0) and (snapped["angle"] != free["angle"]) and abs(turned - snapped["angle"]) < 0.02,
               f"{snapped['angle']:.3f}, free {free['angle']:.3f} degrees")
    set_vectors(e, elements="selected")


def tip_silhouette(e, pointer, view, box):
    print("\n[tip] over the edge of the sphere and back")
    corner = view_corner(view, box.topology)
    vector, _ = unselected(e, pointer, box, "corner", {corner}, corner)
    start, entries = Frame_state(e, [box.node]), e.undo_entries()
    a      = view.window_of(vector["start"])
    # As far out as the sphere shows: its radius at the distance of the start, and a third more.
    depth  = -dot([x - y for x, y in zip(vector["start"], view.eye)], view.axes[2])
    radius = math.dist(vector["start"], vector["tip"]) / depth * view.viewport["height"] / (2.0 * math.tan(0.5 * view.viewport["camera_fov_y"]))
    out    = [a[0] + 1.35 * radius * math.cos(0.7), a[1] - 1.35 * radius * math.sin(0.7)]
    grab   = [round(x) for x in vector["tip_in_window"]]  # the viewport has the pointer on whole pixels, beside the tip
    beside = [p - q for p, q in zip(vector["tip_in_window"], grab)]
    path   = [[round(p + i / 40.0 * (q - p)) for p, q in zip(grab, out)] for i in range(41)]
    pointer.drag(path[0], path[1])
    directions, off, pixel = {}, [], path[1]
    for i in list(range(2, 41)) + list(range(39, 0, -1)):
        pointer.move(path[i], [q - p for p, q in zip(pixel, path[i])])
        pixel = path[i]
        tip   = pointer.state()["tip"]
        directions.setdefault(i, []).append(along(tip))
        if math.dist(path[i], a) < 0.97 * radius:
            off.append(pointer.off(tip, [p + x for p, x in zip(path[i], beside)]))
    order  = [directions[i][0] for i in range(2, 41)]
    steps  = [angle(p, q) for p, q in zip(order, order[1:])]
    back   = max(angle(*x) for x in directions.values() if len(x) == 2)
    beyond = [angle(p, q) for p, q in zip(order[-6:], order[-5:])]
    check_true("inside, the tip is under the pointer all the way", len(off) > 20 and max(off) < TIP_PIXELS, f"{len(off)} places, off by {max(off):.3f} pixels")
    check_true("outside, it rests on the silhouette", max(beyond) < 2.0, f"{max(beyond):.3f} degrees a step")
    check_true("no jump on the way, and the way back is the way out", max(steps) < 20.0 and back < 0.02, f"largest step {max(steps):.2f} degrees, back against out {back:.4f}")
    pointer.move(path[0], [q - p for p, q in zip(pixel, path[0])])
    tip = pointer.state()["tip"]
    check_true("back at the start nothing is turned", tip["angle"] < 0.02, f"{tip['angle']:.4f} degrees")
    e.call("key_press", {"key": "escape"})
    pointer.release()
    check_true("and Escape is exact", not start.differences(Frame_state(e, [box.node])) and (e.undo_entries() == entries))
    set_vectors(e, elements="selected")


def tip_edge_on(e, pointer, view, box):
    print("\n[tip] a twist seen along its plane")
    down = 0.5 * box.scale  # half the box: the eye is in the plane of the top face
    turn = arc([0.0, 1.0, 0.0], view.axes[1])  # the camera looks along the Z axis, tilted
    box.place([p - down * u - 2.0 * b for p, u, b in zip(view.eye, view.axes[1], view.axes[2])], turn)
    box.read()
    facet = max(range(6), key=lambda f: dot(box.direction(box.topology.facets[f][0][0], "normal"), view.axes[1]))
    check_true("the face is edge on", angle(box.direction(box.topology.facets[facet][0][0], "normal"), view.axes[1]) < 0.1)
    set_vectors(e, normals=False, tangents=True, bitangents=True)
    select(e, box.node, "face", {facet})
    pointer.move(pointer.away)
    vector = max((v for v in pointer.vectors(box, strength="selected") if abs(dot(along(v), view.axes[0])) > 0.9), key=lambda v: dot(v["start"], view.axes[2]))
    named  = box.topology.named("face", {facet})
    inward = -60.0 if dot(along(vector), view.axes[0]) > 0.0 else 60.0
    check_swing(e, "edge on", pointer, box, vector, (inward, 0.0), twist(named, vector, box.direction(vector["corners"][0], "normal")), named, {"face": {facet}}, name="Rotate Frames")
    set_vectors(e, normals=True, tangents=False, bitangents=False)
    box.place(view.translation, view.rotation)


def tip_rings(e, pointer, view, box):
    print("\n[tip] against the rings of a gizmo on the same point")
    corner = view_corner(view, box.topology)
    other  = next(c for c in sorted(box.topology.named("vertex", {box.topology.corner_vertex[corner]})) if c != corner)
    select(e, box.node, "corner", {other})
    seen, wrong = {"ring": 0, "tip": 0}, []
    for length in [0.004 * i for i in range(4, 40)]:
        set_vectors(e, elements="all", length=length)
        pointer.move(pointer.away)
        vector = next(v for v in pointer.vectors(box, kind="normal", strength="other") if corner in v["corners"])
        pointer.enter(pointer.gizmos(box)[0])  # large, and it stays so inside the sphere
        tip    = pointer.hover(vector)
        gizmo  = pointer.gizmos(box)[0]
        ring   = pointer.state()["ring"]
        x      = vector["tip_in_window"]
        # Those arcs behind the other rings are not there.
        near   = min(math.dist(view.window_of(place), x) for kind in KINDS for place in ring_places(gizmo, kind, 128))
        seen["ring" if ring else "tip"] += 1 if (ring or tip) else 0
        if (ring and tip) or (ring and near > 8.5):
            wrong.append((round(length, 3), near, bool(tip), bool(ring)))
    check_true("a ring over a tip takes the pointer, the space between the rings does not", not wrong and min(seen.values()) > 0, f"{seen} {wrong}")
    set_vectors(e, elements="selected", length=0.5)


def tip_clicks(e, pointer, view, box):
    print("\n[tip] clicks, the Box gesture, vectors off, an idle pointer")
    corner = view_corner(view, box.topology)
    facet  = box.topology.corner_facet[corner]
    others = [f for f in range(6) if (view.facing(box.topology, f) > 0.2) and (f != facet)]
    set_vectors(e, normals=False, tangents=True)  # a selected normal has no tip
    select(e, box.node, "face", {facet})
    pointer.move(pointer.away)
    start, entries = Frame_state(e, [box.node]), e.undo_entries()
    vectors = pointer.vectors(box, kind="tangent", strength="selected")
    vector  = next(v for v in vectors if corner in v["corners"])
    idle    = pointer.hover(vector) and pointer.state()["tip_scans"]
    e.call("wait_frames", {"frames": 20})
    check_true("a resting pointer searches no tips", pointer.state()["tip_scans"] == idle, f"{pointer.state()['tip_scans'] - idle} searches in 20 frames")

    view.click(view.near_corner(box.topology, next(c for c in box.topology.facets[others[0]][0] if box.topology.corner_vertex[c] == box.topology.corner_vertex[corner]), 0.45))
    check_true("a click on a face near a vector selects it", selection_of(e, box.node)["face"] == {others[0]}, str(selection_of(e, box.node)["face"]))
    select(e, box.node, "face", {facet})
    pointer.move(pointer.away)
    pointer.hover(vector)
    pixel = vector["tip_in_window"]
    view.click(pixel)
    check_true("a click on a tip changes no geometry", not start.differences(Frame_state(e, [box.node])) and (e.undo_entries() == entries))
    on_tip = selection_of(e, box.node)["face"]
    set_vectors(e, tangents=False)
    select(e, box.node, "face", {facet})
    pointer.move(pointer.away)
    check_true("vectors off: no tip", pointer.hover(vector) is None)
    view.click(pixel)
    without = selection_of(e, box.node)["face"]
    check_true("and a click there selects what it does without the vector", on_tip == without, f"{on_tip} {without}")

    e.call("key_press", {"key": "b"})
    select(e, box.node, "face", {facet})
    # The same drag, first without the vector and then with it.
    centers = [view.window(view.center(box.topology, f)) for f in [facet] + others]
    to      = [2.0 * a - b for a, b in zip([sum(c[i] for c in centers) / 3.0 for i in range(2)], pixel)]
    pointer.drag(pixel, to)
    pointer.release()
    e.call("wait_frames", {"frames": 8})
    boxed = selection_of(e, box.node)["face"]
    check_true("vectors off: a drag from there is the Box gesture", (boxed != {facet}) and not start.differences(Frame_state(e, [box.node])), str(boxed))
    set_vectors(e, tangents=True)
    select(e, box.node, "face", {facet})
    pointer.move(pointer.away)
    pointer.hover(vector)
    tip = pointer.drag(pixel, to)
    check_true("with the vector it swings", bool(tip) and tip["dragged"] and tip["angle"] > 1.0, str(tip)[:120])
    pointer.release()
    e.call("wait_frames", {"frames": 8})
    check_true("and selects nothing", (selection_of(e, box.node)["face"] == {facet}) and (len(e.undo_entries()) == len(entries) + 1))
    e.undo()
    set_vectors(e, elements="all")
    # A face whose own tips are elsewhere: tangents of two faces can go along one edge.
    for f in others + [f for f in range(6) if f not in others + [facet]]:
        select(e, box.node, "face", {f})
        pointer.move(pointer.away)
        if min(math.dist(v["tip_in_window"], pixel) for v in pointer.vectors(box, strength="selected")) > 20.0:
            break
    check_true("the tip of an unselected vector leaves the drag to the Box gesture", pointer.hover(vector) is None)
    pointer.drag(pixel, to)
    pointer.release()
    e.call("wait_frames", {"frames": 8})
    check_true("which selects as without vectors", (selection_of(e, box.node)["face"] == boxed) and not start.differences(Frame_state(e, [box.node])), str(selection_of(e, box.node)["face"]))
    set_vectors(e, elements="selected", normals=True, tangents=False)
    click_gesture(e, view)


def tip_fork(e, pointer, view, box, brush):
    print("\n[tip] an instance of a brush, Fork: the hovered vector")
    box.place(box.home)
    brush.place(view.translation, view.rotation)
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "face"})
    nodes, entries = [TIP_BRUSH, TIP_TWIN], e.undo_entries()
    start  = Frame_state(e, nodes)
    center = view.window_of(view.translation)
    pointer.move(center)
    vector = next(iter(sorted((v for v in pointer.vectors(brush, strength="hovered", kind="normal")), key=lambda v: math.dist(v["tip_in_window"], center))))
    hovered = pointer.hover(vector)
    check_true("the tip of the hovered face keeps it hovered", bool(hovered) and (hovered["corners"] == vector["corners"]) and (hovered["strength"] == "hovered"), str(hovered)[:200])
    to   = screen_point(vector, (25.0, 20.0))
    tip  = pointer.drag(vector["tip_in_window"], to, "shift")
    held = Frame_state(e, nodes)
    drawn = [v for v in pointer.vectors(brush, strength="hovered", kind="normal") if v["corners"] == vector["corners"]]
    check_true("Shift: the tip is under the pointer, the vector still drawn", bool(tip) and (pointer.off(tip, to) < TIP_PIXELS) and bool(drawn) and math.dist(drawn[0]["tip"], tip["tip"]) < 1e-3, f"{len(drawn)} drawn")
    pointer.release()
    after = Frame_state(e, nodes)
    changed = changed_by_copy(start.gpu[TIP_BRUSH], after.gpu[TIP_BRUSH])
    check_true("the twin keeps its bytes, held equals committed, one undo entry",
               bool(changed) and not changed_by_copy(start.gpu[TIP_TWIN], after.gpu[TIP_TWIN]) and not held.differences(after) and (len(e.undo_entries()) == len(entries) + 1), str(held.differences(after)))
    e.undo()
    check_true("undo is exact", not start.differences(Frame_state(e, nodes)))
    pointer.move(center)
    pointer.hover(vector)
    pointer.drag(vector["tip_in_window"], to, "shift")
    e.call("key_press", {"key": "escape"})
    pointer.release()
    check_true("Escape is exact", not start.differences(Frame_state(e, nodes)) and (e.undo_entries() == entries))
    brush.place(brush.home)


def run_tip(e):
    e.scene = e.scene_names()[0]  # the scene the first viewport shows
    homes = {TIP_BOX: [0.0, 800.0, 0.0], TIP_SMOOTH: [5.0, 800.0, 0.0], TIP_BRUSH: [10.0, 800.0, 0.0]}
    ball  = {"shape": "uv_sphere", "slice_count": 12, "stack_count": 8, "motion_mode": "none"}
    e.scene_call("create_shape", {"shape": "box", "name": TIP_BOX, "steps": [0, 0, 0], "motion_mode": "none"})
    e.scene_call("create_shape", dict(ball, name=TIP_SMOOTH))
    e.scene_call("create_shape", dict(ball, name=TIP_BRUSH, add_brush=True))
    e.settle()
    e.scene_call("place_brush", {"brush_name": TIP_BRUSH, "name": TIP_TWIN, "position": [15.0, 800.0, 0.0], "motion_mode": "none"})
    e.settle()
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    # No gizmo of a move in the way; Corner mode and Rotate Frames always show the rings.
    e.call("set_transform_mode", {"mode": "move", "geometry_edit_mode": "fork"})
    gizmo = e.call("set_gizmo_visibility", {})
    e.call("set_gizmo_visibility", {"translate": False, "rotate": False, "scale": False})
    weld = Weld_mesh(e, TIP_SMOOTH)
    flat = weld.view.facet_normals(e.gpu(TIP_SMOOTH))
    corners = sorted(weld.view.corner_vertex)
    for node in (TIP_SMOOTH, TIP_BRUSH):
        e.set_frames(node, corners=corners, frames=[{"normal": weld.smooth(flat, weld.point_corners[weld.view.corner_vertex[c]])} for c in corners])
    meshes = {name: Vector_mesh(e, name) for name in homes}
    for name, mesh in meshes.items():
        mesh.home, mesh.weld = homes[name], Weld_mesh(e, name)
        mesh.place(mesh.home)
    box, smooth, brush = meshes.values()
    set_vectors(e, elements="selected", normals=True, tangents=False, bitangents=False, length=0.5)
    view = Corner_view(e, TIP_BOX)
    box.place(view.translation, view.rotation)
    pointer = Tip_pointer(e, view)
    click_gesture(e, view)  # another group may have left the Box gesture, which drags selected tips only
    tip_modes(e, pointer, view, box, smooth)
    tip_tapers(e, pointer, view, box)
    tip_what_turns(e, pointer, view, box)
    tip_selection_back(e, pointer, view, box, smooth)
    tip_twist(e, pointer, view, box)
    tip_places(e, pointer, view, box)
    tip_silhouette(e, pointer, view, box)
    tip_edge_on(e, pointer, view, box)
    tip_rings(e, pointer, view, box)
    tip_clicks(e, pointer, view, box)
    tip_fork(e, pointer, view, box, brush)
    pointer.move(pointer.away)
    e.call("set_gizmo_visibility", {key: gizmo[key] for key in ("translate", "rotate", "scale") if key in gizmo})
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})


RING_BOX   = "nf_box"
RING_BALL  = "nf_ball"   # stores the smooth normals on its corners
RING_BARE  = "nf_bare"   # stores no tangents


class Ring_pointer(Tip_pointer):
    """Finds, hovers and drags the rings of the frame gizmos."""

    def ring(self):
        return self.state()["ring"]

    def hover_ring(self, gizmo, kind):
        self.enter(gizmo)
        self.move(gizmo["grab"][kind])
        return self.ring()

    def turned_pixel(self, gizmo, kind, degrees):
        """Where the pointer goes to turn the ring from its grab pixel."""
        view   = self.view
        pixel  = gizmo["grab"][kind]
        height = view.viewport["height"] / (2.0 * math.tan(0.5 * view.viewport["camera_fov_y"]))
        x      = (pixel[0] - view.viewport["x"] - 0.5 * view.viewport["width"]) / height
        y      = (view.viewport["y"] + 0.5 * view.viewport["height"] - pixel[1]) / height
        ray    = [x * a + y * b - c for a, b, c in zip(*view.axes)]
        axis   = gizmo[kind]
        t      = dot([a - b for a, b in zip(gizmo["center"], view.eye)], axis) / dot(ray, axis)
        radial = [a + t * b - c for a, b, c in zip(view.eye, ray, gizmo["center"])]
        return [round(v) for v in view.window_of([a + b for a, b in zip(gizmo["center"], rotated(quaternion(axis, degrees), radial))])]

    def drag_ring(self, gizmo, kind, to, *modifiers):
        self.enter(gizmo)
        self.e.call("mouse_drag", {"from": gizmo["grab"][kind], "to": to, "frames": 4, "hold": True, "modifiers": list(modifiers)})
        self.e.call("wait_frames", {"frames": 2})
        return self.ring()


def ring_gizmo(e, pointer, mesh, mode, elements, corner):
    """Selects, and gives the gizmo that shows the frame of the corner's group."""
    select(e, mesh.node, mode, elements)
    pointer.move(pointer.away)
    return next(g for g in pointer.gizmos(mesh) if corner in g["corners"])


def check_ring(e, label, pointer, mesh, gizmo, kind, named, mode, elements, transform_mode, *modifiers, degrees=40.0, full=True):
    """One ring by pixel: the hover, the axis, what turns, the other gizmos, held against committed, undo, redo, Escape."""
    node, corners = mesh.node, sorted(mesh.topology.corner_vertex)
    check_true(f"{label}: the ring can be grabbed", gizmo["grab"][kind] is not None, str(gizmo["grab"]))
    if gizmo["grab"][kind] is None:
        return
    before, start, entries = shown_vectors(mesh, corners), Frame_state(e, [node]), e.undo_entries()
    normals = {c: mesh.frames[c]["normal"] for c in gizmo["corners"]}
    state   = pointer.hover_ring(gizmo, kind) and pointer.state()
    ring    = state and state["ring"]
    check_true(f"{label}: the pointer is on it, and on no tip", bool(ring) and (ring["axis"], ring["corner"], ring["dragged"]) == (kind, gizmo["corner"], False) and (state["tip"] is None), str(ring)[:200])
    off = angle(gizmo[kind], before[gizmo["corner"], kind])
    check_true(f"{label}: it turns about that axis of the frame", off < 0.05, f"off by {off:.4f} degrees")
    to   = pointer.turned_pixel(gizmo, kind, degrees)
    ring = pointer.drag_ring(gizmo, kind, to, *modifiers)
    if not (ring and ring["dragged"]):
        check_true(f"{label}: the drag runs", False, str(ring)[:200])
        pointer.release()
        return
    turn   = quaternion(gizmo[kind], ring["angle"])
    frames = (kind == "normal") or (transform_mode == "rotate_frames")
    after  = shown_vectors(mesh, corners)
    off    = max(angle(after[key], turned_vector(mesh, named, before, after, *key, turn, frames)) for key in after)
    check_true(f"{label}: one rotation turns the {len(named)} named corners, no other", (off < 0.05) and any(angle(after[c, k], before[c, k]) > 5.0 for c in named for k in KINDS), f"off by {off:.4f} degrees")
    check_true(f"{label}: by the pointer's angle", abs(ring["angle"] - degrees) < 5.0, f"{ring['angle']:.2f} of {degrees} degrees")
    if kind == "normal":
        check_true(f"{label}: the normal stays bit for bit, the tangent turns", all(mesh.frames[c]["normal"] == n for c, n in normals.items()) and all(angle(after[c, "tangent"], before[c, "tangent"]) > 5.0 for c in set(gizmo["corners"]) & named))
    held_gizmos = pointer.gizmos(mesh)
    off = max(angle(g[k], after[g["corner"], k]) for g in held_gizmos for k in KINDS)
    check_true(f"{label}: every gizmo has turned with its frame", (off < 0.05) and any(gizmo["corner"] in g["corners"] for g in held_gizmos), f"{len(held_gizmos)} gizmos, off by {off:.4f} degrees")
    mesh.weld.check_state(f"{label}, held", e.gpu(node))
    held, selected = Frame_state(e, [node]), selection_of(e, node)
    pointer.release()
    committed = Frame_state(e, [node])
    name      = "Rotate Frames" if frames else "Rotate Normals"
    check_true(f"{label}: held equals committed, one undo entry", not held.differences(committed) and (e.undo_entries() == entries + [name]), f"{held.differences(committed)} {e.undo_entries()[len(entries):]}")
    check_true(f"{label}: the selection stays", (selected[mode] == elements) and (selection_of(e, node)[mode] == elements), str(selected[mode])[:200])
    e.undo()
    check_true(f"{label}: undo is exact", not start.differences(Frame_state(e, [node])))
    if full:
        e.redo()
        check_true(f"{label}: redo is exact", not committed.differences(Frame_state(e, [node])))
        e.undo()
    pointer.move(pointer.away)
    pointer.drag_ring(gizmo, kind, to, *modifiers)
    e.call("key_press", {"key": "escape"})
    e.call("wait_frames", {"frames": 2})
    cancelled = start.differences(Frame_state(e, [node]))
    pointer.move(gizmo["grab"][kind], [a - b for a, b in zip(gizmo["grab"][kind], to)])
    pointer.release()
    check_true(f"{label}: Escape is exact, the selection too, and the rest of the motion does nothing",
               not cancelled and not start.differences(Frame_state(e, [node])) and (e.undo_entries() == entries) and (selection_of(e, node)[mode] == elements), str(cancelled))


def rings_dragged(e, pointer, view, box, ball):
    print("\n[frame_gizmo] each ring by pixel")
    corner = view_corner(view, box.topology)
    facet  = box.topology.corner_facet[corner]
    away   = [0.0, 910.0, 0.0]
    front  = [a - 0.9 * b for a, b in zip(view.translation, view.axes[2])]
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    ball.place(front, view.rotation)
    box.place(away)
    # The welded point of four corners that the eye sees best.
    ball.read()
    points = [g for g in ball.groups if len(g) == 4]
    group  = max(points, key=lambda g: dot(ball.direction(g[0], "normal"), normalized([a - b for a, b in zip(view.eye, ball.world(ball.positions[ball.topology.corner_vertex[g[0]]]))])))
    vertex = ball.topology.corner_vertex[group[0]]
    cases  = [
        ("box corner",       box,  view.translation, (1.0, 1.0, 1.0),   "corner", {corner}, corner,   "rotate_normals"),
        ("box face, frames", box,  view.translation, (1.0, 1.0, 1.0),   "face",   {facet},  corner,   "rotate_frames"),
        ("sphere point",     ball, front,            (1.0, 1.0, 1.0),   "vertex", {vertex}, group[0], "rotate_normals"),
        ("a welded corner",  ball, front,            (1.0, 1.0, 1.0),   "corner", {group[0]}, group[0], "rotate_normals"),
        ("stretched",        box,  front,            (0.8, 1.3, 0.6),   "face",   {facet},  corner,   "rotate_normals"),
        ("mirrored",         box,  front,            (-1.1, 0.7, 0.9),  "face",   None,     None,     "rotate_normals"),
    ]
    for label, mesh, place, scale, mode, elements, grabbed, transform_mode in cases:
        for other in (box, ball):
            other.place(place if other is mesh else away, view.rotation, scale if other is mesh else (1.0, 1.0, 1.0))
        e.call("set_mesh_component_mode", {"mode": mode})
        e.call("set_transform_mode", {"mode": transform_mode})
        if elements is None:  # the face in front is another one on a mirrored node
            select(e, mesh.node, mode, set(mesh.topology.all[mode]))
            pointer.move(pointer.away)
            middle   = view.window_of(place)
            seen     = [g for g in pointer.gizmos(mesh) if all(g["grab"].values()) and dot(g["normal"], view.axes[2]) > 0.3]
            grabbed  = min(seen, key=lambda g: math.dist(g["center_in_window"], middle))["corner"]
            elements = {mesh.topology.corner_facet[grabbed]}
        gizmo = ring_gizmo(e, pointer, mesh, mode, elements, grabbed)
        named = mesh.topology.named(mode, elements)
        check_true(f"{label}: one gizmo for a normal", vector_state(e)["gizmo_count"] == (4 if mode == "face" else 1), f"{vector_state(e)['gizmo_count']}, corners {gizmo['corners']}")
        for kind in KINDS:
            check_ring(e, f"{label}, about the {kind}", pointer, mesh, gizmo, kind, named, mode, elements, transform_mode, full=kind == "tangent")
        if mode == "face":
            for kind in (("normal", "tangent") if label.startswith("box") else ("bitangent",)):
                check_ring(e, f"{label}, Shift, about the {kind}", pointer, mesh, gizmo, kind, set(gizmo["corners"]), mode, elements, transform_mode, "shift", full=False)
    ball.place(away)
    box.place(view.translation, view.rotation)
    e.call("set_transform_mode", {"mode": "rotate_normals"})


def rings_drawn(e, pointer, view, box):
    print("\n[frame_gizmo] pixels: rings beside the line, no marks during a drag")
    corner = view_corner(view, box.topology)
    e.call("set_mesh_component_mode", {"mode": "corner"})
    e.call("set_transform_mode", {"mode": "rotate_normals"})
    gizmo  = ring_gizmo(e, pointer, box, "corner", {corner}, corner)
    image  = view.shot("frame_gizmo_corner")
    count  = {kind: ring_pixels(view, image, gizmo, kind) for kind in KINDS}
    check_true("each ring has the color of its axis", all(x >= 12 for x in count.values()), f"of 48 places {count}")
    length = 0.5 * box.side()

    def line(shot):
        """Of 20 places along the normal beyond the rings, and of its tip, those that are blue."""
        places = [[c + (1.3 * gizmo["radius"] + (length - 1.3 * gizmo["radius"]) * i / 20.0) * n for c, n in zip(gizmo["center"], gizmo["normal"])] for i in range(1, 21)]
        pixels = [[round(x) for x in view.window_of(place)] for place in places]
        return sum(any(is_ring_color("normal", shot.getpixel((x + dx, y + dy))) for dx in (-1, 0, 1) for dy in (-1, 0, 1)) for x, y in pixels)

    box.read()
    selected = line(image)
    own      = next(v for v in pointer.vectors(box, kind="normal", strength="selected") if corner in v["corners"])
    no_tip   = pointer.hover(own)
    pointer.move(pointer.away)
    other    = next(c for c in sorted(box.topology.all["corner"]) if box.topology.corner_vertex[c] != box.topology.corner_vertex[corner])
    set_vectors(e, elements="all")
    select(e, box.node, "corner", {other})
    drawn = line(view.shot("frame_gizmo_corner_unselected"))
    set_vectors(e, elements="selected")
    check_true("a selected normal has its line as an unselected one has", (selected >= 15) and (drawn >= 15), f"{selected} and {drawn} of 20 places")
    check_true("the tip of the line that has a gizmo at rest is no handle", own["has_gizmo"] and (no_tip is None), str(no_tip)[:200])
    e.set_frames(box.node, corners=[corner], normal=box.frames[corner]["normal"], tangent=box.frames[corner]["tangent"], handedness=-1)
    e.settle()
    gizmo = ring_gizmo(e, pointer, box, "corner", {corner}, corner)
    image = view.shot("frame_gizmo_mirrored")
    magenta = sum(1 for x, y in (view.window_of(place) for place in ring_places(gizmo, "bitangent")) if (lambda c: min(c[0], c[2]) > c[1] + 60)(image.getpixel((round(x), round(y)))))
    check_true("handedness -1: the ring about the bitangent is magenta", (gizmo["handedness"] == -1.0) and (magenta >= 12), f"{magenta} of 48 places")
    check_ring(e, "handedness -1", pointer, box, gizmo, "bitangent", {corner}, "corner", {corner}, "rotate_normals", full=False)
    e.undo()
    handles = e.call("get_transform_handles")["handles"]
    set_vectors(e, normals=False)
    e.call("wait_frames", {"frames": 3})
    single = sorted({h["handle"] for h in e.call("get_transform_handles")["handles"]})
    check_true("the one gizmo of the selection is there with the normals off alone", (handles == []) and bool(single) and all(x.startswith("Rotate") for x in single) and (vector_state(e)["gizmo_count"] == 0), str(single))
    set_vectors(e, normals=True)

    gizmo  = ring_gizmo(e, pointer, box, "corner", {corner}, corner)
    before = shown_marks(e, view, box.topology, "frame_gizmo_before", None)
    ring   = pointer.drag_ring(gizmo, "tangent", pointer.turned_pixel(gizmo, "tangent", 50.0))
    shot   = view.shot("frame_gizmo_drag")
    held   = shown_marks(e, view, box.topology, "frame_gizmo_held", None)
    e.call("key_press", {"key": "escape"})
    pointer.release()
    view.leave()
    after  = shown_marks(e, view, box.topology, "frame_gizmo_after", None)
    # Clear of the lines of the large gizmo; before the drag it was at rest.
    lines  = [view.window_of(place) for kind in KINDS for place in ring_places(dict(ring, radius=gizmo["large_radius"]), kind, 128)] + [view.window_of(gizmo["center"])]
    covers = lambda c: min(math.dist(view.near_corner(box.topology, c, view.mark_amount(box.topology, c)), x) for x in lines) > 20.0
    check_true("no marks during a ring drag, back after it", all(before[c] and not held[c] for c in before if covers(c)) and (after == before), f"{before} {held} {after}")
    # The swept sector is yellow, outside the ring.
    v      = view.viewport
    yellow = sum(1 for p in shot.crop((int(v["x"]), int(v["y"]) + 40, int(v["x"] + v["width"]), int(v["y"] + v["height"]) - 120)).getdata() if p[0] > 150 and p[1] > 150 and p[2] < 110)
    check_true("the dragged ring shows its protractor", bool(ring) and ring["dragged"] and (yellow > 100), f"{yellow} yellow pixels")


def rings_snapped(e, pointer, view, box):
    print("\n[frame_gizmo] snapping")
    corner  = view_corner(view, box.topology)
    gizmo   = ring_gizmo(e, pointer, box, "corner", {corner}, corner)
    to      = pointer.turned_pixel(gizmo, "tangent", 37.0)
    angles  = []
    for modifiers in ((), ("ctrl",)):
        angles.append(pointer.drag_ring(gizmo, "tangent", to, *modifiers)["angle"])
        e.call("key_press", {"key": "escape"})
        pointer.release()
        pointer.move(pointer.away)
    # As the Rotate tool with a gizmo of this frame: X the tangent, Z the normal. Snap Absolute is on in the default configuration.
    columns = [gizmo["tangent"], cross(gizmo["normal"], gizmo["tangent"]), gizmo["normal"]]
    trace   = sum(columns[i][i] for i in range(3))
    w       = 0.5 * math.sqrt(1.0 + trace)
    vector  = [(columns[1][2] - columns[2][1]) / (4.0 * w), (columns[2][0] - columns[0][2]) / (4.0 * w), (columns[0][1] - columns[1][0]) / (4.0 * w)]
    twist   = math.degrees(2.0 * math.atan2(dot(vector, gizmo["tangent"]), w))
    away    = lambda x: abs(x - 5.0 * round(x / 5.0))
    check_true("Ctrl snaps the angle from the frame's own zero, as the Rotate tool does", (away(twist + angles[1]) < 0.01) and (away(twist + angles[0]) > 0.01) and (abs(angles[1] - angles[0]) <= 7.51), f"twist {twist:.3f}, free {angles[0]:.3f}, snapped {angles[1]:.3f}")


def rings_shared_point(e, pointer, view, box):
    print("\n[frame_gizmo] three normals on one point: one gizmo, with the move gizmo there")
    corner = view_corner(view, box.topology)
    vertex = box.topology.corner_vertex[corner]
    named  = box.topology.named("vertex", {vertex})
    # Another point that shows, for a selection of two.
    second = min((v for v in box.topology.all["vertex"] if v != vertex), key=lambda v: math.dist(view.window(view.positions[v]), view.window(view.positions[vertex])))
    set_vectors(e, elements="selected")
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    for mode in ("rotate_normals", "move"):
        e.call("set_transform_mode", {"mode": mode})
        gizmo = ring_gizmo(e, pointer, box, "vertex", {vertex}, corner)
        lines = [v["corners"] for v in pointer.vectors(box, kind="normal", strength="selected", has_gizmo=False)]
        box.check(f"{mode}, one point", "vertex", {vertex})
        check_true(f"{mode}: one gizmo of all its corners, the other normals are lines alone", (len(pointer.gizmos(box)) == 1) and (set(gizmo["corners"]) == named) and (gizmo["corner"] == min(named)) and (sorted(sum(lines, [])) == sorted(named - {min(named)})), f"{gizmo['corners']} {lines}")
        view.shot(f"frame_gizmo_point_{mode}")
        check_ring(e, f"{mode}, a point", pointer, box, gizmo, "tangent", named, "vertex", {vertex}, mode, full=False)
        pointer.move(pointer.away)
    e.call("set_transform_mode", {"mode": "rotate_normals"})
    gizmo = ring_gizmo(e, pointer, box, "vertex", {vertex, second}, corner)
    check_true("two points: a gizmo each", len(pointer.gizmos(box)) == 2)
    check_ring(e, "two points", pointer, box, gizmo, "tangent", box.topology.named("vertex", {vertex, second}), "vertex", {vertex, second}, "rotate_normals", full=False)
    check_ring(e, "two points, Shift", pointer, box, gizmo, "bitangent", named, "vertex", {vertex, second}, "rotate_normals", "shift", full=False)
    e.call("set_transform_mode", {"mode": "move"})
    ring_gizmo(e, pointer, box, "vertex", {vertex}, corner)
    handles = e.call("get_transform_handles")["handles"]
    arrows  = [h for h in handles if h["handle"].startswith(("Translate", "Scale"))]
    wrong   = []
    for h in arrows:
        pointer.enter(pointer.gizmos(box)[0])
        pointer.move([h["x"], h["y"]])
        state = pointer.state()
        if state["ring"] or state["tip"]:
            wrong.append(h["handle"])
    check_true("the move gizmo is there without its rings, and its handles win over the rings and the sphere", (len(arrows) >= 6) and (len(arrows) == len(handles)) and not wrong, f"{len(arrows)} of {len(handles)} handles, {wrong}")
    start  = Frame_state(e, [box.node])
    handle = arrows[0]
    e.call("mouse_drag", {"from": [handle["x"], handle["y"]], "to": [handle["x"] + 40, handle["y"] - 30], "frames": 4, "hold": True})
    box.read()
    off   = [math.dist(g["center"], box.world(box.positions[vertex])) for g in pointer.gizmos(box)]
    moved = start.differences(Frame_state(e, [box.node]))
    check_true("a move drag takes the gizmo along", bool(moved) and (len(off) == 1) and (max(off) < 1e-4), f"{handle['handle']}: {off}")
    e.call("key_press", {"key": "escape"})
    pointer.release()
    box.read()
    check_true("and Escape is exact", not start.differences(Frame_state(e, [box.node])))
    e.call("set_transform_mode", {"mode": "rotate_normals"})


def rings_bare(e, pointer, view, bare, box):
    print("\n[frame_gizmo] a frame without a tangent")
    box.place([0.0, 910.0, 0.0])
    bare.place(view.translation, view.rotation)
    for kind in ("corner", "vertex"):
        for name in ("tangent", "bitangent"):
            e.scene_call("set_mesh_attribute_values", {"node_name": bare.node, "attribute": f"{kind}_{name}", "elements": sorted(bare.topology.all[kind]), "clear": True})
    e.settle()
    attributes = e.attributes(bare.node)
    stored = {name for elements in attributes for x in elements for name, value in x["attributes"].items() if ("tangent" in name) and value["present"]}
    corner = view_corner(view, bare.topology)
    gizmo  = ring_gizmo(e, pointer, bare, "corner", {corner}, corner)
    square = max(abs(dot(gizmo[a], gizmo[b])) for a, b in (("normal", "tangent"), ("normal", "bitangent"), ("tangent", "bitangent")))
    unit   = max(abs(math.hypot(*gizmo[k]) - 1.0) for k in KINDS)
    check_true("it stores none, its axes are square", not stored and (square < 1e-5) and (unit < 1e-5), f"{stored} {square:.1e}")
    axes   = [[gizmo[k] for k in KINDS]]
    for act in (lambda: None, lambda: pointer.move(view.near_corner(bare.topology, corner, 0.8)), lambda: pointer.move(pointer.away), lambda: ring_gizmo(e, pointer, bare, "corner", {corner}, corner)):
        act()
        g = pointer.gizmos(bare)[0]
        axes.append([g[k] for k in KINDS])
    check_true("the same axes in every frame", all(x == axes[0] for x in axes))
    check_ring(e, "no tangent", pointer, bare, gizmo, "tangent", {corner}, "corner", {corner}, "rotate_normals", full=False)
    bare.place([0.0, 920.0, 0.0])
    box.place(view.translation, view.rotation)


def rings_limit(e, pointer, view, ball, box):
    print("\n[frame_gizmo] the limit")
    box.place([0.0, 910.0, 0.0])
    ball.place([a - 0.9 * b for a, b in zip(view.translation, view.axes[2])], view.rotation)
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    select(e, ball.node, "vertex", set(ball.topology.all["vertex"]))
    middle = view.window_of(ball.translation)
    pointer.move(middle)
    state  = pointer.state(gizmo_limit=1000, vector_limit=1000)
    lines  = [v for v in state["vectors"] if (v["strength"] == "selected") and (v["kind"] == "normal") and not v["has_gizmo"]]
    total  = len(ball.topology.all["vertex"])
    check_true("up to the limit, the others are lines alone", (len(state["gizmos"]) == state["gizmo_count"] == state["gizmo_limit"] < total) and (len(lines) == state["gizmos_left_out"] == total - state["gizmo_limit"]) and (state["counts"]["selected"]["normal"] == total), f"{state['gizmo_count']} gizmos, {len(lines)} lines, {total} points")
    label  = next((i["label"] for i in e.call("get_imgui_items", {"window": view.viewport["title"], "limit": 500})["items"] if "###vectors" in (i.get("label") or "")), "")
    check_true("the toolbar marks it", label.startswith("Vectors*"), label)
    front  = [a + ball.scale * 1.0 * b for a, b in zip(ball.translation, view.axes[2])]
    check_true("those around the pointer are gizmos", max(math.dist(g["center"], front) for g in state["gizmos"]) <= min(math.dist(v["start"], front) for v in lines) + 0.3, "")
    select(e, ball.node, "vertex", {0})
    label  = next((i["label"] for i in e.call("get_imgui_items", {"window": view.viewport["title"], "limit": 500})["items"] if "###vectors" in (i.get("label") or "")), "")
    check_true("and not below it", not label.startswith("Vectors*"), label)
    nearest = sorted(ball.topology.all["face"], key=lambda f: -dot(view.axes[2], normalized([sum(ball.world(ball.positions[v])[i] for v in ball.topology.facets[f][1]) / len(ball.topology.facets[f][1]) - ball.translation[i] for i in range(3)])))[:6]
    select(e, ball.node, "face", set(nearest))
    pointer.move(pointer.away)
    view.shot("frame_gizmo_sphere")
    ball.place([0.0, 900.0, 0.0])
    box.place(view.translation, view.rotation)


def rings_clicks(e, pointer, view, box):
    print("\n[frame_gizmo] clicks, a resting pointer, a locked mesh, a ring seen edge on")
    corner = view_corner(view, box.topology)
    facet  = box.topology.corner_facet[corner]
    e.call("set_mesh_component_mode", {"mode": "face"})
    gizmo  = ring_gizmo(e, pointer, box, "face", {facet}, corner)
    view.shot("frame_gizmo_face")
    pixel  = gizmo["grab"]["normal"]
    start, entries = Frame_state(e, [box.node]), e.undo_entries()
    pointer.hover_ring(gizmo, "normal")
    idle   = pointer.state()
    e.call("wait_frames", {"frames": 20})
    check_true("a resting pointer searches no rings", bool(idle["ring"]) and (pointer.state()["ring_scans"] == idle["ring_scans"]), f"{pointer.state()['ring_scans'] - idle['ring_scans']} searches in 20 frames")
    # From a face beside the large gizmo straight onto the ring.
    set_vectors(e, length=0.2)  # with room beside the gizmo
    gizmo   = ring_gizmo(e, pointer, box, "face", {facet}, corner)
    pixel   = gizmo["grab"]["normal"]
    outside = view.pixels(1.0) * gizmo["large_radius"] / math.dist(view.eye, gizmo["center"])
    hovered = lambda state: [v["corners"] for v in state["vectors"] if v["strength"] == "hovered"]
    before, after = [], {"ring": None, "vectors": []}
    for degrees, pixels in ((d, p) for d in range(0, 360, 30) for p in range(4, 60, 6)):
        pointer.enter(gizmo)
        pointer.move([gizmo["center_in_window"][0] + (outside + pixels) * math.cos(math.radians(degrees)), gizmo["center_in_window"][1] + (outside + pixels) * math.sin(math.radians(degrees))])
        state = pointer.state(vector_limit=100, gizmo_limit=10)
        if hovered(state) and any((g["corner"], g["size"]) == (gizmo["corner"], "large") for g in state["gizmos"]):
            before = hovered(state)
            pointer.move(pixel)
            after = pointer.state(vector_limit=100)
            break
    check_true("a ring ends the hover of what the pointer was on before", bool(before) and bool(after["ring"]) and not hovered(after), f"{before}, then {hovered(after)}")
    view.click(pixel)
    selected = selection_of(e, box.node)["face"]
    check_true("a click on a ring selects and turns nothing", (selected == {facet}) and not start.differences(Frame_state(e, [box.node])) and (e.undo_entries() == entries), f"{selected} of {facet}")
    set_vectors(e, length=0.5)

    gizmo   = ring_gizmo(e, pointer, box, "face", {facet}, corner)
    pixel   = gizmo["grab"]["normal"]
    node_id = e.frames(box.node, corners=[0])["node_id"]
    seen = []
    for locked in (False, True, False):
        e.scene_call("set_item_flags", {"ids": [node_id], "flags": ["lock_edit"], "enabled": locked})
        pointer.enter(gizmo)
        pointer.move(pixel)
        seen.append((pointer.ring() is not None, pointer.gizmos(box)[0]["blocked"]))
    check_true("the rings of a locked mesh do not take the pointer", seen == [(True, False), (False, True), (True, False)], str(seen))

    # The face looks at the eye: the rings about its tangent and bitangent are lines on the screen.
    back  = arc([0.0, 1.0, 0.0], view.axes[2])
    box.place([p - 3.0 * b for p, b in zip(view.eye, view.axes[2])], back)
    box.read()
    top   = max(range(6), key=lambda f: dot(box.direction(box.topology.facets[f][0][0], "normal"), view.axes[2]))
    named = box.topology.named("face", {top})
    select(e, box.node, "face", {top})
    pointer.move(pointer.away)
    corner = pointer.gizmos(box)[0]["corner"]
    off    = [a - b for a, b in zip(pointer.gizmos(box)[0]["center"], view.eye)]
    box.place([p - dot(off, u) * u_ - dot(off, v) * v_ for p, u_, v_ in zip(box.translation, view.axes[0], view.axes[1]) for u, v in [view.axes[:2]]], back)
    gizmo  = next(g for g in pointer.gizmos(box) if g["corner"] == corner)
    sine  = dot(normalized([a - b for a, b in zip(gizmo["center"], view.eye)]), gizmo["tangent"])
    grab  = gizmo["grab"]["tangent"]
    along_line = normalized([dot(cross(gizmo["tangent"], view.axes[2]), view.axes[0]), -dot(cross(gizmo["tangent"], view.axes[2]), view.axes[1]), 0.0])
    angles = []
    for pixels in (10.0, 20.0, 30.0):
        ring = pointer.drag_ring(gizmo, "tangent", [round(grab[i] + pixels * along_line[i]) for i in range(2)])
        angles.append(ring["angle"] if ring and ring["dragged"] else 0.0)
        e.call("key_press", {"key": "escape"})
        pointer.release()
        pointer.move(pointer.away)
    steps = [abs(angles[0]), abs(angles[1] - angles[0]), abs(angles[2] - angles[1])]
    # The pointer is on the side of the ring toward the eye.
    want  = math.degrees(math.dist(view.eye, gizmo["center"]) / gizmo["large_radius"] - 1.0) * 10.0 / view.pixels(1.0)
    check_true("a ring seen edge on turns evenly along its line, by its size", (0.8 * want < min(steps)) and (max(steps) < 1.6 * min(steps)) and (max(steps) < 1.3 * want), f"{angles} degrees, {want:.2f} a step expected, after 10, 20 and 30 pixels, {math.degrees(math.asin(abs(sine))):.1f} degrees off edge on")
    box.place(view.translation, view.rotation)


def rings_escape(e, pointer, view, box):
    print("\n[frame_gizmo] Escape while a ring, a sphere or a tip is pressed and has not moved")
    corner = view_corner(view, box.topology)
    facet  = box.topology.corner_facet[corner]
    entries = e.undo_entries()
    for part in ("ring", "sphere", "tip"):
        if part == "tip":
            vector, selected = unselected(e, pointer, box, "face", {facet}, corner)
            pixel, elements  = vector["tip_in_window"], selected["face"]
            hovered = bool(pointer.hover(vector))
        else:
            gizmo    = ring_gizmo(e, pointer, box, "face", {facet}, corner)
            elements = {facet}
            if part == "ring":
                pixel, hovered = gizmo["grab"]["normal"], bool(pointer.hover_ring(gizmo, "normal"))
            else:
                place = sphere_vector(gizmo)
                pixel, hovered = place["tip_in_window"], bool(pointer.hover(place))
        e.call("inject_input_events", {"events": [{"type": "mouse_button", "button": "left", "pressed": True, "pointer_x": pixel[0], "pointer_y": pixel[1], "frame": 0}]})
        e.call("wait_frames", {"frames": 2})
        e.call("key_press", {"key": "escape"})
        e.call("wait_frames", {"frames": 2})
        kept = selection_of(e, box.node)["face"]
        pointer.release()
        select(e, box.node, "face", elements)  # the release was a click
        e.call("key_press", {"key": "escape"})
        e.call("wait_frames", {"frames": 2})
        after = selection_of(e, box.node)["face"]
        check_true(f"{part}: a press alone keeps the selection from Escape, which deselects after the release", hovered and (kept == elements) and (after == set()), f"hovered {hovered}, {kept} of {elements}, then {after}")
    check_true("no undo entry", e.undo_entries() == entries, str(e.undo_entries()[len(entries):]))
    set_vectors(e, elements="selected")


NO_GIZMO = {"rest": 0, "large": 0, "beside_large": 0, "hidden": 0}


def sizes(gizmos):
    return {size: sum(g["size"] == size for g in gizmos) for size in NO_GIZMO}


def ball_in_front(view, ball, box, scale=1.0):
    """The smooth sphere where the whole of it shows."""
    box.place([0.0, 910.0, 0.0])
    ball.place([a - 4.2 * b for a, b in zip(view.eye, view.axes[2])], view.rotation, [scale] * 3)
    ball.read()


def ball_point(view, ball, cosine):
    """The welded point of four corners whose normal has about this cosine to the eye."""
    def seen(group):
        point = ball.world(ball.positions[ball.topology.corner_vertex[group[0]]])
        return dot(ball.direction(group[0], "normal"), normalized([a - b for a, b in zip(view.eye, point)]))
    group = min((g for g in ball.groups if len(g) == 4), key=lambda g: abs(seen(g) - cosine))
    return ball.topology.corner_vertex[group[0]], group


def sphere_growth(e, pointer, view, box, ball):
    print("\n[frame_sphere] a gizmo grows under the pointer")
    ball_in_front(view, ball, box)
    vertex, group = ball_point(view, ball, 0.8)
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    e.call("set_transform_mode", {"mode": "rotate_normals"})
    gizmo  = ring_gizmo(e, pointer, ball, "vertex", {vertex}, group[0])
    view.shot("frame_sphere_rest")
    pixels = view.viewport["height"] / (2.0 * math.tan(0.5 * view.viewport["camera_fov_y"])) / abs(dot([a - b for a, b in zip(gizmo["center"], view.eye)], view.axes[2]))
    small, large = pixels * gizmo["rest_radius"], pixels * gizmo["large_radius"]
    center = gizmo["center_in_window"]
    slant  = normalized([1.0, 0.6, 0.0])[:2]
    at     = lambda reach: [c + reach * x for c, x in zip(center, slant)]
    seen   = []
    # Out of the margins: a few pixels around the small sphere, a grab radius around the large one.
    steps  = [(large + 40.0, "rest"), (0.5 * (small + large), "rest"), (small + 12.0, "rest"), (small - 3.0, "large"), (small + 12.0, "large"), (small - 3.0, "large"), (small + 12.0, "large"),
              (0.5 * (small + large), "large"), (large - 4.0, "large"), (large + 25.0, "rest"), (large - 4.0, "rest"), (small + 12.0, "rest"), (0.0, "large")]
    for reach, _ in steps:
        pointer.move(at(reach))
        g = pointer.gizmos(ball)[0]
        seen.append((g["size"], abs(g["radius"] - (g["large_radius"] if g["size"] == "large" else g["rest_radius"])) < 1e-6))
    check_true("it grows inside the small sphere, stays large between the two, shrinks outside the large one", seen == [(want, True) for _, want in steps], f"small {small:.0f}, large {large:.0f} pixels: {[x[0] for x in seen]}")
    view.shot("frame_sphere_large")
    before = pointer.state()
    e.call("wait_frames", {"frames": 20})
    after  = pointer.state(gizmo_limit=1)
    check_true("a resting pointer changes nothing", (after["ring_scans"], after["tip_scans"], rebuilds(after), after["gizmos"][0]["size"]) == (before["ring_scans"], before["tip_scans"], rebuilds(before), "large"))
    print("\n[frame_sphere] not stuck")
    e.call("set_transform_mode", {"mode": "rotate_normals"})
    camera = view.viewport["camera_path"].split("/")[-1]

    def move_camera(right):
        e.scene_call("set_node_transform", {"node_name": camera, "space": "world", "translation": [a + right * b for a, b in zip(view.eye, view.axes[0])]})

    def reselect():
        select(e, ball.node, "vertex", {vertex})

    def deselect():
        e.call("clear_mesh_component_selection")
        gone = pointer.gizmos(ball)
        check_true("deselected: no gizmo", gone == [])
        pointer.move(pointer.away)
        reselect()

    def change_mode():
        e.call("set_mesh_component_mode", {"mode": "object"})
        e.call("wait_frames", {"frames": 2})
        e.call("set_mesh_component_mode", {"mode": "vertex"})
        pointer.move(pointer.away)
        reselect()

    outside = [view.viewport["x"] - 60, center[1]]
    for label, act, back in (
        ("the pointer leaves the view", lambda: pointer.move(outside), lambda: None),
        ("a deselection",               deselect,                     lambda: None),
        ("a mode change",               change_mode,                  lambda: None),
        ("a camera move",               lambda: move_camera(0.5),     lambda: move_camera(0.0)),
        ("another selection",           lambda: select(e, ball.node, "vertex", {ball_point(view, ball, 0.5)[0]}), reselect),
    ):
        reselect()
        pointer.move(pointer.away)
        pointer.enter(gizmo)
        first = sizes(pointer.gizmos(ball))
        act()
        then = sizes(pointer.gizmos(ball))
        check_true(f"{label}: small again", (first["large"], then["large"], then["rest"]) == (1, 0, 1), f"{first} {then}")
        back()
        e.call("wait_frames", {"frames": 3})
    pointer.move(pointer.away)
    pointer.enter(gizmo)
    move_camera(0.02)
    check_true("a small camera move under the pointer keeps it large", sizes(pointer.gizmos(ball))["large"] == 1)
    move_camera(0.0)
    pointer.move(outside)
    pointer.enter(gizmo)
    check_true("back at the same pixel it grows again", sizes(pointer.gizmos(ball))["large"] == 1)

    print("\n[frame_sphere] one large at a time, and what is inside its sphere")
    ball_in_front(view, ball, box, 0.4)
    set_vectors(e, length=1.5)  # longer than the way to the next point
    vertex, group = ball_point(view, ball, 0.8)
    select(e, ball.node, "face", {ball.topology.corner_facet[group[0]]})
    pointer.move(pointer.away)
    resting = pointer.gizmos(ball)
    pixels  = [view.pixels(1.0) / abs(dot([a - b for a, b in zip(g["center"], view.eye)], view.axes[2])) for g in resting]
    small   = pixels[0] * resting[0]["rest_radius"]
    large   = pixels[0] * resting[0]["large_radius"]
    found   = []
    for g in resting:
        pointer.move(pointer.away)
        pointer.enter(g)
        now    = pointer.gizmos(ball)
        big    = next((x for x in now if x["size"] == "large"), None)
        inside = {x["corner"] for x in now if x is not big and math.dist(x["center_in_window"], g["center_in_window"]) < large - 2.0}
        lines  = pointer.vectors(ball, kind="normal", strength="selected", has_gizmo=True)
        found.append((big is not None and big["corner"] == g["corner"] and (len(lines) == len(now)), sizes(now)["large"], inside == {x["corner"] for x in now if x["size"] == "hidden"}, len(inside)))
    check_true("each in turn, those inside its sphere give way, and every one keeps its line", (len(resting) == 4) and all(x[:3] == (True, 1, True) for x in found) and any(x[3] for x in found), str(found))
    select(e, ball.node, "vertex", {vertex})
    # Another point under the large sphere, clear of the rings.
    pointer.move(pointer.away)
    gizmo   = pointer.gizmos(ball)[0]
    center  = gizmo["center_in_window"]
    pointer.enter(gizmo)
    places  = []
    seen    = lambda g: dot(ball.direction(g[0], "normal"), view.axes[2]) > 0.3
    for g in (g for g in ball.groups if len(g) == 4 and g != group and seen(g)):
        pixel = view.window_of(ball.world(ball.positions[ball.topology.corner_vertex[g[0]]]))
        if small + 10.0 < math.dist(pixel, center) < large - 10.0:
            pointer.move(center)
            pointer.move(pixel)
            state = pointer.state(vector_limit=1000, gizmo_limit=1)
            if not state["ring"]:
                places.append((pixel, state, ball.topology.corner_vertex[g[0]]))
    check_true("there are points inside, off the rings", bool(places))
    if places:
        pixel, state, inner = min(places, key=lambda x: x[0][1])  # an object of the scene covers the lower ones
        hovered = [v["corners"] for v in state["vectors"] if v["strength"] == "hovered"]
        check_true("the large sphere covers the component behind it", (state["gizmos"][0]["size"] == "large") and bool(state["tip"]) and state["tip"]["sphere"] and not hovered, f"{state['tip']} {hovered}"[:300])
        entries = e.undo_entries()
        view.click(pixel)
        check_true("a click on the sphere changes nothing", (selection_of(e, ball.node)["vertex"] == {vertex}) and (e.undo_entries() == entries), f"{selection_of(e, ball.node)['vertex']}, {inner} is behind it")
    set_vectors(e, length=0.5)
    pointer.move(pointer.away)


def line_of(pointer, mesh, gizmo):
    """The line of the normal that a gizmo is on."""
    return next(v for v in pointer.vectors(mesh, kind="normal", has_gizmo=True) if gizmo["corner"] in v["corners"])


def on_line(view, image, vector):
    """Of 10 places along the wide half of a line, those that are blue."""
    a, b = view.window_of(vector["start"]), vector["tip_in_window"]
    return sum(is_blue(image.getpixel(tuple(round(x + (0.12 + 0.04 * i) * (y - x)) for x, y in zip(a, b)))) for i in range(10))


def sphere_lengths(e, pointer, view, box, ball):
    print("\n[frame_sphere] the large gizmo is as long as the line")
    ball_in_front(view, ball, box)
    # Normals that point to a side, a long one less, so that it stays in the view.
    seen   = lambda g: dot(ball.direction(g[0], "normal"), view.axes[2])
    choose = lambda cosine: min((g for g in ball.groups if len(g) == 4), key=lambda g: abs(seen(g) - cosine) + abs(dot(ball.direction(g[0], "normal"), view.axes[1])))
    group  = choose(0.6)
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    e.call("set_transform_mode", {"mode": "rotate_normals"})
    side = ball.side()
    rest = ring_gizmo(e, pointer, ball, "vertex", {ball.topology.corner_vertex[group[0]]}, group[0])["rest_radius"]
    off  = lambda a, b: max(abs(x - y) for x, y in zip(a, b))
    for label, length in (("longer", 0.5), ("much longer", 1.5), ("as long as the gizmo at rest is wide", rest / side), ("a little shorter", 0.97 * rest / side), ("a little longer", 1.03 * rest / side), ("short", 0.05 * rest / side)):
        set_vectors(e, length=length)
        group  = choose(0.9 if label == "much longer" else 0.6)
        vertex = ball.topology.corner_vertex[group[0]]
        gizmo  = ring_gizmo(e, pointer, ball, "vertex", {vertex}, group[0])
        name   = f"frame_length_{label.replace(' ', '_')}"
        line   = line_of(pointer, ball, gizmo)
        reach  = math.dist(line["start"], line["tip"])
        want   = max(reach, gizmo["rest_radius"])
        blue   = [on_line(view, view.shot(f"{name}_rest"), line)]
        pointer.move(line["tip_in_window"])
        state  = pointer.state(gizmo_limit=1)
        no_tip = (state["tip"] is None) or state["tip"]["sphere"]
        center = gizmo["center_in_window"]
        steps  = []
        small, large = (view.pixels(1.0) * x / math.dist(view.eye, gizmo["center"]) for x in (gizmo["rest_radius"], want))
        for reach_pixels in (large + 40.0, small - 3.0, small + 5.0, small - 3.0, small + 5.0, large - 4.0, large + 25.0, small - 3.0):
            pointer.move([center[0] + (-1.0 if line["tip_in_window"][0] > center[0] else 1.0) * reach_pixels, center[1]])
            steps.append(pointer.gizmos(ball)[0]["size"])
        pointer.enter(gizmo)
        big    = pointer.gizmos(ball)[0]
        # Beside the line, which the cross at the pointer would cover.
        pointer.move([c - 0.5 * large * (t - c) / math.dist(line["tip_in_window"], center) for c, t in zip(center, line["tip_in_window"])])
        image  = view.shot(f"{name}_large")
        held   = [line_of(pointer, ball, gizmo)]
        blue.append(on_line(view, image, held[0]))
        end    = [c + want * n for c, n in zip(big["center"], big["normal"])]
        check_true(f"{label}: the sphere has the line's length, never less than at rest, the normal's tip at its end",
                   (big["size"] == "large") and (abs(big["radius"] - want) < 1e-5) and (abs(reach - length * side * ball.scale) < 1e-4) and (off(big["tip"]["position"], end) < 1e-5) and ((want > reach) or (off(end, line["tip"]) < 1e-4)),
                   f"radius {big['radius']:.4f}, line {reach:.4f}, at rest {gizmo['rest_radius']:.4f}")
        check_true(f"{label}: the tip of the line is no other handle", no_tip, str(state["tip"])[:200])
        check_true(f"{label}: no flicker on the way in and out", steps == ["rest"] + ["large"] * 5 + ["rest", "large"], str(steps))
        # Both handles, with the camera moved during the drag: the size at rest would follow it.
        camera, radii = view.viewport["camera_path"].split("/")[-1], []
        for kind in ("sphere", "tangent"):
            pointer.move(pointer.away)
            pointer.enter(gizmo)
            grab = gizmo["grab"][kind]
            for step in ((30, 25), (55, 10)):
                if step == (30, 25):
                    e.call("mouse_drag", {"from": grab, "to": [grab[0] + 30, grab[1] + 25], "frames": 4, "hold": True})
                else:
                    pointer.move([grab[0] + step[0], grab[1] + step[1]], (25, -15))
                g    = pointer.gizmos(ball)[0]
                line = line_of(pointer, ball, gizmo)
                radii.append((g["size"] == "large", abs(g["radius"] - want) < 1e-5, abs(math.dist(line["start"], line["tip"]) - reach) < 1e-5, angle(along(line), g["normal"]) < 0.05, angle(g["normal"], gizmo["normal"]) > 0.5))
            if kind == "sphere":
                blue.append(on_line(view, view.shot(f"{name}_drag"), line))
            e.scene_call("set_node_transform", {"node_name": camera, "space": "world", "translation": [a + 0.8 * b for a, b in zip(view.eye, view.axes[2])]})
            radii.append(abs(pointer.gizmos(ball)[0]["radius"] - want) < 1e-5)
            e.scene_call("set_node_transform", {"node_name": camera, "space": "world", "translation": view.eye})
            e.call("key_press", {"key": "escape"})
            pointer.release()
        check_true(f"{label}: in a drag the line follows, and its length and the radius stay", all(x is True or (x is not False and all(x)) for x in radii), str(radii))
        if label != "short":  # hidden under the mark
            check_true(f"{label}: the line is drawn at rest, large and in a drag", min(blue) >= 6, f"{blue} of 10 places")  # a ring can lie over some
    set_vectors(e, length=0.5)
    pointer.move(pointer.away)


def is_ring_drawn(image, pixel, kind):
    """The color of the ring about a kind of vector is at a pixel."""
    channel = {"tangent": 0, "bitangent": 1, "normal": 2}[kind]
    colors  = [image.getpixel((round(pixel[0]) + i, round(pixel[1]) + j)) for i in range(-3, 4) for j in range(-3, 4)]
    return any(c[channel] > max(c[i] for i in range(3) if i != channel) + 60 for c in colors)


def sphere_fills_view(e, pointer, view, box, ball):
    print("\n[frame_sphere] a sphere larger than the view, and the eye inside it")
    ball_in_front(view, ball, box)
    vertex, group  = ball_point(view, ball, 0.85)
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    e.call("set_transform_mode", {"mode": "rotate_normals"})
    v      = view.viewport
    inside = lambda p: (v["x"] + 60 < p[0] < v["x"] + v["width"] - 60) and (v["y"] + 90 < p[1] < v["y"] + v["height"] - 160)
    point  = lambda g: ball.world(ball.positions[ball.topology.corner_vertex[g[0]]])
    facing = lambda g: dot(ball.direction(g[0], "normal"), normalized([a - b for a, b in zip(view.eye, point(g))]))
    groups = [g for g in ball.groups if (len(g) == 4) and (g != group) and (point(g)[1] > 0.75) and inside(view.window_of(point(g))) and (facing(g) > 0.3)]
    groups = [g for g in groups if math.dist(view.window_of(point(g)), view.window_of(point(group))) > 150.0]
    second = groups[0]
    # Toward the eye, so that the rings that cross there are in the view.
    toward = normalized([a - b + 0.25 * c for a, b, c in zip(view.eye, point(group), view.axes[0])])
    e.set_frames(ball.node, corners=group, normal=normalized([dot(column, toward) for column in zip(*ball.matrix)]))
    e.settle()
    other  = ball.topology.corner_vertex[second[0]]
    for label, reach in (("larger than the view", 2.4), ("the eye inside", 6.0)):
        set_vectors(e, length=reach / ball.side())
        gizmo = ring_gizmo(e, pointer, ball, "vertex", {vertex, other}, group[0])
        two   = next(g for g in pointer.gizmos(ball) if g["corner"] != gizmo["corner"])
        pointer.enter(gizmo)
        now   = {g["corner"]: g for g in pointer.gizmos(ball)}
        fill  = view.shot(f"frame_fill_{label.replace(' ', '_')}")
        big   = now[gizmo["corner"]]
        check_true(f"{label}: it fills the view and hides no other gizmo", big["fills_view"] and (big["size"], now[two["corner"]]["size"]) == ("large", "rest") and ((math.dist(view.eye, big["center"]) < big["radius"]) == (label == "the eye inside")), f"{big['size']}, radius {big['radius']:.2f}, {now[two['corner']]['size']}")
        seen  = []
        for g in (two, gizmo, two, gizmo):
            for i in range(1, 5):  # on the way
                a, b = (gizmo, two) if g is two else (two, gizmo)
                pointer.move([x + 0.25 * i * (y - x) for x, y in zip(a["center_in_window"], b["center_in_window"])])
            seen.append({x["corner"]: x["size"] for x in pointer.gizmos(ball)}[g["corner"]])
        check_true(f"{label}: the pointer on the other makes that the large one, and back", seen == ["large"] * 4, str(seen))
        for kind in KINDS:
            grab = big["grab"][kind]
            if grab is None:
                continue
            pointer.move(pointer.away)
            pointer.enter(gizmo)
            pointer.move(grab)
            ring = pointer.ring()
            if not ring and not is_ring_drawn(fill, grab, kind):
                continue  # the content hides it there
            check_true(f"{label}: the ring about the {kind} can be grabbed", bool(ring) and ((ring["corner"], ring["axis"]) == (gizmo["corner"], kind)), str(ring)[:200])
            to   = pointer.turned_pixel(big, kind, 5.0)
            ring = pointer.drag_ring(big, kind, to)
            image = view.shot(f"frame_fill_{label.replace(' ', '_')}_{kind}_drag")
            place = min(ring_places(big, kind, 720), key=lambda x: math.dist(view.window_of(x), grab) if dot([a - b for a, b in zip(x, view.eye)], view.axes[2]) < 0.0 else 1e9)
            sine  = abs(dot(normalized([a - b for a, b in zip(place, view.eye)]), big[kind]))
            # Seen edge on a ring is dragged along its line, where a pixel is no place on the plane.
            turned = bool(ring) and ring["dragged"] and ((abs(ring["angle"] - 5.0) < 1.0) if sine > 0.17 else (abs(ring["angle"]) > 0.5))
            check_true(f"{label}: and turns with the pointer", turned, f"{ring and ring['angle']} of 5 degrees, {grab} to {to}, seen at {math.degrees(math.asin(sine)):.1f} degrees")
            e.call("key_press", {"key": "escape"})
            pointer.release()
        check_true(f"{label}: some ring is in reach", any(big["grab"][kind] for kind in KINDS), str(big["grab"]))
        free = []
        for g in groups[1:]:
            pixel = view.window_of(point(g))
            pointer.move(pointer.away)
            pointer.enter(gizmo)
            pointer.move(pixel)
            state = pointer.state(gizmo_limit=2)
            if not state["ring"]:
                free.append((g, pixel, {x["corner"]: x["size"] for x in state["gizmos"]}[gizmo["corner"]], bool(state["tip"]) and state["tip"]["sphere"]))
        # An eye inside does not point at the sphere.
        is_covered = label != "the eye inside"
        check_true(f"{label}: points inside are {'covered' if is_covered else 'free'}, with the gizmo large", bool(free) and all((x[2] == "large") and (x[3] == is_covered) for x in free), str([x[2:] for x in free]))
        view.click(free[0][1])
        want  = {vertex, other} if is_covered else {ball.topology.corner_vertex[free[0][0][0]]}
        check_true(f"{label}: and a click selects {'nothing' if is_covered else 'one'}", selection_of(e, ball.node)["vertex"] == want, str(selection_of(e, ball.node)["vertex"]))
        select(e, ball.node, "vertex", {vertex, other})
        pointer.enter(gizmo)
        pointer.move([v["x"] - 60, gizmo["center_in_window"][1]])
        check_true(f"{label}: at rest when the pointer leaves the view", sizes(pointer.gizmos(ball))["rest"] == 2, str(sizes(pointer.gizmos(ball))))
    e.undo()
    ball.read()
    set_vectors(e, length=0.5)
    pointer.move(pointer.away)


def sphere_corner_marks(e, pointer, view, box, ball):
    print("\n[frame_sphere] the three colors of the corner marks")
    ball.place([0.0, 910.0, 0.0])
    box.place(view.translation, view.rotation)
    e.call("set_mesh_component_mode", {"mode": "corner"})
    view.positions = e.positions(box.node)
    # The corner marks of a shown face that are in the image: the box, this near, has points outside of it.
    vertex  = box.topology.corner_vertex[view_corner(view, box.topology)]
    marks   = lambda c: view.near_corner(box.topology, c, view.mark_amount(box.topology, c))
    faces   = [[c for c in corners if view.is_clear(marks(c))] for corners, vertices in box.topology.facets if vertex in vertices]
    corners = max(faces, key=len)
    corner  = next(c for c in corners if box.topology.corner_vertex[c] == vertex)
    hover, rest = [c for c in corners if c != corner][:2]
    select(e, box.node, "corner", {corner})
    set_vectors(e, normals=False)
    pointer.move(view.near_corner(box.topology, hover, 0.35))
    image = view.shot("frame_corner_marks")
    kinds = [mark_color(image.getpixel(tuple(int(x) for x in marks(c)))) for c in (rest, corner, hover)]
    check_true("unselected half cyan, selected orange, hovered white", kinds == [UNSELECTED, SELECTED, HOVERED], str(kinds))
    set_vectors(e, normals=True)
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    pointer.move(pointer.away)


def sphere_vector(gizmo):
    """A place on the sphere of a gizmo, between the rings, as the tip of a vector for check_swing(), which reads where it is."""
    return {"corners": gizmo["corners"], "kind": "normal", "start": gizmo["center"], "tip": None, "tip_in_window": gizmo["grab"]["sphere"], "gizmo": gizmo}


def is_blue(color, strength=60):
    return color[2] > max(color[0], color[1]) + strength


def sphere_drags(e, pointer, view, box, ball):
    print("\n[frame_sphere] the sphere")
    ball_in_front(view, ball, box)
    vertex, group = ball_point(view, ball, 0.8)
    second        = ball_point(view, ball, 0.5)[0]
    corner        = view_corner(view, box.topology)
    point         = box.topology.corner_vertex[corner]
    facet         = box.topology.corner_facet[corner]
    front         = [a - 2.6 * b for a, b in zip(view.eye, view.axes[2])]
    back          = [a - 5.0 * b for a, b in zip(view.eye, view.axes[2])]  # its tips are in the view
    away          = [0.0, 910.0, 0.0]
    cases = [
        ("sphere point",         ball, ball.translation, (1.0, 1.0, 1.0),  "vertex", {vertex},         group[0], "rotate_normals", ()),
        ("sphere point, frames", ball, ball.translation, (1.0, 1.0, 1.0),  "vertex", {vertex, second}, group[0], "rotate_frames",  ()),
        ("Shift",                ball, ball.translation, (1.0, 1.0, 1.0),  "vertex", {vertex, second}, group[0], "rotate_normals", ("shift",)),
        ("box point",            box,  front,            (1.0, 1.0, 1.0),  "vertex", {point},          corner,   "rotate_normals", ()),
        ("box point, Move mode", box,  front,            (1.0, 1.0, 1.0),  "vertex", {point},          corner,   "move",           ()),
        ("box corner",           box,  front,            (1.0, 1.0, 1.0),  "corner", {corner},         corner,   "rotate_normals", ()),
        ("scaled",               box,  back,             (0.8, 1.3, 0.6),  "face",   {facet},          corner,   "rotate_normals", ()),
        ("mirrored",             box,  front,            (-1.1, 0.7, 0.9), "corner", None,             None,     "rotate_frames",  ()),
    ]
    for label, mesh, place, scale, mode, elements, grabbed, transform_mode, modifiers in cases:
        for other in (box, ball):
            other.place(place if other is mesh else away, view.rotation, scale if other is mesh else (1.0, 1.0, 1.0))
        e.call("set_mesh_component_mode", {"mode": mode})
        e.call("set_transform_mode", {"mode": transform_mode})
        if elements is None:  # the corner in front is another one on a mirrored node
            select(e, mesh.node, mode, set(mesh.topology.all[mode]))
            pointer.move(pointer.away)
            grabbed  = min((g for g in pointer.gizmos(mesh) if dot(g["normal"], view.axes[2]) > 0.3), key=lambda g: math.dist(g["center_in_window"], view.window_of(place)))["corner"]
            elements = {grabbed}
        gizmo = ring_gizmo(e, pointer, mesh, mode, elements, grabbed)
        off   = [max(abs(p - c - gizmo["radius"] * n) for p, c, n in zip(gizmo["tip"]["position"], gizmo["center"], gizmo["normal"]))]
        pointer.enter(gizmo)
        big   = next(g for g in pointer.gizmos(mesh) if g["corner"] == gizmo["corner"])
        off.append(max(abs(p - c - big["large_radius"] * n) for p, c, n in zip(big["tip"]["position"], big["center"], big["normal"])))
        check_true(f"{label}: the tip is where the normal meets the sphere, small and large, and the sphere can be grabbed", (max(off) < 1e-5) and bool(big["grab"]["sphere"]), f"off by {max(off):.1e}, {big['grab']}")
        named  = set(gizmo["corners"]) if modifiers else mesh.topology.named(mode, elements)
        vector = sphere_vector(big)
        name   = "Rotate Frames" if transform_mode == "rotate_frames" else "Rotate Normals"
        check_swing(e, label, pointer, mesh, vector, (50.0, 35.0), world_turn(mesh, named, vector, transform_mode == "rotate_frames"), named, {mode: elements}, *modifiers, name=name, image=f"sphere_{label.replace(' ', '_').replace(',', '')}")
        pointer.move(pointer.away)

    print("\n[frame_sphere] the silhouette, a normal that points away, snapping, the cross, the rings that cross at the normal")
    box.place(away)
    ball_in_front(view, ball, box)
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    e.call("set_transform_mode", {"mode": "rotate_normals"})
    gizmo  = ring_gizmo(e, pointer, ball, "vertex", {vertex}, group[0])
    vector = sphere_vector(gizmo)
    facing = lambda tip: dot(along(tip), normalized([a - b for a, b in zip(view.eye, tip["tip"])]))
    to_eye = normalized([a - b for a, b in zip(view.eye, gizmo["center"])])
    away   = math.dist(view.eye, gizmo["center"])
    radius = gizmo["large_radius"]
    def angle_off(pixel):
        """Between the ray of a pixel and the center, radians."""
        port  = view.viewport
        unit  = 2.0 * math.tan(0.5 * port["camera_fov_y"]) / port["height"]
        x, y  = (pixel[0] - port["x"] - 0.5 * port["width"]) * unit, (0.5 * port["height"] - pixel[1] + port["y"]) * unit
        ray   = normalized([x * a + y * b - c for a, b, c in zip(*view.axes)])
        return math.acos(-dot(ray, to_eye))
    reached = []
    for far in (260.0, 330.0):
        pointer.enter(gizmo)
        pixel = [round(gizmo["center_in_window"][0] + far), round(gizmo["center_in_window"][1] + 40.0)]
        tip   = pointer.drag(vector["tip_in_window"], pixel)
        size  = pointer.gizmos(ball)[0]["size"]
        edge  = math.asin(radius / away)
        want  = 90.0 - math.degrees(edge) + math.degrees((angle_off(pixel) - edge) * away / radius)
        want  = math.degrees(math.acos(math.cos(math.radians(want))))  # around the back
        reached.append((abs(math.degrees(math.acos(dot(along(tip), to_eye))) - want), want, size, tip["dragged"]))
        pointer.move(vector["tip_in_window"])
        back  = pointer.state()["tip"]["angle"]
        e.call("key_press", {"key": "escape"})
        pointer.release()
        pointer.move(pointer.away)
        check_true("the way back from off the sphere undoes the turn", back < 0.1, f"{back} degrees")
    check_true("a pointer off the sphere turns it on over the far side, a radian for each radius, and it stays large", all((x[0] < 1.0) and (x[1] > 90.0) and (x[2] == "large") and x[3] for x in reached), str(reached))
    check_true("small after a drag that ends outside", sizes(pointer.gizmos(ball))["large"] == 0)

    back   = normalized([-0.8 * z + 0.6 * x for x, z in zip(view.axes[0], view.axes[2])])
    normal = normalized([dot(column, back) for column in zip(*ball.matrix)])
    e.set_frames(ball.node, corners=group, normal=normal)
    e.settle()
    gizmo  = ring_gizmo(e, pointer, ball, "vertex", {vertex}, group[0])
    pointer.enter(gizmo)
    big    = pointer.gizmos(ball)[0]
    pointer.move(big["tip"]["in_window"])
    state  = pointer.state()
    near_side = bool(state["ring"]) or (bool(state["tip"]) and state["tip"]["sphere"] and (facing(state["tip"]) > 0.0))
    check_true("a normal that points away: its tip is behind the sphere, whose near side is under the pointer", near_side, f"{state['tip']} {state['ring']}"[:300])
    vector = sphere_vector(big)
    held   = check_swing(e, "points away", pointer, ball, vector, (-40.0, 25.0), world_turn(ball, set(group), vector), set(group), {"vertex": {vertex}})
    check_true("points away: the grabbed place stays on the near side", bool(held) and (facing(held) > 0.0), "")
    e.undo()

    pointer.move(pointer.away)
    gizmo  = ring_gizmo(e, pointer, ball, "vertex", {vertex}, group[0])
    vector = sphere_vector(gizmo)
    angles = []
    for modifiers in ((), ("ctrl",)):
        pointer.enter(gizmo)
        angles.append(pointer.drag(vector["tip_in_window"], screen_point(vector, (47.0, 21.0)), *modifiers)["angle"])
        e.call("key_press", {"key": "escape"})
        pointer.release()
    away_from = lambda x: abs(x - 5.0 * round(x / 5.0))
    check_true("Ctrl snaps the angle from the start", (away_from(angles[1]) < 0.01) and (away_from(angles[0]) > 0.01) and (abs(angles[1] - angles[0]) <= 7.51), str(angles))
    pointer.enter(gizmo)
    pointer.move(vector["tip_in_window"])
    x, y   = (round(v) for v in vector["tip_in_window"])
    shot   = view.shot("frame_sphere_hovered")
    white  = lambda image: sum(min(image.getpixel((x + i, y + j))) > 200 for i in range(-3, 4) for j in range(-3, 4))
    marked = white(shot)
    pointer.enter(gizmo)
    check_true("a white cross at the place under the pointer", (marked >= 9) and (white(view.shot("frame_sphere_not_hovered")) < marked), f"{marked} white pixels of 49")
    pointer.move(next(g for g in pointer.gizmos(ball))["tip"]["in_window"])
    state  = pointer.state()
    check_true("where the rings cross at the normal a ring is hovered", bool(state["ring"]) and (state["tip"] is None), f"{state['ring']} {state['tip']}"[:300])
    pointer.move(pointer.away)
    ball.place([0.0, 900.0, 0.0])


def sphere_siblings(e, pointer, view, box):
    print("\n[frame_sphere] separate corners of one point: a gizmo each, reached by the tips of their lines")
    box.place(view.translation, view.rotation)
    corner = view_corner(view, box.topology)
    corners = sorted(box.topology.named("vertex", {box.topology.corner_vertex[corner]}))
    e.call("set_mesh_component_mode", {"mode": "corner"})
    e.call("set_transform_mode", {"mode": "rotate_normals"})
    gizmo  = ring_gizmo(e, pointer, box, "corner", set(corners), corners[0])
    radii  = [g["radius"] for g in sorted(pointer.gizmos(box), key=lambda g: g["corner"])]
    view.shot("frame_sphere_corners_rest")
    check_true("around each other at rest", (len(radii) == 3) and all(b > 1.05 * a for a, b in zip(radii, radii[1:])), str(radii))
    pointer.enter(gizmo)
    view.shot("frame_sphere_corners_large")
    now    = {g["corner"]: g["size"] for g in pointer.gizmos(box)}
    check_true("under the pointer the lowest one is large, the others share its sphere", now == {corners[0]: "large", corners[1]: "beside_large", corners[2]: "beside_large"}, str(now))
    for c in corners:
        pointer.enter(gizmo)
        g     = next(g for g in pointer.gizmos(box) if g["corner"] == c)
        pointer.move(g["tip"]["in_window"])
        state = pointer.state(gizmo_limit=10)
        large = [x["corner"] for x in state["gizmos"] if x["size"] == "large"]
        check_true(f"corner {c}: the tip of its line makes it the large one", large == [c], f"{large} {state['tip']}"[:300])
        ring  = pointer.state(gizmo_limit=10)["gizmos"]
        kind  = "normal"
        grab  = next(x for x in ring if x["corner"] == c)["grab"][kind]
        pointer.move(grab)
        ring  = pointer.ring()
        check_true(f"corner {c}: and its ring can be grabbed", bool(ring) and ((ring["corner"], ring["axis"]) == (c, kind)), str(ring)[:200])
    vector = sphere_vector(gizmo)
    pointer.move(pointer.away)  # another one is large
    check_swing(e, "one of three corners, Shift", pointer, box, vector, (30.0, 30.0), world_turn(box, {corners[0]}, vector), {corners[0]}, {"corner": set(corners)}, "shift")
    pointer.move(pointer.away)


def sphere_table(e, pointer, view, box):
    print("\n[frame_sphere] one kind of rings at a time")
    box.place(view.translation, view.rotation)
    corner = view_corner(view, box.topology)
    vertex = box.topology.corner_vertex[corner]
    facet  = box.topology.corner_facet[corner]
    ring   = box.topology.facets[facet][1]
    edge   = tuple(sorted((vertex, ring[(ring.index(vertex) + 1) % 4])))
    one, two, line, face = ("vertex", {vertex}), ("vertex", set(edge)), ("edge", {edge}), ("face", {facet})
    # Rings of the transform gizmo, arrows and boxes, frame gizmos, lines of selected normals without a gizmo. A box edge has two normals at each end.
    cases  = [(mode, *one, False, False, 1, 2) for mode in ("rotate_normals", "rotate_frames")]
    cases += [(mode, *two, False, False, 2, 4) for mode in ("rotate_normals", "rotate_frames")]
    cases += [("rotate_normals", *line, False, False, 4, 0), ("rotate_normals", *face, False, False, 4, 0), ("rotate_frames", *face, False, False, 4, 0)]
    cases += [(mode, *one, False, True, 1, 2) for mode in ("move", "extrude")]
    cases += [("move", *two, True, True, 0, 6), ("move", *line, True, True, 0, 4), ("move", *face, True, True, 0, 4), ("extrude", *face, True, True, 0, 4)]
    set_vectors(e, elements="selected")
    for transform_mode, mode, elements, rings, arrows, gizmos, lines in cases:
        e.call("set_mesh_component_mode", {"mode": mode})
        e.call("set_transform_mode", {"mode": transform_mode})
        select(e, box.node, mode, elements)
        pointer.move(pointer.away)
        state   = pointer.state(vector_limit=1000)
        handles = {h["handle"] for h in e.call("get_transform_handles")["handles"]}
        shown   = (any(h.startswith("Rotate") for h in handles), any(h.startswith("Translate") for h in handles) and any(h.startswith("Scale") for h in handles),
                   state["gizmo_count"], sum(((v["strength"], v["kind"]) == ("selected", "normal")) and not v["has_gizmo"] for v in state["vectors"]))
        check_true(f"{transform_mode}, {mode}, {len(elements)} selected", shown == (rings, arrows, gizmos, lines), f"rings, arrows, gizmos, lines: {shown}")
        if (transform_mode, mode) == ("move", "face"):
            view.shot("frame_sphere_table_face_move")
            box.place([a - 5.0 * b for a, b in zip(view.eye, view.axes[2])], view.rotation)  # whose tips are clear of the handles
            box.read()
            for vector in pointer.vectors(box, kind="normal", strength="selected"):
                if pointer.hover(vector):
                    named = box.topology.named("face", {facet})
                    check_swing(e, "the line of a selected normal in Move mode", pointer, box, vector, (-25.0, -25.0), world_turn(box, named, vector), named, {"face": {facet}})
                    break
            else:
                check_true("the tip of a selected line can be grabbed in Move mode", False)
            box.place(view.translation, view.rotation)
    e.call("set_transform_mode", {"mode": "move"})
    select(e, box.node, "vertex", {vertex})
    set_vectors(e, normals=False)
    pointer.move(pointer.away)
    handles = {h["handle"] for h in e.call("get_transform_handles")["handles"]}
    check_true("one point with the normals off: still no rings, they would turn it about itself", bool(handles) and not any(h.startswith("Rotate") for h in handles), str(sorted(handles)))
    set_vectors(e, normals=True)


def sphere_roots(e, pointer, view, box, ball):
    print("\n[frame_sphere] the root of a tapered line is round")
    ball_in_front(view, ball, box)
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    e.call("set_transform_mode", {"mode": "move"})
    set_vectors(e, elements="all")
    vertex = ball_point(view, ball, 0.7)[0]
    select(e, ball.node, "vertex", {vertex})
    pointer.move(pointer.away)
    image  = view.shot("frame_sphere_whole_view")
    seen   = [v for v in pointer.vectors(ball, kind="normal", strength="other") if dot(along(v), normalized([a - b for a, b in zip(view.eye, v["start"])])) > 0.3]
    seen   = [v for v in seen if v["start"][1] > 0.7]  # above the floor and the objects of the scene
    middle = [[0.5 * (a + b) for a, b in zip(view.window_of(v["start"]), v["tip_in_window"])] for v in seen]
    middle = [m for m in middle if (view.viewport["y"] + 10 < m[1] < view.viewport["y"] + view.viewport["height"] - 120)]
    bluer  = lambda m: max(c[2] - c[0] for c in (image.getpixel((round(m[0]) + dx, round(m[1]) + dy)) for dx in (-1, 0, 1) for dy in (-1, 0, 1)))
    drawn  = sum(bluer(m) > 50 for m in middle)
    check_true("the unselected normals on the near side show, with one point selected", (len(middle) >= 10) and (drawn == len(middle)), f"{drawn} of {len(middle)}")
    e.call("clear_mesh_component_selection")
    for cosine in (0.6, 0.35, 0.2, 0.1):
        vertex, group = ball_point(view, ball, cosine)
        pixel  = view.window_of(ball.world(ball.positions[vertex]))
        inside = view.window_of(ball.world([0.0, 0.0, 0.0]))
        # A point of the outline is not under the pointer at its own pixel.
        pointer.move([p + 3.0 * (c - p) / math.dist(pixel, inside) for p, c in zip(pixel, inside)])
        vector = next(v for v in pointer.vectors(ball, kind="normal", strength="hovered"))
        image  = view.shot(f"frame_sphere_root_{cosine}")
        a, b   = view.window_of(vector["start"]), vector["tip_in_window"]
        axis   = [(y - x) / math.dist(a, b) for x, y in zip(a, b)]
        # The half disc on the side away from the tip; a hovered line is 7 pixels wide there.
        places = [(a[0] - r * (math.cos(t) * axis[0] - math.sin(t) * axis[1]), a[1] - r * (math.cos(t) * axis[1] + math.sin(t) * axis[0])) for r in (1.0, 2.4) for t in (math.radians(x) for x in range(-80, 81, 20))]
        blue   = sum(is_blue(image.getpixel((int(x), int(y))), 100) for x, y in places)
        check_true(f"seen at a cosine of {cosine}: a whole round end over the surface", (set(vector["corners"]) == set(group)) and (blue == len(places)), f"{blue} of {len(places)} places")
    pointer.move(pointer.away)
    set_vectors(e, elements="selected")


def ring_scene(e):
    """The view, the pointer and the meshes of the groups frame_gizmo and frame_sphere, in Rotate Normals."""
    e.scene = e.scene_names()[0]  # the scene the first viewport shows
    in_the_way = [node["id"] for node in e.scene_call("get_scene_nodes")["nodes"] if node["name"] in DEFAULT_SHAPES]
    if in_the_way:
        e.scene_call("delete_nodes", {"ids": in_the_way})
    e.scene_call("create_shape", {"shape": "box", "name": RING_BOX, "steps": [0, 0, 0], "motion_mode": "none"})
    e.scene_call("create_shape", {"shape": "box", "name": RING_BARE, "steps": [0, 0, 0], "motion_mode": "none"})
    e.scene_call("create_shape", {"shape": "uv_sphere", "slice_count": 12, "stack_count": 8, "motion_mode": "none", "name": RING_BALL})
    e.settle()
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "vertex"})
    e.call("set_transform_mode", {"mode": "rotate_normals", "geometry_edit_mode": "fork"})
    weld    = Weld_mesh(e, RING_BALL)
    flat    = weld.view.facet_normals(e.gpu(RING_BALL))
    corners = sorted(weld.view.corner_vertex)
    e.set_frames(RING_BALL, corners=corners, frames=[{"normal": weld.smooth(flat, weld.point_corners[weld.view.corner_vertex[c]])} for c in corners])
    box, ball, bare = Vector_mesh(e, RING_BOX), Vector_mesh(e, RING_BALL), Vector_mesh(e, RING_BARE)
    for mesh, home in ((box, 900.0), (ball, 910.0), (bare, 920.0)):
        mesh.weld = Weld_mesh(e, mesh.node)
        mesh.place([0.0, home, 0.0])
    set_vectors(e, elements="selected", normals=True, tangents=False, bitangents=False, length=0.5)
    view = Corner_view(e, RING_BOX)
    view.translation = [t + 0.15 * up for t, up in zip(view.translation, view.axes[1])]  # its rings are above the Hotbar
    box.place(view.translation, view.rotation)
    pointer = Ring_pointer(e, view)
    click_gesture(e, view)
    return view, pointer, box, ball, bare


def end_ring_scene(e, pointer):
    pointer.move(pointer.away)
    e.call("clear_mesh_component_selection")
    e.call("set_transform_mode", {"mode": "move"})
    e.call("set_mesh_component_mode", {"mode": "object"})
    ids = [e.frames(node, corners=[0])["node_id"] for node in (RING_BOX, RING_BALL, RING_BARE)]
    e.scene_call("delete_nodes", {"ids": ids})  # the other group makes its own
    e.settle()


def run_frame_gizmo(e):
    view, pointer, box, ball, bare = ring_scene(e)
    rings_dragged(e, pointer, view, box, ball)
    rings_drawn(e, pointer, view, box)
    rings_snapped(e, pointer, view, box)
    rings_shared_point(e, pointer, view, box)
    rings_bare(e, pointer, view, bare, box)
    rings_limit(e, pointer, view, ball, box)
    rings_clicks(e, pointer, view, box)
    rings_escape(e, pointer, view, box)
    end_ring_scene(e, pointer)


def run_frame_sphere(e):
    view, pointer, box, ball, _ = ring_scene(e)
    sphere_growth(e, pointer, view, box, ball)
    sphere_lengths(e, pointer, view, box, ball)
    sphere_fills_view(e, pointer, view, box, ball)
    sphere_drags(e, pointer, view, box, ball)
    sphere_siblings(e, pointer, view, box)
    sphere_table(e, pointer, view, box)
    sphere_roots(e, pointer, view, box, ball)
    sphere_corner_marks(e, pointer, view, box, ball)
    end_ring_scene(e, pointer)


def hotbar_rows(e, view):
    """The window x of the middle of the view, and the first and last window row of the Hotbar there."""
    v, x = view.viewport, round(0.5 * view.viewport["width"])
    rows = [v["y"] + y for y in range(round(0.5 * v["height"]), v["height"] - 1, 4) if hover_slot(e, x, y, "rendertarget")]
    return v["x"] + x, min(rows), max(rows)


def hover_slot(e, x, y, name):
    """Whether something of the slot is under a viewport pixel, y from the top."""
    return any(s["valid"] for s in e.call("pick_at", {"x": x, "y": y})["slots"] if s["slot"] == name)


def bring_to(view, box, pixel_of, target):
    """Moves the box across the view until the pixel pixel_of() gives is the target."""
    for _ in range(16):
        pixel = pixel_of()
        if math.dist(pixel, target) < 8.0:
            break
        depth = -dot([a - b for a, b in zip(box.translation, view.eye)], view.axes[2])
        scale = 0.6 * depth / view.pixels(1.0)  # what is nearer than the box moves further
        right, up = (target[0] - pixel[0]) * scale, (pixel[1] - target[1]) * scale
        box.place([a + right * b + up * c for a, b, c in zip(box.translation, view.axes[0], view.axes[1])], view.rotation)
        box.read()


def run_hotbar(e):
    print("\n[hotbar] handles and elements behind the Hotbar")
    view, pointer, box, ball, bare = ring_scene(e)
    e.call("set_mesh_component_mode", {"mode": "face"})
    corner = view_corner(view, box.topology)
    facet  = box.topology.corner_facet[corner]
    pointer.move([v + 0.5 * s for v, s in zip((view.viewport["x"], view.viewport["y"]), (view.viewport["width"], view.viewport["height"]))])
    e.call("wait_frames", {"frames": 5})  # the Hotbar goes to the hovered view
    x, top, bottom = hotbar_rows(e, view)
    target = [x, round(0.5 * (top + bottom))]
    check_true("the Hotbar is found", bottom - top > 20, f"rows {top} to {bottom} at {x}")

    def gizmo_now():
        return ring_gizmo(e, pointer, box, "face", {facet}, corner)

    def press_through(label, pixel):
        """A press on the Hotbar and a drag up from it."""
        start, entries, selected = Frame_state(e, [box.node]), e.undo_entries(), selection_of(e, box.node)["face"]
        e.call("mouse_drag", {"from": pixel, "to": [pixel[0] + 40, pixel[1] - 120], "frames": 4, "hold": True})
        e.call("wait_frames", {"frames": 2})
        dragged = [name for name in ("ring", "tip") if (pointer.state()[name] or {}).get("dragged")]
        pointer.release()
        after = selection_of(e, box.node)["face"]
        check_true(f"{label}: a drag from the Hotbar turns and selects nothing", not dragged and not start.differences(Frame_state(e, [box.node])) and (e.undo_entries() == entries) and (after == selected), f"dragged {dragged}, selected {selected} then {after}, {e.undo_entries()[len(entries):]}")

    bring_to(view, box, lambda: gizmo_now()["grab"]["normal"], target)
    gizmo = gizmo_now()
    pixel = gizmo["grab"]["normal"]
    check_true("a ring is behind the Hotbar", top < pixel[1] < bottom, f"{pixel}, rows {top} to {bottom}")
    view.shot("hotbar_ring")
    ring = pointer.hover_ring(gizmo, "normal")
    check_true("the ring does not take the pointer", ring is None, str(ring)[:200])
    press_through("ring", pixel)

    # Of a face whose normal points down on the screen: the center, which makes the gizmo large, stays in the view.
    box.place(view.translation, view.rotation)
    box.read()
    seen   = [f for f in range(6) if view.facing(box.topology, f) > 0.2]
    facet  = min(seen, key=lambda f: dot(box.direction(box.topology.facets[f][0][0], "normal"), view.axes[1]))
    corner = box.topology.facets[facet][0][0]
    bring_to(view, box, lambda: gizmo_now()["grab"]["sphere"], target)
    place = sphere_vector(gizmo_now())
    pixel = place["tip_in_window"]
    check_true("a place on the sphere is behind the Hotbar", hover_slot(e, pixel[0] - view.viewport["x"], pixel[1] - view.viewport["y"], "rendertarget"), f"{pixel}, center {place['gizmo']['center_in_window']}")
    view.shot("hotbar_sphere")
    pointer.enter(place["gizmo"])
    pointer.move(pixel)
    tip = pointer.state()["tip"]
    check_true("the sphere does not take the pointer", tip is None, str(tip)[:200])
    press_through("sphere", pixel)

    # A drag that began above the Hotbar goes on over it.
    bring_to(view, box, lambda: gizmo_now()["center_in_window"], [x, top - 200])
    gizmo = gizmo_now()
    kind  = next(k for k in KINDS if (gizmo["grab"][k] is not None) and (gizmo["grab"][k][1] < top - 20))
    ring  = pointer.drag_ring(gizmo, kind, target)
    check_true("a drag begun above goes on over the Hotbar", bool(ring) and ring["dragged"] and (abs(ring["angle"]) > 1.0), str(ring)[:200])
    e.call("key_press", {"key": "escape"})
    pointer.move([x, top - 60])
    pointer.release()

    # Another face than the selected one behind the Hotbar.
    set_vectors(e, normals=False)
    hidden = min(range(6), key=lambda f: view.facing(box.topology, f))
    e.call("set_transform_mode", {"mode": "move"})
    bring_to(view, box, lambda: view.window_of(box.translation), target)
    for gesture in ("Click", "Box", "Paint"):
        click_gesture(e, view, gesture)
        select(e, box.node, "face", {hidden})
        press_through(gesture, target)
    click_gesture(e, view)
    tool = e.call("get_input_state")["active_tool"]
    view.click(target)
    check_true("a click on the Hotbar selects nothing behind it", selection_of(e, box.node)["face"] == {hidden}, str(selection_of(e, box.node)["face"]))
    e.call("set_active_tool", {"tool": tool})

    # The transform gizmo of the box in Object mode.
    e.call("set_mesh_component_mode", {"mode": "object"})
    e.scene_call("select_items", {"ids": [box.node_id]})
    bring_to(view, box, lambda: view.window_of(box.translation), [x, top - 200])
    v, center = view.viewport, view.window_of(box.translation)
    def tool_at(pixel):
        return hover_slot(e, pixel[0] - v["x"], pixel[1] - v["y"], "tool")
    offset = next((d for r in range(20, 160, 10) for d in ((0, -r), (r, 0), (-r, 0), (0, r), (r, r), (-r, r), (r, -r), (-r, -r)) if tool_at([center[0] + d[0], center[1] + d[1]])), None)
    check_true("a handle of the transform gizmo is found above the Hotbar", offset is not None)
    if offset is not None:
        bring_to(view, box, lambda: [a + b for a, b in zip(view.window_of(box.translation), offset)], target)
        found = [d for d in range(-12, 13, 4) if tool_at([target[0] + d, target[1]])]
        check_true("behind it no handle takes the pointer", not found, str(found))
    end_ring_scene(e, pointer)


PROPERTIES = "Properties"
ROW_BOX    = "np_box"
ROW_BOX2   = "np_box2"
ROW_BALL   = "np_ball"   # two instances of one brush: a shared Geometry
ROW_TWIN   = "np_ball_twin"
MIXED      = "mixed"


class Rows:
    """The "Selected Elements" rows of the Properties window, driven by the pointer and the keyboard."""

    def __init__(self, e):
        self.e = e

    def items(self):
        self.e.call("wait_frames", {"frames": 2})
        return self.e.call("get_imgui_items", {"window": PROPERTIES, "limit": 3000, "visible_only": False})["items"]

    def item(self, label, items=None):
        return next((i for i in (self.items() if items is None else items) if i.get("display_label") == label), None)

    def values(self):
        """{row: value}: the three numbers of a vector as floats or "mixed", the handedness and the count as text."""
        result = {}
        for item in self.items():
            label = item.get("display_label", "")
            if label.startswith("Corners.") or label.startswith("Problem."):
                row, _, text = label.partition(".")
                result[row] = text
            elif label in ("Normal.x", "Tangent.x"):
                result[label[:-2]] = [x if x == MIXED else float(x) for x in item["value"].split()]
            elif label == "Handedness":
                result[label] = item["value"]
        return result

    def type(self, row, *texts):
        """Types into the components from x on, moving with Tab; None leaves one as it is."""
        item = self.item(f"{row}.x")
        self.e.call("imgui_scroll_to_item", {"window": PROPERTIES, "id": item["id"]})
        self.e.call("imgui_click", {"window": PROPERTIES, "id": item["id"], "modifiers": IMGUI_CTRL})
        for index, text in enumerate(texts):
            if index > 0:
                self.e.call("key_press", {"key": "tab"})
            if text is not None:
                self.e.call("key_press", {"key": "a", "modifiers": IMGUI_CTRL})
                self.e.call("type_text", {"text": text})
        self.e.call("key_press", {"key": "enter"})
        self.e.settle()

    def drag(self, label, pixels):
        """Holds a drag of one component."""
        item = self.item(label)
        self.e.call("imgui_scroll_to_item", {"window": PROPERTIES, "id": item["id"]})
        rect = self.e.call("get_imgui_item_rect", {"window": PROPERTIES, "id": item["id"]})
        rect = rect.get("rect", rect)
        start = [rect["x"] + 0.5 * rect["width"], rect["y"] + 0.5 * rect["height"]]
        self.e.call("mouse_drag", {"from": start, "to": [start[0] + pixels, start[1]], "frames": 4, "hold": True})
        self.e.call("wait_frames", {"frames": 2})

    def release(self):
        self.e.call("mouse_release", {"button": "left"})
        self.e.settle()

    def choose_handedness(self, entry):
        item = self.item("Handedness")
        self.e.call("imgui_scroll_to_item", {"window": PROPERTIES, "id": item["id"]})
        self.e.call("imgui_click", {"window": PROPERTIES, "id": item["id"]})
        self.e.call("wait_frames", {"frames": 2})
        self.e.call("imgui_click", {"label": entry})
        self.e.settle()


def shown_frames(e, node, corners):
    return [(x["normal"], x["tangent"], x["handedness"]) for x in (frame_entries(e.frames(node, corners=corners))[c] for c in corners)]


def stored_frames(e, node, corners):
    """The corners' frames as the Geometry shows them, their GPU bytes checked against them."""
    frames, streams = shown_frames(e, node, corners), e.gpu(node)
    off = max(max(angle(n, gpu_vertex(streams, "normal", c)), angle(t, gpu_vertex(streams, "tangent", c)[:3])) for c, (n, t, _) in zip(corners, frames))
    sign = all(gpu_vertex(streams, "tangent", c)[3] == w for c, (_, _, w) in zip(corners, frames))
    check_true(f"{node}: the GPU vertices hold the Geometry's frames", (off < 0.01) and sign, f"{off:.4f} degrees, handedness {sign}")
    return frames


def near(a, b, tolerance=1e-5):
    return all((x == y) if MIXED in (x, y) else abs(x - y) <= tolerance for x, y in zip(a, b))


def expected_row(vectors):
    return [vectors[0][c] if all(abs(v[c] - vectors[0][c]) <= 1e-5 for v in vectors) else MIXED for c in range(3)]


def replaced(vector, component, value):
    return [value if i == component else x for i, x in enumerate(vector)]


def rows_selection(e, rows, box):
    print("\n[properties] the rows and the selection, equal and mixed values")
    e.call("set_mesh_component_mode", {"mode": "object"})
    check_true("no rows in Object mode", rows.values() == {}, str(rows.values()))
    select(e, ROW_BOX, "face", {0})
    face = sorted(box.named("face", [0]))
    frames = shown_frames(e, ROW_BOX, face)
    shown = rows.values()
    check_true("a face: the count and the four rows", (shown.get("Corners") == "4 of 1 face") and (set(shown) == {"Corners", "Normal", "Tangent", "Handedness"}), str(shown))
    check_true("equal values are shown", near(shown["Normal"], frames[0][0]) and near(shown["Tangent"], expected_row([t for _, t, _ in frames])) and (shown["Handedness"] == f"{int(frames[0][2]):+d}"), f"{shown} {frames[0]}")
    vertex = box.corner_vertex[face[0]]
    pair = [face[0], next(c for c, v in sorted(box.corner_vertex.items()) if (v == vertex) and (c != face[0]))]
    select(e, ROW_BOX, "corner", set(pair))
    frames = shown_frames(e, ROW_BOX, sorted(pair))
    shown = rows.values()
    normals = expected_row([n for n, _, _ in frames])
    check_true("two corners of one point: differing components are mixed", (shown.get("Corners") == "2 of 1 point") and (normals.count(MIXED) == 2) and near(shown["Normal"], normals) and near(shown["Tangent"], expected_row([t for _, t, _ in frames])), f"{shown} {frames}")
    e.call("clear_mesh_component_selection")
    check_true("the rows go with the selection", rows.values() == {}, str(rows.values()))
    select(e, ROW_BOX, "face", {0})
    e.call("set_mesh_component_mode", {"mode": "object"})
    check_true("and with the component mode", rows.values() == {}, str(rows.values()))
    return face, sorted(pair)


def rows_typed(e, rows, box, face, pair):
    print("\n[properties] typed values")
    select(e, ROW_BOX, "face", {0})
    start, entries = Frame_state(e, [ROW_BOX]), e.undo_entries()
    before = shown_frames(e, ROW_BOX, face)
    rows.type("Normal", "1", "2", "2")
    normal = [1.0 / 3.0, 2.0 / 3.0, 2.0 / 3.0]
    after = stored_frames(e, ROW_BOX, face)
    check_true("a typed normal, normalized as a whole, on all four corners", all(near(n, normal) for n, _, _ in after), str(after[0]))
    squared = [normalized([t - dot(old, normal) * n for t, n in zip(old, normal)]) for _, old, _ in before]
    check_true("each corner keeps its tangent, squared", all(near(t, s) for (_, t, _), s in zip(after, squared)), f"{after[0][1]} {squared[0]}")
    shown = rows.values()
    check_true("the row then shows the normalized value", near(shown["Normal"], normal), str(shown))
    check_true("one undo entry, selection kept", (e.undo_entries() == entries + ["Set Normals"]) and (selection_of(e, ROW_BOX)["face"] == {0}), str(e.undo_entries()[len(entries):]))
    committed = Frame_state(e, [ROW_BOX])
    e.undo()
    check_true("undo is exact", not start.differences(Frame_state(e, [ROW_BOX])))
    e.redo()
    check_true("redo is exact", not committed.differences(Frame_state(e, [ROW_BOX])))
    e.undo()

    select(e, ROW_BOX, "corner", set(pair))
    before = shown_frames(e, ROW_BOX, pair)
    rows.type("Normal", None, "0.5")
    after = stored_frames(e, ROW_BOX, pair)
    check_true("one component of a mixed normal: each corner keeps its other two", all(near(n, normalized(replaced(old, 1, 0.5))) for (n, _, _), (old, _, _) in zip(after, before)), f"{after} {before}")
    e.undo()

    # The first corner's own value is an edit too: the others differ from it. Typed as shown and shorter, ended by Enter and by Tab.
    component = rows.values()["Normal"].index(MIXED)
    own       = before[0][0][component]
    entries   = e.undo_entries()
    for text in (f"{own:.3f}", f"{own:.0f}"):
        for ending in ("Enter", "Tab"):
            select(e, ROW_BOX, "corner", set(pair))
            rows.type("Normal", *([None] * component + [text] + ([None] if ending == "Tab" else [])))
            after = stored_frames(e, ROW_BOX, pair)
            want  = [normalized(replaced(old, component, own)) for old, _, _ in before]
            check_true(f"the first corner's value, typed as {text} and {ending}, reaches every corner", all(near(n, w) for (n, _, _), w in zip(after, want)) and (e.undo_entries() == entries + ["Set Normals"]), f"{after} {want} {e.undo_entries()[len(entries):]}")
            if e.undo_entries() != entries:
                e.undo()
    select(e, ROW_BOX, "corner", set(pair))
    rows.type("Normal", *([None] * (component + 1)))
    check_true("Enter without typing leaves a mixed component", (e.undo_entries() == entries) and (rows.values()["Normal"][component] == MIXED) and ("Problem" not in rows.values()), f"{rows.values()} {e.undo_entries()[len(entries):]}")

    select(e, ROW_BOX, "face", {0})
    before = shown_frames(e, ROW_BOX, face)
    entries = e.undo_entries()
    rows.type("Tangent", "1", "1", "1")
    after = stored_frames(e, ROW_BOX, face)
    n = before[0][0]
    squared = normalized([1.0 - sum(n) * x for x in n])
    check_true("a typed tangent is squared to the normal", all(near(t, squared) and near(m, n) for m, t, _ in after), f"{after[0]} {squared}")
    check_true("one undo entry", e.undo_entries() == entries + ["Set Tangents"], str(e.undo_entries()[len(entries):]))
    e.undo()

    wanted = -before[0][2]
    rows.choose_handedness(f"{int(wanted):+d}")
    after = stored_frames(e, ROW_BOX, face)
    element = e.scene_call("get_mesh_attribute_values", {"node_name": ROW_BOX, "domain": "corner", "indices": [face[0]]})["elements"][0]
    bitangent = element["attributes"]["corner_bitangent"]["value"]
    check_true("handedness flips the bitangent", all(w == wanted for _, _, w in after) and near(bitangent, [wanted * x for x in cross(after[0][0], after[0][1])]), f"{after[0]} {bitangent}")
    check_true("one undo entry", e.undo_entries() == entries + ["Set Handedness"], str(e.undo_entries()[len(entries):]))
    rows.choose_handedness(f"{int(wanted):+d}")
    check_true("the value every corner has adds nothing", e.undo_entries() == entries + ["Set Handedness"], str(e.undo_entries()[len(entries):]))
    e.undo()
    check_true("undo is exact", not start.differences(Frame_state(e, [ROW_BOX])))


def rows_refused(e, rows):
    print("\n[properties] refused input")
    select(e, ROW_BOX, "face", {0})
    start, entries = Frame_state(e, [ROW_BOX]), e.undo_entries()
    normal = rows.values()["Normal"]
    along = [f"{x:.6f}" for x in normal]
    for label, row, texts in (("a zero normal", "Normal", ("0", "0", "0")), ("a non-finite normal", "Normal", ("1e39",)), ("a tangent along the normal", "Tangent", along)):
        rows.type(row, *texts)
        shown = rows.values()
        check_true(f"{label} is refused, said so, and changes nothing", ("Refused" in shown.get("Problem", "")) and not start.differences(Frame_state(e, [ROW_BOX])) and (e.undo_entries() == entries), f"{shown} {e.undo_entries()[len(entries):]}")
    select(e, ROW_BOX, "face", {1})
    check_true("the problem goes with the selection", "Problem" not in rows.values(), str(rows.values()))


def rows_drag(e, rows, view, box, corner):
    print("\n[properties] a held drag")
    select(e, ROW_BOX, "corner", {corner})
    marks = lambda name: shown_marks(e, view, box, f"rows_marks_{name}", None)
    start, entries = Frame_state(e, [ROW_BOX]), e.undo_entries()
    view.leave()
    before = marks("before")
    rows.drag("Normal.x", 40)
    during = marks("held")
    held = Frame_state(e, [ROW_BOX])
    live = rows.values()
    changed = changed_by_copy(start.gpu[ROW_BOX], held.gpu[ROW_BOX])
    check_true("held: the fill and the solid wireframe copy show it", set(changed) == {"vertex", "expanded_vertex"}, str(changed))
    check_true("held: no undo entry yet", e.undo_entries() == entries)
    rows.release()
    committed = Frame_state(e, [ROW_BOX])
    check_true("held equals committed", not held.differences(committed), str(held.differences(committed)))
    check_true("no marks while the value is dragged, back after the release", all(before.values()) and not any(during.values()) and (marks("release") == before), f"{before} {during}")
    after = stored_frames(e, ROW_BOX, [corner])
    check_true("one undo entry, the row normalized", (e.undo_entries() == entries + ["Set Normals"]) and near(rows.values()["Normal"], after[0][0]), f"{e.undo_entries()[len(entries):]} {live} {after[0]}")
    e.undo()
    check_true("undo is exact", not start.differences(Frame_state(e, [ROW_BOX])))
    rows.drag("Normal.x", 40)
    e.call("key_press", {"key": "escape"})
    e.call("wait_frames", {"frames": 2})
    check_true("Escape takes the held drag back", not start.differences(Frame_state(e, [ROW_BOX])))
    rows.release()
    check_true("and adds nothing, selection kept", not start.differences(Frame_state(e, [ROW_BOX])) and (e.undo_entries() == entries) and (selection_of(e, ROW_BOX)["corner"] == {corner}), str(e.undo_entries()[len(entries):]))


def rows_meshes(e, rows, box):
    print("\n[properties] two meshes")
    select(e, ROW_BOX, "face", {0})
    select(e, ROW_BOX2, "face", {0}, extend=True)
    nodes, face = [ROW_BOX, ROW_BOX2], sorted(box.named("face", [0]))
    start, entries = Frame_state(e, nodes), e.undo_entries()
    shown = rows.values()
    check_true("both are counted", shown.get("Corners") == "8 of 2 faces in 2 meshes", str(shown))
    rows.type("Normal", "0", "0", "1")
    frames = stored_frames(e, ROW_BOX, face) + stored_frames(e, ROW_BOX2, face)
    check_true("both take the normal, one undo entry", all(near(n, [0.0, 0.0, 1.0]) for n, _, _ in frames) and (e.undo_entries() == entries + ["Set Normals"]), f"{frames[0]} {e.undo_entries()[len(entries):]}")
    e.undo()
    check_true("one undo restores both", not start.differences(Frame_state(e, nodes)))


def rows_mixed_items(e, rows):
    print("\n[properties] the first item's own value typed into a mixed row of several items")
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})
    ids = {node: e.frames(node, corners=[0])["node_id"] for node in (ROW_BOX, ROW_BOX2)}
    for item, position in zip(ids.values(), ([1.0, 900.0, 3.0], [5.0, 901.0, 4.0])):
        e.scene_call("set_node_transform", {"node_id": item, "translation": position})
    e.scene_call("select_items", {"ids": list(ids.values())})

    def positions():
        nodes = {n["id"]: n.get("position") for n in e.scene_call("get_scene_nodes")["nodes"]}
        return [nodes[i] for i in ids.values()]

    def type_into(label, text, *keys):
        item = rows.item(label)
        e.call("imgui_scroll_to_item", {"window": PROPERTIES, "id": item["id"]})
        e.call("imgui_click", {"window": PROPERTIES, "id": item["id"], "modifiers": IMGUI_CTRL})
        e.call("key_press", {"key": "a", "modifiers": IMGUI_CTRL})
        e.call("type_text", {"text": text})
        for key in keys:
            e.call("key_press", {"key": key})
        e.settle()

    if rows.item("* Translation.x") is None:
        header = rows.item("Local Transform")
        e.call("imgui_scroll_to_item", {"window": PROPERTIES, "id": header["id"]})
        e.call("imgui_click", {"window": PROPERTIES, "id": header["id"]})
    start, entries = positions(), e.undo_entries()
    # Which box the row takes as the first is not known here: either value has to reach both.
    for x in (start[0][0], start[1][0]):
        for keys in (("enter",), ("tab", "enter")):
            type_into("* Translation.x", f"{x:g}", *keys)
            after = positions()
            check_true(f"vector {x:g}, {' '.join(keys)}: both items take it, the other components stay", after == [[x] + p[1:] for p in start], f"{start} then {after}")
            check_true("one undo entry", len(e.undo_entries()) == len(entries) + 1, str(e.undo_entries()[len(entries):]))
            e.undo()
            check_true("undo is exact", (positions() == start) and (e.undo_entries() == entries), str(positions()))
        type_into("* Translation.x", f"{x:g}", "escape")
        check_true("Escape changes nothing", (positions() == start) and (e.undo_entries() == entries), f"{positions()} {e.undo_entries()[len(entries):]}")

    lights = [n["id"] for n in e.scene_call("get_scene_nodes")["nodes"] if n["name"].startswith("Directional light")][:2]
    def intensities():
        return [next(p["value"] for p in e.call("get_item_properties", {"item_id": i})["properties"] if p["name"] == "intensity") for i in lights]
    e.scene_call("select_items", {"ids": lights})
    type_into("Intensity", "3", "enter")
    e.call("set_item_property", {"item_id": lights[1], "property": "intensity", "value": 7.0})
    e.settle()
    before, entries = intensities(), e.undo_entries()
    e.scene_call("select_items", {"ids": lights})
    for value in before:  # which light is the first is not known here: either value has to reach both
        type_into("* Intensity" if rows.item("* Intensity") else "Intensity", f"{float(value):g}", "enter")
        check_true(f"scalar {value}: both lights take it, one undo entry", (intensities() == [value, value]) and (len(e.undo_entries()) == len(entries) + 1), f"{before} then {intensities()}, {e.undo_entries()[len(entries):]}")
        e.undo()
    e.scene_call("select_items", {"ids": []})


def rows_fork(e, rows):
    print("\n[properties] a brush instance in Fork mode")
    e.call("clear_mesh_component_selection")
    select(e, ROW_BALL, "face", {14})
    nodes = [ROW_BALL, ROW_TWIN]
    start, entries = Frame_state(e, nodes), e.undo_entries()
    rows.type("Normal", "0", "0", "1")
    corners = sorted(selection_of(e, ROW_BALL)["named"])
    frames = stored_frames(e, ROW_BALL, corners)
    check_true("the instance takes the normal, its twin keeps its bytes", all(near(n, [0.0, 0.0, 1.0]) for n, _, _ in frames) and not changed_by_copy(start.gpu[ROW_TWIN], e.gpu_copies(ROW_TWIN)), str(frames[0]))
    check_true("one undo entry", e.undo_entries() == entries + ["Set Normals"], str(e.undo_entries()[len(entries):]))
    e.undo()
    check_true("undo is exact", not start.differences(Frame_state(e, nodes)))


def run_properties(e):
    e.scene = e.scene_names()[0]
    for name, x in ((ROW_BOX, 0.0), (ROW_BOX2, 5.0)):
        e.scene_call("create_shape", {"shape": "box", "name": name, "steps": [0, 0, 0], "motion_mode": "none", "position": [x, 900.0, 0.0]})
    e.scene_call("create_shape", {"shape": "uv_sphere", "slice_count": 12, "stack_count": 8, "motion_mode": "none", "name": ROW_BALL, "add_brush": True, "position": [10.0, 900.0, 0.0]})
    e.settle()
    e.scene_call("place_brush", {"brush_name": ROW_BALL, "name": ROW_TWIN, "position": [15.0, 900.0, 0.0], "motion_mode": "none"})
    e.settle()
    e.call("clear_mesh_component_selection")
    e.scene_call("select_items", {"ids": []})
    e.call("set_transform_mode", {"mode": "move", "geometry_edit_mode": "fork"})
    e.call("set_window_visibility", {"title": PROPERTIES, "visible": True, "focus": True})
    rows, box = Rows(e), Topology(e, ROW_BOX)
    face, pair = rows_selection(e, rows, box)
    rows_typed(e, rows, box, face, pair)
    rows_refused(e, rows)
    view = Corner_view(e, ROW_BOX)  # in sight, for the marks
    rows_drag(e, rows, view, box, pair[0])
    e.scene_call("set_node_transform", {"node_name": ROW_BOX, "translation": [0.0, 900.0, 0.0], "rotation_xyzw": [0.0, 0.0, 0.0, 1.0]})
    rows_meshes(e, rows, box)
    rows_fork(e, rows)
    rows_mixed_items(e, rows)
    select(e, ROW_BOX, "face", {0})
    path = os.path.join(OUTPUT, "selected_elements.png")
    e.call("wait_frames", {"frames": 3})
    e.call("capture_screenshot", {"path": os.path.abspath(path)})
    print(f"rows image: {os.path.abspath(path)}")
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})


NK_BOX    = "nk_box"     # 2 x 1 x 0.5, so its faces differ in area
NK_BALL   = "nk_ball"    # point_normals until a command edits it
NK_SLANT  = "nk_slant"   # rotated, scaled unevenly
NK_MIRROR = "nk_mirror"  # mirrored
NK_BARE   = "nk_bare"    # without texture coordinates
NK_BRUSH  = "nk_brush"   # with a second instance, turned differently
NK_TWIN   = "nk_brush_twin"

# translation, rotation_xyzw, scale
NK_POSES = {
    NK_BOX:    ([0.0, 0.0, 0.0],  quaternion(normalized([1.0, 2.0, 0.5]), 35.0), [1.0, 1.0, 1.0]),
    NK_BALL:   ([4.0, 0.0, 0.0],  quaternion(normalized([0.0, 1.0, 1.0]), 70.0), [1.0, 1.0, 1.0]),
    NK_SLANT:  ([8.0, 0.0, 0.0],  quaternion(normalized([2.0, 1.0, 1.0]), 50.0), [1.0, 0.5, 1.6]),
    NK_MIRROR: ([12.0, 0.0, 0.0], quaternion(normalized([0.0, 0.0, 1.0]), 25.0), [-1.0, 0.7, 1.3]),
    NK_BARE:   ([16.0, 0.0, 0.0], [0.0, 0.0, 0.0, 1.0],                          [1.0, 1.0, 1.0]),
}


def conjugate(q):
    return [-q[0], -q[1], -q[2], q[3]]


def vector_to_world(node, v):
    _, q, s = NK_POSES[node]
    return rotated(q, [a * b for a, b in zip(v, s)])


def normal_to_world(node, n):
    _, q, s = NK_POSES[node]
    return normalized(rotated(q, [a / b for a, b in zip(n, s)]))


def normal_to_node(node, n):
    _, q, s = NK_POSES[node]
    return normalized([a * b for a, b in zip(rotated(conjugate(q), n), s)])


def vector_to_node(node, v):
    _, q, s = NK_POSES[node]
    return normalized([a / b for a, b in zip(rotated(conjugate(q), v), s)])


def total(vectors):
    return [sum(v[axis] for v in vectors) for axis in range(3)]


def square(tangent, normal):
    return normalized([t - dot(tangent, normal) * n for t, n in zip(tangent, normal)])


def with_normal(frame, normal):
    """A normal edit: the tangent is made square to the new normal, the handedness stays."""
    normal = normalized(normal)
    return (normal, square(frame[1], normal), frame[2])


def same_frame(a, b):
    return (angle(a[0], b[0]) < 0.05) and (angle(a[1], b[1]) < 0.05) and (a[2] == b[2])


class Command_mesh:
    """A node's topology and face normals from its positions."""

    def __init__(self, e, node):
        self.e, self.node, self.topology = e, node, Topology(e, node)
        positions = e.positions(node)
        self.area, self.point_corners = [], {}
        for corners, vertices in self.topology.facets:
            ring = [positions[v] for v in vertices]
            self.area.append(total([cross(a, b) for a, b in zip(ring, ring[1:] + ring[:1])]))
        self.flat = [normalized(a) for a in self.area]
        for corner, vertex in sorted(self.topology.corner_vertex.items()):
            self.point_corners.setdefault(vertex, []).append(corner)
        self.positions = positions

    def frames(self):
        return {x["corner"]: (x["normal"], x["tangent"], x["handedness"]) for x in self.e.all_frames(self.node)["corners"]}

    def flat_of(self, corner):
        return self.flat[self.topology.corner_facet[corner]]

    def smooth_of(self, corner):
        return normalized(total([self.flat_of(c) for c in self.point_corners[self.topology.corner_vertex[corner]]]))

    def by_angle_of(self, corner, degrees):
        """The normal of the faces of the corner's point joined across edges at the point that meet at less than the angle."""
        topology, vertex = self.topology, self.topology.corner_vertex[corner]
        group = {corner}
        while True:
            edges = set().union(*(topology.corner_edges[c] for c in group))
            more = {
                other for other in self.point_corners[vertex]
                if (other not in group) and any(
                    (edge in edges) and (angle(self.flat_of(other), self.flat_of(c)) < degrees)
                    for c in group for edge in topology.corner_edges[other] & topology.corner_edges[c]
                )
            }
            if not more:
                return normalized(total([self.flat_of(c) for c in group]))
            group |= more


def run_command(e, label, tool, name, expected, args=None, act=None, changed_meshes=None):
    """expected: {mesh: {corner: frame}} of the corners the command may change; every other corner keeps its frame."""
    before     = {m: m.frames() for m in expected}
    attributes = {m: e.attributes(m.node) for m in expected}
    gpu        = {m: e.gpu(m.node) for m in expected}
    entries    = e.undo_entries()
    reply = act() if act else e.call(tool, args or {})
    e.settle()
    changed = {m: [c for c, f in expected[m].items() if not same_frame(f, before[m][c])] for m in expected}
    count   = sum(len(c) for c in changed.values())
    if not act:
        meshes = sum(bool(c) for c in changed.values()) if changed_meshes is None else changed_meshes
        check_true(f"{label}: queued for the corners that change", reply["queued"] and (reply["changed_corners"] == count) and (reply["changed_meshes"] == meshes), f"{reply}, expected {count} on {meshes}")
    after = {m: m.frames() for m in expected}
    wrong = [(m.node, c) for m in expected for c in after[m] if not same_frame(after[m][c], expected[m].get(c, before[m][c]))]
    check_true(f"{label}: the frames of every corner", (not wrong) and (count > 0), f"{count} change, wrong: {wrong[:4]}")
    check_true(f"{label}: one undo entry", (len(e.undo_entries()) == len(entries) + 1) and (name in e.undo_entries()[-1]), str(e.undo_entries()[len(entries):]))
    after_attributes = {m: e.attributes(m.node) for m in expected}
    after_gpu        = {m: e.gpu(m.node) for m in expected}
    e.undo()
    check_true(f"{label}: undo exact", all((e.attributes(m.node) == attributes[m]) and (gpu_bytes(e.gpu(m.node)) == gpu_bytes(gpu[m])) for m in expected))
    e.redo()
    check_true(f"{label}: redo exact", all((e.attributes(m.node) == after_attributes[m]) and (gpu_bytes(e.gpu(m.node)) == gpu_bytes(after_gpu[m])) for m in expected))


def unchanged_command(e, label, tool, args=None, text="nothing to change"):
    entries = e.undo_entries()
    reply = e.call(tool, args or {})
    e.settle()
    check_true(f"{label}: nothing to change queues nothing", (not reply["queued"]) and (text in reply["reason"]) and (e.undo_entries() == entries), str(reply))


def refused_command(e, label, tool, text, args=None):
    entries = e.undo_entries()
    check_refused(label, lambda: e.call(tool, args or {}), text)
    e.settle()
    check_true(f"refused: {label}: no undo entry", e.undo_entries() == entries)


def normals_of(mesh, corners, normal_of):
    frames = mesh.frames()
    return {c: with_normal(frames[c], normal_of(c)) for c in corners}


def commands_reset(e, box, ball):
    print("\n[commands] Reset: smooth, flat, by angle")
    every = box.topology.all["corner"]
    select(e, NK_BOX, "vertex", box.topology.all["vertex"])
    unchanged_command(e, "flat on a hard edged box", "reset_mesh_normals_flat")
    unchanged_command(e, "by 30 degrees on a box", "reset_mesh_normals_by_angle")

    point = box.point_corners[0]
    select(e, NK_BOX, "corner", {point[0]})
    run_command(e, "smooth, one corner", "reset_mesh_normals_smooth", "Reset Normals Smooth", {box: normals_of(box, [point[0]], box.smooth_of)})
    run_command(e, "flat, one corner", "reset_mesh_normals_flat", "Reset Normals Flat", {box: normals_of(box, [point[0]], box.flat_of)})
    select(e, NK_BOX, "vertex", box.topology.all["vertex"])
    run_command(e, "by 100 degrees, a box", "reset_mesh_normals_by_angle", "Reset Normals By Angle", {box: normals_of(box, every, box.smooth_of)}, args={"angle": 100.0})
    run_command(e, "by the default angle, a welded box", "reset_mesh_normals_by_angle", "Reset Normals By Angle", {box: normals_of(box, every, box.flat_of)})
    refused_command(e, "an angle of 200", "reset_mesh_normals_by_angle", "[0, 180]", {"angle": 200.0})

    check_true("the sphere shows point normals", e.all_frames(NK_BALL)["normal_style"] == "point_normals")
    select(e, NK_BALL, "vertex", ball.topology.all["vertex"])
    all_corners = ball.topology.all["corner"]
    degrees = 26.0  # joins across the rings of the sphere, not across its slices at the equator
    expected = normals_of(ball, all_corners, lambda c: ball.by_angle_of(c, degrees))
    groups = {len({tuple(round(x, 4) for x in expected[c][0]) for c in corners}) for corners in ball.point_corners.values()}
    check_true("this angle splits some points and not others", (1 in groups) and (max(groups) > 1), str(sorted(groups)))
    run_command(e, "by 26 degrees, a sphere", "reset_mesh_normals_by_angle", "Reset Normals By Angle", {ball: expected}, args={"angle": degrees})
    run_command(e, "flat, a sphere", "reset_mesh_normals_flat", "Reset Normals Flat", {ball: normals_of(ball, all_corners, ball.flat_of)})
    run_command(e, "smooth, a faceted sphere", "reset_mesh_normals_smooth", "Reset Normals Smooth", {ball: normals_of(ball, all_corners, ball.smooth_of)})
    unchanged_command(e, "smooth on a smooth sphere", "reset_mesh_normals_smooth")


def commands_flatten(e, box, ball):
    print("\n[commands] Flatten: two meshes")
    large = max(range(len(box.area)), key=lambda f: math.dist(box.area[f], [0.0, 0.0, 0.0]))
    other = next(f for f in range(len(box.area)) if (abs(dot(box.flat[f], box.flat[large])) < 0.5))
    faces = {box: {large, other}, ball: {0, 1}}
    select(e, NK_BOX, "face", faces[box])
    select(e, NK_BALL, "face", faces[ball], extend=True)
    expected = {}
    for mesh, facets in faces.items():
        normal = total([mesh.area[f] for f in facets])
        expected[mesh] = normals_of(mesh, mesh.topology.named("face", facets), lambda _: normal)
    check_true("the average is weighted by area", angle(total([box.area[f] for f in faces[box]]), total([box.flat[f] for f in faces[box]])) > 5.0)
    run_command(e, "two meshes", "flatten_mesh_normals", "Flatten Normals", expected)
    unchanged_command(e, "flatten again", "flatten_mesh_normals")
    e.undo()


def commands_align(e, box, slant):
    print("\n[commands] Align: one normal in the world, over two turned nodes")
    picked = {box: box.point_corners[0][:2], slant: [slant.point_corners[1][0]]}
    select(e, NK_BOX, "corner", set(picked[box]))
    select(e, NK_SLANT, "corner", set(picked[slant]), extend=True)
    world = normalized(total([normal_to_world(m.node, m.frames()[c][0]) for m, corners in picked.items() for c in corners]))
    expected = {m: normals_of(m, corners, lambda _: normal_to_node(m.node, world)) for m, corners in picked.items()}
    run_command(e, "two meshes", "align_mesh_normals", "Align Normals", expected)
    unchanged_command(e, "align again", "align_mesh_normals")
    e.undo()


def commands_copy_paste(e, box, slant, mirror):
    print("\n[commands] Copy and Paste")
    source = box.point_corners[0]  # three faces: three different frames
    select(e, NK_BOX, "corner", set(source))
    frames = box.frames()
    normal  = normalized(total([normal_to_world(NK_BOX, frames[c][0]) for c in source]))
    tangent = square(total([normalized(vector_to_world(NK_BOX, frames[c][1])) for c in source]), normal)
    handedness = 1.0 if sum(frames[c][2] for c in source) >= 0 else -1.0
    entries, attributes = e.undo_entries(), e.attributes(NK_BOX)
    reply = e.call("copy_mesh_frame")
    e.settle()
    check_true("copy changes nothing", reply["copied"] and (e.undo_entries() == entries) and (e.attributes(NK_BOX) == attributes), str(reply))

    target = slant.point_corners[2]
    select(e, NK_SLANT, "corner", set(target))
    local_normal = normal_to_node(NK_SLANT, normal)
    before = slant.frames()
    run_command(e, "paste normal on a turned, unevenly scaled node", "paste_mesh_normal", "Paste Normal", {slant: {c: with_normal(before[c], local_normal) for c in target}})
    pasted = (local_normal, square(vector_to_node(NK_SLANT, tangent), local_normal), handedness)
    run_command(e, "paste frame on it", "paste_mesh_frame", "Paste Frame", {slant: {c: pasted for c in target}})
    check_true("the pasted frame shows the copied normal in the world", angle(normal_to_world(NK_SLANT, slant.frames()[target[0]][0]), normal) < 0.05)
    unchanged_command(e, "paste frame again", "paste_mesh_frame")
    unchanged_command(e, "paste normal again", "paste_mesh_normal")
    e.undo()
    e.undo()

    print("\n[commands] a mirrored frame")
    corner = box.point_corners[3][0]
    frame = box.frames()[corner]
    e.set_frames(NK_BOX, corners=[corner], normal=frame[0], tangent=frame[1], handedness=-1)
    select(e, NK_BOX, "corner", {corner})
    e.call("copy_mesh_frame")
    # The clipboard holds values: the source can change afterwards.
    e.set_frames(NK_BOX, corners=[corner], normal=[0.0, 1.0, 0.0], tangent=[1.0, 0.0, 0.0], handedness=1)
    target = mirror.point_corners[0]
    select(e, NK_MIRROR, "vertex", {0})
    local_normal = normal_to_node(NK_MIRROR, normal_to_world(NK_BOX, frame[0]))
    pasted = (local_normal, square(vector_to_node(NK_MIRROR, normalized(vector_to_world(NK_BOX, frame[1]))), local_normal), -1.0)
    run_command(e, "paste a handedness -1 frame on a mirrored node", "paste_mesh_frame", "Paste Frame", {mirror: {c: pasted for c in target}})
    for _ in range(3):
        e.undo()


def commands_flip(e, box):
    print("\n[commands] Flip Handedness, the Operations window's button")
    corners = box.point_corners[1]
    select(e, NK_BOX, "corner", set(corners))
    frames = box.frames()
    flipped = {box: {c: (frames[c][0], frames[c][1], -frames[c][2]) for c in corners}}
    run_command(e, "flip", "flip_mesh_handedness", "Flip Handedness", flipped)
    e.undo()

    def click():
        e.call("set_window_visibility", {"title": "Operations", "visible": True, "focus": True})
        e.call("wait_frames", {"frames": 3})
        e.call("imgui_scroll_to_item", {"window": "Operations", "label": "Flip Handedness"})
        e.call("wait_frames", {"frames": 2})
        e.call("imgui_click", {"window": "Operations", "label": "Flip Handedness"})
        e.call("wait_frames", {"frames": 2})

    run_command(e, "the button", None, "Flip Handedness", flipped, act=click)
    e.undo()


def commands_regenerate(e, box, bare):
    print("\n[commands] Regenerate Tangents")
    facet = 0
    corners, vertices = box.topology.facets[facet]
    values = e.scene_call("get_mesh_attribute_values", {"node_name": NK_BOX, "domain": "corner", "indices": corners, "attributes": ["corner_texcoord_0"]})["elements"]
    uv = [x["attributes"]["corner_texcoord_0"]["value"] for x in values]
    p = [box.positions[v] for v in vertices]
    e1, e2 = [[a - b for a, b in zip(p[i], p[0])] for i in (1, 2)]
    d1, d2 = [(uv[i][0] - uv[0][0], -(uv[i][1] - uv[0][1])) for i in (1, 2)]
    det = d1[0] * d2[1] - d1[1] * d2[0]
    along_u = [(a * d2[1] - b * d1[1]) / det for a, b in zip(e1, e2)]
    along_v = [(b * d1[0] - a * d2[0]) / det for a, b in zip(e1, e2)]

    # A tilted normal and a tangent that has nothing to do with the texture coordinates.
    edited = corners[:2]
    normal = normalized([a + 0.3 * b for a, b in zip(box.flat[facet], normalized(along_v))])
    skew = square([a + b for a, b in zip(normalized(along_u), normalized(along_v))], normal)
    e.set_frames(NK_BOX, corners=edited, normal=normal, tangent=skew, handedness=1)
    tangent = square(along_u, normal)
    handedness = 1.0 if dot(cross(normal, tangent), along_v) > 0 else -1.0
    select(e, NK_BOX, "corner", set(edited))
    run_command(e, "from the texture coordinates and the normals", "regenerate_mesh_tangents", "Regenerate Tangents", {box: {c: (normal, tangent, handedness) for c in edited}})
    unchanged_command(e, "regenerate again", "regenerate_mesh_tangents")
    e.undo()
    e.undo()

    every = sorted(bare.topology.all["corner"])
    e.scene_call("set_mesh_attribute_values", {"node_name": NK_BARE, "attribute": "corner_texcoord_0", "elements": every, "clear": True})
    e.scene_call("set_mesh_attribute_values", {"node_name": NK_BARE, "attribute": "vertex_texcoord_0", "elements": sorted(bare.topology.all["vertex"]), "clear": True})
    e.settle()
    select(e, NK_BOX, "corner", set(edited))
    select(e, NK_BARE, "corner", {0}, extend=True)
    attributes = e.attributes(NK_BOX)
    refused_command(e, "a mesh without texture coordinates", "regenerate_mesh_tangents", "no texture coordinates")
    check_true("and the other mesh is untouched", e.attributes(NK_BOX) == attributes)


def commands_shared(e):
    print("\n[commands] a shared Geometry: Fork and Shared")
    mesh, twin = Command_mesh(e, NK_BRUSH), Command_mesh(e, NK_TWIN)
    face = mesh.topology.facets[0][0]
    try:
        for edit_mode in ("fork", "shared"):
            e.call("set_transform_mode", {"geometry_edit_mode": edit_mode})
            select(e, NK_BRUSH, "face", {0})
            frames, start = mesh.frames(), {n: e.gpu(n) for n in (NK_BRUSH, NK_TWIN)}
            run_command(e, edit_mode, "reset_mesh_normals_by_angle", "Reset Normals By Angle", {mesh: {c: with_normal(frames[c], mesh.smooth_of(c)) for c in face}}, args={"angle": 100.0})
            if edit_mode == "fork":
                check_true("fork: the twin keeps its bytes", gpu_bytes(e.gpu(NK_TWIN)) == gpu_bytes(start[NK_TWIN]))
            else:
                check_true("shared: the twin changes with it", gpu_bytes(e.gpu(NK_TWIN)) == gpu_bytes(e.gpu(NK_BRUSH)) != gpu_bytes(start[NK_TWIN]))
            e.undo()
        beside = next(f for f in range(len(mesh.flat)) if abs(dot(mesh.flat[f], mesh.flat[0])) < 0.5)
        select(e, NK_BRUSH, "face", {0})
        select(e, NK_TWIN, "face", {beside}, extend=True)
        frames = mesh.frames()
        picked = face + mesh.topology.facets[beside][0]
        normal = total([mesh.area[0], mesh.area[beside]])
        run_command(e, "shared, two instances selected", "flatten_mesh_normals", "Flatten Normals", {mesh: {c: with_normal(frames[c], normal) for c in picked}})
        check_true("shared: one Geometry, one value", gpu_bytes(e.gpu(NK_TWIN)) == gpu_bytes(e.gpu(NK_BRUSH)))
        e.undo()
    finally:
        e.call("set_transform_mode", {"geometry_edit_mode": "shared"})


def commands_refusals(e, box):
    print("\n[commands] refusals")
    tools = ("reset_mesh_normals_smooth", "reset_mesh_normals_flat", "reset_mesh_normals_by_angle", "flatten_mesh_normals", "align_mesh_normals",
             "copy_mesh_frame", "paste_mesh_normal", "paste_mesh_frame", "flip_mesh_handedness", "regenerate_mesh_tangents")
    e.call("clear_mesh_component_selection")
    for tool in tools:
        refused_command(e, f"{tool} without a selection", tool, "live selection")

    select(e, NK_BOX, "face", {0})
    node_id = e.frames(NK_BOX, corners=[0])["node_id"]
    e.scene_call("lock_items", {"ids": [node_id]})
    e.settle()
    for tool in tools:
        refused_command(e, f"{tool} on a locked mesh", tool, "locked")
    e.scene_call("unlock_items", {"ids": [node_id]})
    e.settle()

    drag = Component_drag(e, NK_BOX, "face", facets=[0])
    drag.step([0.0, 0.1, 0.0])
    for tool in tools:
        refused_command(e, f"{tool} during a held edit", tool, "edit")
    drag.cancel()

    select(e, NK_BOX, "face", {0})
    e.scene_call("physics_play")
    try:
        e.call("wait_frames", {"frames": 3})
        for tool in tools:
            refused_command(e, f"{tool} during play", tool, "play")
    finally:
        e.scene_call("physics_stop", {"result": "revert"})
        e.settle()


def run_commands(e):
    e.scene = e.scene_names()[0]  # the scene the first viewport shows
    shapes = {
        NK_BOX:    {"shape": "box", "size": [2.0, 1.0, 0.5]},
        NK_BALL:   {"shape": "uv_sphere", "slice_count": 12, "stack_count": 8},
        NK_SLANT:  {"shape": "box"},
        NK_MIRROR: {"shape": "box"},
        NK_BARE:   {"shape": "box"},
        NK_BRUSH:  {"shape": "box", "add_brush": True, "position": [20.0, 100.0, 0.0]},
    }
    for name, args in shapes.items():
        e.scene_call("create_shape", dict({"name": name, "motion_mode": "none", "steps": [0, 0, 0]} if args["shape"] == "box" else {"name": name, "motion_mode": "none"}, **args))
    e.settle()
    e.scene_call("place_brush", {"brush_name": NK_BRUSH, "name": NK_TWIN, "position": [24.0, 100.0, 0.0], "motion_mode": "none"})
    e.settle()
    for name, (translation, rotation, scale) in NK_POSES.items():
        e.scene_call("set_node_transform", {"node_name": name, "translation": [translation[0], translation[1] + 100.0, translation[2]], "rotation_xyzw": rotation, "scale": scale})
    e.scene_call("set_node_transform", {"node_name": NK_TWIN, "rotation_xyzw": quaternion([0.0, 1.0, 0.0], 40.0)})
    e.call("set_transform_mode", {"geometry_edit_mode": "shared"})
    e.settle()
    select(e, NK_BOX, "face", {0})
    for tool in ("paste_mesh_normal", "paste_mesh_frame"):
        refused_command(e, f"{tool} with nothing copied", tool, "nothing copied")
    box, ball, slant, mirror, bare = (Command_mesh(e, name) for name in (NK_BOX, NK_BALL, NK_SLANT, NK_MIRROR, NK_BARE))
    commands_reset(e, box, ball)
    commands_flatten(e, box, ball)
    commands_align(e, box, slant)
    commands_copy_paste(e, box, slant, mirror)
    commands_flip(e, box)
    commands_regenerate(e, box, bare)
    commands_shared(e)
    commands_refusals(e, box)
    e.call("clear_mesh_component_selection")
    e.call("set_mesh_component_mode", {"mode": "object"})


GROUPS = {
    "numeric": run_numeric,
    "move": run_move,
    "curvature": run_curvature,
    "corner": run_corner,
    "weld": run_weld,
    "display": run_display,
    "gizmo": run_gizmo,
    "held": run_held,
    "tip": run_tip,
    "frame_gizmo": run_frame_gizmo,
    "frame_sphere": run_frame_sphere,
    "hotbar": run_hotbar,
    "properties": run_properties,
    "commands": run_commands,
}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    add_editor_arguments(parser)
    parser.add_argument("--only", action="append", choices=sorted(GROUPS), help="run this group (repeatable)")
    args = parser.parse_args()
    os.makedirs(OUTPUT, exist_ok=True)
    with editor_client(args) as client:
        editor = Editor(client)
        for name in (args.only or list(GROUPS)):
            GROUPS[name](editor)
    return report()


if __name__ == "__main__":
    sys.exit(main())
