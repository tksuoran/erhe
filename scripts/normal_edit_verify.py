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

Usage:
    py -3 scripts/normal_edit_verify.py [--editor <path to editor>] [--only numeric] [--only move] [--only curvature]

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

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from erhe_mcp import check_close, check_true, report, wait_for_save  # noqa: E402
from prepared_asset_verify import add_editor_arguments, editor_client  # noqa: E402

BOX    = "ne_box"
SPHERE = "ne_sphere"
TWIN   = "ne_sphere_twin"  # second instance of the sphere brush: the same Geometry
SMOOTH  = "ne_smooth"   # a sphere whose corners store the smooth normals
SHARED  = "ne_shared"   # as SMOOTH, with a second instance
SHARED_TWIN = "ne_shared_twin"
POLYGON = "ne_polygon"  # polygon_normals
OUTPUT = os.path.join("logs", "normal_edit_verify")

EDGE_LINE_ATTRIBUTES = [
    {"usage": "position", "usage_index": 0, "offset": 0, "size": 16},
    {"usage": "normal", "usage_index": 1, "offset": 16, "size": 16}
]

NORMAL_CURVATURE = 44    # erhe::scene_renderer::Shader_debug::normal_curvature
IMAGE_SIZE       = 256
DISC_FRACTION    = 0.9   # of the disc radius: the outer ring, the silhouette, is left out of sphere readings
FLAT_TOLERANCE   = 1e-3  # |t| that counts as 0

WAIT_TIMEOUT_S = 120.0  # only a hung editor or a condition that never holds reaches it


class Editor:
    """One scene of the editor the script drives."""

    def __init__(self, client):
        self.c = client
        self.scene = ""

    def call(self, tool, args=None):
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
        """Returns once queued operations and their rebuilds are done."""
        keys = ("pending", "running", "queued_operations", "pending_scene_commits", "asset_loads")

        def idle():
            status = self.call("get_async_status")
            return all(int(status.get(key, 0)) == 0 for key in keys)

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
    os.makedirs(OUTPUT, exist_ok=True)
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
    group_normal_style(e)
    group_queued(e)
    group_refusals(e)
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


class Component_drag:
    """A mesh component move held over MCP, as a drag holds it: transform_selection with end_edit false. A step is a
    translation, or a turn (rotation_xyzw) about the selection's center."""

    def __init__(self, editor, node, mode, transform_mode="move", **components):
        self.e = editor
        editor.call("set_transform_mode", {"mode": transform_mode})
        editor.scene_call("select_mesh_components", dict({"node_name": node, "mode": mode}, **components))
        editor.call("wait_frames", {"frames": 2})
        self.start = editor.call("get_transform_state")["anchor_frame"]["translation"]

    def step(self, offset, **args):
        edit = {"rotation_xyzw": offset} if len(offset) == 4 else {"translation": [a + b for a, b in zip(self.start, offset)]}
        self.e.call("transform_selection", dict(edit, end_edit=False, **args) if "end_edit" not in args else dict(edit, **args))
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
    check_drag(e, "box face extrude", BOX, "face", MOVE_STEPS, "extrude", in_place=False, facets=[2])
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
    for node in (SMOOTH, SHARED):
        e.set_frames(node, corners=corners, frames=[{"normal": normals[view.corner_vertex[c]]} for c in corners])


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
    os.makedirs(OUTPUT, exist_ok=True)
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


GROUPS = {
    "numeric": run_numeric,
    "move": run_move,
    "curvature": run_curvature,
}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    add_editor_arguments(parser)
    parser.add_argument("--only", action="append", choices=sorted(GROUPS), help="run this group (repeatable)")
    args = parser.parse_args()
    with editor_client(args) as client:
        editor = Editor(client)
        for name in (args.only or list(GROUPS)):
            GROUPS[name](editor)
    return report()


if __name__ == "__main__":
    sys.exit(main())
