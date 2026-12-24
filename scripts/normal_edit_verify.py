#!/usr/bin/env python3
"""Verify mesh normal and tangent frame editing (doc/editor/operations.md "Corner frame edits") over MCP.

Launches a headless editor, makes a scene with a box (corner_normals) and two instances of a sphere brush
(point_normals) and checks what an edit leaves in the Geometry, in the GPU vertex buffers and in the undo stack.

Groups (--only <group>, repeatable; default: all):
    numeric   set_mesh_corner_frames / get_mesh_corner_frames: values, GPU bytes, undo / redo, addressing,
              normal style change, shared geometry, refused input, glTF scene save and open
    curvature the Normal Curvature shader debug mode (doc/erhe/shader_variants.md "Normal curvature"): linear images
              of spheres, a plane, a box and an inward-facing sphere, the range argument, an edit and its undo

Usage:
    py -3 scripts/normal_edit_verify.py [--editor <path to editor>] [--only numeric] [--only curvature]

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
OUTPUT = os.path.join("logs", "normal_edit_verify")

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
        info = self.scene_call("get_mesh_buffer_info", {"node_name": node, "variant": "original"})
        streams = []
        for stream in info["vertex_streams"]:
            data = self.scene_call("get_mesh_buffer_data", {
                "node_name": node, "variant": "original", "buffer": "vertex",
                "stream": stream["stream"], "element_count": stream["count"]
            })
            streams.append((stream, base64.b64decode(data["data"])))
        return streams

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
