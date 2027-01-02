#!/usr/bin/env python3
"""Comprehensive geometry nodes smoke test.

Launches a headless editor (--editor; --port drives one that runs already) and
drives its MCP server through the full
geometry nodes feature: every node type, parameter sweeps with undo/redo,
incremental evaluation proof (trace log), multi-link join, structural
churn with deep undo/redo, output node edge cases, multi-link partial
disconnects, invalid connect rejection (type mismatch, self links,
cycles), bad group asset files, embedded groups (typed pins, instance
values, nesting, copy and paste, editing an entered group, scene and USD round trip), out-of-range parameter abuse, output
physics edge cases, the Graph Mesh asset + the node's graph-mesh binding
(create/select/bind/re-bake/shared-bake/physics/unbind + scene v7
save/load round-trip), residency (a hidden graph's release and restore),
and stress chains. --only names sections. Prints a structured PASS/FAIL
report.

Geometry graphs only live in Graph_mesh content-library assets (no window
scratch graph, no graph file save/load): every block starts by creating +
selecting a fresh asset (fresh_graph()); persistence is scene save/load,
covered by section_graph_mesh_asset. The output node publishes a bake to
its owning asset - scene content appears only where a node's own
Geometry_graph_mesh.graph_mesh value binds it to the asset. Group
nodes still read subgraph JSON files; the test authors those files
directly (write_graph_file).
"""

import argparse
import json
import math
import os
import pathlib
import re
import sys
import tempfile
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import editor_build  # noqa: E402
from erhe_mcp import IMGUI_CTRL, McpClient, skip, wait_for_save, wait_for_scene_release  # noqa: E402
from prepared_asset_verify import REPO_ROOT, Editor  # noqa: E402
import verify_jobs  # noqa: E402

CLIENT = None
STRESS = False  # --stress
SHOTS = False  # --shots
LOG_PATH = pathlib.Path(editor_build.log_path())
RESULTS = []


def rpc(method, params, timeout=180):
    return CLIENT.post(method, params, timeout)


_graph_reply = None  # the get_geometry_graph reply, while it is the last call made


def call_once(tool, args=None, timeout=180):
    global _graph_reply
    _graph_reply = None
    payload = rpc("tools/call", {"name": tool, "arguments": args or {}}, timeout=timeout)
    if "error" in payload:
        raise RuntimeError(f"{tool}: {payload['error']}")
    result = payload.get("result", {})
    content = result.get("content")
    text = content[0]["text"] if (isinstance(content, list) and content and "text" in content[0]) else ""
    if result.get("isError", False):
        raise RuntimeError(f"{tool}: {text}")
    try:
        return json.loads(text)
    except (json.JSONDecodeError, TypeError):
        return text


def is_busy_error(error):
    text = str(error)
    return ("Request timed out" in text) or ("Server busy" in text)


# Heavy graph evaluations (subdivide x6, realize of hundreds of
# instances) block the editor main thread longer than the MCP server's
# per-request wait; the queued request still executes when the main
# thread gets to it, only the HTTP response gives up early.
#
# call(): for QUERIES and other idempotent tools - retries freely until
# the server drains (deadline_s budget).
# mutate(): for mutations - issues the request ONCE; on a server-side
# timeout it polls with a cheap query until the server responds again,
# then treats the mutation as applied (never re-issues, which would
# double-execute and corrupt undo/redo counts).
def call(tool, args=None, timeout=180, deadline_s=900):
    deadline = time.time() + deadline_s
    while True:
        try:
            return call_once(tool, args, timeout=timeout)
        except RuntimeError as error:
            if not is_busy_error(error) or (time.time() > deadline):
                raise


def mutate(tool, args=None, deadline_s=900):
    try:
        return call_once(tool, args)
    except RuntimeError as error:
        if not is_busy_error(error):
            raise
        print(f"  (server busy on {tool}; waiting for the evaluation to finish)")
        deadline = time.time() + deadline_s
        while True:
            try:
                call_once("get_undo_redo_stack")
                return None  # mutation applied; result unavailable
            except RuntimeError as poll_error:
                if not is_busy_error(poll_error) or (time.time() > deadline):
                    raise


def screenshot(path):
    """An image of the editor to look at, with --shots; no check reads it."""
    if SHOTS:
        call("capture_screenshot", {"path": path})


def wait_frames(count):
    call("wait_frames", {"frames": count})


def check(section, name, condition, detail=""):
    RESULTS.append((section, name, bool(condition), detail))
    status = "PASS" if condition else "FAIL"
    print(f"[{status}] {section}: {name}" + (f" -- {detail}" if detail and not condition else ""))
    return bool(condition)


def add_node(type_name):
    return call("geometry_graph_add_node", {"type": type_name})


def connect(src, sslot, dst, dslot):
    return mutate("geometry_graph_connect", {
        "source_node_id": src, "source_slot": sslot, "sink_node_id": dst, "sink_slot": dslot})


# A rejected call returns an MCP error immediately (rejection happens
# before evaluation, so re-issuing on a busy server is harmless).
# Returns the error text, or None when the call unexpectedly succeeded.
# Busy errors are retried, not reported as the expected rejection.
def call_expect_error(tool, args=None):
    try:
        call(tool, args)
        return None
    except RuntimeError as error:
        return str(error)


def connect_expect_error(src, sslot, dst, dslot):
    return call_expect_error("geometry_graph_connect", {
        "source_node_id": src, "source_slot": sslot, "sink_node_id": dst, "sink_slot": dslot})


def disconnect(src, sslot, dst, dslot):
    return mutate("geometry_graph_disconnect", {
        "source_node_id": src, "source_slot": sslot, "sink_node_id": dst, "sink_slot": dslot})


def set_param(node_id, parameters):
    return mutate("geometry_graph_set_parameter", {"node_id": node_id, "parameters": parameters})


def get_graph():
    """The graph the window shows, evaluated. Read again only after another call, which may have changed it."""
    global _graph_reply
    if _graph_reply is None:
        reply = call("get_geometry_graph")
        _graph_reply = reply
    return _graph_reply


def node_by_id(graph, node_id):
    for node in graph["nodes"]:
        if node["id"] == node_id:
            return node
    return None


def out_payload(node_id, slot=0):
    node = node_by_id(get_graph(), node_id)
    if node is None:
        return None
    payloads = node.get("output_payloads", [])
    return payloads[slot] if slot < len(payloads) else None


def geometry_counts(node_id, slot=0):
    payload = out_payload(node_id, slot)
    if payload is None or payload.get("type") != "geometry":
        return None
    return (payload["vertex_count"], payload["facet_count"])


_scene_name_cache = None
_fresh_count = 0
_current_graph_name = None


def scene_name_of_test():
    global _scene_name_cache
    if _scene_name_cache is None:
        _scene_name_cache = call("list_scenes")["scenes"][0]["name"]
    return _scene_name_cache


def fresh_graph():
    """Start the next block on a new, empty Graph_mesh asset (created in
    the content library; create_graph_mesh points the Geometry Graph window
    at it, so the window and the geometry_graph_* tools target the new asset
    - issue #252, no longer via the global selection). Graphs only live in
    the content library - there is no window scratch graph and no
    clear/load tool."""
    global _fresh_count, _current_graph_name
    _fresh_count += 1
    _current_graph_name = f"Smoke {_fresh_count}"
    mutate("create_graph_mesh", {"name": _current_graph_name, "scene_name": scene_name_of_test()})


def current_graph_has_bake():
    entries = call("get_graph_meshes", {"scene_name": scene_name_of_test()})["graph_meshes"]
    for entry in entries:
        if entry["name"] == _current_graph_name:
            return bool(entry.get("has_bake"))
    return False


def write_graph_file(path, nodes, links):
    """Author a group-asset graph JSON file (the v1 format
    Group_node::load_subgraph parses): nodes = [(type, parameters), ...],
    links = [(source_index, source_slot, sink_index, sink_slot), ...]."""
    doc = {
        "version": 1,
        "nodes": [{"type": t, "parameters": p} for (t, p) in nodes],
        "links": [{"source_node": a, "source_slot": b, "sink_node": c, "sink_slot": d} for (a, b, c, d) in links],
    }
    path = pathlib.Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(doc), encoding="utf-8")


def ensure_group_assets():
    """The group-asset files the sections reference (authored directly -
    graph file save no longer exists)."""
    write_graph_file("logs/geometry_smoke/smoke_group.json",
                     [("group_input", {}), ("subdivide", {"mode": 0, "iterations": 1}), ("group_output", {})],
                     [(0, 0, 1, 0), (1, 0, 2, 0)])
    write_graph_file("logs/geometry_smoke/smoke_group_no_output.json",
                     [("group_input", {}), ("subdivide", {"mode": 0, "iterations": 1})],
                     [(0, 0, 1, 0)])
    # Asset A contains a group node referencing asset B (smoke_group.json).
    write_graph_file("logs/geometry_smoke/smoke_group_nested.json",
                     [("group_input", {}), ("group", {"path": "logs/geometry_smoke/smoke_group.json"}), ("group_output", {})],
                     [(0, 0, 1, 0), (1, 0, 2, 0)])


def undo(n=1):
    for _ in range(n):
        mutate("undo")


def redo(n=1):
    for _ in range(n):
        mutate("redo")


def undo_depth():
    stack = call("get_undo_redo_stack")
    return len(stack.get("undo", []))


def log_size():
    return LOG_PATH.stat().st_size if LOG_PATH.is_file() else 0


def log_tail(start):
    with open(LOG_PATH, "r", encoding="utf-8", errors="replace") as f:
        f.seek(start)
        return f.read()


# ---------------------------------------------------------------- sections

def section_every_node_type():
    S = "node-types"
    fresh_graph()

    # All five primitives into a multi-link join into output.
    prims = {}
    for type_name in ("mesh_box", "mesh_sphere", "mesh_torus", "mesh_cone", "mesh_disc"):
        prims[type_name] = add_node(type_name)["id"]
    join = add_node("join")["id"]
    output = add_node("output")["id"]
    for node_id in prims.values():
        connect(node_id, 0, join, 0)
    connect(join, 0, output, 0)

    total_v = 0
    for type_name, node_id in prims.items():
        counts = geometry_counts(node_id)
        check(S, f"{type_name} produces geometry", counts is not None and counts[0] > 0, f"counts={counts}")
        if counts:
            total_v += counts[0]
    join_counts = geometry_counts(join)
    check(S, "join (5 inputs) merges all vertices", join_counts is not None and join_counts[0] == total_v,
          f"join={join_counts} expected_v={total_v}")
    check(S, "output publishes a bake to the asset", current_graph_has_bake())

    # Operation chain: box -> passthrough -> subdivide -> conway ->
    # transform -> lattice -> triangulate -> normalize -> reverse -> repair -> output
    fresh_graph()
    box = add_node("mesh_box")["id"]
    ops = {}
    for type_name in ("passthrough", "subdivide", "conway", "transform", "lattice", "triangulate", "normalize", "reverse", "repair"):
        ops[type_name] = add_node(type_name)["id"]
    output = add_node("output")["id"]
    chain = [box] + list(ops.values()) + [output]
    for a, b in zip(chain, chain[1:]):
        connect(a, 0, b, 0)

    box_counts = geometry_counts(box)
    check(S, "box baseline (default box is 26/24)", box_counts == (26, 24), f"counts={box_counts}")
    pass_counts = geometry_counts(ops["passthrough"])
    check(S, "passthrough forwards geometry unchanged", pass_counts == box_counts, f"counts={pass_counts}")
    sub_counts = geometry_counts(ops["subdivide"])
    check(S, "subdivide grows mesh", sub_counts is not None and sub_counts[0] > box_counts[0], f"counts={sub_counts}")
    for type_name in ("conway", "transform", "lattice", "triangulate", "normalize", "reverse", "repair"):
        counts = geometry_counts(ops[type_name])
        check(S, f"{type_name} produces geometry", counts is not None and counts[0] > 0, f"counts={counts}")

    # Lattice deform: identity passes counts through; a corner control point
    # offset deforms positions without changing topology.
    fresh_graph()
    box = add_node("mesh_box")["id"]
    lattice = add_node("lattice")["id"]
    output = add_node("output")["id"]
    connect(box, 0, lattice, 0)
    connect(lattice, 0, output, 0)
    box_counts = geometry_counts(box)
    lattice_counts = geometry_counts(lattice)
    check(S, "lattice identity preserves counts", lattice_counts == box_counts,
          f"box={box_counts} lattice={lattice_counts}")
    corner_offsets = [0.0] * 24  # 1x1x1 lattice: 8 control points
    corner_offsets[0:3] = [0.5, 0.5, 0.5]
    set_param(lattice, {"divisions": [1, 1, 1], "offsets": corner_offsets})
    lattice_counts = geometry_counts(lattice)
    check(S, "lattice deform preserves counts", lattice_counts == box_counts,
          f"box={box_counts} lattice={lattice_counts}")

    # Value nodes and math into a primitive parameter pin.
    fresh_graph()
    fv = add_node("float")["id"]
    iv = add_node("integer")["id"]
    vv = add_node("vector")["id"]
    math1 = add_node("math")["id"]
    math2 = add_node("math")["id"]
    box = add_node("mesh_box")["id"]
    tr = add_node("transform")["id"]
    output = add_node("output")["id"]
    set_param(fv, {"value": 2.0})
    connect(fv, 0, math1, 0)
    connect(fv, 0, math1, 1)          # 2 + 2 = 4
    connect(math1, 0, math2, 0)
    connect(math1, 0, math2, 1)       # 4 + 4 = 8
    connect(math2, 0, box, 0)         # x size 8
    set_param(vv, {"value": [0.0, 3.0, 0.0]})
    connect(box, 0, tr, 0)
    connect(vv, 0, tr, 1)             # translation pin driven by vector node
    connect(tr, 0, output, 0)
    m1 = out_payload(math1)
    m2 = out_payload(math2)
    check(S, "float -> math chain", m1 and m1.get("value") == 4.0 and m2 and m2.get("value") == 8.0,
          f"m1={m1} m2={m2}")
    check(S, "integer node outputs int", out_payload(iv) and out_payload(iv).get("type") == "int")
    tr_counts = geometry_counts(tr)
    check(S, "vector drives transform pin", tr_counts == (26, 24), f"counts={tr_counts}")

    # Instances: sphere -> distribute -> instance(box) -> realize -> output
    fresh_graph()
    sphere = add_node("mesh_sphere")["id"]
    dist = add_node("distribute")["id"]
    box = add_node("mesh_box")["id"]
    inst = add_node("instance")["id"]
    real = add_node("realize")["id"]
    output = add_node("output")["id"]
    connect(sphere, 0, dist, 0)
    connect(dist, 0, inst, 0)
    connect(box, 0, inst, 1)
    connect(inst, 0, real, 0)
    connect(real, 0, output, 0)
    set_param(dist, {"count": 10})
    p = out_payload(dist)
    check(S, "distribute outputs 10 points", p and p.get("type") == "points" and p.get("point_count") == 10, f"p={p}")
    q = out_payload(inst)
    check(S, "instance outputs 10 instances", q and q.get("type") == "instances" and q.get("instance_count") == 10, f"q={q}")
    r = geometry_counts(real)
    check(S, "realize flattens 10 boxes", r == (10 * 26, 10 * 24), f"counts={r}")

    # Boolean of two boxes.
    fresh_graph()
    box_a = add_node("mesh_box")["id"]
    box_b = add_node("mesh_box")["id"]
    tr = add_node("transform")["id"]
    boolean = add_node("mesh_boolean")["id"]
    output = add_node("output")["id"]
    set_param(tr, {"translation": [0.5, 0.5, 0.5]})
    connect(box_a, 0, boolean, 0)
    connect(box_b, 0, tr, 0)
    connect(tr, 0, boolean, 1)
    connect(boolean, 0, output, 0)
    b = geometry_counts(boolean)
    check(S, "boolean produces geometry", b is not None and b[0] > 0, f"counts={b}")

    # Mesh values: two boxes into the measure and the clearance nodes.
    fresh_graph()
    box = add_node("mesh_box")["id"]
    measure = add_node("mesh_measure")["id"]
    clearance = add_node("mesh_clearance")["id"]
    connect(box, 0, measure, 0)
    connect(box, 0, clearance, 0)
    connect(box, 0, clearance, 1)
    closed = (out_payload(measure, 5) or {}).get("value")
    overlap = (out_payload(clearance, 1) or {}).get("value")
    check(S, "mesh_measure reads a closed box", closed is True, f"closed={closed}")
    check(S, "mesh_clearance of a box with itself overlaps", overlap is True, f"overlap={overlap}")

    # Regions: a plate with a hole, offset.
    fresh_graph()
    plate, hole, cut, grown = [add_node(name)["id"] for name in ("region_rectangle", "region_circle", "region_boolean", "region_offset")]
    set_param(hole, {"radius": 0.25})
    set_param(cut, {"operation": "difference"})
    connect(plate, 0, cut, 0)
    connect(hole, 0, cut, 1)
    connect(cut, 0, grown, 0)
    region = out_payload(grown)
    check(S, "region nodes give a plate with a hole", region.get("type") == "region" and region.get("hole_count") == 1 and 1.0 < region.get("area", 0.0) < 1.44, str(region))

    # Groups: author the asset file directly, then use it.
    ensure_group_assets()
    fresh_graph()
    box = add_node("mesh_box")["id"]
    group = add_node("group")["id"]
    output = add_node("output")["id"]
    connect(box, 0, group, 0)
    connect(group, 0, output, 0)
    set_param(group, {"path": "logs/geometry_smoke/smoke_group.json"})
    g = geometry_counts(group)
    check(S, "group applies asset subgraph (CC on 26/24 box = 98/96)", g == (98, 96), f"counts={g}")

    screenshot("logs/smoke_nodes.png")


def section_general_nodes():
    """The bool, compare, switch, random, frame and repeat nodes, the transform's matrix input and the rounding math
    operations: values, limits, undo, a property write, and a group made of them, which writes and reads each node."""
    S = "general-nodes"
    palette = {entry["type"]: category["name"] for category in call("get_geometry_graph_palette")["categories"] for entry in category["entries"]}
    expected = {"bool": "Values", "components": "Values", "compare": "Values", "random": "Values", "frame": "Values", "expression": "Values", "repeat": "Points",
                "switch_float": "Switch", "switch_int": "Switch", "switch_vec3": "Switch", "switch_geometry": "Switch"}
    check(S, "the palette has each type", {name: palette.get(name) for name in expected} == expected, str({name: palette.get(name) for name in expected}))

    def value(node_id, slot=0):
        return (out_payload(node_id, slot) or {}).get("value")

    fresh_graph()
    size, limit, flag = add_node("float")["id"], add_node("compare")["id"], add_node("bool")["id"]
    set_param(size, {"value": 2.5})
    set_param(limit, {"operation": 2, "a": -1.0, "b": 2.0})
    check(S, "compare reads its parameters", out_payload(limit) == {"type": "bool", "value": False}, str(out_payload(limit)))
    connect(size, 0, limit, 0)
    check(S, "compare reads its link", value(limit) is True, str(out_payload(limit)))
    formula = add_node("expression")["id"]
    set_param(formula, {"formula": "clamp(2 * a, b, 4) + 0.5", "b": 1.0})
    connect(size, 0, formula, 0)
    check(S, "an expression reads its link and its constants", value(formula) == 4.5, str(out_payload(formula)))
    refused = call_expect_error("geometry_graph_set_parameter", {"node_id": formula, "parameters": {"formula": "2 * a +"}})
    check(S, "a text that is no formula is refused with its place", "syntax error near position 7 in '2 * a +'" in str(refused) and value(formula) == 4.5, str(refused))
    set_param(formula, {"formula": "1 / (a - 2.5)"})
    warnings = node_by_id(get_graph(), formula).get("warnings", [])
    check(S, "a formula without a finite result gives no output and says why", out_payload(formula) == {"type": "empty"} and any("the result is inf" in entry for entry in warnings), str(warnings))
    # The same typed on the canvas, where the text stays in the field.
    set_param(formula, {"formula": "a + b"})
    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": True, "focus": True})
    wait_layout()
    call("geometry_graph_set_view", {"zoom": 1.0})
    wait_frames(5)
    field = next((i for i in call("get_imgui_items", {"window": GRAPH_WINDOW, "limit": 2000})["items"] if (i.get("label") or "") == "##formula"), None)
    if check(S, "the formula has a field on the canvas", field is not None):
        for text, kept, has_warning in (("a + (b", "a + b", True), ("a - b", "a - b", False)):
            call("mouse_click", {"x": field["center_x"], "y": field["center_y"]})
            call("key_press", {"key": "a", "modifiers": IMGUI_CTRL})
            call("type_text", {"text": text})
            call("key_press", {"key": "enter"})
            wait_frames(5)
            node = node_by_id(get_graph(), formula)
            check(S, f"'{text}' typed leaves the node with '{kept}'", node["parameters"]["formula"] == kept and bool(node.get("warnings")) == has_warning, str(node))
    set_param(flag, {"value": True})
    check(S, "bool gives its value", out_payload(flag) == {"type": "bool", "value": True}, str(out_payload(flag)))
    undo()
    check(S, "undo of a bool edit", value(flag) is False)
    mutate("set_item_property", {"item_id": flag, "property": "value", "value": "true"})
    check(S, "a property write reaches the bool", value(flag) is True)

    rounding = add_node("math")["id"]
    results = []
    for operation in (11, 12, 13):
        set_param(rounding, {"operation": operation, "a": 2.5})
        results.append(value(rounding))
    check(S, "math floor, ceil and round of 2.5", results == [2.0, 3.0, 3.0], str(results))

    # A random count and a switch on it.
    draw = add_node("random")["id"]
    set_param(draw, {"seed": 1, "stream": "random", "index": 0, "minimum": 2.0, "maximum": 6.0})
    first = [value(draw, 0), value(draw, 1)]
    check(S, "random gives the first draw of the stream", abs(first[0] - (2.0 + (4.0 * 0.9911369681358337))) < 1.0e-5 and first[1] == 6, str(first))
    set_param(draw, {"index": 1})
    second = [value(draw, 0), value(draw, 1)]
    set_param(draw, {"index": 0})
    check(S, "random depends on the index alone", second != first and [value(draw, 0), value(draw, 1)] == first, f"{first}, {second}")

    box, sphere, choice = add_node("mesh_box")["id"], add_node("mesh_sphere")["id"], add_node("switch_geometry")["id"]
    connect(box, 0, choice, 1)
    connect(sphere, 0, choice, 2)
    counts = {}
    for index in (-1, 0, 1, 9):
        set_param(choice, {"index": index})
        counts[index] = geometry_counts(choice)
    check(S, "switch clamps to the last linked option", counts == {-1: geometry_counts(box), 0: geometry_counts(box), 1: geometry_counts(sphere), 9: geometry_counts(sphere)}, str(counts))
    for type_name, zero in (("switch_float", 0.0), ("switch_int", 0), ("switch_vec3", [0.0, 0.0, 0.0])):
        empty = add_node(type_name)["id"]
        check(S, f"{type_name} without a linked option gives zero", value(empty) == zero, str(out_payload(empty)))

    # The step of a repeat, and the same matrix on a transform.
    step, repeat, solid, move, output = add_node("frame")["id"], add_node("repeat")["id"], add_node("realize")["id"], add_node("transform")["id"], add_node("output")["id"]
    set_param(step, {"form": 1, "origin": [3.0, 0.5, 0.0], "direction": [4.0, 0.0, 3.0]})
    set_param(choice, {"index": 0})
    matrix = value(step) or [0.0] * 16
    check(S, "frame gives a mat4 with a unit axis", max(abs(a - b) for a, b in zip(matrix, [0.8, 0.0, 0.6, 0.0, 0.0, 1.0, 0.0, 0.0, -0.6, 0.0, 0.8, 0.0, 3.0, 0.5, 0.0, 1.0])) < 1.0e-6, str(matrix))
    connect(choice, 0, repeat, 0)
    connect(draw, 1, repeat, 1)
    connect(step, 0, repeat, 2)
    connect(repeat, 0, solid, 0)
    connect(solid, 0, move, 0)
    connect(step, 0, move, 4)
    connect(move, 0, output, 0)
    check(S, "repeat gives count instances", out_payload(repeat) == {"type": "instances", "instance_count": 6}, str(out_payload(repeat)))
    check(S, "they realize, and the transform takes the matrix", geometry_counts(move) == (6 * 26, 6 * 24), str(geometry_counts(move)))
    disconnect(draw, 1, repeat, 1)
    set_param(repeat, {"count": 0})
    check(S, "a count of 0 gives none", out_payload(repeat) == {"type": "empty"} and out_payload(move) == {"type": "empty"}, str(out_payload(repeat)))
    set_param(repeat, {"count": 3})

    members = [size, limit, draw, box, sphere, choice, step, repeat, solid, move]
    scene, carrier = scene_name_of_test(), "General Carrier"
    bind_node(scene, carrier)
    wait_layout()
    mesh, before = output_mesh(scene, carrier), graph_shape()
    instance = group_selected(members)
    check(S, "a group of the nodes gives the same mesh", output_mesh(scene, carrier) == mesh)
    ungroup(instance["id"])
    check(S, "Ungroup gives the graph back", graph_shape() == before and output_mesh(scene, carrier) == mesh, first_difference(graph_shape(), before))


def section_part_nodes():
    """The part nodes: lengths and frames from links, the parts of several links on one mesh, what makes no part, undo,
    a property write, the previews, and a group made of them, which writes and reads each node."""
    S = "part-nodes"
    palette = {entry["type"]: category["name"] for category in call("get_geometry_graph_palette")["categories"] for entry in category["entries"]}
    expected = {"box": "Parts", "prism": "Parts", "lathe": "Parts", "profile": "Parts", "transform_part": "Parts", "repeat_part": "Parts", "part_to_geometry": "Parts", "kit_map": "Parts", "extrusion": "Parts", "formula_profile": "Parts", "formula_points": "Parts", "point_at": "Values", "loft": "Parts", "sweep": "Parts", "bored_plate": "Parts", "ring_wall": "Parts", "faces": "Parts", "weld": "Parts", "geometry_part": "Parts",
                "rock_piece": "Nature", "stone": "Nature", "rock_shaft": "Nature", "rock_face": "Nature", "grid_solid": "Nature", "loft_lengths": "Nature", "loft_slope": "Nature", "hex_lattice": "Nature", "limit_rise": "Nature", "trunk": "Nature", "limb": "Nature", "stem": "Nature", "tube": "Nature", "leaf_arc": "Nature", "ribbon": "Nature", "frond": "Nature", "pointed_leaf": "Nature", "foliage_clump": "Nature", "foliage_tier": "Nature", "leaf": "Nature", "leaf_shell": "Nature", "wind_branch": "Nature", "leaf_coordinate": "Nature", "switch_part": "Switch", "switch_profile": "Switch"}
    check(S, "the palette has each type", {name: palette.get(name) for name in expected} == expected, str({name: palette.get(name) for name in expected}))

    def bounds(scene, carrier):
        points = [element["position"] for page in output_mesh(scene, carrier)["vertex"] for element in page["elements"]]
        return [round(pick(p[k] for p in points), 4) for pick in (min, max) for k in range(3)]

    def warnings(node_id):
        return node_by_id(get_graph(), node_id).get("warnings", [])

    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": True, "focus": True})
    fresh_graph()
    outline, extrusion, extruded = [add_node(name)["id"] for name in ("formula_profile", "extrusion", "part_to_geometry")]
    connect(outline, 0, extrusion, 1)
    connect(extrusion, 0, extruded, 0)
    check(S, "an outline of two points makes no part", len(warnings(extrusion)) == 1 and "it takes 3 or more" in warnings(extrusion)[0], str(warnings(extrusion)))
    set_param(outline, {"rows": ["0; 0", "wide; 0", "wide; 1", "0; 1"], "inputs": [{"name": "wide", "value": 2.0}]})
    check(S, "an outline of formulas is extruded", geometry_counts(extruded) == (8, 6) and not warnings(extrusion), f"{geometry_counts(extruded)}, {warnings(extrusion)}")
    set_param(outline, {"rows": ["i; 0", "1 / (i - 1); 1"], "count": 2})
    check(S, "a point that is no number is told on the node", len(warnings(outline)) == 1 and "at i = 1" in warnings(outline)[0], str(warnings(outline)))
    undo()
    set_param(extrusion, {"pieces": [["0", "i+1", "i+2"]], "piece_count": 2})
    check(S, "pieces by a formula repeat", geometry_counts(extruded) == (8, 8) and not warnings(extrusion), f"{geometry_counts(extruded)}, {warnings(extrusion)}")
    set_param(extrusion, {"piece_count": 3})
    check(S, "a piece past the outline is told", "The piece 3 has the point 4 of 4" in str(warnings(extrusion)), str(warnings(extrusion)))
    undo(2)
    number = add_node("float")["id"]
    connect(number, 0, outline, 2)
    set_param(number, {"value": 3.0})
    links = len(get_graph()["links"])
    set_param(outline, {"rows": ["0; 0", "broad; 0", "broad; 1", "0; 1"], "inputs": [{"name": "broad", "value": 2.0}]})
    check(S, "a renamed input of a profile keeps its link", len(get_graph()["links"]) == links and geometry_counts(extruded) == (8, 6), str(geometry_counts(extruded)))
    undo(4)
    for node_id, field, value in ((outline, "rows", ["a; b; c; d"]), (outline, "inputs", [{"name": "e"}]), (extrusion, "axis", "w"), (extrusion, "pieces", [[0, -1]]),
                                  (extrusion, "pieces", [[0, 1, "k"]])):
        error = call_expect_error("geometry_graph_set_parameter", {"node_id": node_id, "parameters": {field: value}})
        check(S, f"{field} {value} is refused", error is not None, str(error))
    check(S, "the extrusion is as before", geometry_counts(extruded) == (8, 6), str(geometry_counts(extruded)))
    fresh_graph()
    outline, rings, loft, lofted, sweep, swept, rim, plate, plated = [add_node(name)["id"] for name in (
        "formula_profile", "formula_points", "loft", "part_to_geometry", "sweep", "part_to_geometry", "formula_profile", "bored_plate", "part_to_geometry")]
    set_param(outline, {"rows": ["1; 0", "r = 1 - i / 4", "r; i + 1"], "count": 3})
    set_param(rings, {"around": 8, "rows": ["a = 2 * pi * j / m", "p.x * cos(a); p.y; -p.x * sin(a)"]})
    set_param(loft, {"ring_points": 8, "along": "profile"})
    connect(outline, 0, rings, 3)
    check(S, "a profile with a row of values between its rows has no points of it", out_payload(outline).get("type") != "empty" and not warnings(outline), str(warnings(outline)))
    set_param(outline, {"rows": ["r = 1 - i / 4", "if eq(i, 0): 1.1; 0", "r; i + 1"]})
    connect(rings, 0, loft, 1)
    connect(outline, 0, loft, 3)
    connect(loft, 0, lofted, 0)
    check(S, "rings over a profile are lofted", geometry_counts(lofted) == (4 * 8, 3 * 8 + 2) and not warnings(loft), f"{geometry_counts(lofted)}, {warnings(loft)}")
    set_param(loft, {"last_end": "point", "last_point": [0.0, 4.0, 0.0], "cells": "1 + j % 2"})
    check(S, "cells by a formula and an end in a point", geometry_counts(lofted) == (4 * 8 + 1, 3 * 16 + 1 + 8), f"{geometry_counts(lofted)}, {warnings(loft)}")
    set_param(rings, {"around": 7})
    check(S, "points that are no whole rings are told on the node", "no whole number of rings of 8" in str(warnings(loft)), str(warnings(loft)))
    undo()
    set_param(sweep, {"side_scale": -0.1})
    path = add_node("formula_points")["id"]
    set_param(path, {"rows": ["x = x + i", "x; 0.1 * i; 0"], "count": 5})
    connect(path, 0, sweep, 1)
    connect(sweep, 0, swept, 0)
    end = add_node("point_at")["id"]
    check(S, "a point of no list has no value", "there is no list of points" in str(warnings(end)), str(warnings(end)))
    connect(path, 0, end, 0)
    carried = lambda: [payload.get("value") for payload in node_by_id(get_graph(), end)["output_payloads"]]
    check(S, "the last point of a list gives the sum as a number", carried()[0] == 10.0 and not warnings(end), f"{carried()}, {warnings(end)}")
    set_param(end, {"index": 2})
    check(S, "a point by its number", carried()[0] == 3.0, str(carried()))
    set_param(end, {"index": 5})
    check(S, "a point past the list is told", "the list has 5 points and none at 5" in str(warnings(end)) and carried() == [None] * 3, f"{warnings(end)}, {carried()}")
    undo(2)
    check(S, "undo gives the last point back", carried()[0] == 10.0 and not warnings(end), f"{carried()}, {warnings(end)}")
    check(S, "a wire is swept along points that carry a sum", geometry_counts(swept) == (5 * 4, 4 * 4 + 2) and not warnings(sweep), f"{geometry_counts(swept)}, {warnings(sweep)}")
    set_param(sweep, {"side_scale": 0.1})
    check(S, "a sweep that is inside out is told", "inside out" in str(warnings(sweep)), str(warnings(sweep)))
    undo()
    set_param(rim, {"rows": ["cos(2 * pi * i / n); -sin(2 * pi * i / n)"], "count": 6})
    connect(rim, 0, plate, 1)
    connect(plate, 0, plated, 0)
    check(S, "a plate has a bore", geometry_counts(plated) == (4 * 6, 4 * 6) and not warnings(plate), f"{geometry_counts(plated)}, {warnings(plate)}")
    set_param(plate, {"bore": 2.0})
    check(S, "a bore wider than its plate is told", "The bore reaches the point 1" in str(warnings(plate)), str(warnings(plate)))
    undo()
    outside, inside, doorway, room, walled = [add_node(name)["id"] for name in ("formula_profile", "formula_profile", "formula_points", "ring_wall", "part_to_geometry")]
    for node_id, half in ((outside, 2), (inside, 1.7)):
        set_param(node_id, {"rows": [f"{half}; {half}", f"{half}; -{half}", f"-{half}; -{half}", f"-{half}; {half}"]})
    set_param(doorway, {"rows": ["-0.5; 0; 2", "-0.5; 0; 1.7", "0.5; 0.5; 2", "0.5; 0.5; 1.7"]})
    for source, pin in ((outside, 1), (inside, 2), (doorway, 5)):
        connect(source, 0, room, pin)
    connect(room, 0, walled, 0)
    check(S, "a wall around a room has a doorway", geometry_counts(walled) == (6 * 6, 36) and not warnings(room), f"{geometry_counts(walled)}, {warnings(room)}")
    set_param(doorway, {"rows": ["-0.5; 0; 2", "-0.5; 0; 1.7", "0.5; 1.5; 2", "0.5; 1.5; 1.7"]})
    check(S, "a doorway higher than its wall is told", "The opening 1 goes from the height 0 to 1.5" in str(warnings(room)), str(warnings(room)))
    undo()
    check(S, "undo gives the doorway back", geometry_counts(walled) == (6 * 6, 36) and not warnings(room), f"{geometry_counts(walled)}, {warnings(room)}")
    for node_id, field, value in ((rings, "rows", ["1; 2"]), (rings, "rows", ["a = a + j", "a; 0; 0"]), (loft, "cells", "k"), (loft, "hard_rings", "j"), (sweep, "along", "far"), (plate, "slot", 16), (room, "clearance", "wide"), (end, "index", 1.5)):
        error = call_expect_error("geometry_graph_set_parameter", {"node_id": node_id, "parameters": {field: value}})
        check(S, f"{field} {value} is refused", error is not None, str(error))
    counts, before = [geometry_counts(node_id) for node_id in (lofted, swept, plated, walled)], graph_shape()
    instance = group_selected([outline, rings, loft, path, end, sweep, rim, plate, outside, inside, doorway, room])
    check(S, "a group of lofts, sweeps, plates and a ring wall gives the same meshes", [geometry_counts(node_id) for node_id in (lofted, swept, plated, walled)] == counts, str(counts))
    ungroup(instance["id"])
    check(S, "its Ungroup gives the graph back", graph_shape() == before, first_difference(graph_shape(), before))
    fresh_graph()
    cube, sides, ends, joined, weld, welded = [add_node(name)["id"] for name in ("formula_points", "faces", "faces", "part_to_geometry", "weld", "part_to_geometry")]
    set_param(cube, {"rows": ["cos(pi * (j + 0.5) / 2); i; -sin(pi * (j + 0.5) / 2)"], "count": 2, "around": 4})
    set_param(sides, {"rows": ["int next = (i + 1) % n", "slot i: i; next; next + 4; i + 4"], "count": 4})
    set_param(ends, {"rows": ["3; 2; 1; 0", "4; 5; 6; 7"]})
    for node_id in (sides, ends):
        connect(cube, 0, node_id, 1)
        connect(node_id, 0, joined, 0)
        connect(node_id, 0, weld, 0)
    connect(weld, 0, welded, 0)
    check(S, "the points of two faces nodes stay apart", geometry_counts(joined) == (16, 6) and not warnings(sides) and not warnings(ends), f"{geometry_counts(joined)}, {warnings(sides)}")
    check(S, "a weld makes one of two points at one place", geometry_counts(welded) == (8, 6) and not warnings(weld), f"{geometry_counts(welded)}, {warnings(weld)}")
    set_param(sides, {"rows": ["i; i + 1; i + 5; i + 4"]})
    check(S, "a facet of a point past the list is told", len(warnings(sides)) == 1 and "row 1" in warnings(sides)[0], str(warnings(sides)))
    undo()
    for field, value in (("rows", ["0; 1"]), ("rows", ["hard 1"]), ("rows", ["slot 1; 0; 1; 2"]), ("map", "round"), ("edges", "sharp"), ("slot", 16)):
        error = call_expect_error("geometry_graph_set_parameter", {"node_id": sides, "parameters": {field: value}})
        check(S, f"{field} {value} of faces is refused", error is not None, str(error))
    error = call_expect_error("geometry_graph_set_parameter", {"node_id": weld, "parameters": {"edges": "around_faces"}})
    check(S, "edges of a weld around faces are refused", error is not None, str(error))
    set_param(weld, {"edges": "named"})
    set_param(sides, {"edges": "named"})
    before = graph_shape()
    instance = group_selected([cube, sides, ends, weld])
    check(S, "a group of faces and a weld gives the same mesh", geometry_counts(welded) == (8, 6), str(geometry_counts(welded)))
    ungroup(instance["id"])
    check(S, "Ungroup gives the faces back", graph_shape() == before, first_difference(graph_shape(), before))
    fresh_graph()
    pieces = [add_node(name)["id"] for name in ("trunk", "limb", "foliage_clump", "foliage_tier", "leaf", "leaf_shell", "rock_piece")]
    trunk, limb, clump, tier, leaf, shell, rock = pieces
    stations, rim, branch, flutter, grown = [add_node(name)["id"] for name in ("profile", "formula_points", "wind_branch", "leaf_coordinate", "part_to_geometry")]
    check(S, "a rock without stations and a leaf without points are told", "no stations" in str(warnings(rock)) and "no points" in str(warnings(shell)), f"{warnings(rock)}, {warnings(shell)}")
    set_param(stations, {"rows": [[1.0, 0.4], [0.5, 1.0]]})
    set_param(rim, {"rows": ["if eq(i, 0): 0; 0; 0", "cos(pi * i / 2); 0; -sin(pi * i / 2)"], "count": 4})
    set_param(clump, {"first_draw": 8, "detail": 1.0})
    connect(stations, 0, rock, 1)
    connect(rim, 0, shell, 1)
    for source, sink in ((limb, branch), (leaf, branch), (shell, flutter), (clump, flutter), (branch, grown), (flutter, grown), (trunk, grown), (tier, grown), (rock, grown)):
        connect(source, 0, sink, 0)
    whole = geometry_counts(grown)
    check(S, "limbs, leaves and rocks on wind branches are one mesh", whole[0] > 100 and not any(warnings(node_id) for node_id in (*pieces, branch, flutter)), f"{whole}, {[warnings(node_id) for node_id in pieces]}")
    following = node_by_id(get_graph(), clump)["output_payloads"][1].get("value")
    check(S, "a clump tells the draw after its own", following == 8 + 51, str(following))
    connect(tier, 0, branch, 0)
    check(S, "a part on two wind branches is told", "on a wind branch already" in str(warnings(branch)), str(warnings(branch)))
    undo()
    check(S, "undo gives the one branch back", geometry_counts(grown) == whole and not warnings(branch), f"{geometry_counts(grown)}, {warnings(branch)}")
    for node_id, field, value in ((clump, "base", "square"), (leaf, "section", "round"), (rock, "first_draw", -1), (branch, "weights", "two"), (limb, "sides", 2.5), (shell, "slot", 16)):
        error = call_expect_error("geometry_graph_set_parameter", {"node_id": node_id, "parameters": {field: value}})
        check(S, f"{field} {value} is refused", error is not None, str(error))
    before = graph_shape()
    instance = group_selected([*pieces, stations, rim, branch, flutter])
    check(S, "a group of the pieces and their wind gives the same mesh", geometry_counts(grown) == whole, str(geometry_counts(grown)))
    ungroup(instance["id"])
    check(S, "Ungroup gives the pieces back", graph_shape() == before, first_difference(graph_shape(), before))
    # Leaves on one arc, a stem and a tube; an arc that goes into a group.
    fresh_graph()
    arc, ribbon, frond, small, stem, tube = pieces = [add_node(name)["id"] for name in ("leaf_arc", "ribbon", "frond", "pointed_leaf", "stem", "tube")]
    stations, leaflets, rings, branch, grown = [add_node(name)["id"] for name in ("formula_points", "formula_points", "formula_points", "wind_branch", "part_to_geometry")]
    check(S, "a ribbon without an arc and a stem without stations are told", "no arc" in str(warnings(ribbon)) and "no stations" in str(warnings(stem)), f"{warnings(ribbon)}, {warnings(stem)}")
    set_param(arc, {"length": 2.0, "elevation": 1.2, "end_elevation": -0.5, "at": 0.5})
    set_param(stations, {"rows": ["i / 5; 0.1; 0", "0.05; -1; 0"], "count": 4})
    set_param(leaflets, {"rows": ["0.2 + 0.2 * i; 0.4; 0.3"], "count": 4})
    set_param(rings, {"rows": ["i / 2; 1 - 0.2 * i; 0"], "count": 3})
    for source, output, sink, pin in ((arc, 0, ribbon, 1), (stations, 0, ribbon, 2), (arc, 0, frond, 1), (leaflets, 0, frond, 2), (rings, 0, stem, 1), (ribbon, 0, branch, 0), (frond, 0, branch, 0),
                                      (arc, 1, branch, 1), (arc, 2, branch, 2), (arc, 3, small, 1), (branch, 0, grown, 0), (small, 0, grown, 0), (stem, 0, grown, 0), (tube, 0, grown, 0)):
        connect(source, output, sink, pin)
    whole = geometry_counts(grown)
    check(S, "leaves on an arc, a stem and a tube are one mesh", whole[0] > 80 and not any(warnings(node_id) for node_id in (*pieces, branch)), f"{whole}, {[warnings(node_id) for node_id in pieces]}")
    payload = node_by_id(get_graph(), arc)["output_payloads"][0]
    check(S, "an arc tells its length", payload.get("type") == "leaf_arc" and payload.get("length") == 2.0, str(payload))
    for node_id, field, value in ((arc, "fall", "up"), (ribbon, "skin", "bark"), (frond, "weight", "two"), (tube, "steps", 2.5), (stem, "first_draw", -1)):
        error = call_expect_error("geometry_graph_set_parameter", {"node_id": node_id, "parameters": {field: value}})
        check(S, f"{field} {value} is refused", error is not None, str(error))
    inner = group_selected([ribbon, stations])["id"]
    check(S, "an arc goes into a group", geometry_counts(grown) == whole, str(geometry_counts(grown)))
    group_selected([arc, inner, frond, small, stem, tube, leaflets, rings, branch])
    check(S, "a group of them all gives the same mesh", geometry_counts(grown) == whole, str(geometry_counts(grown)))
    # A shaft whose next draws a stone goes on from, a wall of a rock face, and prisms' places on a lattice.
    fresh_graph()
    shaft, shaft_rows, stone, stations = [add_node(name)["id"] for name in ("rock_shaft", "formula_points", "stone", "profile")]
    face, face_rows, wall, grown, lattice, heights, level, lengths, slope = [add_node(name)["id"] for name in (
        "rock_face", "formula_points", "grid_solid", "part_to_geometry", "hex_lattice", "formula_points", "limit_rise", "loft_lengths", "loft_slope")]
    check(S, "a shaft without rows and a list without points are told", "no rows" in str(warnings(shaft)) and "no list" in str(warnings(level)), f"{warnings(shaft)}, {warnings(level)}")
    set_param(shaft_rows, {"rows": ["1 - 0.2 * i; i / 4; 0", "1; i; eq(i, 1)", "if eq(i, 1): 0.7; 0.375; 0", "if eq(i, 1): 1; 1; 2"], "count": 4})
    set_param(shaft, {"cell_stream": "cells", "ledge_stream": "ledges", "columns": 9})
    set_param(stations, {"rows": [[1.0, 0.4], [0.5, 1.0]]})
    set_param(face_rows, {"rows": ["1 - 0.1 * i; i / 2; 0", "0; 0; 0"], "count": 4})
    set_param(face, {"columns": 5, "length": 2.0, "noise": 0.1})
    set_param(wall, {"row_points": 6, "end": -1.0})
    connect(shaft_rows, 0, shaft, 1)
    connect(stations, 0, stone, 1)
    connect(shaft, 2, stone, 22)
    connect(face_rows, 0, face, 0)
    connect(face, 0, wall, 1)
    connect(face, 0, lengths, 0)
    set_param(lengths, {"ring_points": 6, "wrap": "open"})
    connect(face, 0, slope, 0)
    set_param(slope, {"ring_points": 6, "last_end": "open"})
    connect(lattice, 0, heights, 3)
    set_param(heights, {"rows": ["p.x; 5 * i; p.y"]})
    connect(heights, 0, level, 0)
    for source in (shaft, stone, wall):
        connect(source, 0, grown, 0)
    whole = geometry_counts(grown)
    rocks = (shaft, stone, face, wall, lattice, level, lengths, slope)
    check(S, "a shaft, a stone and a wall of rock are one mesh", whole[0] > 80 and not any(warnings(node_id) for node_id in rocks), f"{whole}, {[warnings(node_id) for node_id in rocks]}")
    outputs = {node_id: node_by_id(get_graph(), node_id)["output_payloads"] for node_id in (shaft, lattice, lengths, slope)}
    check(S, "a shaft tells the draws after its own", all(outputs[shaft][k].get("value", 0) > 0 for k in (1, 2)), str(outputs[shaft]))
    check(S, "a grid tells its lengths", outputs[lengths][0].get("value", 0) >= 1.5 and outputs[lengths][1].get("value", 0) >= 2.0, str(outputs[lengths]))
    check(S, "a standing grid tells its slope", outputs[slope][0].get("value", 0) > 45.0, str(outputs[slope]))
    for node_id, field, value in ((shaft, "cell_stream", 1), (slope, "last_end", "loop"), (shaft, "columns", 2.5), (wall, "side", "roof"), (lattice, "slot", 1), (lengths, "wrap", True)):
        error = call_expect_error("geometry_graph_set_parameter", {"node_id": node_id, "parameters": {field: value}})
        check(S, f"{field} {value} is refused", error is not None, str(error))
    before = graph_shape()
    instance = group_selected([*rocks, shaft_rows, face_rows, stations, heights])
    check(S, "a group of the rocks gives the same mesh", geometry_counts(grown) == whole, str(geometry_counts(grown)))
    ungroup(instance["id"])
    check(S, "Ungroup gives the rocks back", graph_shape() == before, first_difference(graph_shape(), before))
    fresh_graph()
    width, right, post, rung, step, rungs, posts, choice, mesh, output = [add_node(name)["id"] for name in (
        "float", "math", "box", "box", "frame", "repeat_part", "transform_part", "switch_part", "part_to_geometry", "output")]
    set_param(width, {"value": 2.0})
    set_param(right, {"operation": 2, "b": 0.5})
    set_param(post, {"lo": [-1.0, 0.0, -0.1], "hi": [-0.9, 3.0, 0.1]})
    set_param(rung, {"lo": [-0.9, 0.3, -0.05], "hi": [0.9, 0.4, 0.05], "slot": 1, "map_mode": "along"})
    set_param(step, {"origin": [0.0, 0.5, 0.0]})
    set_param(rungs, {"count": 5})
    set_param(posts, {"translation": [1.9, 0.0, 0.0]})
    set_param(choice, {"index": 1})
    for link_ in ((width, right, 0), (right, rung, 4), (rung, rungs, 0), (step, rungs, 2), (post, posts, 0), (rung, choice, 1), (rungs, choice, 2),
                  (post, mesh, 0), (posts, mesh, 0), (choice, mesh, 0), (mesh, output, 0)):
        connect(link_[0], 0, link_[1], link_[2])
    check(S, "two posts and five rungs are one mesh", geometry_counts(mesh) == (7 * 8, 7 * 6), str(geometry_counts(mesh)))
    set_param(choice, {"index": 0})
    check(S, "the switch takes the one rung", geometry_counts(mesh) == (3 * 8, 3 * 6), str(geometry_counts(mesh)))
    undo()
    check(S, "undo brings the five back", geometry_counts(mesh) == (7 * 8, 7 * 6), str(geometry_counts(mesh)))

    scene, carrier = scene_name_of_test(), "Part Carrier"
    bind_node(scene, carrier)
    wait_layout()
    check(S, "the mesh has the bounds of the parts", bounds(scene, carrier) == [-1.0, 0.0, -0.1, 1.0, 3.0, 0.1], str(bounds(scene, carrier)))
    set_param(width, {"value": 3.0})
    check(S, "a linked length reaches the mesh", bounds(scene, carrier) == [-1.0, 0.0, -0.1, 1.5, 3.0, 0.1], str(bounds(scene, carrier)))
    mutate("set_item_property", {"item_id": post, "property": "hi", "value": "-0.9, 3.5, 0.1"})
    check(S, "a property write reaches the box", node_by_id(get_graph(), post)["parameters"]["hi"][1] == 3.5 and bounds(scene, carrier)[4] == 3.5, str(node_by_id(get_graph(), post)["parameters"]))
    undo()

    error = connect_expect_error(rungs, 0, output, 0)
    check(S, "a part does not link to a geometry", error is not None, str(error))
    for node_id, good, bad in ((posts, {"scale": [1.0, 1.0, 1.0]}, {"scale": [-1.0, 1.0, 1.0]}), (post, {"hi": [-0.9, 3.0, 0.1]}, {"hi": [-0.9, 0.0, 0.1]}),
                               (rungs, {"count": 5}, {"count": 0})):
        set_param(node_id, bad)
        check(S, f"{bad} makes no part", geometry_counts(mesh) != (7 * 8, 7 * 6) and (("count" in bad) or len(warnings(node_id)) == 1), f"{geometry_counts(mesh)}, {warnings(node_id)}")
        set_param(node_id, good)
    set_param(rungs, {"count": 20000})
    check(S, "too many parts give no mesh and a warning", out_payload(mesh) == {"type": "empty"} and len(warnings(mesh)) == 1, f"{out_payload(mesh)}, {warnings(mesh)}")
    set_param(rungs, {"count": 5})
    check(S, "no warning is left", not any(warnings(node_id) for node_id in (post, posts, rungs, mesh)))

    previews = preview_settle()[2]
    parts = [post, rung, rungs, posts, choice, mesh]
    check(S, "every part node has a preview", all(node_id in previews for node_id in parts), str(sorted(previews)))
    screenshot("logs/smoke_parts.png")

    before_mesh, before = output_mesh(scene, carrier), graph_shape()
    instance = group_selected([width, right, post, rung, step, rungs, posts, choice, mesh])
    check(S, "a group of the nodes gives the same mesh", output_mesh(scene, carrier) == before_mesh)
    ungroup(instance["id"])
    check(S, "Ungroup gives the graph back", graph_shape() == before and output_mesh(scene, carrier) == before_mesh, first_difference(graph_shape(), before))
    # Behind another tab, as in the default layout: the sections after this one build no previews.
    call("set_window_visibility", {"title": "Texture Graph", "visible": True, "focus": True})


def section_for_each():
    """formulas and for_each_part: rows as pins, a rename and a reorder that keep links, refusals; a group that runs once per
    index, what it refuses, a nested one, save and load, copy and paste, Group Selected and Ungroup around it."""
    S = "for-each"
    palette = {entry["type"]: category["name"] for category in call("get_geometry_graph_palette")["categories"] for entry in category["entries"]}
    expected = {"formulas": "Values", "for_each_part": "Groups", "for_each_index": "Groups"}
    check(S, "the palette has each type", {name: palette.get(name) for name in expected} == expected, str({name: palette.get(name) for name in expected}))

    def pins(node_id, side="outputs"):
        return [pin["name"] for pin in node_by_id(get_graph(), node_id)[side]]

    def warnings(node_id):
        return node_by_id(get_graph(), node_id).get("warnings", [])

    def values(node_id):
        return [payload.get("value") for payload in node_by_id(get_graph(), node_id)["output_payloads"]]

    def refusal(node_id, **parameters):
        return str(call_expect_error("geometry_graph_set_parameter", {"node_id": node_id, "parameters": parameters}))

    fresh_graph()
    formulas, width, box, mesh = [add_node(name)["id"] for name in ("formulas", "float", "box", "part_to_geometry")]
    set_param(width, {"value": 4.0})
    set_param(formulas, {"inputs": [{"name": "width", "value": 1.0}, {"name": "share", "value": 0.25}],
                         "rows": ["half = width / 2", "edge = share * half", "int count = 2.6 * half", "bool wide = gt(width, 3)", "vec3 at = half; edge; 0"]})
    check(S, "each row is an output and each input a pin", pins(formulas) == ["half", "edge", "count", "wide", "at"] and pins(formulas, "inputs") == ["width", "share"], f"{pins(formulas)}, {pins(formulas, 'inputs')}")
    connect(width, 0, formulas, 0)
    connect(formulas, 0, box, 4)
    connect(formulas, 1, box, 5)
    connect(box, 0, mesh, 0)
    check(S, "a row reads the rows above it", values(formulas)[:3] == [2.0, 0.5, 5], str(values(formulas)))
    links = len(get_graph()["links"])
    depth = undo_depth()
    set_param(formulas, {"rows": ["middle = width / 2", "edge = share * middle", "int count = 2.6 * middle", "bool wide = gt(width, 3)", "vec3 at = middle; edge; 0"]})
    check(S, "a renamed row keeps its link, in one undo entry", pins(formulas)[0] == "middle" and len(get_graph()["links"]) == links and undo_depth() == depth + 1, str(pins(formulas)))
    set_param(formulas, {"rows": ["bool wide = gt(width, 3)", "middle = width / 2", "edge = share * middle"]})
    slots = {link["source_slot"] for link in get_graph()["links"] if link["source_node_id"] == formulas}
    check(S, "a moved row takes its link along", pins(formulas) == ["wide", "middle", "edge"] and slots == {1, 2}, f"{pins(formulas)}, {slots}")
    undo(2)
    check(S, "undo gives the rows and the links back", pins(formulas) == ["half", "edge", "count", "wide", "at"] and len(get_graph()["links"]) == links, str(pins(formulas)))
    rows = node_by_id(get_graph(), formulas)["parameters"]["rows"]
    for label, bad, word in (("a formula that does not read", ["half = width /", *rows[1:]], "half"), ("a row below", ["half = edge", *rows[1:]], "edge"),
                             ("a name twice", [*rows, "half = 1"], "half"), ("a linked row that goes", rows[1:], "half"), ("no name", ["= 1", *rows], "")):
        error = refusal(formulas, rows=bad)
        check(S, f"{label} is refused by name", word in error and values(formulas)[:3] == [2.0, 0.5, 5], error)
    set_param(formulas, {"rows": ["half = width / 2", "edge = 1 / (width - 4)", *rows[2:4], "vec3 at = half; 0; 0"]})
    check(S, "a row that is no number is told", any("edge" in warning for warning in warnings(formulas)), str(warnings(formulas)))
    undo()
    check(S, "and the undo clears it", not warnings(formulas), str(warnings(formulas)))

    # Inputs of a type, a component of a vec3, and names the language has.
    fresh_graph()
    typed, whole = [add_node(name)["id"] for name in ("formulas", "integer")]
    set_param(typed, {"inputs": [{"name": "sides", "type": "int", "value": 3}, {"name": "open", "type": "bool", "value": True}],
                      "rows": ["vec3 p = sides; select(open, 1, 2); 0.5", "sum = p.x + 10 * p.y"]})
    set_param(whole, {"value": 7})
    connect(whole, 0, typed, 0)
    check(S, "an int and a bool are read, and the components of a vec3", values(typed)[1] == 17.0, str(values(typed)))
    for name in ("pi", "e", "min"):
        error = refusal(typed, rows=[f"{name} = 1"])
        check(S, f"a row of the name '{name}' is refused", f"'{name}' is a function or constant" in error, error)

    # A row of boxes: a group made of a part node, a count and the index.
    fresh_graph()
    box, mesh, output, count, step = [add_node(name)["id"] for name in ("box", "part_to_geometry", "output", "integer", "float")]
    connect(box, 0, mesh, 0)
    connect(mesh, 0, output, 0)
    set_param(count, {"value": 5})
    set_param(step, {"value": 2.0})
    row = group_selected([box], "Row")["id"]
    enter(row)
    nodes = {node["type"]: node["id"] for node in get_graph()["nodes"]}
    index, place, count_input, step_input = [add_node(name)["id"] for name in ("for_each_index", "formulas", "group_input", "group_input")]
    set_param(count_input, {"name": "count", "type": "int", "order": 0, "default": 1})
    set_param(step_input, {"name": "pitch", "type": "float", "order": 1})
    set_param(place, {"inputs": [{"name": "i", "type": "int"}, {"name": "pitch", "value": 1.0}], "rows": ["low = i * pitch", "high = low + 1"]})
    for link_ in ((index, 0, place, 0), (step_input, 0, place, 1), (place, 0, nodes["box"], 1), (place, 1, nodes["box"], 4)):
        connect(*link_)
    leave()
    check(S, "the group runs once", geometry_counts(mesh) == (8, 6), str(geometry_counts(mesh)))
    set_param(row, {"for_each": True})
    connect(count, 0, row, 0)
    connect(step, 0, row, 1)
    check(S, "it runs for each index, and the parts are one mesh", geometry_counts(mesh) == (5 * 8, 5 * 6) and node_by_id(get_graph(), row)["group"]["for_each"], str(geometry_counts(mesh)))
    undo(3)
    check(S, "undo turns it off", geometry_counts(mesh) == (8, 6) and not node_by_id(get_graph(), row)["group"]["for_each"], str(geometry_counts(mesh)))
    for _ in range(3):
        mutate("redo")
    set_param(count, {"value": 0})
    check(S, "a count of 0 gives no part and no warning", geometry_counts(mesh) in (None, (0, 0)) or out_payload(mesh) == {"type": "empty"}, str(out_payload(mesh)))
    check(S, "and none on the group", not warnings(row), str(warnings(row)))
    set_param(count, {"value": 1001})
    check(S, "a count over the bound is told", any("0 to 1000" in warning for warning in warnings(row)), str(warnings(row)))
    set_param(count, {"value": 5})
    enter(row)
    set_param(place, {"rows": ["low = i * pitch", "high = low + 3 - i"]})
    leave()
    check(S, "a run without a part names its index", any("at index 3" in warning for warning in warnings(row)), str(warnings(row)))
    undo()
    check(S, "its undo gives the parts back", geometry_counts(mesh) == (5 * 8, 5 * 6) and not warnings(row), f"{geometry_counts(mesh)}, {warnings(row)}")

    scene, carrier = scene_name_of_test(), "For Each Carrier"
    bind_node(scene, carrier)
    wait_layout()

    # While no window shows the graph, a count of 0 leaves the nodes of the group waiting: the next count runs them.
    depth = undo_depth()
    enter(row)
    nodes = {node["type"]: node["id"] for node in get_graph()["nodes"]}
    still = add_node("box")["id"]  # no input and no index reaches it
    set_param(still, {"lo": [0.0, 5.0, 0.0], "hi": [1.0, 7.0, 1.0]})
    connect(still, 0, nodes["group_output"], 0)
    leave()
    both = output_mesh(scene, carrier)

    def run_hidden(change):
        """The change on a graph that no window shows and that is released; the run it causes has ended after it."""
        call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": False})  # an enter and a leave show it
        entry = wait_memory(lambda memory: is_released(memory) and not memory["resident"])
        change()
        wait_memory(lambda memory: memory["baked_revision"] > entry["baked_revision"])
        return is_released(entry) and not entry["resident"]

    set_param(count, {"value": 0})
    enter(row)
    set_param(still, {"hi": [1.0, 6.0, 1.0]})
    set_param(still, {"hi": [1.0, 7.0, 1.0]})
    leave()
    was_released = [run_hidden(undo), run_hidden(redo), run_hidden(lambda: set_param(count, {"value": 5}))]
    check(S, "a hidden graph has all parts after a count of 0", all(was_released) and output_mesh(scene, carrier, evaluated=False) == both, f"released: {was_released}")
    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": True, "focus": True})
    while undo_depth() > depth:
        undo()
    wait_layout()
    before_mesh, before = output_mesh(scene, carrier), graph_shape()
    outer = group_selected([row])["id"]
    check(S, "a group around it gives the same mesh", output_mesh(scene, carrier) == before_mesh)
    ungroup(outer)
    check(S, "Ungroup gives the graph back", graph_shape() == before and output_mesh(scene, carrier) == before_mesh, first_difference(graph_shape(), before))
    row = group_with_label("Row")
    error = call_expect_error("geometry_graph_ungroup", {"node_id": row})
    check(S, "Ungroup of the group itself is refused", "once per index" in str(error) and graph_shape() == before, str(error))
    call("geometry_graph_clipboard", {"action": "copy", "node_ids": [row]})
    pasted = call("geometry_graph_clipboard", {"action": "paste", "position": [400.0, 900.0]})["node_ids"][0]
    wait_layout()
    check(S, "a pasted one runs for each index", node_by_id(get_graph(), pasted)["group"]["for_each"], "")
    undo()
    bare = add_node("for_each_part")["id"]
    check(S, "one without a group says so or gives nothing", out_payload(bare) in (None, {"type": "empty"}) or warnings(bare), f"{out_payload(bare)}, {warnings(bare)}")
    undo()


def section_shape_group():
    """The parameter fields of group_input: undo, refusals, the value rows of an instance, save and load; shape_output in
    and out of a group; the order of the parts on a pin over undo, redo, save and load."""
    S = "shape-group"
    kept = scene_names()
    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": True, "focus": True})
    try:
        shape_group_fields(S)
        shape_group_output(S)
        shape_group_round_trip(S)
    finally:
        close_scenes_except(kept)
        call("set_window_visibility", {"title": "Node Properties", "visible": False})  # it covers the canvas of a later section
        call("set_window_visibility", {"title": "Texture Graph", "visible": True, "focus": True})


SHAPE_MEMBERS = ("connector", "handle", "supply", "map_property", "detail_count", "check", "light_frame")
SHAPE_FIELDS = {"id": "smoke.crate", "kit": "smoke", "display_name": "Crate", "material_slots": ["wood", "iron"], "seam_sides": ["-y"], "collision": "box"}


def shape_group_asset():
    """Two boxes on one mesh, the second one as wide as the first input. The outputs of the group are size and the mesh of the shape."""
    return group_asset("Shape", [
        ("group_input",      {"name": "width", "type": "float", "order": 0, "default": 0.5, "description": "Size along X", "unit": "m", "min": 0.25, "max": 0.75,
                              "default_scale": "modules", "derive": {"min": 0.3, "max": 0.7, "step": 0.1}}),
        ("group_input",      {"name": "slot", "type": "int", "order": 1, "default": 0, "labels": ["wood", "iron"], "text": "unless_default"}),
        ("group_input",      {"name": "plain", "type": "float", "order": 2, "default": 0.5}),
        ("box",              {}),
        ("box",              {"lo": [0.0, 1.0, 0.0], "hi": [0.9, 1.5, 0.5]}),
        ("shape_output",     SHAPE_FIELDS),
        ("group_output",     {"name": "size", "type": "float"}),
        ("connector",        {"name": "right", "order": 1, "types": ["generic", "wall"], "outward": [1.0, 0.0, 0.0]}),
        ("connector",        {"name": "base", "order": 0, "types": ["wall-floor"], "outward": [0.0, -1.0, 0.0], "up": [0.0, 0.0, 1.0]}),
        ("handle",           {"order": 0, "side": "+x"}),
        ("supply",           {"property": "child.length", "priority": 2}),
        ("group_input",      {"name": "seed", "type": "int", "order": 3, "default": 1, "min": 0, "max": 1000}),
        ("map_property",     {"property": "child.length"}),
        ("detail_count",     {"least": 3}),
        ("group_input",      {"name": "count", "type": "int", "order": 4, "default": 8, "min": 3, "max": 64}),
        ("check",            {"b": 0.1, "message": "width {a} m is less than {b} m"}),
        ("light_frame",      {"position": [0.0, 1.0, 0.0]}),
    ], [(0, 0, 4, 4), (3, 0, 5, 0), (4, 0, 5, 0), (0, 0, 6, 0), (0, 0, 7, 1), (0, 0, 10, 1),
        (11, 0, 0, 0), (0, 0, 9, 0), (7, 0, 10, 0), (0, 0, 12, 0), (14, 0, 13, 0),  # the seed, and what a member refers to
        (7, 0, 5, 9), (8, 0, 5, 9), (9, 0, 5, 10), (10, 0, 5, 11), (12, 0, 5, 12), (13, 0, 5, 13), (0, 0, 15, 0), (15, 0, 5, 14), (16, 0, 5, 15)])  # the members of the shape


def shape_group_fields(S):
    fresh_graph()
    instance = add_group(shape_group_asset(), "smoke_shape")["id"]
    enter(instance)
    wait_layout()  # a layout step would drop what undo left to redo
    node = next(n["id"] for n in get_graph()["nodes"] if n["parameters"].get("name") == "plain")
    fields = lambda: node_by_id(get_graph(), node)["parameters"]
    before = fields()
    check(S, "an input without the fields shows none", before == {"name": "plain", "type": "float", "order": 2, "default": 0.5}, str(before))
    stated = {"description": "An angle", "unit": "degrees", "min": 0.0, "max": 90.0}
    set_param(node, stated)
    check(S, "the fields are taken and the rest is kept", fields() == {**before, **stated}, str(fields()))
    undo()
    check(S, "undo removes them", fields() == before, str(fields()))
    redo()
    check(S, "redo gives them again", fields() == {**before, **stated}, str(fields()))
    depth = undo_depth()
    for bad, message in (({"min": 100.0}, "is empty"), ({"max": None}, "both 'min' and 'max'"), ({"unit": "feet"}, "is no unit"), ({"labels": ["a"]}, "needs an int input")):
        error = call_expect_error("geometry_graph_set_parameter", {"node_id": node, "parameters": bad})
        check(S, f"{bad} is refused", error is not None and message in error and fields() == {**before, **stated} and undo_depth() == depth, str(error))
    leave()

    # The rows of the instance: a long drag ends at the range.
    mutate("set_window_visibility", {"title": "Geometry Graph", "visible": True, "focus": True})
    mutate("set_window_visibility", {"title": "Node Properties", "visible": True, "focus": True})
    call("geometry_graph_select_nodes", {"node_ids": [instance]})
    wait_frames(30)
    screenshot("logs/smoke_shape_values.png")
    def find_row(name):
        rows = call("get_imgui_items", {"window": "Node Properties", "limit": 2000})["items"]
        return next((i for i in rows if (i.get("label") or "").removeprefix("* ") == name), None), rows

    for name, distance, expected in (("width", 200, 0.75), ("width", -300, 0.25), ("plain", 300, 90.0)):
        field, rows = find_row(name)
        if field is not None:  # it may be below the edge of a small window
            call("imgui_scroll_to_item", {"window": "Node Properties", "label": field["label"]})
            field, rows = find_row(name)
        if not check(S, f"the row of '{name}' is shown", field is not None, str([i.get("label") for i in rows])):
            continue
        depth = undo_depth()
        call("mouse_drag", {"from": [field["center_x"], field["center_y"]], "to": [field["center_x"] + distance, field["center_y"]], "frames": 20})
        value = node_by_id(get_graph(), instance)["parameters"]["values"].get(name)
        check(S, f"a drag of '{name}' by {distance} ends at {expected}", value == expected and undo_depth() == depth + 1, str(value))
    rows = call("get_imgui_items", {"window": "Node Properties", "limit": 2000})["items"]
    field = next(i for i in rows if (i.get("label") or "").removeprefix("* ") == "slot")
    call("mouse_click", {"x": field["center_x"], "y": field["center_y"]})
    wait_frames(5)
    screenshot("logs/smoke_shape_labels.png")
    depth = undo_depth()
    call("imgui_click", {"label": "iron"})
    wait_frames(5)
    check(S, "the row of 'slot' offers its labels", node_by_id(get_graph(), instance)["parameters"]["values"].get("slot") == 1 and undo_depth() == depth + 1,
          str(node_by_id(get_graph(), instance)["parameters"]["values"]))
    enter(instance)
    call("geometry_graph_select_nodes", {"node_ids": [next(n["id"] for n in get_graph()["nodes"] if n["parameters"].get("name") == "width")]})
    wait_frames(30)
    screenshot("logs/smoke_shape_input.png")
    call("geometry_graph_select_nodes", {"node_ids": [node_of_type("shape_output")]})
    wait_frames(30)
    screenshot("logs/smoke_shape_output.png")
    leave()


def shape_group_output(S):
    fresh_graph()
    palette = {entry["type"]: category["name"] for category in call("get_geometry_graph_palette")["categories"] for entry in category["entries"]}
    for type_name in ("shape_output", *SHAPE_MEMBERS, "agent", "detail"):
        error = call_expect_error("geometry_graph_add_node", {"type": type_name})
        check(S, f"{type_name} is offered, and refused at top level", palette.get(type_name) == "Kit Shape" and error is not None and "belongs in a group" in error
              and get_graph()["nodes"] == [], str(error))
    instance = add_group(shape_group_asset(), "smoke_shape")["id"]
    outputs = [(pin["name"], pin["key"]) for pin in node_by_id(get_graph(), instance)["outputs"]]
    check(S, "an instance has the output of the group and the mesh of the shape", outputs == [("size", 2), ("mesh", 1)], str(outputs))
    enter(instance)
    wait_layout()
    shape = node_of_type("shape_output")
    node = node_by_id(get_graph(), shape)
    check(S, "it has nine inputs of values, seven of members, and no output",
          [pin["name"] for pin in node["inputs"][9:]] == ["connectors", "handles", "supplies", "properties", "detail counts", "checks", "light frames"] and node["outputs"] == [] and not node.get("warnings"), str(node))
    error = call_expect_error("geometry_graph_add_node", {"type": "shape_output"})
    check(S, "a second one is refused", error is not None and "has one 'shape_output'" in error, str(error))
    for name, value in (("collision", "sphere"), ("material_slots", "wood"), ("seam_sides", ["up"])):
        error = call_expect_error("geometry_graph_set_parameter", {"node_id": shape, "parameters": {name: value}})
        check(S, f"{name} {value} is refused", error is not None and f"'{name}' must be" in error, str(error))
    shape_group_members(S)
    shape_group_canvas_rows(S, shape)
    shape_group_pin_kinds(S)
    before = node["parameters"]
    set_param(shape, {"material_slots": [], "wind": {"flexibility": 0.5}})
    changed = node_by_id(get_graph(), shape)
    check(S, "a shape without a slot warns", any("no material slot" in warning for warning in changed.get("warnings", [])), str(changed.get("warnings")))
    undo()
    check(S, "undo gives the fields back", node_by_id(get_graph(), shape)["parameters"] == before)
    call("geometry_graph_clipboard", {"action": "copy", "node_ids": [shape]})
    for label, message in (("of a second one", "has one 'shape_output'"), ("at top level", "belongs in a group")):
        mark = log_size()
        error = call_expect_error("geometry_graph_clipboard", {"action": "paste", "position": [0.0, 900.0]})
        check(S, f"a paste {label} is refused", error is not None and message in log_tail(mark), str(error))
        if label == "of a second one":
            leave()
    depth = undo_depth()
    error = call_expect_error("geometry_graph_ungroup", {"node_id": instance})
    check(S, "Ungroup that would put it at top level is refused", error is not None and "belongs in a group" in error and undo_depth() == depth, str(error))


def shape_group_canvas_rows(S, shape):
    """The rows of the inputs on the canvas, named as their pins; a constant is dragged there."""
    call("geometry_graph_set_view", {"zoom": 0.25})
    wait_frames(5)
    screenshot("logs/smoke_shape_canvas.png")
    rows = {(i.get("label") or "").removeprefix("* "): i for i in call("get_imgui_items", {"window": GRAPH_WINDOW, "limit": 4000})["items"]}
    names = {"ceiling scale", "low x", "high z", "length"}  # shape_output, box, supply
    if not check(S, "the inputs of one number have an editor on the canvas named as their pin", names <= rows.keys(), str(sorted(rows))):
        return
    x, y = rows["ceiling scale"]["center_x"], rows["ceiling scale"]["center_y"]
    depth = undo_depth()
    call("mouse_drag", {"from": [x, y], "to": [x + 60, y], "frames": 10})
    value = node_by_id(get_graph(), shape)["parameters"]["ceiling_scale"]
    check(S, "a drag of its row on the canvas changes the ceiling scale in one undo step", value > 1.0 and undo_depth() == depth + 1, f"{value}, {undo_depth() - depth} steps")
    undo()
    check(S, "undo gives the ceiling scale back", node_by_id(get_graph(), shape)["parameters"]["ceiling_scale"] == 1.0)


def shape_group_pin_kinds(S):
    """The kinds of pins the canvas hides, with their links and nodes (the popup: scripts/schematic_verify.py --only-pin-kinds)."""
    def view(**arguments):
        reply = call("geometry_graph_set_view", {"zoom": 0.25, **arguments})
        wait_frames(5)
        return [kind["name"] for kind in reply["pin_kinds"] if not kind["shown"]], reply["hidden_node_ids"]

    ids = lambda *types: sorted(n["id"] for n in get_graph()["nodes"] if n["type"] in types)
    rows = lambda: {(i.get("label") or "").removeprefix("* ") for i in call("get_imgui_items", {"window": GRAPH_WINDOW, "limit": 4000})["items"]}
    before, depth = graph_shape(), undo_depth()
    check(S, "all kinds of pins are shown at first", view() == ([], []), str(view()))
    kinds = {kind["name"] for kind in call("geometry_graph_set_view", {"zoom": 0.25})["pin_kinds"]}
    check(S, "the kinds are those of the graph's pins", {"float", "int", "part", "connector", "handle", "supply", "property", "detail_count", "check", "light_frame"} <= kinds and "curve" not in kinds, str(sorted(kinds)))
    for name, type_name in (("handle", "handle"), ("property", "map_property"), ("detail_count", "detail_count"), ("connector", "connector"),
                            ("check", "check"), ("light_frame", "light_frame")):
        # The input 'count' goes to the detail count alone, so it goes with it.
        expected = sorted(ids(type_name) + ([node_named("count")] if name == "detail_count" else []))
        check(S, f"without the pins of {name} its nodes are hidden, and what leads to them alone", view(hidden_pin_kinds=[name]) == ([name], expected), str(view()))
    members = ids(*SHAPE_MEMBERS)
    view(hidden_pin_kinds=[])
    selected = call("geometry_graph_select_nodes", {"node_ids": members})["selected_count"]
    wait_frames(5)
    hidden = view(hidden_pin_kinds=["connector", "handle", "supply", "property", "detail_count", "check", "light_frame"])
    check(S, "without the pins of members the graph of the mesh is left", set(members) <= set(hidden[1]) and not set(hidden[1]) & set(ids("box", "shape_output", "group_output")), str(hidden))
    check(S, "the rows of the hidden nodes are not on the canvas", "length" not in rows() and {"ceiling scale", "low x"} <= rows(), str(sorted(rows())))
    deleted = call("delete_selected_graph_items", {"graph_mesh": _current_graph_name, "scene_name": scene_name_of_test()})
    check(S, "a hidden node loses its selection, so Delete does not reach it", selected == len(members) and not deleted["deleted"] and graph_shape() == before, f"{selected}, {deleted}")
    error = call_expect_error("geometry_graph_set_view", {"zoom": 0.25, "hidden_pin_kinds": ["float", "rope"]})
    check(S, "an unknown kind is refused, and the choice stays", error is not None and "no pins of the kind 'rope'" in error and view() == hidden, str(error))
    check(S, "an empty list shows all again", view(hidden_pin_kinds=[]) == ([], []) and "length" in rows(), str(view()))
    check(S, "the choice changes no graph and is no undo entry", graph_shape() == before and undo_depth() == depth, first_difference(graph_shape(), before))


def shape_group_members(S):
    """The member nodes of the entered group: pins, refusals, warnings, and their order over undo and redo."""
    connector = lambda name: next(n for n in get_graph()["nodes"] if n["type"] == "connector" and n["parameters"]["name"] == name)
    members = lambda: sorted(json.dumps([n["type"], n["parameters"]], sort_keys=True) for n in get_graph()["nodes"] if n["type"] in SHAPE_MEMBERS)
    right, handle, supply = connector("right"), node_of_type("handle"), node_of_type("supply")
    nodes = [node_by_id(get_graph(), node_of_type(type_name)) for type_name in SHAPE_MEMBERS]
    check(S, "a connector has seven inputs, a handle and a light frame six, a check five, a supply two, the others one", [len(n["inputs"]) for n in nodes] == [7, 6, 2, 1, 1, 5, 6]
          and all(len(n["outputs"]) == 1 and not n.get("warnings") for n in nodes), str([(n["type"], n.get("warnings")) for n in nodes]))
    shape_group_member_links(S)
    before = members()
    for node_id, name, value in ((right["id"], "types", ["door"]), (right["id"], "outward", [1.0]), (handle, "side", "up"), (supply, "property", "color"),
                                 (node_of_type("check"), "failure", "equal"), (node_of_type("light_frame"), "type", "area")):
        error = call_expect_error("geometry_graph_set_parameter", {"node_id": node_id, "parameters": {name: value}})
        check(S, f"{name} {value} is refused", error is not None and f"'{name}' must be" in error and members() == before, str(error))
    set_param(right["id"], {"up": [2.0, 0.0, 0.0]})
    warnings = node_by_id(get_graph(), right["id"]).get("warnings", [])
    check(S, "a connector whose axes are along each other warns", len(warnings) == 1 and "is along its outward axis" in warnings[0], str(warnings))
    undo()
    for name in ("base", "right"):
        mutate("geometry_graph_remove_node", {"node_id": connector(name)["id"]})
        undo()
        check(S, f"undo of the removal of '{name}' keeps the members and their orders", members() == before, str(members()))
        redo()
        undo()
        check(S, f"and so does the undo of its redo, '{name}'", members() == before, str(members()))
    for name in SHAPE_MEMBERS:
        call("geometry_graph_select_nodes", {"node_ids": [node_of_type(name)]})
        wait_frames(30)
        screenshot(f"logs/smoke_shape_{name}.png")


def shape_group_member_links(S):
    """A member without a link to the shape_output, one without the link it needs, one with a link from another node."""
    warnings = lambda node_id: node_by_id(get_graph(), node_id).get("warnings", [])
    shape = node_of_type("shape_output")
    other = add_node("math")["id"]
    wait_layout()
    before = graph_shape()
    for type_name, message in (("handle", "the pin 'parameter' has no link"), ("supply", "the pin 'connector' has no link"),
                               ("map_property", "the pin 'parameter' has no link"), ("detail_count", "the pin 'parameter' has no link")):
        node = node_of_type(type_name)
        outgoing = next(link for link in get_graph()["links"] if link["source_node_id"] == node)
        source = next(link for link in get_graph()["links"] if (link["sink_node_id"], link["sink_slot"]) == (node, 0))["source_node_id"]
        disconnect(node, 0, shape, outgoing["sink_slot"])
        check(S, f"a {type_name} without a link to the shape_output warns", warnings(node) == ["Not of the shape: link it to the Shape Output"], str(warnings(node)))
        undo()
        disconnect(source, 0, node, 0)
        check(S, f"a {type_name} that refers to nothing warns", warnings(node) == [message], str(warnings(node)))
        undo()
        check(S, f"undo gives the links of the {type_name} back", graph_shape() == before and warnings(node) == [], first_difference(graph_shape(), before))
    handle = node_of_type("handle")
    disconnect(node_named("width"), 0, handle, 0)
    connect(other, 0, handle, 0)
    check(S, "a handle that takes a value in place of a parameter warns", len(warnings(handle)) == 1 and "comes from a Group Input" in warnings(handle)[0], str(warnings(handle)))
    undo()
    undo()
    # An input with a derive rule has the pin for the seed, one without has none.
    width, plain = node_named("width"), node_named("plain")
    pins = lambda node_id: [pin["name"] for pin in node_by_id(get_graph(), node_id)["inputs"]]
    check(S, "an input with a derive rule has a pin for the seed", (pins(width), pins(plain)) == (["seed"], []), f"{pins(width)}, {pins(plain)}")
    error = call_expect_error("geometry_graph_set_parameter", {"node_id": width, "parameters": {"derive": None}})
    check(S, "a rule whose seed is linked is not taken away", error is not None and "the seed is linked" in error and pins(width) == ["seed"], str(error))
    mutate("geometry_graph_remove_node", {"node_id": other})


def node_named(name):
    """The input of the entered group."""
    return next(n["id"] for n in get_graph()["nodes"] if n["type"] == "group_input" and n["parameters"].get("name") == name)


def shape_group_round_trip(S):
    kept = scene_names()
    scene = create_scene()
    graph_name = "Smoke Shape Group"
    mutate("create_graph_mesh", {"name": graph_name, "scene_name": scene})
    instance = add_group(shape_group_asset(), "smoke_shape")["id"]
    connect(instance, 1, add_node("output")["id"], 0)
    carrier = "Shape Carrier"
    mutate("create_node", {"name": carrier, "scene_name": scene})
    wait_for_scene_node(scene, carrier)
    mutate("set_node_graph_mesh", {"scene_name": scene, "node_name": carrier, "graph_mesh": graph_name})
    old = output_mesh(scene, carrier)
    enter(instance)
    wait_layout()
    mesh = node_of_type("shape_output")
    first, second = order_of(mesh)
    width = next(n["id"] for n in get_graph()["nodes"] if n["parameters"].get("name") == "width")
    for label, edit in (("another link", lambda: disconnect(width, 0, second, 4)), ("the first part's link", lambda: disconnect(first, 0, mesh, 0)),
                        ("the first part", lambda: mutate("geometry_graph_remove_node", {"node_id": first}))):
        edit()
        edited = output_mesh(scene, carrier)
        undo()
        # A removed node has a new id after the undo.
        check(S, f"undo of a removal of {label} keeps the order of the parts", order_of(mesh)[1:] == [second] and output_mesh(scene, carrier) == old and edited != old, str(order_of(mesh)))
        redo()
        check(S, f"redo of a removal of {label}", output_mesh(scene, carrier) == edited)
        undo()
        check(S, f"undo of the redo of a removal of {label}", order_of(mesh)[1:] == [second] and output_mesh(scene, carrier) == old, str(order_of(mesh)))
    first = order_of(mesh)[0]
    disconnect(first, 0, mesh, 0)
    connect(first, 0, mesh, 0)
    moved = output_mesh(scene, carrier)
    check(S, "a relinked part moves to the end", order_of(mesh) == [second, first] and moved != old, str(order_of(mesh)))
    leave()
    before = group_state()
    with tempfile.TemporaryDirectory(prefix="erhe_shape_group_") as temporary_dir:
        path = pathlib.Path(temporary_dir) / "smoke_shape_group.glb"
        wait_for_save(call, mutate("save_scene", {"scene_name": scene, "path": str(path)}))
        asset = saved_graph(read_glb_json(path), graph_name)["groups"][0]["asset"]
        saved = next(n["parameters"] for n in asset["nodes"] if n["parameters"].get("name") == "width")
        check(S, "the fields are saved", saved == shape_group_asset()["nodes"][0]["parameters"], str(saved))
        close_scenes_except(kept)
        loaded = load_graph_scene(S, path, graph_name)
        after = group_state()
        check(S, "a reload keeps the group", after == before, first_difference(after, before))
        elements = lambda mesh_: {domain: [page["elements"] for page in pages] for domain, pages in mesh_.items()}
        reloaded = output_mesh(loaded, carrier)
        check(S, "and the order of the parts", elements(reloaded) == elements(moved), first_difference(elements(reloaded), elements(moved)))
        close_scenes_except(kept)


def section_parameter_sweeps():
    """Sweep valid edge values on every parameter of every node type;
    verify re-evaluation and undo/redo of each change."""
    S = "param-sweep"

    def sweep(node_id, params_a, params_b, verify=None, label=""):
        # params_a then params_b; undo -> back to a-state; redo -> b-state
        set_param(node_id, params_a)
        state_a = node_by_id(get_graph(), node_id)["parameters"]
        set_param(node_id, params_b)
        state_b = node_by_id(get_graph(), node_id)["parameters"]
        ok = True
        for key, value in params_b.items():
            if state_b.get(key) != value and not isinstance(value, float):
                ok = False
        undo(1)
        state_after_undo = node_by_id(get_graph(), node_id)["parameters"]
        redo(1)
        state_after_redo = node_by_id(get_graph(), node_id)["parameters"]
        round_trip = (state_after_undo == state_a) and (state_after_redo == state_b)
        extra_ok = verify() if verify else True
        check(S, f"{label} sweep+undo/redo", ok and round_trip and extra_ok,
              f"a={state_a} b={state_b} undo={state_after_undo}")

    fresh_graph()
    box = add_node("mesh_box")["id"]
    output = add_node("output")["id"]
    connect(box, 0, output, 0)
    sweep(box, {"size": [0.1, 0.1, 0.1], "subdivisions": [1, 1, 1], "power": 1.0},
               {"size": [4.0, 2.0, 1.0], "subdivisions": [3, 2, 1], "power": 0.5},
          verify=lambda: geometry_counts(box)[0] > 26, label="box size/steps/power")

    fresh_graph()
    sphere = add_node("mesh_sphere")["id"]
    output = add_node("output")["id"]
    connect(sphere, 0, output, 0)
    params = node_by_id(get_graph(), sphere)["parameters"]
    print(f"  (sphere parameters: {params})")
    def edge_values(parameters, float_value, int_value, flip_bools):
        swept = {}
        for key, value in parameters.items():
            if isinstance(value, bool):
                swept[key] = (not value) if flip_bools else value
            elif isinstance(value, float):
                swept[key] = float_value
            elif isinstance(value, int):
                swept[key] = int_value
            else:
                swept[key] = value
        return swept

    params = node_by_id(get_graph(), sphere)["parameters"]
    a = edge_values(params, 0.25, 3, False)
    b = edge_values(params, 3.0, 16, True)
    sweep(sphere, a, b, verify=lambda: geometry_counts(sphere)[0] > 0, label="sphere all")

    fresh_graph()
    formulas = add_node("formulas")["id"]
    sweep(formulas, {"inputs": [], "rows": ["x = 1"]},
                    {"inputs": [{"name": f"a{i}", "value": float(i)} for i in range(32)], "rows": [f"{('int ', 'bool ', '')[i % 3]}x{i} = a{i} + {i}" for i in range(32)]},
          verify=lambda: len(node_by_id(get_graph(), formulas)["outputs"]) == 32, label="formulas from 1 row to 32")
    row = add_node("for_each_part")["id"]
    sweep(row, {"for_each": False}, {"for_each": True}, label="for_each_part on")

    for prim in ("mesh_torus", "mesh_cone", "mesh_disc"):
        fresh_graph()
        node = add_node(prim)["id"]
        output = add_node("output")["id"]
        connect(node, 0, output, 0)
        params = node_by_id(get_graph(), node)["parameters"]
        print(f"  ({prim} parameters: {params})")
        a = edge_values(params, 0.3, 3, False)
        b = edge_values(params, 2.5, 12, True)
        sweep(node, a, b, verify=lambda n=node: geometry_counts(n)[0] > 0, label=f"{prim} all")

    # Subdivide: mode 0/1, iterations edge 0 and 6 (on a small box).
    fresh_graph()
    box = add_node("mesh_box")["id"]
    sub = add_node("subdivide")["id"]
    output = add_node("output")["id"]
    connect(box, 0, sub, 0)
    connect(sub, 0, output, 0)
    sweep(sub, {"mode": 0, "iterations": 0}, {"mode": 1, "iterations": 2},
          verify=lambda: geometry_counts(sub)[0] > 26, label="subdivide mode/iterations")
    set_param(sub, {"mode": 0, "iterations": 0})
    counts_0 = geometry_counts(sub)
    check(S, "subdivide 0 iterations passes through", counts_0 == (26, 24), f"counts={counts_0}")

    # Conway: all 9 operators.
    fresh_graph()
    box = add_node("mesh_box")["id"]
    conway = add_node("conway")["id"]
    output = add_node("output")["id"]
    connect(box, 0, conway, 0)
    connect(conway, 0, output, 0)
    params = node_by_id(get_graph(), conway)["parameters"]
    print(f"  (conway parameters: {params})")
    all_ok = True
    for op_index in range(9):
        set_param(conway, {"operation": op_index})
        counts = geometry_counts(conway)
        if counts is None or counts[0] == 0:
            all_ok = False
            print(f"  conway operation {op_index}: FAILED counts={counts}")
        undo(1)
    check(S, "conway all 9 operators produce geometry (each undone)", all_ok)
    sweep(conway, {"kis_height": 0.0, "truncate_ratio": 0.1, "chamfer_ratio": 0.1, "gyro_ratio": -0.45},
                  {"kis_height": 1.0, "truncate_ratio": 0.45, "chamfer_ratio": 0.9, "gyro_ratio": 0.45},
          verify=lambda: geometry_counts(conway)[0] > 0, label="conway ratios")

    # Per-operator Conway node types (palette "Conway" group): each operator
    # is its own factory type; the legacy "conway" node (exercised above)
    # still loads and adopts its "operation" parameter.
    all_ok = True
    for type_name in ("conway_ambo", "conway_dual", "conway_join", "conway_kis", "conway_meta",
                      "conway_subdivide", "conway_truncate", "conway_chamfer", "conway_gyro"):
        fresh_graph()
        box = add_node("mesh_box")["id"]
        node = add_node(type_name)["id"]
        output = add_node("output")["id"]
        connect(box, 0, node, 0)
        connect(node, 0, output, 0)
        counts = geometry_counts(node)
        if counts is None or counts[0] == 0:
            all_ok = False
            print(f"  {type_name}: FAILED counts={counts}")
    check(S, "per-operator conway node types produce geometry", all_ok)

    # Transform.
    fresh_graph()
    box = add_node("mesh_box")["id"]
    tr = add_node("transform")["id"]
    output = add_node("output")["id"]
    connect(box, 0, tr, 0)
    connect(tr, 0, output, 0)
    sweep(tr, {"translation": [0.0, 0.0, 0.0], "rotation": [0.0, 0.0, 0.0], "scale": [1.0, 1.0, 1.0]},
              {"translation": [5.0, -3.0, 2.0], "rotation": [45.0, 90.0, -30.0], "scale": [2.0, 0.5, 3.0]},
          verify=lambda: geometry_counts(tr) == (26, 24), label="transform trs")

    # Distribute / instance.
    fresh_graph()
    sphere = add_node("mesh_sphere")["id"]
    dist = add_node("distribute")["id"]
    box = add_node("mesh_box")["id"]
    inst = add_node("instance")["id"]
    real = add_node("realize")["id"]
    output = add_node("output")["id"]
    connect(sphere, 0, dist, 0)
    connect(dist, 0, inst, 0)
    connect(box, 0, inst, 1)
    connect(inst, 0, real, 0)
    connect(real, 0, output, 0)
    sweep(dist, {"count": 0, "seed": 0}, {"count": 20, "seed": 42},
          verify=lambda: out_payload(dist).get("point_count") == 20, label="distribute count/seed")
    sweep(inst, {"scale": 0.01, "align": True}, {"scale": 2.0, "align": False},
          verify=lambda: out_payload(inst).get("instance_count") == 20, label="instance scale/align")

    # Boolean all modes.
    fresh_graph()
    box_a = add_node("mesh_box")["id"]
    box_b = add_node("mesh_box")["id"]
    tr = add_node("transform")["id"]
    boolean = add_node("mesh_boolean")["id"]
    output = add_node("output")["id"]
    set_param(tr, {"translation": [0.5, 0.5, 0.5]})
    connect(box_a, 0, boolean, 0)
    connect(box_b, 0, tr, 0)
    connect(tr, 0, boolean, 1)
    connect(boolean, 0, output, 0)
    params = node_by_id(get_graph(), boolean)["parameters"]
    print(f"  (boolean parameters: {params})")
    all_ok = True
    for mode in range(3):
        set_param(boolean, {"operation": mode})
        counts = geometry_counts(boolean)
        if counts is None or counts[0] == 0:
            all_ok = False
            print(f"  boolean operation {mode}: FAILED counts={counts}")
    check(S, "boolean all modes produce geometry", all_ok)

    # Value nodes and math.
    fresh_graph()
    fv = add_node("float")["id"]
    iv = add_node("integer")["id"]
    vv = add_node("vector")["id"]
    math_node = add_node("math")["id"]
    connect(fv, 0, math_node, 0)
    sweep(fv, {"value": -100.0}, {"value": 100.0},
          verify=lambda: out_payload(fv).get("value") == 100.0, label="float value")
    sweep(iv, {"value": -5}, {"value": 9}, verify=lambda: out_payload(iv).get("value") == 9, label="integer value")
    sweep(vv, {"value": [-1.0, -2.0, -3.0]}, {"value": [1.0, 2.0, 3.0]}, label="vector value")
    params = node_by_id(get_graph(), math_node)["parameters"]
    print(f"  (math parameters: {params})")
    op_count_ok = True
    for op_index in list(range(0, 5)) + [9, 10]:  # add..power, sine, cosine
        try:
            set_param(math_node, {"operation": op_index, "a": 0.5, "b": 2.0})
            if out_payload(math_node).get("type") != "float":
                op_count_ok = False
                print(f"  math operation {op_index}: no float output")
            undo(1)
        except RuntimeError as error:
            op_count_ok = False
            print(f"  math operation {op_index}: {error}")
            break
    check(S, "math operation sweep (each undone)", op_count_ok)

    # Output node parameters.
    fresh_graph()
    box = add_node("mesh_box")["id"]
    output = add_node("output")["id"]
    connect(box, 0, output, 0)
    sweep(output, {"name": "Smoke A", "physics": False, "physics_motion": "static"},
                  {"name": "Smoke B", "physics": True, "physics_motion": "dynamic"},
          verify=current_graph_has_bake, label="output name/physics")

    # Group path parameter round trip already covered in 6e verify; sweep empty/set.
    ensure_group_assets()
    fresh_graph()
    box = add_node("mesh_box")["id"]
    group = add_node("group")["id"]
    output = add_node("output")["id"]
    connect(box, 0, group, 0)
    connect(group, 0, output, 0)
    sweep(group, {"path": ""}, {"path": "logs/geometry_smoke/smoke_group.json"},
          verify=lambda: geometry_counts(group) == (98, 96), label="group path")


def section_extra_rows():
    """The parameters without a property ("Extra" in Node Properties): an edit there is one undo entry, as on the canvas."""
    S = "extra-rows"
    fresh_graph()
    lattice = add_node("lattice")["id"]
    offsets = [0.25] + [0.0] * 23
    set_param(lattice, {"divisions": [1, 1, 1], "offsets": offsets})
    read = lambda: node_by_id(get_graph(), lattice)["parameters"]["offsets"]
    mutate("set_window_visibility", {"title": "Geometry Graph", "visible": True, "focus": True})
    mutate("set_window_visibility", {"title": "Node Properties", "visible": True, "focus": True})
    call("geometry_graph_select_nodes", {"node_ids": [lattice]})
    wait_frames(30)
    depth = undo_depth()
    # Items of the row are named by their place in it: the offset is 4 to 6, Reset all offsets the last.
    call("imgui_scroll_to_item", {"window": "Node Properties", "label": "Extra.7"})
    call("imgui_click", {"window": "Node Properties", "label": "Extra.7"})
    wait_frames(5)
    check(S, "Reset all offsets is one entry", not any(read()) and undo_depth() == depth + 1, f"{read()}, {undo_depth() - depth}")
    undo()
    check(S, "its undo gives the offsets back", read() == offsets, str(read()))
    redo()
    check(S, "its redo resets them again", not any(read()), str(read()))
    call("imgui_scroll_to_item", {"window": "Node Properties", "label": "Extra.4"})
    field = next(i for i in call("get_imgui_items", {"window": "Node Properties", "limit": 2000})["items"] if i.get("label") == "Extra.4")
    x, y = field["center_x"], field["center_y"]
    call("mouse_drag", {"from": [x, y], "to": [x + 60, y], "frames": 10})
    wait_frames(5)
    check(S, "a drag of an offset is one entry", any(read()) and undo_depth() == depth + 2, f"{read()}, {undo_depth() - depth}")
    undo()
    check(S, "and its undo takes it back", not any(read()), str(read()))
    mutate("set_window_visibility", {"title": "Node Properties", "visible": False})


# Input pins of a value type without a row that has a constant, by node type ("*" at the end: any that begins so) and pin.
LINKED_INPUT_EXEMPT = {
    ("switch_*", "option *"): "an option without a link gives nothing: it has no constant",
    ("connector", "position"): "the rows of x, y and z show it",
    ("connector", "only if"): "no constant: the row says always, true or false",
    ("light_frame", "position"): "the rows of x, y and z show it",
    ("light_frame", "only if"): "no constant: the row says always, true or false",
    ("check", "only if"): "no constant: the row says always, true or false",
    ("handle", "*"): "reads which Group Input the link comes from, not its value; the row names it",
    ("map_property", "parameter"): "reads which Group Input the link comes from, not its value; the row names it",
    ("detail_count", "parameter"): "reads which Group Input the link comes from, not its value; the row names it",
    ("group_output", "*"): "gives on what the link gives: it has no constant",
}

# The parameters under which a type shows a row for each input; more than one where they exclude each other.
LINKED_INPUT_PARAMETERS = {
    "expression": [{"formula": "a + b + c + d + e + f + g + h"}],
    "frame": [{"form": 1}, {"form": 2}, {"form": 3}, {"form": 4}],
    "extrusion": [{"end": "point", "pieces": [["0", "i+1", "i+2"]]}],
    "formula_profile": [{"rows": ["wide; i", "0; sides"], "inputs": [{"name": "wide", "value": 2.0}, {"name": "sides", "type": "int", "value": 3}, {"name": "open", "type": "bool", "value": True}]}],
    "formula_points": [{"rows": ["wide; i; j", "0; sides; 0"], "inputs": [{"name": "wide", "value": 2.0}, {"name": "sides", "type": "int", "value": 3}, {"name": "open", "type": "bool", "value": True}]}],
    "faces": [{"rows": ["0; 1; sides", "1; wide; sides"], "inputs": [{"name": "wide", "value": 2.0}, {"name": "sides", "type": "int", "value": 3}, {"name": "open", "type": "bool", "value": True}]}],
    "loft": [{"first_end": "point", "last_end": "point", "pieces": [["0", "i+1", "i+2"]]}, {"along": "longest_cell"}],
    "formulas": [{"rows": ["sum = wide + sides"], "inputs": [{"name": "wide", "value": 2.0}, {"name": "sides", "type": "int", "value": 3}, {"name": "open", "type": "bool", "value": True}]}],
    "supply": [{"property": "child.length"}],
    "group_output": [{"type": "float"}],
    "check": [{"message": "{a} {b} {c} {d}"}],
}

PIN_KINDS = {2: "float", 3: "int", 4: "bool", 5: "vec3"}  # by Geometry_pin_key
LINKED_INPUT_SOURCES = {"float": "float", "int": "integer", "bool": "bool", "vec3": "formulas"}  # not vector, whose rows are named as those of a position

# (type, pin, linked value, shown value): what the evaluation makes of a value past a limit.
LINKED_INPUT_LIMITS = [
    ("switch_part", "index", 5, 0), ("random", "index", -4, 0), ("repeat", "count", 200000, 100000), ("repeat_part", "count", -3, 0),
    ("distribute", "count", 200000, 100000), ("mesh_sphere", "slices", 1, 3), ("mesh_torus", "minor steps", 1, 3), ("subdivide", "iterations", 9, 6),
    ("sdf_grid_sphere", "radius", -1.0, 0.001), ("sdf_grid_to_mesh", "adaptivity", 2.0, 1.0), ("sdf_grid_smooth", "iterations", 50, 20), ("integer", "value", 2.6, 3),
]


def numbers_of(item):
    """The numbers an item shows; a bool is 0 or 1."""
    text = (item.get("value") or "").replace("true", "1").replace("false", "0")
    return [float(number) for number in re.findall(r"-?[0-9.]+(?:e[-+]?[0-9]+)?", text)]


def section_linked_inputs():
    """A row whose value an input pin can give, for each node type of the palette: with a link it shows what the link gives, read only,
    on the canvas and in Node Properties, and without it the constant again."""
    S = "linked-inputs"
    scene = scene_name_of_test()
    for title in (GRAPH_WINDOW, "Node Properties"):
        mutate("set_window_visibility", {"title": title, "visible": True, "focus": True})

    def exemption(type_name, pin):
        matches = lambda pattern, text: text.startswith(pattern[:-1]) if pattern.endswith("*") else text == pattern
        return next((key for key in LINKED_INPUT_EXEMPT if matches(key[0], type_name) and matches(key[1], pin)), None)

    def canvas_rows(names):
        """The items of the row of each pin; the node looked at is right of its sources."""
        rows = {}
        for item in call("get_imgui_items", {"window": GRAPH_WINDOW, "limit": 4000, "visible_only": False})["items"]:
            name = re.sub(r"\.[xyz]$", "", item.get("label") or "")
            if name in names and "value" in item:
                rows.setdefault(name, []).append(item)
        for name, found in rows.items():
            right = max(found, key=lambda item: item["x"])
            rows[name] = [item for item in found if right["x"] - item["x"] < 10 * right["height"]]  # a node is less wide
        return rows

    def properties():
        return call("get_imgui_items", {"window": "Node Properties", "limit": 4000, "visible_only": False})["items"]

    def enabled_ids():
        return {item["id"] for item in properties() if not item["status"]["disabled"]}

    def close(shown, expected):
        return len(shown) == len(expected) and all(abs(a - b) <= 0.0006 + 1e-5 * abs(b) for a, b in zip(shown, expected))

    def is_read_only(row, expected):
        return bool(row) and all(item["status"]["disabled"] and close(numbers_of(item), expected) for item in row)

    def make_source(kind, value):
        node = add_node(LINKED_INPUT_SOURCES[kind])["id"]
        set_param(node, {"rows": ["vec3 p = {}; {}; {}".format(*value)], "inputs": []} if kind == "vec3" else {"value": value})
        return node

    opened_parameters = False

    def settle():
        wait_layout()
        get_graph()
        wait_frames(3)

    def select(node_id):
        nonlocal opened_parameters
        call("geometry_graph_select_nodes", {"node_ids": [node_id]})
        wait_frames(3)
        if parameters_open() is False:
            click_parameters()
            opened_parameters = True

    def parameters_open():
        """Whether the "Parameters" header of Node Properties is open; None without one."""
        return next((item["status"]["opened"] for item in properties() if item.get("label") == "Parameters" and item["status"]["openable"]), None)

    def click_parameters():
        call("imgui_scroll_to_item", {"window": "Node Properties", "label": "Parameters"})
        call("imgui_click", {"window": "Node Properties", "label": "Parameters"})
        wait_frames(3)

    shape = group_asset("Linked Shape", [("box", {}), ("shape_output", SHAPE_FIELDS)], [(0, 0, 1, 0)])
    covered, exempted, checked_types = {}, set(), 0
    mutate("create_node", {"name": "Linked Input Mesh", "scene_name": scene})
    fresh_graph()
    ball, made = add_node("mesh_sphere")["id"], add_node("output")["id"]
    connect(ball, 0, made, 0)
    bind_node(scene, "Linked Input Mesh")

    types = [entry["type"] for category in call("get_geometry_graph_palette")["categories"] for entry in category["entries"]]
    for type_name in [*types, "smoke_values"]:
        for parameters in LINKED_INPUT_PARAMETERS.get(type_name, [{}]):
            fresh_graph()
            if type_name == "smoke_values":  # an instance of a group
                node_id = add_group(SMOKE_VALUES, "smoke_values")["id"]
            elif type_name == "for_each_part":  # its count has a row in Node Properties once it has a group
                node_id = add_group(group_asset("Linked Row", [("box", {}), ("group_output", {"name": "parts", "type": "part"}), ("group_input", {"name": "count", "type": "int", "default": 2})], [(0, 0, 1, 0)]), "smoke_linked_row")["id"]
                set_param(node_id, {"for_each": True})
            elif type_name in ("shape_output", "agent", "detail", *SHAPE_MEMBERS):  # these belong in a shape
                enter(add_group(shape, "smoke_linked_shape")["id"])
                node_id = node_of_type("shape_output") if type_name == "shape_output" else add_node(type_name)["id"]
            else:
                node_id = add_node(type_name)["id"]
            if type_name == "scene_mesh":
                parameters = {"mesh": "Linked Input Mesh Mesh"}
            if parameters:
                set_param(node_id, parameters)
            pins = [(pin["slot"], pin["name"], PIN_KINDS[pin["key"]]) for pin in node_by_id(get_graph(), node_id)["inputs"] if pin["key"] in PIN_KINDS]
            for _, name, _ in pins:
                covered.setdefault((type_name, name), False)
            if not pins:
                continue
            if type_name in ("switch_geometry", "switch_part", "switch_profile", "switch_region", "switch_selection"):  # the index reaches a linked option
                option = add_node({"switch_geometry": "mesh_box", "switch_part": "box", "switch_profile": "profile", "switch_region": "region_circle", "switch_selection": "select_tag"}[type_name])["id"]
                connect(option, 0, node_id, 6)
            checked_types += 1
            settle()
            select(node_id)
            names = {name for _, name, _ in pins}
            before = canvas_rows(names)
            stored = node_by_id(get_graph(), node_id)["parameters"]
            enabled_before = enabled_ids()
            linked, component_count = {}, 0
            for slot, name, kind in pins:
                key = exemption(type_name, name)
                if key is not None:
                    exempted.add(key)
                    covered[(type_name, name)] = True
                    check(S, f"{type_name}: the exempt pin '{name}' has no constant to edit", not any(item["status"]["inputable"] or item["status"]["checkable"] for item in before.get(name, [])), str(before.get(name)))
                    if not type_name.startswith("switch_"):
                        continue
                    constant = [0.0] * (3 if kind == "vec3" else 1)
                elif name not in before:
                    continue  # not shown at these parameters
                else:
                    covered[(type_name, name)] = True
                    if not check(S, f"{type_name}: the row of '{name}' is edited without a link", all(not item["status"]["disabled"] for item in before[name]), str(before[name])):
                        continue
                    constant = numbers_of(before[name][0])
                    if not constant:
                        constant = [0.0]
                if kind == "float":
                    value = 7.0 if type_name == "integer" else constant[0] + 0.25
                    expected = [value]
                elif kind == "int":
                    value = 1 if name == "collision" else int(constant[0]) + 1
                    expected = [0.0 if type_name == "scene_mesh" else float(value)]  # the mesh has one primitive
                elif kind == "bool":
                    value = not constant[0]
                    expected = [float(value)]
                else:
                    expected = value = [constant[0] + 0.25, constant[1] + 0.5, constant[2] + 0.75]
                source = make_source(kind, value)
                connect(source, 0, node_id, slot)
                linked[name] = (source, slot, expected)
                if key is None:
                    component_count += len(expected)
            rows_checked = {name: expected for name, (_, _, expected) in linked.items() if exemption(type_name, name) is None}
            if not linked:
                continue
            settle()
            select(node_id)
            after = canvas_rows(names)
            for name, expected in rows_checked.items():
                row = after.get(name, [])
                check(S, f"{type_name}: the row of '{name}' shows the linked value, read only", is_read_only(row, expected),
                      f"expected {expected}, {[(item.get('label'), item.get('value'), item['status']['disabled']) for item in row]}")
            shown = [item for item in properties() if item["status"]["disabled"]]
            wrong = [name for name, expected in rows_checked.items() if not any(set(map(lambda v: round(v, 3), expected)) <= {round(v, 3) for v in numbers_of(item)} for item in shown)]
            check(S, f"{type_name}: Node Properties shows the linked values, read only", not wrong, f"{wrong}: {[(item.get('label'), item.get('value')) for item in shown]}")
            if type_name not in ("smoke_values", "for_each_part"):  # there a text takes the place of the widget
                turned = enabled_before & {item["id"] for item in shown}
                check(S, f"{type_name}: Node Properties leaves none of them to edit", len(turned) >= component_count, f"{len(turned)} of {component_count}")
            check(S, f"{type_name}: the constants stay as they are", node_by_id(get_graph(), node_id)["parameters"] == stored)
            for source, slot, _ in linked.values():
                disconnect(source, 0, node_id, slot)
            get_graph()
            wait_frames(3)
            again = canvas_rows(names)
            state = lambda rows: {name: [(item.get("label"), item.get("value"), item["status"]["disabled"]) for item in rows.get(name, [])] for name in rows_checked}
            check(S, f"{type_name}: without the links the constants are back, to edit", state(again) == state(before) and enabled_before <= enabled_ids(), f"{state(again)}, before {state(before)}")
    missed = sorted(key for key, is_covered in covered.items() if not is_covered)
    check(S, "each input of a value type has a row or an exemption", not missed, str(missed))
    check(S, "each exemption is of a pin there is", exempted == set(LINKED_INPUT_EXEMPT), str(set(LINKED_INPUT_EXEMPT) - exempted))
    check(S, "the palette has types with such inputs", checked_types >= 40, str(checked_types))

    for type_name, name, value, expected in LINKED_INPUT_LIMITS:
        if type_name not in types:
            continue  # a build without OpenVDB
        fresh_graph()
        node_id = add_node(type_name)["id"]
        slot, kind = next((pin["slot"], PIN_KINDS[pin["key"]]) for pin in node_by_id(get_graph(), node_id)["inputs"] if pin["name"] == name)
        source = make_source(kind, value)
        connect(source, 0, node_id, slot)
        settle()
        row = canvas_rows({name}).get(name, [])
        check(S, f"{type_name}: '{name}' linked to {value} shows {expected}, which the node uses", is_read_only(row, [expected]), str([(item.get("value"), item["status"]["disabled"]) for item in row]))

    # A linked position shows in the rows of x, y and z, and each can have a link of its own.
    fresh_graph()
    enter(add_group(shape, "smoke_linked_shape")["id"])
    connector = add_node("connector")["id"]
    connect(make_source("vec3", [1.5, 2.5, 3.5]), 0, connector, 0)
    connect(make_source("float", 9.0), 0, connector, 2)
    settle()
    rows = canvas_rows({"x", "y", "z"})
    check(S, "connector: a linked position is in the rows of its components", all(is_read_only(rows.get(name, []), [value]) for name, value in (("x", 1.5), ("y", 9.0), ("z", 3.5))), str(rows))

    # One component of a vector linked: the others are edited in Node Properties.
    fresh_graph()
    box = add_node("mesh_box")["id"]
    connect(make_source("float", 2.5), 0, box, 1)
    settle()
    select(box)
    size = [item for item in properties() if re.fullmatch(r"Size\.[xyz]", item.get("label") or "")]
    if check(S, "mesh_box: Node Properties has the linked component of the size read only", [item["status"]["disabled"] for item in size] == [False, True, False] and numbers_of(size[1]) == [1.0, 2.5, 1.0], str(size)):
        depth = undo_depth()
        call("mouse_drag", {"from": [size[2]["center_x"], size[2]["center_y"]], "to": [size[2]["center_x"] + 60, size[2]["center_y"]], "frames": 10})
        stored = node_by_id(get_graph(), box)["parameters"]["size"]
        check(S, "mesh_box: a drag of another component leaves the constant of the linked one", stored[:2] == [1.0, 1.0] and stored[2] > 1.0 and undo_depth() == depth + 1, str(stored))
    if opened_parameters and parameters_open():  # the header stays open for the nodes of later sections
        click_parameters()
    mutate("set_window_visibility", {"title": "Node Properties", "visible": False})


def section_incremental():
    S = "incremental"
    # The per-node evaluation line is a trace of editor.graph_editor, which
    # config/editor/logging.json leaves at info so an ordinary run does not
    # carry it. Raise it for this run only.
    levels = call("set_log_levels", {"loggers": {"editor.graph_editor": "trace"}})
    check(S, "evaluation trace enabled",
          bool(levels) and any(e.get("name") == "editor.graph_editor" for e in levels.get("applied", [])),
          detail=str(levels))
    fresh_graph()
    box = add_node("mesh_box")["id"]
    sub = add_node("subdivide")["id"]
    out1 = add_node("output")["id"]
    sphere = add_node("mesh_sphere")["id"]
    conway = add_node("conway")["id"]
    out2 = add_node("output")["id"]
    connect(box, 0, sub, 0)
    connect(sub, 0, out1, 0)
    connect(sphere, 0, conway, 0)
    connect(conway, 0, out2, 0)
    set_param(out2, {"name": "Chain Two"})
    get_graph()

    mark = log_size()
    set_param(box, {"size": [2.0, 2.0, 2.0]})
    get_graph()
    wait_frames(2)
    tail = log_tail(mark)
    eval_lines = [line for line in tail.splitlines() if "evaluating node" in line]
    chain1_ids = {str(box), str(sub), str(out1)}
    chain2_ids = {str(sphere), str(conway), str(out2)}
    evaluated_ids = set()
    for line in eval_lines:
        evaluated_ids.add(line.rsplit(" ", 1)[-1])
    touched_chain2 = evaluated_ids & chain2_ids
    check(S, "editing chain 1 re-evaluates only chain 1",
          evaluated_ids and not touched_chain2 and evaluated_ids <= chain1_ids | {"?"},
          f"evaluated={sorted(evaluated_ids)} chain1={sorted(chain1_ids)} chain2={sorted(chain2_ids)}")

    mark = log_size()
    set_param(conway, {"operation": 1})
    get_graph()
    wait_frames(2)
    tail = log_tail(mark)
    eval_lines = [line for line in tail.splitlines() if "evaluating node" in line]
    evaluated_ids = {line.rsplit(" ", 1)[-1] for line in eval_lines}
    check(S, "editing chain 2 re-evaluates only conway+output",
          evaluated_ids and evaluated_ids <= {str(conway), str(out2)},
          f"evaluated={sorted(evaluated_ids)}")

    call("set_log_levels", {"loggers": {"editor.graph_editor": "info"}})


def section_structural_churn():
    S = "churn"
    fresh_graph()
    box = add_node("mesh_box")["id"]
    sub = add_node("subdivide")["id"]
    output = add_node("output")["id"]
    connect(box, 0, sub, 0)
    connect(sub, 0, output, 0)

    # 12 further undoable operations: disconnect, reconnect, remove
    # subdivide, re-add path via direct box->output, parameter edits...
    disconnect(sub, 0, output, 0)                       # 6
    connect(box, 0, output, 0)                          # 7
    set_param(box, {"size": [2.0, 1.0, 1.0]})           # 8
    disconnect(box, 0, output, 0)                       # 9
    call("geometry_graph_remove_node", {"node_id": sub})  # 10
    connect(box, 0, output, 0)                          # 11
    set_param(box, {"size": [3.0, 3.0, 3.0]})           # 12
    tr = add_node("transform")["id"]                    # 13
    disconnect(box, 0, output, 0)                       # 14
    connect(box, 0, tr, 0)                              # 15
    connect(tr, 0, output, 0)                           # 16
    set_param(tr, {"scale": [2.0, 2.0, 2.0]})           # 17

    graph_end = get_graph()
    end_nodes = len(graph_end["nodes"])
    end_links = len(graph_end["links"])
    stack = call("get_undo_redo_stack")
    print(f"  (undo stack: {json.dumps(stack)[:300]})")

    undo(17)
    graph_zero = get_graph()
    check(S, "17 undos back to empty graph", len(graph_zero["nodes"]) == 0 and len(graph_zero["links"]) == 0,
          f"nodes={len(graph_zero['nodes'])} links={len(graph_zero['links'])}")
    redo(17)
    graph_redone = get_graph()
    check(S, "17 redos restore final graph", len(graph_redone["nodes"]) == end_nodes and len(graph_redone["links"]) == end_links,
          f"nodes={len(graph_redone['nodes'])}/{end_nodes} links={len(graph_redone['links'])}/{end_links}")
    tr_counts = geometry_counts(tr)
    check(S, "redone chain evaluates", tr_counts is not None and tr_counts[0] == 26, f"counts={tr_counts}")

    # Removal of a linked middle node restores links on undo.
    fresh_graph()
    box = add_node("mesh_box")["id"]
    sub = add_node("subdivide")["id"]
    output = add_node("output")["id"]
    connect(box, 0, sub, 0)
    connect(sub, 0, output, 0)
    links_before = len(get_graph()["links"])
    call("geometry_graph_remove_node", {"node_id": sub})
    links_removed = len(get_graph()["links"])
    undo(1)
    graph_restored = get_graph()
    check(S, "middle node removal + undo restores links",
          links_before == 2 and links_removed == 0 and len(graph_restored["links"]) == 2,
          f"before={links_before} removed={links_removed} restored={len(graph_restored['links'])}")


def section_output_edge_cases():
    """Output node edge cases under the asset model: the bake follows the
    output node's existence and connect state on a BOUND scene node (the
    output itself never creates scene content)."""
    S = "output-node"
    sn = scene_name_of_test()
    fresh_graph()
    asset_name = _current_graph_name
    box = add_node("mesh_box")["id"]
    out1 = add_node("output")["id"]
    connect(box, 0, out1, 0)
    get_graph()  # evaluation barrier
    check(S, "connected output publishes a bake", current_graph_has_bake())

    # Adding a graph never touches the scene: only an explicit bind does.
    mutate("create_node", {"name": "Out Edge Node", "scene_name": sn})
    check(S, "bound scene node created", wait_for_scene_node(sn, "Out Edge Node"))
    mutate("set_node_graph_mesh", {"node_name": "Out Edge Node", "graph_mesh": asset_name, "scene_name": sn})
    get_graph()
    check(S, "bound node materializes the bake", controlled_mesh_facets(sn, "Out Edge Node") == 24,
          f"mesh={controlled_mesh(sn, 'Out Edge Node')}")

    def bound_mesh_facets():
        return controlled_mesh_facets(sn, "Out Edge Node")

    # Removing the output node publishes an empty bake -> the bound node's
    # controlled mesh clears (primitives dropped, attachment kept); undo
    # restores it.
    call("geometry_graph_remove_node", {"node_id": out1})
    get_graph()
    gone = not bound_mesh_facets()  # None (no mesh) or 0 (cleared)
    undo(1)
    get_graph()
    back = bound_mesh_facets() == 24
    check(S, "output removal clears the bound mesh; undo restores it", gone and back, f"gone={gone} back={back}")

    # Disconnecting the input publishes an empty bake (attachment stays,
    # controlled mesh clears); reconnect restores.
    disconnect(box, 0, out1, 0)
    get_graph()
    binding = graph_mesh_binding(sn, "Out Edge Node")
    facets = bound_mesh_facets()
    check(S, "disconnected output keeps the binding, clears mesh",
          (binding == asset_name) and not facets, f"binding={binding} facets={facets}")
    connect(box, 0, out1, 0)
    get_graph()
    check(S, "reconnect restores the bound mesh", bound_mesh_facets() == 24, f"facets={bound_mesh_facets()}")

    # Cleanup: unbind so later sections see a plain node.
    mutate("set_node_graph_mesh", {"node_name": "Out Edge Node", "graph_mesh": "", "scene_name": sn})


def section_multilink_partial_disconnect():
    """Disconnect ONE link of a multi-link pin; the merged output must
    shrink by exactly that input's contribution, with undo/redo."""
    S = "multilink"

    # Join with 3 inputs.
    fresh_graph()
    box = add_node("mesh_box")["id"]
    sphere = add_node("mesh_sphere")["id"]
    torus = add_node("mesh_torus")["id"]
    join = add_node("join")["id"]
    output = add_node("output")["id"]
    for node_id in (box, sphere, torus):
        connect(node_id, 0, join, 0)
    connect(join, 0, output, 0)
    box_counts = geometry_counts(box)
    sphere_counts = geometry_counts(sphere)
    torus_counts = geometry_counts(torus)
    full = (box_counts[0] + sphere_counts[0] + torus_counts[0],
            box_counts[1] + sphere_counts[1] + torus_counts[1])
    check(S, "join (3 inputs) merges all", geometry_counts(join) == full, f"join={geometry_counts(join)} expected={full}")
    disconnect(sphere, 0, join, 0)
    partial = (full[0] - sphere_counts[0], full[1] - sphere_counts[1])
    check(S, "disconnecting one join input shrinks by exactly that primitive",
          geometry_counts(join) == partial, f"join={geometry_counts(join)} expected={partial}")
    undo(1)
    check(S, "undo restores merged counts", geometry_counts(join) == full, f"join={geometry_counts(join)}")
    redo(1)
    check(S, "redo shrinks again", geometry_counts(join) == partial, f"join={geometry_counts(join)}")

    # Instance points pin: two distribute nodes into one instance node.
    fresh_graph()
    sphere = add_node("mesh_sphere")["id"]
    dist_a = add_node("distribute")["id"]
    dist_b = add_node("distribute")["id"]
    box = add_node("mesh_box")["id"]
    inst = add_node("instance")["id"]
    real = add_node("realize")["id"]
    output = add_node("output")["id"]
    connect(sphere, 0, dist_a, 0)
    connect(sphere, 0, dist_b, 0)
    set_param(dist_a, {"count": 4, "seed": 1})
    set_param(dist_b, {"count": 6, "seed": 2})
    connect(dist_a, 0, inst, 0)
    connect(dist_b, 0, inst, 0)
    connect(box, 0, inst, 1)
    connect(inst, 0, real, 0)
    connect(real, 0, output, 0)
    check(S, "instance points pin accumulates two distributes (4+6)",
          out_payload(inst).get("instance_count") == 10, f"inst={out_payload(inst)}")
    disconnect(dist_b, 0, inst, 0)
    check(S, "disconnecting one distribute shrinks instances to 4",
          out_payload(inst).get("instance_count") == 4, f"inst={out_payload(inst)}")
    undo(1)
    check(S, "undo restores 10 instances", out_payload(inst).get("instance_count") == 10, f"inst={out_payload(inst)}")

    # Realize instances pin: two instance nodes into one realize.
    fresh_graph()
    sphere = add_node("mesh_sphere")["id"]
    dist_a = add_node("distribute")["id"]
    dist_b = add_node("distribute")["id"]
    box = add_node("mesh_box")["id"]
    inst_a = add_node("instance")["id"]
    inst_b = add_node("instance")["id"]
    real = add_node("realize")["id"]
    output = add_node("output")["id"]
    connect(sphere, 0, dist_a, 0)
    connect(sphere, 0, dist_b, 0)
    set_param(dist_a, {"count": 4, "seed": 1})
    set_param(dist_b, {"count": 6, "seed": 2})
    connect(dist_a, 0, inst_a, 0)
    connect(dist_b, 0, inst_b, 0)
    connect(box, 0, inst_a, 1)
    connect(box, 0, inst_b, 1)
    connect(inst_a, 0, real, 0)
    connect(inst_b, 0, real, 0)
    connect(real, 0, output, 0)
    check(S, "realize pin accumulates two instance nodes (10 boxes)",
          geometry_counts(real) == (10 * 26, 10 * 24), f"real={geometry_counts(real)}")
    disconnect(inst_b, 0, real, 0)
    check(S, "disconnecting one instance node shrinks realize to 4 boxes",
          geometry_counts(real) == (4 * 26, 4 * 24), f"real={geometry_counts(real)}")
    undo(1)
    check(S, "undo restores 10 realized boxes",
          geometry_counts(real) == (10 * 26, 10 * 24), f"real={geometry_counts(real)}")


def section_invalid_connects():
    """Type-mismatched, self, and cycle-forming connects must be
    rejected: MCP error, no link created, no undo stack entry, and the
    evaluation must settle (no perpetual re-evaluation)."""
    S = "invalid-connect"
    fresh_graph()
    fv = add_node("float")["id"]
    box = add_node("mesh_box")["id"]
    sub = add_node("subdivide")["id"]
    math_node = add_node("math")["id"]
    tr_a = add_node("transform")["id"]
    tr_b = add_node("transform")["id"]
    tr_c = add_node("transform")["id"]
    connect(box, 0, sub, 0)          # valid baseline link
    connect(tr_a, 0, tr_b, 0)        # A -> B
    connect(tr_b, 0, tr_c, 0)        # B -> C
    links_before = len(get_graph()["links"])
    depth_before = undo_depth()

    error = connect_expect_error(fv, 0, sub, 0)  # float -> geometry
    check(S, "float -> geometry input rejected", error is not None, f"error={error}")
    error = connect_expect_error(box, 0, math_node, 0)  # geometry -> float
    check(S, "geometry -> float input rejected", error is not None, f"error={error}")
    error = connect_expect_error(box, 0, sub, 1)  # geometry -> int (iterations pin)
    check(S, "geometry -> int input rejected", error is not None, f"error={error}")
    error = connect_expect_error(sub, 0, sub, 0)  # self link
    check(S, "self connect rejected", error is not None, f"error={error}")
    error = connect_expect_error(tr_b, 0, tr_a, 0)  # 2-node cycle
    check(S, "two node cycle (B -> A) rejected", error is not None, f"error={error}")
    error = connect_expect_error(tr_c, 0, tr_a, 0)  # 3-node cycle
    check(S, "three node cycle (C -> A) rejected", error is not None, f"error={error}")

    links_after = len(get_graph()["links"])
    check(S, "no links created by rejected connects", links_after == links_before,
          f"before={links_before} after={links_after}")
    check(S, "no undo entries from rejected connects", undo_depth() == depth_before,
          f"before={depth_before} after={undo_depth()}")

    # The graph must settle: no sort failures, no per-frame re-evaluation.
    call("set_log_levels", {"loggers": {"editor.graph_editor": "trace"}})  # "evaluating node" is a trace line
    wait_frames(30)
    mark = log_size()
    wait_frames(90)
    tail = log_tail(mark)
    call("set_log_levels", {"loggers": {"editor.graph_editor": "info"}})
    check(S, "evaluation settles after rejected connects",
          ("evaluating node" not in tail) and ("not acyclic" not in tail),
          f"tail={tail[-300:]}")


def section_group_asset_errors():
    """A bad group file leaves the node failed and empty; a cycle, too deep a nesting and a node
    that publishes are refused when the file is loaded, at every nesting level."""
    S = "group-asset-errors"
    graphs_dir = pathlib.Path("logs/geometry_smoke")
    graphs_dir.mkdir(parents=True, exist_ok=True)
    ensure_group_assets()
    (graphs_dir / "smoke_bad_json.json").write_text("this is not json {{{", encoding="utf-8")

    # Group node error paths: bad path, non-graph file, no Group Output.
    fresh_graph()
    box = add_node("mesh_box")["id"]
    group = add_node("group")["id"]
    output = add_node("output")["id"]
    connect(box, 0, group, 0)
    connect(group, 0, output, 0)
    set_param(group, {"path": "logs/geometry_smoke/smoke_does_not_exist.json"})
    payload = out_payload(group)
    check(S, "group with nonexistent asset evaluates to empty",
          payload is not None and payload.get("type") == "empty", f"payload={payload}")
    set_param(group, {"path": "logs/geometry_smoke/smoke_bad_json.json"})
    payload = out_payload(group)
    check(S, "group with non-graph asset evaluates to empty",
          payload is not None and payload.get("type") == "empty", f"payload={payload}")

    # An asset without a Group Output node produces no output.
    set_param(group, {"path": "logs/geometry_smoke/smoke_group_no_output.json"})
    payload = out_payload(group)
    check(S, "group asset without Group Output evaluates to empty",
          payload is not None and payload.get("type") == "empty", f"payload={payload}")

    # Nested groups: asset A contains a group node referencing asset B.
    set_param(group, {"path": "logs/geometry_smoke/smoke_group_nested.json"})
    g = geometry_counts(group)
    check(S, "nested group (A references B) applies inner subdivide", g == (98, 96), f"counts={g}")

    with tempfile.TemporaryDirectory(prefix="erhe_group_errors_") as temporary_dir:
        directory = pathlib.Path(temporary_dir)
        through = [(0, 0, 1, 0), (1, 0, 2, 0)]

        def file_of(name, inner_type, parameters):
            path = directory / f"{name}.json"
            write_graph_file(path, [("group_input", {}), (inner_type, parameters), ("group_output", {})], through)
            return path

        def refused(label, path, text):
            set_param(group, {"path": str(directory / "level_7.json")})
            check(S, f"{label}: the group before it works", geometry_counts(group) == (98, 96), str(geometry_counts(group)))
            set_param(group, {"path": str(path)})
            node = node_by_id(get_graph(), group)
            check(S, f"{label} is refused at load", node["group"]["failed"] and text in node["group"]["error"]
                  and node["output_payloads"][0]["type"] == "empty" and node["inputs"][0]["link_count"] == 1, str(node["group"]))
            undo()
            check(S, f"{label}: undo returns to the working group", geometry_counts(group) == (98, 96)
                  and not node_by_id(get_graph(), group)["group"]["failed"])

        # level_0 holds the subdivide, level_n nests level_(n-1): level_7 is the eighth level.
        file_of("level_0", "subdivide", {"mode": 0, "iterations": 1})
        for level in range(1, 9):
            file_of(f"level_{level}", "group", {"path": str(directory / f"level_{level - 1}.json")})
        refused("a chain of nine files", directory / "level_8.json", "nests deeper than 8")

        refused("a file that contains itself", file_of("self", "group", {"path": str(directory / "." / "self.json")}), "contains itself")
        file_of("b", "group", {"path": str(directory / "a.json")})
        refused("two files that contain each other", file_of("a", "group", {"path": str(directory / "b.json")}), "contains itself")

        # The cycle goes through an entry of the file's own table.
        entry = group_asset("Entry", [("group_input", {}), ("group", {"path": str(directory / "table.json")}), ("group_output", {})], through)
        table = group_asset("Table", [("group_input", {}), ("smoke_entry", {}), ("group_output", {})], through)
        (directory / "table.json").write_text(json.dumps({**table, "groups": [{"name": "smoke_entry", "asset": entry}]}), encoding="utf-8")
        refused("a file whose own entry contains it", directory / "table.json", "contains itself")

        # A node that publishes: in a file, in the file it nests, in its table, and in an added entry.
        for type_name in ("output", "sdf_raymarch", "sdf_function_output"):
            publishing = [("group_input", {}), (type_name, {}), ("group_output", {})]
            write_graph_file(directory / "publishing.json", publishing, [(0, 0, 2, 0)])
            text = f"holds no '{type_name}' node"
            refused(f"a file with {type_name}", directory / "publishing.json", text)
            if type_name == "output":
                refused(f"a file nesting a file with {type_name}", file_of("nests", "group", {"path": str(directory / "publishing.json")}), text)
                (directory / "table.json").write_text(
                    json.dumps({**table, "groups": [{"name": "smoke_entry", "asset": group_asset("Entry", publishing, [(0, 0, 2, 0)])}]}), encoding="utf-8")
                refused(f"a file whose table holds {type_name}", directory / "table.json", text)
            error = call_expect_error("geometry_graph_add_group", {"asset": group_asset("Bad", publishing, []), "name": "smoke_publishing"})
            check(S, f"an added entry with {type_name} is refused", error is not None and text in error, str(error))

        # A nested file that is only missing fails that inner group; the outer one says so.
        outer = file_of("outer", "group", {"path": str(directory / "missing.json")})
        set_param(group, {"path": str(outer)})
        node = node_by_id(get_graph(), group)
        check(S, "a missing nested file is reported by the outer group",
              not node["group"]["failed"] and "missing.json" in str(node["group"]["error"]) and node["output_payloads"][0]["type"] == "empty", str(node["group"]))
    check(S, "refused groups left the graph as it was", len(get_graph()["nodes"]) == 3)


def section_parameter_abuse():
    """Out-of-range and degenerate parameter values must clamp or behave
    harmlessly - never crash."""
    S = "param-abuse"

    # Subdivide iterations clamp to [0, 6].
    fresh_graph()
    box = add_node("mesh_box")["id"]
    sub = add_node("subdivide")["id"]
    output = add_node("output")["id"]
    connect(box, 0, sub, 0)
    connect(sub, 0, output, 0)
    set_param(sub, {"iterations": -5})
    counts = geometry_counts(sub)
    check(S, "subdivide iterations -5 clamps to 0 (pass-through)", counts == (26, 24), f"counts={counts}")
    disc = add_node("mesh_disc")["id"]  # one triangle: six levels stay light
    set_param(disc, {"slices": 3})
    disconnect(box, 0, sub, 0)
    connect(disc, 0, sub, 0)
    set_param(sub, {"iterations": 99})
    counts = geometry_counts(sub)
    check(S, "subdivide iterations 99 clamps to 6", geometry_counts(disc)[1] == 1 and counts is not None and counts[1] == 3 * (4 ** 5),
          f"disc={geometry_counts(disc)} counts={counts}")
    set_param(sub, {"iterations": 0})

    # Distribute count clamps to >= 0; empty points flow downstream.
    fresh_graph()
    sphere = add_node("mesh_sphere")["id"]
    dist = add_node("distribute")["id"]
    box = add_node("mesh_box")["id"]
    inst = add_node("instance")["id"]
    real = add_node("realize")["id"]
    output = add_node("output")["id"]
    connect(sphere, 0, dist, 0)
    connect(dist, 0, inst, 0)
    connect(box, 0, inst, 1)
    connect(inst, 0, real, 0)
    connect(real, 0, output, 0)
    set_param(dist, {"count": -10})
    payload = out_payload(dist)
    check(S, "distribute count -10 clamps to 0 points",
          payload is not None and payload.get("point_count") == 0, f"payload={payload}")
    payload = out_payload(real)
    check(S, "realize of empty instances evaluates to empty",
          payload is not None and payload.get("type") == "empty", f"payload={payload}")

    # Instance scale 0 produces degenerate but valid geometry.
    set_param(dist, {"count": 10})
    set_param(inst, {"scale": 0.0})
    counts = geometry_counts(real)
    check(S, "instance scale 0 realizes degenerate but valid geometry",
          counts == (10 * 26, 10 * 24), f"counts={counts}")

    # Box size 0 / negative.
    fresh_graph()
    box = add_node("mesh_box")["id"]
    output = add_node("output")["id"]
    connect(box, 0, output, 0)
    set_param(box, {"size": [0.0, 0.0, 0.0]})
    counts = geometry_counts(box)
    check(S, "box size 0 survives (degenerate geometry)", counts == (26, 24), f"counts={counts}")
    set_param(box, {"size": [-2.0, 1.0, 1.0]})
    counts = geometry_counts(box)
    check(S, "box negative size survives", counts == (26, 24), f"counts={counts}")

    # Out-of-range operation indices: conway and math keep the operation
    # they have; the boolean gives an empty result.
    fresh_graph()
    box = add_node("mesh_box")["id"]
    conway = add_node("conway")["id"]
    output = add_node("output")["id"]
    connect(box, 0, conway, 0)
    connect(conway, 0, output, 0)
    ambo_counts = geometry_counts(conway)
    set_param(conway, {"operation": 42})
    counts = geometry_counts(conway)
    check(S, "conway operation 42 changes nothing", counts == ambo_counts and counts[0] > 0, f"counts={counts}")
    set_param(conway, {"operation": 0})
    counts = geometry_counts(conway)
    check(S, "conway operation 0 works after an out-of-range one", counts is not None and counts[0] > 0, f"counts={counts}")

    fresh_graph()
    box_a = add_node("mesh_box")["id"]
    box_b = add_node("mesh_box")["id"]
    boolean = add_node("mesh_boolean")["id"]
    output = add_node("output")["id"]
    connect(box_a, 0, boolean, 0)
    connect(box_b, 0, boolean, 1)
    connect(boolean, 0, output, 0)
    set_param(boolean, {"operation": 99})
    counts = geometry_counts(boolean)
    check(S, "boolean operation 99 yields empty geometry, no crash", counts == (0, 0), f"counts={counts}")

    fresh_graph()
    math_node = add_node("math")["id"]
    set_param(math_node, {"operation": 99, "a": 3.0, "b": 4.0})
    payload = out_payload(math_node)
    check(S, "math operation 99 adds, as before",
          payload is not None and payload.get("value") == 7.0, f"payload={payload}")

    # An undo entry is text, which has no number that is not finite: no edit takes one.
    set_param(math_node, {"operation": 0})
    for value in ("nan", "inf", "-inf"):
        refusal = call_expect_error("set_item_property", {"item_id": math_node, "property": "a", "value": value})
        check(S, f"a property edit to {value} is refused", refusal is not None and "is not finite" in refusal, str(refusal))
    mutate("set_item_property", {"item_id": math_node, "property": "a", "expression": "1 / 0"})
    check(S, "an expression that is not finite leaves the value", out_payload(math_node).get("value") == 7.0, str(out_payload(math_node)))
    set_param(math_node, {"b": 5.0})
    undo(2)
    redo(2)
    check(S, "undo and redo of the edits after it", out_payload(math_node).get("value") == 8.0, str(out_payload(math_node)))
    check(S, "editor alive after parameter abuse", len(get_graph()["nodes"]) == 1)

    # (-1) ^ 0.5 is a NaN radius: the nodes that hand the mesh to Geogram refuse it, no node draws it, and the run goes on.
    fresh_graph()
    radius = add_node("math")["id"]
    set_param(radius, {"operation": 4, "a": -1.0, "b": 0.5})
    ball = add_node("mesh_sphere")["id"]
    box = add_node("mesh_box")["id"]
    repair = add_node("repair")["id"]
    boolean = add_node("mesh_boolean")["id"]
    after = add_node("passthrough")["id"]
    lattice = add_node("lattice")["id"]
    output = add_node("output")["id"]
    mark = log_size()
    connect(radius, 0, ball, 0)
    connect(ball, 0, lattice, 0)
    connect(ball, 0, output, 0)
    connect(ball, 0, repair, 0)
    connect(box, 0, boolean, 0)
    connect(ball, 0, boolean, 1)
    connect(box, 0, after, 0)
    graph = get_graph()
    for node_id, text in ((repair, "the mesh has a point that is not finite"), (boolean, "the second mesh has a point that is not finite")):
        warnings = node_by_id(graph, node_id).get("warnings", [])
        check(S, f"'{text}' is a warning of the node", any(text in warning for warning in warnings) and geometry_counts(node_id) is None, str(warnings))
    for name, node_id in (("the sphere", ball), ("the output", output)):
        warnings = node_by_id(graph, node_id).get("warnings", [])
        check(S, f"{name} tells that the mesh is not drawn", any("Not drawn: the mesh has a point that is not finite" in warning for warning in warnings), str(warnings))
    check(S, "the nodes after it are evaluated", geometry_counts(after) is not None and geometry_counts(lattice) is not None and "evaluation failed" not in log_tail(mark), log_tail(mark)[-400:])
    set_param(radius, {"a": 1.0})
    check(S, "a finite radius gives the repaired mesh again", geometry_counts(repair) is not None and not any(node_by_id(get_graph(), node_id).get("warnings") for node_id in (ball, repair, boolean, lattice, output)), str(geometry_counts(repair)))


def section_output_physics_edges():
    """Output node physics under the asset model: the physics flags travel
    with the bake to a BOUND scene node's rigid-body values and follow the
    graph's connect state."""
    S = "output-physics"
    sn = scene_name_of_test()
    fresh_graph()
    asset_name = _current_graph_name
    box = add_node("mesh_box")["id"]
    output = add_node("output")["id"]
    connect(box, 0, output, 0)
    set_param(output, {"name": "Phys Edge", "physics": True, "physics_motion": "dynamic"})

    mutate("create_node", {"name": "Phys Edge Node", "scene_name": sn})
    check(S, "bound scene node created", wait_for_scene_node(sn, "Phys Edge Node"))
    mutate("set_node_graph_mesh", {"node_name": "Phys Edge Node", "graph_mesh": asset_name, "scene_name": sn})
    get_graph()

    def has_physics():
        return node_physics(sn, "Phys Edge Node") is not None

    check(S, "rigid body present after enable", has_physics())

    # All three motion modes.
    for motion in ("static", "kinematic", "dynamic"):
        set_param(output, {"physics_motion": motion})
        get_graph()
        params = node_by_id(get_graph(), output)["parameters"]
        check(S, f"physics motion mode '{motion}' applies and keeps the body",
              (params.get("physics_motion") == motion) and has_physics(), f"params={params}")

    # Disconnecting the input publishes an empty bake -> the rigid body is
    # removed (the bound scene node itself remains).
    disconnect(box, 0, output, 0)
    get_graph()
    check(S, "disconnect removes the rigid body, keeps scene node",
          wait_for_scene_node(sn, "Phys Edge Node") and not has_physics(),
          f"physics={node_physics(sn, 'Phys Edge Node')}")
    connect(box, 0, output, 0)
    get_graph()
    check(S, "reconnect restores the rigid body", has_physics())

    # Disabling physics removes the body from the bound node.
    set_param(output, {"physics": False})
    get_graph()
    check(S, "physics disable removes the rigid body", not has_physics())

    # Cleanup: unbind so later sections see a plain node.
    mutate("set_node_graph_mesh", {"node_name": "Phys Edge Node", "graph_mesh": "", "scene_name": sn})


def section_mesh_report():
    """get_geometry_graph with mesh_report, and "require closed" of the Output node: warning, empty scene mesh, undo, save and load."""
    S = "mesh_report"
    sn = scene_name_of_test()
    fresh_graph()
    asset_name = _current_graph_name
    box = add_node("mesh_box")["id"]
    torus = add_node("mesh_torus")["id"]
    disc = add_node("mesh_disc")["id"]
    output = add_node("output")["id"]
    connect(box, 0, output, 0)

    def report(node_id, graph=None):
        graph = graph or call("get_geometry_graph", {"mesh_report": True})
        return node_by_id(graph, node_id)["output_payloads"][0].get("mesh_report", {})

    reported = call("get_geometry_graph", {"mesh_report": True})
    b, t, d = report(box, reported), report(torus, reported), report(disc, reported)
    check(S, "a box is closed, of genus 0, with a volume",
          b.get("closed") is True and b.get("genus") == 0 and b.get("component_count") == 1 and b.get("volume", 0.0) > 0.0 and b.get("boundary_edge_count") == 0, str(b))
    check(S, "a torus is closed, of genus 1", t.get("closed") is True and t.get("genus") == 1, str(t))
    boundary = d.get("boundary_edge_count", 0)
    check(S, "a disc is open, without genus and volume",
          d.get("closed") is False and boundary > 0 and "genus" not in d and "volume" not in d, str(d))
    check(S, "without the argument there is no report", "mesh_report" not in out_payload(box), str(out_payload(box)))

    node_name = "Smoke Closed Node"
    mutate("create_node", {"name": node_name, "scene_name": sn})
    check(S, "bound scene node created", wait_for_scene_node(sn, node_name))
    mutate("set_node_graph_mesh", {"node_name": node_name, "graph_mesh": asset_name, "scene_name": sn})
    get_graph()
    facets = lambda scene: (controlled_mesh_facets(scene, node_name) or 0)
    warnings = lambda node_id: node_by_id(get_graph(), node_id).get("warnings", [])
    check(S, "require_closed is off by default", node_by_id(get_graph(), output)["parameters"].get("require_closed") is False)

    set_param(output, {"require_closed": True})
    get_graph()
    check(S, "a closed mesh is published with require_closed", facets(sn) > 0 and warnings(output) == [], f"{facets(sn)} {warnings(output)}")
    disconnect(box, 0, output, 0)
    connect(disc, 0, output, 0)
    get_graph()
    refusal = f"not closed: {boundary} boundary edges, 0 non-manifold edges"
    check(S, "an open mesh is refused with the counts", warnings(output) == [refusal], str(warnings(output)))
    check(S, "and the scene mesh is empty", facets(sn) == 0, str(controlled_mesh(sn, node_name)))

    set_param(output, {"require_closed": False})
    get_graph()
    check(S, "off publishes the open mesh", facets(sn) > 0 and warnings(output) == [], f"{facets(sn)} {warnings(output)}")
    undo()
    get_graph()
    check(S, "undo refuses again", facets(sn) == 0 and warnings(output) == [refusal], f"{facets(sn)} {warnings(output)}")
    redo()
    get_graph()
    check(S, "redo publishes", facets(sn) > 0 and warnings(output) == [], f"{facets(sn)} {warnings(output)}")
    undo()
    get_graph()

    scene_path = pathlib.Path("logs/geometry_smoke/smoke_mesh_report.glb")
    scene_path.parent.mkdir(parents=True, exist_ok=True)
    wait_for_save(call, mutate("save_scene", {"scene_name": sn, "path": str(scene_path)}))
    mutate("load_scene", {"path": str(scene_path)})
    loaded = "smoke_mesh_report"
    check(S, "the saved scene loads", wait_for_scene(loaded))
    mutate("set_geometry_graph_target", {"graph_mesh": asset_name, "scene_name": loaded})
    outputs = [n for n in get_graph()["nodes"] if n["type"] == "output"]
    check(S, "the loaded Output node has require_closed and refuses",
          len(outputs) == 1 and outputs[0]["parameters"].get("require_closed") is True and outputs[0].get("warnings") == [refusal], str(outputs))
    check(S, "and its scene mesh is empty", facets(loaded) == 0, str(controlled_mesh(loaded, node_name)))
    mutate("set_geometry_graph_target", {"graph_mesh": ""})
    mutate("close_scene", {"scene_name": loaded})
    scene_path.unlink(missing_ok=True)
    mutate("set_node_graph_mesh", {"node_name": node_name, "graph_mesh": "", "scene_name": sn})


def section_mesh_measure():
    """The mesh_measure and mesh_clearance nodes: values, links to math, warnings, undo and redo, save and load."""
    S = "mesh_measure"
    sn = scene_name_of_test()
    palette = {entry["type"]: category["name"] for category in call("get_geometry_graph_palette")["categories"] for entry in category["entries"]}
    check(S, "the palette has both types", palette.get("mesh_measure") == "Values" and palette.get("mesh_clearance") == "Values", str(palette.get("mesh_measure")))
    fresh_graph()
    asset_name = _current_graph_name
    a, b = add_node("mesh_box")["id"], add_node("mesh_box")["id"]
    move, disc = add_node("transform")["id"], add_node("mesh_disc")["id"]
    measure, clearance = add_node("mesh_measure")["id"], add_node("mesh_clearance")["id"]
    doubled = add_node("math")["id"]
    for box in (a, b):
        set_param(box, {"size": [1.0, 1.0, 1.0]})
    set_param(move, {"translation": [1.5, 0.0, 0.0]})
    set_param(doubled, {"operation": 2, "b": 2.0})

    def value(node_id, slot=0):
        return (out_payload(node_id, slot) or {}).get("value")

    def near(x, expected):
        return x is not None and abs(x - expected) < 1.0e-5

    def warnings(node_id):
        return node_by_id(get_graph(), node_id).get("warnings", [])

    check(S, "without inputs the clearance warns", value(clearance) == 0.0 and value(clearance, 1) is False and warnings(clearance) == ["input a has no mesh", "input b has no mesh"], str(warnings(clearance)))
    check(S, "without input the measure is zero", [value(measure, slot) for slot in range(6)] == [0.0] * 5 + [False], str([value(measure, slot) for slot in range(6)]))
    connect(a, 0, measure, 0)
    connect(b, 0, move, 0)
    connect(a, 0, clearance, 0)
    connect(move, 0, clearance, 1)
    connect(clearance, 0, doubled, 0)
    values = [value(measure, slot) for slot in range(6)]
    check(S, "a unit box is measured", all(near(x, e) for x, e in zip(values, (1.0, 6.0, 1.0, 1.0, 1.0))) and values[5] is True and warnings(measure) == [], str(values))
    check(S, "boxes 0.5 apart give 0.5, into math", near(value(clearance), 0.5) and value(clearance, 1) is False and near(value(doubled), 1.0), f"{value(clearance)} {value(doubled)}")
    set_param(move, {"translation": [0.5, 0.0, 0.0]})
    check(S, "overlapping boxes give overlap", value(clearance) == 0.0 and value(clearance, 1) is True and warnings(clearance) == [], str(value(clearance)))
    undo()
    check(S, "undo moves them apart", near(value(clearance), 0.5) and value(clearance, 1) is False, str(value(clearance)))
    redo()
    check(S, "redo overlaps them", value(clearance, 1) is True)
    undo()
    disconnect(a, 0, measure, 0)
    connect(disc, 0, measure, 0)
    open_warning = "the mesh is not closed: it has no volume"
    check(S, "an open mesh has no volume and warns", value(measure) == 0.0 and value(measure, 5) is False and value(measure, 1) > 0.0 and warnings(measure) == [open_warning], str(warnings(measure)))

    scene_path = pathlib.Path("logs/geometry_smoke/smoke_mesh_measure.glb")
    scene_path.parent.mkdir(parents=True, exist_ok=True)
    wait_for_save(call, mutate("save_scene", {"scene_name": sn, "path": str(scene_path)}))
    mutate("load_scene", {"path": str(scene_path)})
    loaded = "smoke_mesh_measure"
    check(S, "the saved scene loads", wait_for_scene(loaded))
    mutate("set_geometry_graph_target", {"graph_mesh": asset_name, "scene_name": loaded})
    by_type = {n["type"]: n["id"] for n in get_graph()["nodes"]}
    check(S, "the loaded nodes give their values and warnings",
          near(value(by_type["mesh_clearance"]), 0.5) and warnings(by_type["mesh_measure"]) == [open_warning], str(by_type))
    mutate("set_geometry_graph_target", {"graph_mesh": ""})
    mutate("close_scene", {"scene_name": loaded})
    scene_path.unlink(missing_ok=True)


def section_tags():
    """Facet tags: the counts per tag that get_geometry_graph gives, tag_faces with undo and redo, the sides of a solid of a region, the
    column of the spreadsheet, an extruded face of a tagged scene mesh, save and load."""
    S = "tags"
    sn = scene_name_of_test()
    palette = {entry["type"]: category["name"] for category in call("get_geometry_graph_palette")["categories"] for entry in category["entries"]}
    check(S, "the palette has tag_faces", palette.get("tag_faces") == "Mesh Combine", str(palette.get("tag_faces")))
    fresh_graph()
    asset_name = _current_graph_name

    def tags(node_id):
        payloads = node_by_id(call("get_geometry_graph", {"facet_tags": True}), node_id)["output_payloads"]
        return {entry["name"]: entry["facet_count"] for entry in payloads[0].get("facet_tags", [])}

    box, sphere, tag, cut, output = [add_node(name)["id"] for name in ("mesh_box", "mesh_sphere", "tag_faces", "mesh_boolean", "output")]
    set_param(box, {"size": [2.0, 2.0, 2.0]})
    set_param(sphere, {"radius": 0.5})
    set_param(tag, {"tag": "ball"})
    move = add_node("transform")["id"]
    set_param(move, {"translation": [0.0, 1.0, 0.0]})
    set_param(cut, {"operation": 2})
    connect(sphere, 0, move, 0)
    connect(move, 0, tag, 0)
    connect(box, 0, cut, 0)
    connect(tag, 0, cut, 1)
    sides = {"back", "bottom", "front", "left", "right", "top"}
    check(S, "a box has its six sides", set(tags(box)) == sides and len(set(tags(box).values())) == 1, str(tags(box)))
    check(S, "a sphere has no tags", tags(sphere) == {} and out_payload(sphere).get("facet_tags") is None, str(tags(sphere)))
    check(S, "tag_faces tags every facet", tags(tag) == {"ball": out_payload(tag)["facet_count"]}, str(tags(tag)))
    result = tags(cut)
    check(S, "a cut keeps the sides and tags its seam", set(result) == sides | {"ball", "seam"} and result["ball"] == result["seam"] > 8 and result["bottom"] == 2, str(result))
    set_param(tag, {"tag": "dent"})
    check(S, "the name changes", "dent" in tags(cut) and "ball" not in tags(cut), str(tags(cut)))
    undo()
    check(S, "undo gives the name back", "ball" in tags(cut) and "dent" not in tags(cut), str(tags(cut)))
    redo()
    check(S, "redo takes it again", "dent" in tags(cut), str(tags(cut)))
    error = call_expect_error("geometry_graph_set_parameter", {"node_id": tag, "parameters": {"tag": ""}})
    check(S, "an empty name is refused", bool(error) and "dent" in tags(tag), str(error))

    # A solid of a region: its ends, its sides, its hole and the names of the edges.
    plate, hole, both, solid, mesh = [add_node(name)["id"] for name in ("region_rectangle", "region_circle", "region_boolean", "extrude_region", "part_to_geometry")]
    set_param(plate, {"edge_name": "rim"})
    set_param(hole, {"radius": 0.25, "edge_name": "bore"})
    set_param(both, {"operation": "difference"})
    set_param(solid, {"axis": "y"})
    connect(plate, 0, both, 0)
    connect(hole, 0, both, 1)
    region_slot = [pin["name"] for pin in node_by_id(get_graph(), solid)["inputs"]].index("region")
    connect(both, 0, solid, region_slot)
    connect(solid, 0, mesh, 0)
    result = tags(mesh)
    check(S, "a solid of a region has its sides and edge names",
          set(result) == {"back", "bore", "bottom", "cap", "front", "hole", "rim", "side", "top"} and result["rim"] == result["side"] == 4 and result["bore"] == result["hole"] > 8, str(result))

    # The spreadsheet and the mesh component tools see them in a scene mesh.
    connect(box, 0, output, 0)
    node_name = "Smoke Tags Node"
    mutate("create_node", {"name": node_name, "scene_name": sn})
    check(S, "bound scene node created", wait_for_scene_node(sn, node_name))
    mutate("set_node_graph_mesh", {"node_name": node_name, "graph_mesh": asset_name, "scene_name": sn})
    get_graph()
    mesh_name = next(name for name in [node_name] + node_details(sn, node_name).get("children", []) if isinstance(node_details(sn, name).get("mesh"), dict))

    # The transform tool follows the component selection only while a viewport is drawn, which a section before may have covered.
    viewport = next(entry["title"] for entry in call("get_viewports")["viewports"] if entry["scene"] == sn)
    mutate("set_window_visibility", {"title": viewport, "visible": True, "focus": True})
    def select_facet(facet):
        mutate("select_mesh_components", {"scene_name": sn, "node_name": mesh_name, "mode": "face", "facets": [facet]})

    def shown_tags():
        window = call("get_geometry_spreadsheet", {"first_row": 0, "row_count": 256})
        labels = [column["label"] for column in window.get("columns", [])]
        return [row["cells"][labels.index("tags")] for row in window["rows"]] if "tags" in labels else str(window)[:900]
    select_facet(0)
    mutate("set_window_visibility", {"title": "Geometry Spreadsheet", "visible": True})
    wait_frames(3)
    mutate("imgui_click", {"window": "Geometry Spreadsheet", "label": "Facet"})
    wait_frames(3)
    before = shown_tags()
    check(S, "the spreadsheet shows the tags of the faces", set(before) == sides, str(before))
    mutate("set_transform_mode", {"mode": "extrude"})
    mutate("transform_selection", {"space": "global", "translation": [0.0, 8.0, 0.0], "end_edit": True})
    after = shown_tags()
    check(S, "extruding a face keeps the tags and gives the walls side", after == before + ["side"] * 4, str(after[len(before):]))
    undo()
    check(S, "undo removes the walls", shown_tags() == before, str(len(shown_tags())))
    mutate("set_transform_mode", {"mode": "move"})
    mutate("clear_mesh_component_selection")
    mutate("set_window_visibility", {"title": "Geometry Spreadsheet", "visible": False})

    expected = tags(cut)
    scene_path = pathlib.Path("logs/geometry_smoke/smoke_tags.glb")
    scene_path.parent.mkdir(parents=True, exist_ok=True)
    wait_for_save(call, mutate("save_scene", {"scene_name": sn, "path": str(scene_path)}))
    mutate("load_scene", {"path": str(scene_path)})
    loaded = "smoke_tags"
    check(S, "the saved scene loads", wait_for_scene(loaded))
    mutate("set_geometry_graph_target", {"graph_mesh": asset_name, "scene_name": loaded})
    by_type = {n["type"]: n["id"] for n in get_graph()["nodes"]}
    check(S, "the loaded graph gives the same tags", tags(by_type["mesh_boolean"]) == expected, f"{tags(by_type['mesh_boolean'])} {expected}")
    mutate("set_geometry_graph_target", {"graph_mesh": ""})
    mutate("close_scene", {"scene_name": loaded})
    scene_path.unlink(missing_ok=True)
    mutate("set_node_graph_mesh", {"node_name": node_name, "graph_mesh": "", "scene_name": sn})


def section_selections():
    """The selection nodes: the rule of each, undo and redo of every parameter, links, refusals, what tag_faces takes, a group, save and load."""
    S = "selections"
    sn = scene_name_of_test()
    types = ["select_all", "select_tag", "select_normal", "select_slope", "select_sharp", "select_boundary", "select_between", "select_outline", "select_combine"]
    palette = {entry["type"]: category["name"] for category in call("get_geometry_graph_palette")["categories"] for entry in category["entries"]}
    check(S, "the palette has each type", all(palette.get(name) == "Selection" for name in types) and palette.get("switch_selection") == "Switch", str({name: palette.get(name) for name in types}))
    fresh_graph()
    asset_name = _current_graph_name
    node = {name: add_node(name)["id"] for name in types}
    box, tag, choice, angle = [add_node(name)["id"] for name in ("mesh_box", "tag_faces", "switch_selection", "float")]

    def rule(node_id):
        payload = out_payload(node_id)
        return payload.get("rule") if payload.get("type") == "selection" else str(payload)

    def warnings(node_id):
        return node_by_id(get_graph(), node_id).get("warnings", [])

    def tagged():
        payload = node_by_id(call("get_geometry_graph", {"facet_tags": True}), tag)["output_payloads"][0]
        return {entry["name"]: entry["facet_count"] for entry in payload.get("facet_tags", [])}.get("found", 0)

    edits = {
        "select_tag":     [({"tag": "left wall"}, "tag 'left wall'")],
        "select_normal":  [({"direction": [0.0, 0.0, 2.0]}, "normal (0, 0, 1) within 10"), ({"tolerance": 25.0}, "normal (0, 1, 0) within 25")],
        "select_slope":   [({"up": [1.0, 0.0, 0.0]}, "slope 80 to 100 from (1, 0, 0)"), ({"least": 45.0}, "slope 45 to 100 from (0, 1, 0)"), ({"most": 95.0}, "slope 80 to 95 from (0, 1, 0)")],
        "select_sharp":   [({"angle": 45.0}, "sharp 45"), ({"bend": "concave"}, "sharp 30 concave")],
    }
    for name, cases in edits.items():
        wrong = []
        before = rule(node[name])
        for parameters, expected in cases:
            set_param(node[name], parameters)
            edited = rule(node[name])
            undo()
            undone = rule(node[name])
            redo()
            redone = rule(node[name])
            undo()
            if [edited, undone, redone] != [expected, before, expected]:
                wrong.append((parameters, edited, undone, redone))
        check(S, f"{name}: each parameter with undo and redo", not wrong and warnings(node[name]) == [], str(wrong))

    check(S, "a combination without links tells what is missing", warnings(node["select_combine"]) == ["No output: The input a has no link"], str(warnings(node["select_combine"])))
    connect(node["select_normal"], 0, node["select_outline"], 0)
    check(S, "the outline of a selection", rule(node["select_outline"]) == "outline(normal (0, 1, 0) within 10)", rule(node["select_outline"]))
    connect(node["select_normal"], 0, node["select_between"], 0)
    check(S, "between takes both sides", warnings(node["select_between"]) == ["No output: The input b has no link"], str(warnings(node["select_between"])))
    connect(node["select_slope"], 0, node["select_between"], 1)
    connect(node["select_tag"], 0, node["select_combine"], 0)
    connect(node["select_boundary"], 0, node["select_combine"], 0)
    connect(node["select_sharp"], 0, node["select_combine"], 1)
    connect(angle, 0, node["select_sharp"], 0)
    set_param(angle, {"value": 60.0})
    check(S, "several links are united, and a linked angle wins", rule(node["select_combine"]) == "(tag top or boundary) and sharp 60", rule(node["select_combine"]))
    for operation, expected in (("or", "tag top or boundary or sharp 60"), ("without", "(tag top or boundary) without sharp 60"), ("not", "not (tag top or boundary)")):
        set_param(node["select_combine"], {"operation": operation})
        check(S, f"the operation {operation}", rule(node["select_combine"]) == expected, rule(node["select_combine"]))
        undo()

    # What a selection takes, as tag_faces shows it.
    set_param(tag, {"tag": "found"})
    connect(box, 0, tag, 0)
    total = out_payload(box)["facet_count"]
    each = total // 6
    check(S, "without a selection every face gets the tag", tagged() == total, str(tagged()))
    connect(choice, 0, tag, 1)
    set_param(choice, {"index": 5})
    for option, (name, count) in enumerate((("select_tag", each), ("select_slope", 4 * each), ("select_combine", each), ("select_between", None), ("select_all", total))):
        connect(node[name], 0, choice, option + 1)
        taken = tagged()
        check(S, f"{name} takes its faces", taken == count if count is not None else each < taken <= total, f"{taken} of {total}")
    connect(node["select_boundary"], 0, choice, 6)
    check(S, "a closed mesh has no boundary: the mesh goes on without the tag, with a warning",
          tagged() == 0 and out_payload(tag)["facet_count"] == total and warnings(tag) == ["The selection takes no face of the mesh"], f"{tagged()} {warnings(tag)}")
    undo()
    set_param(node["select_tag"], {"tag": "lid"})
    set_param(choice, {"index": 0})
    check(S, "a tag that no face has is told", warnings(tag) == ["No face has the tag 'lid'", "The selection takes no face of the mesh"], str(warnings(tag)))
    undo(2)
    set_param(node["select_tag"], {"tag": ""})
    set_param(choice, {"index": 0})
    check(S, "a wrong value gives no selection, and no mesh where it is used", warnings(node["select_tag"]) == ["No output: A tag has a name"] and out_payload(node["select_tag"]) == {"type": "empty"}
          and out_payload(tag) == {"type": "empty"} and warnings(tag) == ["The input selection is linked to Switch Selection, which gives no selection"], f"{warnings(node['select_tag'])} {warnings(tag)}")
    undo(2)
    error = connect_expect_error(node["select_tag"], 0, tag, 0)
    check(S, "a selection does not link to a geometry", error is not None, str(error))
    error = call_expect_error("geometry_graph_set_parameter", {"node_id": node["select_combine"], "parameters": {"operation": "xor"}})
    check(S, "an unknown operation is refused", error is not None and "without" in str(error), str(error))

    for k, node_id in enumerate([*node.values(), box, tag, choice, angle]):
        place(node_id, (k % 4) * 420, (k // 4) * 420)
    mutate("set_window_visibility", {"title": GRAPH_WINDOW, "visible": True, "focus": True})
    wait_frames(5)
    screenshot("logs/smoke_selections.png")

    before, found = graph_shape(), tagged()
    instance = group_selected([node["select_slope"], node["select_normal"], node["select_between"]])
    pins = node_by_id(get_graph(), instance["id"])["group"]["interface"]
    check(S, "a group gives selections on", tagged() == found and any(pin["type"] == "selection" for pin in pins["outputs"]), f"{tagged()} {pins}")
    undo()
    check(S, "undo gives the graph back", graph_shape() == before, first_difference(graph_shape(), before))

    rules = {name: rule(node[name]) for name in types}
    scene_path = pathlib.Path("logs/geometry_smoke/smoke_selections.glb")
    scene_path.parent.mkdir(parents=True, exist_ok=True)
    wait_for_save(call, mutate("save_scene", {"scene_name": sn, "path": str(scene_path)}))
    mutate("load_scene", {"path": str(scene_path)})
    loaded = "smoke_selections"
    check(S, "the saved scene loads", wait_for_scene(loaded))
    mutate("set_geometry_graph_target", {"graph_mesh": asset_name, "scene_name": loaded})
    by_type = {n["type"]: n["id"] for n in get_graph()["nodes"]}
    after = {name: rule(by_type[name]) for name in types}
    tag = by_type["tag_faces"]
    check(S, "the loaded nodes give the same rules and faces", after == rules and tagged() == found, f"{after} {tagged()} {found}")
    mutate("set_geometry_graph_target", {"graph_mesh": ""})
    mutate("close_scene", {"scene_name": loaded})
    scene_path.unlink(missing_ok=True)
    # Behind another tab, as in the default layout: the sections after this one build no previews.
    call("set_window_visibility", {"title": "Texture Graph", "visible": True, "focus": True})


def section_selection_consumers():
    """The nodes that change a selection: what each does to a box, undo and redo of every parameter, warnings, refusals, the
    highlight of the previews, save and load."""
    S = "selection_consumers"
    sn = scene_name_of_test()
    types = ["bevel_edges", "inset_faces", "delete_faces", "extrude_faces", "set_material", "set_crease"]
    palette = {entry["type"]: category["name"] for category in call("get_geometry_graph_palette")["categories"] for entry in category["entries"]}
    check(S, "the palette has each type", all(palette.get(name) == "Mesh Operations" for name in types), str({name: palette.get(name) for name in types}))
    fresh_graph()
    asset_name = _current_graph_name
    box, top, sides = [add_node(name)["id"] for name in ("mesh_box", "select_tag", "select_slope")]
    bevel, inset, delete, extrude, material, crease = consumers = [add_node(name)["id"] for name in types]
    for node_id in consumers:
        connect(box, 0, node_id, 0)
    connect(top, 0, bevel, 1)
    connect(sides, 0, inset, 1)
    for node_id in (extrude, material, crease):
        connect(top, 0, node_id, 1)

    def warnings(node_id):
        return node_by_id(get_graph(), node_id).get("warnings", [])

    def closed(node_id):
        payload = node_by_id(call("get_geometry_graph", {"mesh_report": True}), node_id)["output_payloads"][0]
        return payload.get("mesh_report", {})

    def counts():
        return [geometry_counts(node_id) for node_id in consumers]

    check(S, "a delete without a selection is refused", warnings(delete) == ["The input selection has no link"] and out_payload(delete) == {"type": "empty"}, str(warnings(delete)))
    connect(top, 0, delete, 1)
    plain = geometry_counts(box)
    check(S, "a bevel and an inset give closed meshes with more faces",
          all(closed(node_id).get("closed") is True and geometry_counts(node_id)[1] > plain[1] and warnings(node_id) == [] for node_id in (bevel, inset)), str(counts()))
    report = closed(delete)
    check(S, "a delete of the top leaves an open mesh", report.get("closed") is False and report.get("non_manifold_edge_count") == 0 and geometry_counts(delete)[1] < plain[1], str(report))

    report = closed(extrude)
    volume = closed(box)["volume"]
    check(S, "an extrusion gives a closed mesh that is larger", report.get("closed") is True and report["volume"] > volume and warnings(extrude) == [], str(report))
    # The whole top sunk: its side faces lie on the sides of the box, and the floor stops just short of the bottom.
    walls = geometry_counts(extrude)[1] - plain[1]
    turned = f"{walls} side faces lie on the faces beside them or go through them. Inset the faces first"
    set_param(extrude, {"distance": -0.5})
    check(S, "a sunk top warns of side faces on its neighbours", warnings(extrude) == [turned] and abs(closed(extrude)["volume"] - (volume - 0.5)) < 1.0e-4, f"{warnings(extrude)} {closed(extrude).get('volume')}")
    set_param(extrude, {"distance": -3.0})
    told, report = warnings(extrude), closed(extrude)
    check(S, "a distance through the box is limited to its reach",
          len(told) == 2 and told[0].startswith("The distance -3 is limited to -0.999, where face ") and told[1] == turned and report.get("closed") is True and 0.0 < report["volume"] < 0.002,
          f"{told} {report.get('volume')}")
    set_param(extrude, {"distance": 0.25, "mode": "individual"})
    check(S, "individual moves the divided top as one face", geometry_counts(extrude)[1] == plain[1] + walls and warnings(extrude) == [] and abs(closed(extrude)["volume"] - (volume + 0.25)) < 1.0e-4,
          f"{geometry_counts(extrude)} {warnings(extrude)} {closed(extrude).get('volume')}")
    for _ in range(3):
        undo()
    made = node_by_id(get_graph(), extrude)["parameters"]
    check(S, "the extrusion is as it was made", abs(made["distance"] - 0.1) < 1.0e-6 and made["mode"] == "region" and made["cut"] is False, str(made))
    check(S, "a material and a crease keep the mesh", counts()[4:] == [plain, plain] and warnings(material) == [] and warnings(crease) == [], str(counts()))
    round_mesh = add_node("subdivide")["id"]
    connect(crease, 0, round_mesh, 0)
    creased = closed(round_mesh)["volume"]
    set_param(crease, {"sharpness": 0.0})
    check(S, "a crease leaves more of the box after a subdivision", creased > closed(round_mesh)["volume"], f"{creased} {closed(round_mesh)['volume']}")
    undo()
    mutate("geometry_graph_remove_node", {"node_id": round_mesh})
    # With cut the sunk top is a lower box: no side face is left, none is warned of, and the text names where it would open.
    set_param(extrude, {"distance": -0.5, "cut": True})
    notes = node_by_id(get_graph(), extrude).get("notes", [])
    check(S, "cut: a sunk top is a lower box without side faces",
          warnings(extrude) == [] and geometry_counts(extrude)[1] <= plain[1] and closed(extrude).get("closed") is True and abs(closed(extrude)["volume"] - (volume - 0.5)) < 1.0e-4,
          f"{warnings(extrude)} {geometry_counts(extrude)} {closed(extrude).get('volume')}")
    check(S, "cut: the reach is a text and no warning", len(notes) == 1 and notes[0].startswith("Opens through face ") and notes[0].endswith(" of the input from 1 on"), str(notes))
    set_param(extrude, {"cut": False})
    check(S, "cut: off gives the side faces and their warning back", warnings(extrude) == [turned] and node_by_id(get_graph(), extrude).get("notes") is None, str(warnings(extrude)))
    undo(2)
    # A panel inside the top sunk past the bottom: a hole, which a bevel of its mouth follows.
    frame, panel, rim_tag, hole, mouth, side_tag, eased = [add_node(name)["id"] for name in ("inset_faces", "select_combine", "select_tag", "extrude_faces", "select_between", "select_tag", "bevel_edges")]
    set_param(frame, {"thickness": 0.25})
    set_param(rim_tag, {"tag": "rim"})
    set_param(side_tag, {"tag": "side"})
    set_param(panel, {"operation": "without"})
    set_param(hole, {"distance": -3.0, "cut": True})
    set_param(eased, {"width": 0.05})
    for source, target, slot in ((box, frame, 0), (top, frame, 1), (top, panel, 0), (rim_tag, panel, 1), (frame, hole, 0), (panel, hole, 1),
                                 (top, mouth, 0), (side_tag, mouth, 1), (hole, eased, 0), (mouth, eased, 1)):
        connect(source, 0, target, slot)
    report, notes = closed(hole), node_by_id(get_graph(), hole).get("notes", [])
    check(S, "cut: a panel sunk past the bottom is a hole through the box",
          warnings(hole) == [] and report.get("closed") is True and report.get("genus") == 1 and abs(report["volume"] - (volume - 0.25)) < 1.0e-4 and len(notes) == 1 and notes[0].endswith(" of the input at 1"),
          f"{warnings(hole)} {report} {notes}")
    report = closed(eased)
    check(S, "cut: the mouth of the hole is bevelled by its tags", warnings(eased) == [] and report.get("closed") is True and volume - 0.26 < report["volume"] < volume - 0.25, f"{warnings(eased)} {report}")
    set_param(hole, {"cut": False})
    told = warnings(hole)
    check(S, "without cut the panel stops short, and the warning names cut",
          len(told) == 1 and told[0].endswith("the faces stop just short of it. Turn cut on for a hole through the solid") and closed(hole)["volume"] > volume - 0.25, str(told))
    undo()
    # A box without its top has no inside: side faces, and the reason first.
    open_cut = add_node("extrude_faces")["id"]
    connect(delete, 0, open_cut, 0)
    connect(sides, 0, open_cut, 1)
    set_param(open_cut, {"distance": -0.1, "cut": True})
    told = warnings(open_cut)
    check(S, "cut: an open mesh gets side faces and the reason", len(told) >= 1 and told[0].startswith("Cut needs a closed mesh") and out_payload(open_cut).get("type") == "geometry", f"{told} {out_payload(open_cut)}")
    for node_id in (open_cut, eased, mouth, side_tag, hole, rim_tag, panel, frame):
        mutate("geometry_graph_remove_node", {"node_id": node_id})

    edits = {
        bevel: [{"width": 0.02}, {"segments": 3}, {"profile": 0.9}, {"width_type": "width"}, {"loop_slide": True}, {"corner": "round"}, {"spread": 0.5}],
        inset: [{"thickness": 0.02}, {"depth": -0.1}, {"mode": "individual"}, {"even_offset": False}, {"relative_offset": True},
                {"boundary": False}, {"edge_rail": False}, {"outset": True}],
        extrude: [{"distance": -0.2}, {"mode": "individual"}, {"mode": "vector"}, {"direction": [1.0, 1.0, 0.0]}, {"cut": True}],
        material: [{"slot": 2}],
        crease: [{"sharpness": 3.5}],
    }
    for node_id, cases in edits.items():
        wrong = []
        for parameters in cases:
            before = node_by_id(get_graph(), node_id)["parameters"]
            set_param(node_id, parameters)
            edited = node_by_id(get_graph(), node_id)["parameters"]
            shape = geometry_counts(node_id)
            undo()
            undone = node_by_id(get_graph(), node_id)["parameters"]
            redo()
            redone = node_by_id(get_graph(), node_id)["parameters"]
            key, value = next(iter(parameters.items()))
            taken = abs(edited[key] - value) < 1.0e-6 if isinstance(value, float) else edited[key] == value
            if not taken or undone != before or redone != edited or shape is None or geometry_counts(node_id) != shape:
                wrong.append((parameters, edited, undone, redone, shape))
            undo()
        check(S, f"{node_by_id(get_graph(), node_id)['type']}: each parameter with undo and redo", not wrong, str(wrong))

    for node_id, parameters in ((bevel, {"width": 0.0}), (bevel, {"segments": 40}), (inset, {"thickness": -1.0}), (delete, {"mode": "x"}),
                                (extrude, {"distance": 0.0}), (extrude, {"mode": "x"}), (extrude, {"cut": 1}), (material, {"slot": 99}), (crease, {"sharpness": -1.0})):
        error = call_expect_error("geometry_graph_set_parameter", {"node_id": node_id, "parameters": parameters})
        check(S, f"refused: {parameters}", error is not None, str(error))

    set_param(top, {"tag": "lid"})
    empty = ["No face has the tag 'lid'", "The selection takes no face of the mesh"]
    check(S, "an empty selection gives the mesh on, with a warning", counts() == [plain, counts()[1]] + [plain] * 4 and warnings(delete) == empty and warnings(extrude) == empty, f"{counts()} {warnings(delete)}")
    undo()

    connect(sides, 0, delete, 1)
    connect(box, 0, inset, 0)
    set_param(sides, {"least": 0.0, "most": 180.0})
    check(S, "every face deleted: an empty mesh with a warning", counts()[2] == (0, 0) and warnings(delete) == ["Every face is deleted: the mesh is empty"], f"{counts()[2]} {warnings(delete)}")
    check(S, "a region inset of every face changes nothing and says so", counts()[1] == plain and len(warnings(inset)) == 1, f"{counts()[1]} {warnings(inset)}")
    undo()
    undo()
    undo()

    set_param(extrude, {"distance": -0.25, "cut": True}) # the file has a cut, and the highlight is its floor
    expected = counts()
    parameters = [node_by_id(get_graph(), node_id)["parameters"] for node_id in consumers]
    check(S, "the extrusion that is saved has its cut", parameters[3]["cut"] is True and expected[3][1] <= plain[1] and warnings(extrude) == [], f"{parameters[3]} {expected[3]} {warnings(extrude)}")
    for k, node_id in enumerate((box, top, sides, *consumers)):
        place(node_id, (k % 3) * 420, (k // 3) * 420)
    mutate("set_window_visibility", {"title": GRAPH_WINDOW, "visible": True, "focus": True})
    wait_frames(5)

    def highlighted():
        previews = preview_settle()[2]
        return [previews.get(node_id, {}).get("highlighted_count") for node_id in (box, *consumers)]

    faces = {tag["name"]: tag["facet_count"] for tag in node_by_id(call("get_geometry_graph", {"facet_tags": True}), box)["output_payloads"][0]["facet_tags"]}
    rim = highlighted()[1]
    walls = sum(faces[name] for name in ("left", "right", "front", "back"))
    check(S, "the previews highlight what each selection takes", rim > 0 and highlighted() == [0, rim, walls, faces["top"], faces["top"], faces["top"], rim], f"{highlighted()} {faces}")
    screenshot("logs/smoke_selection_consumers.png")
    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": False})
    released = wait_release()
    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": True, "focus": True})
    wait_memory(lambda entry: entry["shown"] and not entry["evaluation_pending"])
    check(S, "and again when a hidden graph is shown", is_released(released) and highlighted() == [0, rim, walls, faces["top"], faces["top"], faces["top"], rim], str(highlighted()))
    set_param(top, {"tag": "left"})
    check(S, "the highlight follows the selection", highlighted()[3] == faces["left"], str(highlighted()))
    undo()
    scene_path = pathlib.Path("logs/geometry_smoke/smoke_selection_consumers.glb")
    scene_path.parent.mkdir(parents=True, exist_ok=True)
    wait_for_save(call, mutate("save_scene", {"scene_name": sn, "path": str(scene_path)}))
    mutate("load_scene", {"path": str(scene_path)})
    loaded = "smoke_selection_consumers"
    check(S, "the saved scene loads", wait_for_scene(loaded))
    mutate("set_geometry_graph_target", {"graph_mesh": asset_name, "scene_name": loaded})
    by_type = {n["type"]: n["id"] for n in get_graph()["nodes"]}
    consumers = [by_type[name] for name in types]
    loaded_parameters = [node_by_id(get_graph(), node_id)["parameters"] for node_id in consumers]
    check(S, "the loaded nodes give the same meshes", counts() == expected and loaded_parameters == parameters, f"{counts()} {expected}")
    mutate("set_geometry_graph_target", {"graph_mesh": ""})
    mutate("close_scene", {"scene_name": loaded})
    scene_path.unlink(missing_ok=True)
    call("set_window_visibility", {"title": "Texture Graph", "visible": True, "focus": True})


def section_modifiers():
    """The modifier nodes: what each does to a box, undo and redo of every parameter, warnings, refusals, the previews, save and load."""
    S = "modifiers"
    sn = scene_name_of_test()
    types = ["shell", "mirror", "bend", "twist", "taper", "decimate"]
    palette = {entry["type"]: category["name"] for category in call("get_geometry_graph_palette")["categories"] for entry in category["entries"]}
    check(S, "the palette has each type", all(palette.get(name) == "Mesh Operations" for name in types), str({name: palette.get(name) for name in types}))
    fresh_graph()
    asset_name = _current_graph_name
    box, top, shell, move, cut, mirror = [add_node(name)["id"] for name in ("mesh_box", "select_tag", "shell", "transform", "delete_faces", "mirror")]
    open_side = add_node("select_normal")["id"]
    set_param(box, {"size": [2.0, 2.0, 2.0], "subdivisions": [0, 0, 0]})
    set_param(move, {"translation": [1.0, 0.0, 0.0]})
    set_param(open_side, {"direction": [-1.0, 0.0, 0.0]})
    for src, dst, slot in ((box, shell, 0), (box, move, 0), (move, cut, 0), (open_side, cut, 1), (cut, mirror, 0)):
        connect(src, 0, dst, slot)

    bar, bend, twist, taper, dense, decimate = [add_node(name)["id"] for name in ("mesh_box", "bend", "twist", "taper", "mesh_box", "decimate")]
    set_param(bar, {"size": [1.0, 4.0, 1.0], "subdivisions": [0, 0, 0]})
    set_param(dense, {"size": [2.0, 2.0, 2.0], "subdivisions": [4, 4, 4]})
    for src, dst in ((bar, bend), (bar, twist), (bar, taper), (dense, decimate)):
        connect(src, 0, dst, 0)
    set_param(decimate, {"target": "error", "error": 0.001})

    def warnings(node_id):
        return node_by_id(get_graph(), node_id).get("warnings", [])

    def report(node_id):
        payload = node_by_id(call("get_geometry_graph", {"mesh_report": True}), node_id)["output_payloads"][0]
        return payload.get("mesh_report", {})

    def near(x, expected):
        return x is not None and abs(x - expected) <= 1.0e-4

    hollow = report(shell)
    check(S, "a shell of a closed box is hollow", hollow.get("closed") is True and near(hollow.get("volume"), 8.0 - 1.8 ** 3) and warnings(shell) == [], f"{hollow} {warnings(shell)}")
    connect(top, 0, shell, 1)
    crate = report(shell)
    check(S, "an opened shell is closed, of the volume of a crate", crate.get("closed") is True and near(crate.get("volume"), 8.0 - 1.8 * 1.9 * 1.8) and geometry_counts(shell)[1] == 14, f"{crate} {geometry_counts(shell)}")
    mirrored = report(mirror)
    check(S, "a mirror of a box cut at the plane is closed", mirrored.get("closed") is True and near(mirrored.get("volume"), 16.0) and warnings(mirror) == [], f"{mirrored} {warnings(mirror)}")

    for node_id, name in ((bend, "bend"), (twist, "twist"), (taper, "taper")):
        values = report(node_id)
        check(S, f"{name}: a box stays closed", values.get("closed") is True and warnings(node_id) == [] and geometry_counts(node_id)[1] > 6, f"{values} {geometry_counts(node_id)} {warnings(node_id)}")
    bent = report(bend)
    check(S, "a bend keeps the volume of a bar", abs(bent.get("volume", 0.0) - 4.0) < 0.05, str(bent))
    for node_id, parameters in ((bend, {"angle": 0.0}), (twist, {"angle": 0.0}), (taper, {"scale_a": 1.0, "scale_b": 1.0})):
        set_param(node_id, parameters)
        check(S, f"{node_by_id(get_graph(), node_id)['type']}: nothing to do gives the input", geometry_counts(node_id) == geometry_counts(bar), str(geometry_counts(node_id)))
        undo()
    few = report(decimate)
    check(S, "a decimated box keeps its shape with fewer triangles", few.get("closed") is True and near(few.get("volume"), 8.0) and geometry_counts(decimate)[1] < 150, f"{few} {geometry_counts(decimate)}")

    edits = {
        bend:     [{"angle": 45.0}, {"axis": "z"}, {"toward": "z"}, {"center": [0.5, 0.0, 0.0]}, {"limits_from_bounds": False}, {"cuts": 3}],
        twist:    [{"angle": 45.0}, {"axis": "x"}, {"center": [0.5, 0.0, 0.0]}, {"cuts": 3}],
        taper:    [{"scale_a": 2.0}, {"scale_b": 2.0}, {"axis": "z"}, {"cuts": 0}],
        decimate: [{"target": "ratio"}, {"error": 1.0}, {"lock_borders": True}],
        shell:  [{"thickness": 0.2}, {"side": "outward"}, {"side": "both"}, {"miter_limit": 1.0}],
        mirror: [{"point": [0.5, 0.0, 0.0]}, {"normal": [0.0, 1.0, 0.0]}, {"keep_original": False}, {"weld_distance": 2.5}],
    }
    for node_id, cases in edits.items():
        wrong = []
        for parameters in cases:
            before = node_by_id(get_graph(), node_id)["parameters"]
            volume = report(node_id).get("volume")
            set_param(node_id, parameters)
            edited = node_by_id(get_graph(), node_id)["parameters"]
            shape = geometry_counts(node_id)
            undo()
            undone = node_by_id(get_graph(), node_id)["parameters"]
            restored = report(node_id).get("volume")
            redo()
            redone = node_by_id(get_graph(), node_id)["parameters"]
            key = next(iter(parameters))
            if edited[key] == before[key] or undone != before or redone != edited or restored != volume or geometry_counts(node_id) != shape:
                wrong.append((parameters, edited, undone, redone, shape))
            undo()
        check(S, f"{node_by_id(get_graph(), node_id)['type']}: each parameter with undo and redo", not wrong, str(wrong))

    for node_id, parameters in ((shell, {"thickness": 0.0}), (shell, {"side": "in"}), (shell, {"miter_limit": 0.5}),
                                (mirror, {"normal": [0.0, 0.0, 0.0]}), (mirror, {"weld_distance": -1.0}),
                                (bend, {"toward": "y"}), (bend, {"cuts": -1}), (twist, {"axis": "w"}), (taper, {"scale_a": 0.0}),
                                (bend, {"limits_from_bounds": False, "low": 2.0, "high": 1.0}), (decimate, {"ratio": 0.0}), (decimate, {"error": -1.0})):
        error = call_expect_error("geometry_graph_set_parameter", {"node_id": node_id, "parameters": parameters})
        check(S, f"refused: {parameters}", error is not None, str(error))

    set_param(shell, {"thickness": 1.5})
    check(S, "a thickness over half the box is told", len(warnings(shell)) == 1 and "point backwards" in warnings(shell)[0], str(warnings(shell)))
    undo()
    set_param(mirror, {"point": [1.5, 0.0, 0.0]})
    check(S, "a mesh across the plane is told", any("both sides" in warning for warning in warnings(mirror)), str(warnings(mirror)))
    undo()

    set_param(bend, {"angle": 720.0})
    check(S, "a bend past its center is told", any("crosses itself" in warning for warning in warnings(bend)), str(warnings(bend)))
    undo()

    checked = (shell, mirror, bend, twist, taper, decimate)
    expected = [geometry_counts(node_id) for node_id in checked]
    parameters = [node_by_id(get_graph(), node_id)["parameters"] for node_id in checked]
    for k, node_id in enumerate((box, top, shell, move, open_side, cut, mirror, bar, bend, twist, taper, dense, decimate)):
        place(node_id, (k % 4) * 420, (k // 4) * 420)
    mutate("set_window_visibility", {"title": GRAPH_WINDOW, "visible": True, "focus": True})
    wait_frames(5)
    previews = preview_settle()[2]
    highlighted = [previews.get(node_id, {}).get("highlighted_count") for node_id in (shell, mirror)]
    check(S, "the preview of a shell highlights the opened face", highlighted == [1, 0], str(highlighted))
    screenshot("logs/smoke_modifiers.png")
    scene_path = pathlib.Path("logs/geometry_smoke/smoke_modifiers.glb")
    scene_path.parent.mkdir(parents=True, exist_ok=True)
    wait_for_save(call, mutate("save_scene", {"scene_name": sn, "path": str(scene_path)}))
    mutate("load_scene", {"path": str(scene_path)})
    loaded = "smoke_modifiers"
    check(S, "the saved scene loads", wait_for_scene(loaded))
    mutate("set_geometry_graph_target", {"graph_mesh": asset_name, "scene_name": loaded})
    by_type = {n["type"]: n["id"] for n in get_graph()["nodes"]}
    nodes = [by_type[name] for name in types]  # one node of each type
    loaded_parameters = [node_by_id(get_graph(), node_id)["parameters"] for node_id in nodes]
    counts = [geometry_counts(node_id) for node_id in nodes]
    check(S, "the loaded nodes give the same meshes", counts == expected and loaded_parameters == parameters, f"{counts} {expected}")
    mutate("set_geometry_graph_target", {"graph_mesh": ""})
    mutate("close_scene", {"scene_name": loaded})
    scene_path.unlink(missing_ok=True)
    call("set_window_visibility", {"title": "Texture Graph", "visible": True, "focus": True})


def section_region_nodes():
    """The region nodes: what each gives, undo and redo of every parameter, several links, edge names, warnings, the previews, a
    group, a scene curve that an edit changes, save and load."""
    S = "region_nodes"
    sn = scene_name_of_test()
    types = ["region_rectangle", "region_circle", "region_ellipse", "region_slot", "region_polygon", "region_from_profile", "region_from_curve",
             "region_boolean", "region_offset", "region_fillet", "region_transform", "region_simplify"]
    palette = {entry["type"]: category["name"] for category in call("get_geometry_graph_palette")["categories"] for entry in category["entries"]}
    check(S, "the palette has each type", all(palette.get(name) == "Regions" for name in types) and palette.get("switch_region") == "Switch", str({name: palette.get(name) for name in types}))

    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": True, "focus": True})
    fresh_graph()
    asset_name = _current_graph_name
    node = {name: add_node(name)["id"] for name in types}
    rows, choice, size = add_node("formula_profile")["id"], add_node("switch_region")["id"], add_node("float")["id"]

    def corners(half):
        return [{"position": [x, y, 0.0], "in": [0.0, 0.0, 0.0], "out": [0.0, 0.0, 0.0], "kind": "corner"} for x, y in ((-half, -half), (half, -half), (half, half), (-half, half))]

    def near(x, expected, tolerance=1.0e-4):
        return x is not None and abs(x - expected) <= tolerance

    def area(name):
        return out_payload(node[name]).get("area")

    def warnings(node_id):
        return node_by_id(get_graph(), node_id).get("warnings", [])

    def wait_area(node_id, expected):
        for _ in range(600):  # an edit of a curve reaches the graph by a message
            if near(out_payload(node_id).get("area"), expected):
                return True
            wait_frames(1)
        return False

    check(S, "a node without its region tells so", warnings(node["region_offset"]) == ["No output: The input region has no link"], str(warnings(node["region_offset"])))
    curve = call("create_curve", {"scene_name": sn, "name": "region outline", "closed": True, "points": corners(0.5)})
    set_param(size, {"value": 0.25})
    set_param(rows, {"rows": ["r = 0.5 - 0.1 * (floor(i / 2) % 2)", "r * cos(-2 * pi * i / n); r * sin(-2 * pi * i / n)"], "count": 48})
    connect(rows, 0, node["region_from_profile"], 0)
    connect(node["region_rectangle"], 0, node["region_boolean"], 0)
    connect(node["region_circle"], 0, node["region_boolean"], 1)
    connect(node["region_slot"], 0, node["region_boolean"], 1)
    connect(size, 0, node["region_circle"], 0)
    for name in ("region_offset", "region_fillet", "region_transform"):
        connect(node["region_boolean"], 0, node[name], 0)
    connect(node["region_from_profile"], 0, node["region_simplify"], 0)
    connect(node["region_transform"], 0, choice, 1)
    connect(node["region_ellipse"], 0, choice, 2)

    # Each parameter of each type: a value, undo, redo. The second values all give a region.
    sweeps = {
        "region_rectangle": {"size_x": 2.0, "size_y": 1.5, "corner_radius": 0.25, "chord_error": 0.01, "edge_name": "rim"},
        "region_circle": {"radius": 0.75, "chord_error": 0.01, "edge_name": "bore"},
        "region_ellipse": {"radius_x": 0.75, "radius_y": 0.5, "chord_error": 0.01, "edge_name": "oval"},
        "region_slot": {"length": 1.75, "width": 0.125, "chord_error": 0.01, "edge_name": "slot"},
        "region_polygon": {"sides": 5, "circumradius": 0.75, "corner_radius": 0.125, "chord_error": 0.01, "edge_name": "side"},
        "region_from_profile": {"edge_name": "teeth"},
        "region_from_curve": {"curve": "region outline", "chord_error": 0.01, "edge_name": "curve"},
        "region_boolean": {"operation": "difference"},
        "region_offset": {"delta": 0.05, "miter_limit": 2.0, "chord_error": 0.01, "join": "round"},
        "region_fillet": {"radius": 0.02, "least_turn": 40.0, "chord_error": 0.002, "mode": "chamfer", "corners": "convex"},
        "region_transform": {"x": 0.5, "y": -0.5, "rotation": 30.0, "scale_x": 2.0, "scale_y": 0.5, "mirror": "x"},
        "region_simplify": {"tolerance": 0.01},
    }
    parameters = lambda node_id: node_by_id(get_graph(), node_id)["parameters"]
    same = lambda a, b: near(a, b, 1.0e-6) if isinstance(b, float) else (a == b)
    for name, values in sweeps.items():
        before = parameters(node[name])
        wrong = [] if set(values) == set(before) else [f"keys {sorted(before)}"]
        for key, value in values.items():
            set_param(node[name], {key: value})
            set_one = parameters(node[name])
            undo()
            undone = parameters(node[name])
            redo()
            if not (same(set_one[key], value) and undone == before and parameters(node[name]) == set_one):
                wrong.append(key)
            before = set_one
        check(S, f"{name}: each parameter with undo and redo, and a region", not wrong and out_payload(node[name]).get("type") == "region" and warnings(node[name]) == [],
              f"{wrong}, {out_payload(node[name])}, {warnings(node[name])}")

    plate = out_payload(node["region_boolean"])
    rim, hole = 3.0 - (0.0625 * (4.0 - 3.14159265)), 3.14159265 * 0.0625
    cross = 0.125 * (1.75 - 0.5)  # of the slot beside the round hole, roughly
    check(S, "two links into b are one hole with both names", plate.get("hole_count") == 1 and plate.get("loop_count") == 2 and sorted(plate.get("edge_names", [])) == ["bore", "rim", "slot"], str(plate))
    check(S, "its area and bounds", near(plate.get("area"), rim - hole - cross, 0.02) and plate.get("bounds_min") == [-1.0, -0.75] and plate.get("bounds_max") == [1.0, 0.75], str(plate))
    check(S, "a linked radius wins over the constant", near(area("region_circle"), hole, 0.02), str(area("region_circle")))
    check(S, "a transform scales the area and moves it", near(area("region_transform"), plate["area"]), f"{area('region_transform')}")
    disconnect(node["region_slot"], 0, node["region_boolean"], 1)
    check(S, "without one link the other is cut", near(area("region_boolean"), rim - hole, 0.02) and sorted(out_payload(node["region_boolean"])["edge_names"]) == ["bore", "rim"], str(out_payload(node["region_boolean"])))
    undo()
    check(S, "undo of the disconnect", out_payload(node["region_boolean"]) == plate)
    check(S, "a switch gives a region on", out_payload(choice) == out_payload(node["region_transform"]), str(out_payload(choice)))
    error = connect_expect_error(node["region_circle"], 0, rows, 0)
    check(S, "a region does not link to a profile", error is not None, str(error))
    error = call_expect_error("geometry_graph_set_parameter", {"node_id": node["region_boolean"], "parameters": {"operation": "both"}})
    check(S, "an unknown operation is refused", error is not None and "union" in str(error), str(error))

    set_param(node["region_fillet"], {"radius": 1.0, "corners": "convex"})
    kept = warnings(node["region_fillet"])
    check(S, "corners a fillet keeps are a warning with their count", len(kept) == 1 and kept[0].endswith("corners stay sharp: their edges are too short for the radius") and out_payload(node["region_fillet"]).get("type") == "region", str(kept))
    undo()
    set_param(node["region_circle"], {"chord_error": 0.0})
    check(S, "a wrong value gives no region and its reason, here and after it",
          warnings(node["region_circle"]) == ["No output: The chord error is 0 m; it takes 0.000001 or more"] and out_payload(node["region_circle"]) == {"type": "empty"}
          and warnings(node["region_boolean"]) == ["No output: The input b is linked to Region Circle, which gives no region"], f"{warnings(node['region_circle'])} {warnings(node['region_boolean'])}")
    undo()
    set_param(node["region_offset"], {"delta": -2.0})
    nothing = out_payload(node["region_offset"])
    check(S, "nothing left is a region without loops and no warning", nothing.get("type") == "region" and nothing.get("loop_count") == 0 and nothing.get("area") == 0.0 and warnings(node["region_offset"]) == [], str(nothing))
    undo()

    for k, node_id in enumerate([*node.values(), choice, rows, size]):
        place(node_id, (k % 5) * 400, (k // 5) * 640)
    preview_zoom(0.5)
    previews = preview_settle()[2]
    check(S, "every region node has a preview", all(node_id in previews for node_id in (*node.values(), choice)), str(sorted(previews)))
    screenshot("logs/smoke_regions.png")
    if SHOTS:
        call("geometry_graph_select_nodes", {"node_ids": [node["region_fillet"]]})
        mutate("set_window_visibility", {"title": "Node Properties", "visible": True, "focus": True})
        wait_frames(10)
        screenshot("logs/smoke_region_properties.png")
        mutate("set_window_visibility", {"title": "Node Properties", "visible": False})

    check(S, "a curve gives the region in it", near(area("region_from_curve"), 1.0), str(area("region_from_curve")))
    call("set_curve", {"scene_name": sn, "curve_id": curve["id"], "points": corners(0.75)})
    check(S, "an edit of the curve reaches the region", wait_area(node["region_from_curve"], 2.25), str(area("region_from_curve")))
    undo()
    check(S, "its undo too", wait_area(node["region_from_curve"], 1.0), str(area("region_from_curve")))
    round_points = corners(0.5)
    handle = 0.5 * 0.5522847498
    for point, (x, y, dx, dy) in zip(round_points, ((0.5, 0.0, 0.0, handle), (0.0, 0.5, -handle, 0.0), (-0.5, 0.0, 0.0, -handle), (0.0, -0.5, handle, 0.0))):
        point.update({"position": [x, y, 0.0], "in": [-dx, -dy, 0.0], "out": [dx, dy, 0.0], "kind": "smooth"})
    call("set_curve", {"scene_name": sn, "curve_id": curve["id"], "points": round_points})
    set_param(node["region_from_curve"], {"chord_error": 0.0001})
    quarter = 3.14159265 * 0.25
    check(S, "a round curve keeps within the chord error", wait_area(node["region_from_curve"], quarter), str(area("region_from_curve")))  # a fourth of a thousandth too
    fine = out_payload(node["region_from_curve"])["point_count"]
    set_param(node["region_from_curve"], {"chord_error": 0.01})
    coarse = out_payload(node["region_from_curve"])
    check(S, "a larger chord error gives fewer points", coarse["point_count"] < fine and 0.0 <= quarter - coarse["area"] <= 0.01 * 3.15, f"{fine}, {coarse}")

    before = graph_shape()
    values = {name: out_payload(node[name]) for name in types}
    members = [node[name] for name in types if name not in ("region_circle", "region_from_curve")]
    instance = group_selected(members)
    pins = node_by_id(get_graph(), instance["id"])["group"]["interface"]
    check(S, "a group of the nodes gives the region on", out_payload(choice) == values["region_transform"] and {"name": "b", "type": "region"}.items() <= next(pin for pin in pins["inputs"] if pin["type"] == "region").items(), f"{pins}, {out_payload(choice)}")
    undo()
    check(S, "undo gives the graph back", graph_shape() == before, first_difference(graph_shape(), before))

    scene_path = pathlib.Path("logs/geometry_smoke/smoke_region_nodes.glb")
    scene_path.parent.mkdir(parents=True, exist_ok=True)
    wait_for_save(call, mutate("save_scene", {"scene_name": sn, "path": str(scene_path)}))
    mutate("load_scene", {"path": str(scene_path)})
    loaded = "smoke_region_nodes"
    check(S, "the saved scene loads", wait_for_scene(loaded))
    mutate("set_geometry_graph_target", {"graph_mesh": asset_name, "scene_name": loaded})
    by_type = {n["type"]: n["id"] for n in get_graph()["nodes"]}
    wait_area(by_type["region_from_curve"], values["region_from_curve"]["area"])
    after = {name: out_payload(by_type[name]) for name in types}
    check(S, "the loaded nodes give the same regions", after == values, str([name for name in types if after[name] != values[name]]))
    mutate("set_geometry_graph_target", {"graph_mesh": ""})
    mutate("close_scene", {"scene_name": loaded})
    scene_path.unlink(missing_ok=True)
    # Behind another tab, as in the default layout: the sections after this one build no previews.
    call("set_window_visibility", {"title": "Texture Graph", "visible": True, "focus": True})


def section_region_solids():
    """Solids and functions of regions: extrude_region with each parameter and its undo and redo, the region pins of extrusion, lathe and
    sweep, region_to_sdf2d, an Output node that requires a closed mesh, save and load."""
    S = "region_solids"
    sn = scene_name_of_test()
    palette = {entry["type"]: category["name"] for category in call("get_geometry_graph_palette")["categories"] for entry in category["entries"]}
    check(S, "the palette has both types", palette.get("extrude_region") == "Regions" and palette.get("region_to_sdf2d") == "Regions", str(palette.get("extrude_region")))
    fresh_graph()
    asset_name = _current_graph_name

    def region(type_name, parameters, *sources):
        node_id = add_node(type_name)["id"]
        set_param(node_id, parameters)
        for slot, source in enumerate(sources):
            connect(source, 0, node_id, slot)
        return node_id

    def warnings(node_id):
        return node_by_id(get_graph(), node_id).get("warnings", [])

    def report(node_id):
        return node_by_id(call("get_geometry_graph", {"mesh_report": True}), node_id)["output_payloads"][0].get("mesh_report", {})

    def near(x, expected, tolerance=1.0e-5):
        return x is not None and abs(x - expected) <= tolerance * max(1.0, abs(expected))

    plate = region("region_boolean", {"operation": "difference"}, region("region_rectangle", {"size_x": 2.0, "size_y": 1.5, "corner_radius": 0.25, "edge_name": "rim"}),
                   region("region_circle", {"radius": 0.25, "edge_name": "bore"}))
    moved = region("region_transform", {"x": 2.0}, plate)
    path = add_node("formula_points")["id"]
    set_param(path, {"rows": ["4 * sin(pi * i / 16); 0; 4 * cos(pi * i / 16)"], "count": 9})
    sides = add_node("formula_points")["id"]
    set_param(sides, {"rows": ["sin(pi * i / 16); 0; cos(pi * i / 16)"], "count": 9})
    nodes = {name: add_node(name)["id"] for name in ("extrude_region", "extrusion", "lathe", "sweep", "region_to_sdf2d")}
    check(S, "a node without its region tells so", warnings(nodes["region_to_sdf2d"]) == ["No output: The input region has no link"], str(warnings(nodes["region_to_sdf2d"])))
    pin = {name: next(i for i, entry in enumerate(node_by_id(get_graph(), node_id)["inputs"]) if entry["name"] == "region") for name, node_id in nodes.items()}
    check(S, "the region pins come after those saved graphs link by number", (pin["extrusion"], pin["lathe"], pin["sweep"]) == (7, 7, 8), str(pin))
    for name, node_id in nodes.items():
        connect(moved if name == "lathe" else plate, 0, node_id, pin[name])
    connect(path, 0, nodes["sweep"], 1)
    connect(sides, 0, nodes["sweep"], 2)
    set_param(nodes["lathe"], {"segments": 32})
    meshes = {}
    for name in ("extrude_region", "extrusion", "lathe", "sweep"):
        meshes[name] = add_node("part_to_geometry")["id"]
        connect(nodes[name], 0, meshes[name], 0)
    area = out_payload(plate)["area"]
    around = math.sin(math.pi / 16.0)  # of each of the 32 steps of a turn, by the radius of the middle
    expected = {"extrude_region": (1, 1, area), "extrusion": (1, 1, area), "lathe": (2, 2, area * 2.0 * 32.0 * around), "sweep": (1, 1, area * 4.0 * 8.0 * around)}
    for name, (genus, components, volume) in expected.items():
        r = report(meshes[name])
        check(S, f"{name}: closed, with its genus and volume", r.get("closed") is True and r.get("genus") == genus and r.get("component_count") == components and near(r.get("volume"), volume, 1.0e-4)
              and warnings(nodes[name]) == [], f"{r}, expected {volume}, {warnings(nodes[name])}")
    check(S, "extrusion and extrude_region make one mesh of it", out_payload(meshes["extrusion"]) == out_payload(meshes["extrude_region"]), str(out_payload(meshes["extrusion"])))
    told = warnings(nodes["region_to_sdf2d"])
    check(S, "a function of too many points tells what gives fewer", len(told) == 1 and "up to 64" in told[0] and "Region Simplify" in told[0], str(told))
    disconnect(plate, 0, nodes["region_to_sdf2d"], 0)
    connect(region("region_simplify", {"tolerance": 0.002}, plate), 0, nodes["region_to_sdf2d"], 0)
    if "sdf_grid_from_function" in palette:  # the function as a mesh: the plate again, 0.5 thick
        bar, grid, cells = [add_node(name)["id"] for name in ("sdf3d_extrusion", "sdf_grid_from_function", "sdf_grid_to_mesh")]
        set_param(bar, {"d": 0.25})
        set_param(grid, {"voxel_size": 0.03125})
        for source, sink in ((nodes["region_to_sdf2d"], bar), (bar, grid), (grid, cells)):
            connect(source, 0, sink, 0)
        r = report(cells)
        check(S, "the function of a region has its outline and hole", warnings(nodes["region_to_sdf2d"]) == [] and r.get("closed") is True and r.get("genus") == 1 and near(r.get("volume"), 0.5 * area, 0.03), f"{r}, {warnings(nodes['region_to_sdf2d'])}")

    # Each parameter of extrude_region: a value, undo, redo.
    extruded = nodes["extrude_region"]
    parameters = lambda: node_by_id(get_graph(), extruded)["parameters"]
    values = {"front": 0.25, "back": -0.125, "taper": 0.02, "axis": "y", "front_end": "open", "back_end": "open", "map": "along", "map_space": "piece", "slot": 1, "front_slot": 2, "back_slot": 3, "hole_slot": 4}
    before = parameters()
    wrong = [] if set(values) == set(before) else [f"keys {sorted(before)}"]
    for key, value in values.items():
        set_param(extruded, {key: value})
        set_one = parameters()
        undo()
        undone = parameters()
        redo()
        if not ((near(set_one[key], value, 1.0e-6) if isinstance(value, float) else set_one[key] == value) and undone == before and parameters() == set_one):
            wrong.append(key)
        before = set_one
    opened = report(meshes["extrude_region"])
    points = out_payload(plate)["point_count"]
    check(S, "each parameter with undo and redo, and a mesh with both ends open", not wrong and opened.get("closed") is False and opened.get("boundary_edge_count") == 2 * points, f"{wrong}, {opened}")

    output = add_node("output")["id"]
    connect(meshes["extrude_region"], 0, output, 0)
    node_name = "Smoke Region Solid"
    mutate("create_node", {"scene_name": sn, "name": node_name})
    set_param(output, {"require_closed": True})
    mutate("set_node_graph_mesh", {"node_name": node_name, "graph_mesh": asset_name, "scene_name": sn})
    check(S, "an open solid is not published", any("not closed" in text for text in warnings(output)), str(warnings(output)))
    set_param(extruded, {"front_end": "closed", "back_end": "closed"})
    solid = report(meshes["extrude_region"])
    check(S, "a closed one is, with a taper", warnings(output) == [] and solid.get("closed") is True and solid.get("genus") == 1 and 0.0 < solid.get("volume", 0.0) < area * 0.375, f"{warnings(output)} {solid}")
    set_param(extruded, {"taper": 0.9})
    told = warnings(extruded)
    check(S, "a taper that loses edges names one that works", len(told) == 1 and "The taper of 0.9 m" in told[0] and told[0].endswith("m works"), str(told))
    undo()
    set_param(nodes["extrusion"], {"pieces": [[0, 1, 2]]})
    check(S, "pieces beside a region are a note", warnings(nodes["extrusion"]) == ["The pieces are not used: the region gives its own"] and report(meshes["extrusion"]).get("closed") is True, str(warnings(nodes["extrusion"])))
    undo()
    disconnect(moved, 0, nodes["lathe"], pin["lathe"])
    connect(plate, 0, nodes["lathe"], pin["lathe"])
    check(S, "a region across the axis is refused", any("beyond the axis" in text for text in warnings(nodes["lathe"])), str(warnings(nodes["lathe"])))
    undo()
    undo()
    check(S, "undo of both links", report(meshes["lathe"]).get("closed") is True, str(warnings(nodes["lathe"])))

    results = {node["type"] + str(k): (report(node["id"]), node["parameters"]) for k, node in enumerate(get_graph()["nodes"]) if node["type"] in (*nodes, "part_to_geometry")}
    scene_path = pathlib.Path("logs/geometry_smoke/smoke_region_solids.glb")
    scene_path.parent.mkdir(parents=True, exist_ok=True)
    wait_for_save(call, mutate("save_scene", {"scene_name": sn, "path": str(scene_path)}))
    mutate("load_scene", {"path": str(scene_path)})
    loaded = "smoke_region_solids"
    check(S, "the saved scene loads", wait_for_scene(loaded))
    mutate("set_geometry_graph_target", {"graph_mesh": asset_name, "scene_name": loaded})
    after = {node["type"] + str(k): (report(node["id"]), node["parameters"]) for k, node in enumerate(get_graph()["nodes"]) if node["type"] in (*nodes, "part_to_geometry")}
    check(S, "the loaded nodes give the same solids", after == results, str([key for key in results if after.get(key) != results[key]]))
    mutate("set_geometry_graph_target", {"graph_mesh": ""})
    mutate("close_scene", {"scene_name": loaded})
    scene_path.unlink(missing_ok=True)
    mutate("set_node_graph_mesh", {"node_name": node_name, "graph_mesh": "", "scene_name": sn})


def subdivide_measurement(S):
    fresh_graph()
    box = add_node("mesh_box")["id"]
    sub = add_node("subdivide")["id"]
    output = add_node("output")["id"]
    connect(box, 0, sub, 0)
    connect(sub, 0, output, 0)
    start = time.time()
    set_param(sub, {"iterations": 5})
    counts_5 = geometry_counts(sub)
    t5 = time.time() - start
    check(S, "subdivide x5 on box", counts_5 is not None and counts_5[1] == 24 * (4 ** 5), f"counts={counts_5} t={t5:.1f}s")
    start = time.time()
    set_param(sub, {"iterations": 6})
    counts_6 = geometry_counts(sub)
    t6 = time.time() - start
    check(S, "subdivide x6 on box", counts_6 is not None and counts_6[1] == 24 * (4 ** 6), f"counts={counts_6} t={t6:.1f}s")
    print(f"  (subdivide timings: x5 {t5:.1f}s, x6 {t6:.1f}s)")


def section_stress():
    S = "stress"
    if STRESS:
        subdivide_measurement(S)

    # Boolean of two subdivided meshes.
    fresh_graph()
    box_a = add_node("mesh_box")["id"]
    sub_a = add_node("subdivide")["id"]
    box_b = add_node("mesh_box")["id"]
    sub_b = add_node("subdivide")["id"]
    tr = add_node("transform")["id"]
    boolean = add_node("mesh_boolean")["id"]
    output = add_node("output")["id"]
    connect(box_a, 0, sub_a, 0)
    connect(box_b, 0, sub_b, 0)
    connect(sub_b, 0, tr, 0)
    connect(sub_a, 0, boolean, 0)
    connect(tr, 0, boolean, 1)
    connect(boolean, 0, output, 0)
    set_param(tr, {"translation": [0.6, 0.4, 0.5]})
    start = time.time()
    set_param(sub_a, {"iterations": 3})
    set_param(sub_b, {"iterations": 3})
    counts = geometry_counts(boolean)
    tb = time.time() - start
    check(S, "boolean of two subdivided (x3) meshes", counts is not None and counts[0] > 0, f"counts={counts} t={tb:.1f}s")
    print(f"  (boolean of two subdiv3 timing: {tb:.1f}s)")

    screenshot("logs/smoke_stress.png")


def read_glb_json(path):
    """Parse the JSON chunk of a .glb file."""
    blob = pathlib.Path(path).read_bytes()
    if blob[0:4] != b"glTF":
        raise RuntimeError(f"not a GLB file: {path}")
    offset = 12
    while offset + 8 <= len(blob):
        chunk_length = int.from_bytes(blob[offset:offset + 4], "little")
        chunk_type   = blob[offset + 4:offset + 8]
        if chunk_type == b"JSON":
            return json.loads(blob[offset + 8:offset + 8 + chunk_length].decode("utf-8"))
        offset += 8 + chunk_length
    raise RuntimeError(f"no JSON chunk in GLB: {path}")


def wait_for_scene(scene_name, tries=6000):
    """load_scene is queued; poll list_scenes until the scene appears."""
    for _ in range(tries):
        scenes = call("list_scenes").get("scenes", [])
        if any(s.get("name") == scene_name for s in scenes):
            return True
        wait_frames(1)
    return False


def node_details(scene_name, node_name):
    details = call("get_node_details", {"scene_name": scene_name, "node_name": node_name})
    return details if isinstance(details, dict) else {}


def node_attachments(scene_name, node_name):
    return node_details(scene_name, node_name).get("attachments", [])


def graph_mesh_binding(scene_name, node_name):
    # The Graph Mesh a node sources its mesh from is a value group of the
    # node (doc/editor/geometry_graph_mesh.md), reported under
    # "geometry_graph_mesh"; None means the node is not bound.
    binding = node_details(scene_name, node_name).get("geometry_graph_mesh")
    return binding.get("graph_mesh") if isinstance(binding, dict) else None


def controlled_mesh(scene_name, node_name):
    # A Mesh IS a prim (doc/erhe/usd_compatibility_design.md C5), so the mesh a
    # bake controls is either the bound prim itself (the bind adopted an
    # existing Mesh prim) or the "<node> Mesh" child the bake created. The
    # ghost mesh is a companion of its own and never the controlled mesh.
    details = node_details(scene_name, node_name)
    own = details.get("mesh")
    if isinstance(own, dict):
        return own
    for child in details.get("children", []):
        if child.endswith(" Ghost Mesh"):
            continue
        child_mesh = node_details(scene_name, child).get("mesh")
        if isinstance(child_mesh, dict):
            return child_mesh
    return None


def controlled_mesh_facets(scene_name, node_name):
    mesh = controlled_mesh(scene_name, node_name)
    return mesh.get("facet_count") if isinstance(mesh, dict) else None


def mesh_child_count(scene_name, node_name):
    count = 0
    for child in node_details(scene_name, node_name).get("children", []):
        if child.endswith(" Ghost Mesh"):
            continue
        if isinstance(node_details(scene_name, child).get("mesh"), dict):
            count += 1
    return count


def node_physics(scene_name, node_name):
    # The rigid body is values of the node itself, reported in "physics";
    # None means the node carries no body.
    details = call("get_node_details", {"scene_name": scene_name, "node_name": node_name})
    return details.get("physics") if isinstance(details, dict) else None


def wait_for_scene_node(scene_name, node_name, tries=6000):
    # create_node queues the insert operation; it lands on a later frame's
    # request batch, so poll rather than assuming same-batch visibility.
    for _ in range(tries):
        data = call("get_scene_nodes", {"scene_name": scene_name})
        names = []
        def walk(entries):
            for entry in entries:
                names.append(entry.get("name", ""))
                walk(entry.get("children", []))
        if isinstance(data, dict):
            walk(data.get("nodes", []))
        if node_name in names:
            return True
        wait_frames(1)
    return False


def current_graph_publication():
    get_graph()
    entries = call("get_graph_meshes", {"scene_name": scene_name_of_test()})["graph_meshes"]
    return next(entry for entry in entries if entry["name"] == _current_graph_name)


def section_bake_transform_inputs():
    S = "bake-transform-inputs"
    scene_name = scene_name_of_test()
    for type_name in ("transform_from_node", "lattice"):
        fresh_graph()
        parent_name = f"Key Parent {type_name}"
        driver_name = f"Key Driver {type_name}"
        shape = add_node("mesh_sphere")["id"]
        radius = add_node("float")["id"]
        set_param(radius, {"value": 1.5})
        connect(radius, 0, shape, 0)
        transform = add_node(type_name)["id"]
        output = add_node("output")["id"]
        connect(shape, 0, transform, 0)
        connect(transform, 0, output, 0)

        set_param(transform, {"transform_node": driver_name})
        missing = current_graph_publication()
        check(S, f"{type_name}: unresolved driver leaves the publication unkeyed",
              missing["has_bake"] and missing["baked_input_key"] is None)

        mutate("create_node", {"name": parent_name, "scene_name": scene_name})
        wait_for_scene_node(scene_name, parent_name)
        mutate("create_node", {"name": driver_name, "parent_node_name": parent_name, "scene_name": scene_name})
        wait_for_scene_node(scene_name, driver_name)
        resolved = current_graph_publication()
        key = resolved["baked_input_key"]
        check(S, f"{type_name}: an identity driver that arrives later enables a key",
              bool(key) and resolved["baked_revision"] > missing["baked_revision"])

        mutate("set_node_transform", {"node_name": parent_name, "scene_name": scene_name, "translation": [2, 0, 0]})
        check(S, f"{type_name}: parent movement leaves the local driver key unchanged",
              current_graph_publication()["baked_input_key"] == key)

        mutate("set_node_transform", {"node_name": driver_name, "scene_name": scene_name, "translation": [1, 0, 0]})
        moved = current_graph_publication()
        check(S, f"{type_name}: driver movement changes the key",
              bool(moved["baked_input_key"]) and moved["baked_input_key"] != key)

        if type_name == "transform_from_node":
            set_param(transform, {"space": 1})
            world_key = current_graph_publication()["baked_input_key"]
            mutate("set_node_transform", {"node_name": parent_name, "scene_name": scene_name, "translation": [4, 0, 0]})
            moved_world_key = current_graph_publication()["baked_input_key"]
            check(S, "the world driver key changes when its parent moves",
                  bool(world_key) and bool(moved_world_key) and moved_world_key != world_key)
            carrier = "Smoke Driven Mesh"
            mutate("create_node", {"name": carrier, "scene_name": scene_name})
            mutate("set_node_graph_mesh", {"node_name": carrier, "graph_mesh": _current_graph_name, "scene_name": scene_name})
            with tempfile.TemporaryDirectory(prefix="erhe_bake_driver_") as temporary_dir:
                path = str(pathlib.Path(temporary_dir) / "driver_mesh_bake.glb")
                wait_for_save(call, mutate("save_scene", {"scene_name": scene_name, "path": path}))
                reopened = mutate("load_scene", {"path": path})["scene_name"]
                wait_for_scene(reopened)

                def publication_at_revision(revision):
                    for _ in range(3000):
                        entries = call("get_graph_meshes", {"scene_name": reopened})["graph_meshes"]
                        entry = next((graph for graph in entries if graph["name"] == _current_graph_name), {})
                        if entry.get("baked_revision", 0) >= revision:
                            return entry
                        wait_frames(1)
                    raise RuntimeError(f"driver graph did not publish revision {revision}")

                restored = publication_at_revision(1)
                memory = next(entry for entry in call("get_geometry_graph_memory")["graphs"]
                              if entry["scene"] == reopened and entry["graph_mesh"] == _current_graph_name)
                check(S, "the world driver graph initially restores with the radius payload released",
                      restored["restored_from_bake"] and restored["baked_input_key"] == moved_world_key and memory["payload_count"] == 0,
                      str(restored))
                before = controlled_mesh(reopened, carrier)["world_aabb"]
                mutate("set_node_transform", {"node_name": parent_name, "scene_name": reopened, "translation": [6, 0, 0]})
                edited = publication_at_revision(2)
                after = controlled_mesh(reopened, carrier)["world_aabb"]
                check(S, "an external edit restores the unevaluated radius and republishes the translated sphere",
                      not edited["restored_from_bake"] and bool(edited["baked_input_key"]) and edited["baked_input_key"] != moved_world_key and
                      all(after[bound] == [before[bound][0] + 2.0, *before[bound][1:]] for bound in ("min", "max")),
                      f"{before} -> {after}")
                mutate("close_scene", {"scene_name": reopened})
            mutate("set_node_graph_mesh", {"node_name": carrier, "graph_mesh": "", "scene_name": scene_name})


def section_bake_geometry_inputs():
    S = "bake-geometry-inputs"
    key_sets = []
    source_scenes = []
    for size in (1.0, 2.0, 1.0):
        before = {entry["name"] for entry in call("list_scenes")["scenes"]}
        mutate("create_scene")
        deadline = time.monotonic() + 30.0
        while True:
            added = [entry["name"] for entry in call("list_scenes")["scenes"] if entry["name"] not in before]
            if added or time.monotonic() >= deadline:
                break
        if not check(S, "opened a scene for the source geometry", len(added) == 1, str(added)):
            return
        scene = added[0]
        source_scenes.append(scene)
        shape = mutate("create_shape", {
            "scene_name": scene, "shape": "box", "name": "Bake Source", "add_brush": True, "size": [size, 1.0, 1.0]
        })
        if not check(S, "created a brush and mesh with known names", bool(shape and shape.get("brush_id") and shape.get("node_name")), str(shape)):
            return
        wait_for_scene_node(scene, shape["node_name"])
        keys = {}
        for node_type, parameter, item_name in (
            ("brush", "brush", shape["name"]),
            ("scene_mesh", "mesh", shape["name"]),
        ):
            mutate("create_graph_mesh", {"scene_name": scene, "name": node_type})
            source = add_node(node_type)["id"]
            output = add_node("output")["id"]
            set_param(source, {parameter: item_name})
            connect(source, 0, output, 0)
            get_graph()
            entry = next(entry for entry in call("get_graph_meshes", {"scene_name": scene})["graph_meshes"]
                         if entry["name"] == node_type)
            key = entry["baked_input_key"]
            check(S, f"{node_type} publishes a mesh and input key", bool(entry["has_bake"] and key), str(entry))
            keys[node_type] = key
        key_sets.append(keys)
    for scene in source_scenes:
        mutate("close_scene", {"scene_name": scene})
    for node_type in key_sets[0]:
        first, changed, repeated = (keys[node_type] for keys in key_sets)
        check(S, f"{node_type} content changes the key under the same name", bool(first and changed) and first != changed)
        check(S, f"{node_type} identical captured geometry restores the key", bool(first) and first == repeated)


def section_bake_input_key_in_flight():
    S = "bake-input-key-in-flight"
    fresh_graph()
    box = add_node("mesh_box")["id"]
    subdivide = add_node("subdivide")["id"]
    output = add_node("output")["id"]
    connect(box, 0, subdivide, 0)
    connect(subdivide, 0, output, 0)
    current_graph_publication()
    call("set_log_levels", {"loggers": {"editor.graph_editor": "trace"}})
    try:
        log_before = log_size()
        set_param(subdivide, {"iterations": 4})
        started = wait_memory(lambda entry: entry["evaluation_pending"], tries=120)
        if not check(S, "the publishing evaluation is in flight", started["evaluation_pending"], str(started)):
            return
        set_param(subdivide, {"iterations": 1})
        latest_key = current_graph_publication()["baked_input_key"]
        check(S, "the superseded evaluation omits its input key",
              "input key omitted for superseded run" in log_tail(log_before))
        mutate("undo")
        before_key = current_graph_publication()["baked_input_key"]
        mutate("redo")
        reedited_key = current_graph_publication()["baked_input_key"]
        check(S, "the final edit publishes its own deterministic key",
              bool(latest_key) and bool(before_key) and latest_key != before_key and latest_key == reedited_key)
    finally:
        call("set_log_levels", {"loggers": {"editor.graph_editor": "info"}})


def section_bake_group_inputs():
    S = "bake-group-inputs"
    fresh_graph()
    with tempfile.TemporaryDirectory(prefix="erhe_bake_group_inputs_") as temporary_dir:
        nested = pathlib.Path(temporary_dir) / "nested.json"
        outer = pathlib.Path(temporary_dir) / "outer.json"
        cyclic = pathlib.Path(temporary_dir) / "cyclic.json"
        original_nodes = [("mesh_box", {}), ("group_output", {})]
        edges = [(0, 0, 1, 0)]
        write_graph_file(nested, original_nodes, edges)
        write_graph_file(outer, [("group", {"path": str(nested)}), ("group_output", {})], edges)
        write_graph_file(cyclic, [("group", {"path": str(cyclic)}), ("group_output", {})], edges)

        group = add_node("group")["id"]
        transform = add_node("transform")["id"]
        output = add_node("output")["id"]
        set_param(group, {"path": str(outer)})
        connect(group, 0, transform, 0)
        connect(transform, 0, output, 0)
        original = current_graph_publication()
        key = original["baked_input_key"]
        counts = geometry_counts(group)
        check(S, "the nested group publishes a keyed mesh", bool(key) and counts is not None, str(original))

        write_graph_file(nested, [("mesh_box", {"subdivisions": [3, 3, 3]}), ("group_output", {})], edges)
        set_param(group, {"path": str(outer)})  # reads the files again
        set_param(transform, {"translation": [1.0, 0.0, 0.0]})
        changed = current_graph_publication()
        new_counts = geometry_counts(group)
        check(S, "setting the path again reads a nested file that changed under the same name",
              new_counts is not None and new_counts != counts, f"{counts} -> {new_counts}")
        mutate("undo")
        no_transform = current_graph_publication()["baked_input_key"]
        check(S, "identical root parameters still key the new nested file differently",
              bool(no_transform) and no_transform != key and no_transform != changed["baked_input_key"])

        set_param(group, {"path": str(cyclic)})
        uncached = current_graph_publication()
        check(S, "a group reference cycle publishes no cache key", uncached["baked_input_key"] is None, str(uncached))


def section_bake_input_key():
    S = "bake-input-key"
    fresh_graph()

    box = add_node("mesh_box")["id"]
    sphere = add_node("mesh_sphere")["id"]
    join = add_node("join")["id"]
    output = add_node("output")["id"]
    connect(box, 0, join, 0)
    connect(sphere, 0, join, 0)
    connect(join, 0, output, 0)
    baked = current_graph_publication()
    key = baked["baked_input_key"]
    if not check(S, "the published mesh has an input key", bool(key) and len(key) == 32, str(baked)):
        return

    mutate("geometry_graph_set_node_layout", {"node_id": box, "position": [300, 150], "width": 220})
    moved = current_graph_publication()
    check(S, "a layout edit keeps the input key and revision",
          (moved["baked_input_key"], moved["baked_revision"]) == (key, baked["baked_revision"]))

    set_param(sphere, {"radius": 0.75})
    edited = current_graph_publication()
    check(S, "a parameter edit changes the published key with the revision",
          bool(edited["baked_input_key"]) and edited["baked_input_key"] != key
          and edited["baked_revision"] > baked["baked_revision"])
    mutate("undo")
    check(S, "undo recovers the original key", current_graph_publication()["baked_input_key"] == key)

    disconnect(box, 0, join, 0)
    connect(box, 0, join, 0)
    reordered = current_graph_publication()["baked_input_key"]
    check(S, "multi-input order changes the key", bool(reordered) and reordered != key)

    mutate("geometry_graph_set_display_flags", {"node_id": sphere, "display": True})
    display = current_graph_publication()["baked_input_key"]
    check(S, "the display designation changes the key", bool(display) and display != reordered)
    mutate("geometry_graph_set_display_flags", {"node_id": box, "ghost": True})
    ghost = current_graph_publication()["baked_input_key"]
    check(S, "the ghost designation changes the key", bool(ghost) and ghost != display)

    add_node("output")
    check(S, "a second mesh output makes the graph ineligible", current_graph_publication()["baked_input_key"] is None)


def section_bake_producer_inputs():
    S = "bake-producer-inputs"
    scene = scene_name_of_test()
    producer, consumer = "Smoke Mesh Producer", "Smoke Mesh Consumer"
    source_carrier, sink_carrier = "Smoke Producer Carrier", "Smoke Consumer Carrier"

    def create_asset(name, binding):
        mutate("create_node", {"name": binding, "scene_name": scene})
        mutate("create_graph_mesh", {"name": name, "scene_name": scene})
        mutate("set_node_graph_mesh", {"scene_name": scene, "node_name": binding, "graph_mesh": name})

    def publications(in_scene):
        return {entry["name"]: entry for entry in call("get_graph_meshes", {"scene_name": in_scene})["graph_meshes"]}

    create_asset(consumer, sink_carrier)
    source = add_node("scene_mesh")["id"]
    set_param(source, {"mesh": source_carrier + " Mesh"})
    output = add_node("output")["id"]
    connect(source, 0, output, 0)
    get_graph()
    check(S, "the unresolved source has no key", publications(scene)[consumer]["baked_input_key"] is None)

    mutate("create_node", {"name": source_carrier, "scene_name": scene})
    mutate("create_graph_mesh", {"name": producer, "scene_name": scene})
    box = add_node("mesh_box")["id"]
    producer_output = add_node("output")["id"]
    connect(box, 0, producer_output, 0)
    get_graph()
    mutate("set_node_graph_mesh", {"scene_name": scene, "node_name": source_carrier, "graph_mesh": producer})
    get_graph()
    first = publications(scene)[consumer]
    check(S, "binding an already published producer resolves and re-evaluates the consumer",
          bool(first["baked_input_key"]) and controlled_mesh_facets(scene, sink_carrier) == 24, str(first))

    set_param(box, {"subdivisions": [2, 2, 2]})
    get_graph()
    second = publications(scene)[consumer]
    facets = controlled_mesh_facets(scene, sink_carrier)
    check(S, "producer edits refresh the consumed geometry and the consumer key",
          bool(second["baked_input_key"]) and second["baked_input_key"] != first["baked_input_key"] and facets > 24, str(second))

    direct_carrier = "Smoke Producer Direct Mesh"
    mutate("create_shape", {"shape": "box", "name": direct_carrier, "scene_name": scene})
    mutate("set_node_graph_mesh", {"scene_name": scene, "node_name": direct_carrier, "graph_mesh": producer})
    mutate("set_geometry_graph_target", {"graph_mesh": consumer, "scene_name": scene})
    direct_source = add_node("scene_mesh")["id"]
    set_param(direct_source, {"mesh": direct_carrier})
    join = add_node("join")["id"]
    connect(direct_source, 0, join, 0)
    connect(source, 0, join, 0)
    connect(join, 0, output, 0)
    get_graph()
    before_save = publications(scene)[consumer]["baked_input_key"]
    with tempfile.TemporaryDirectory(prefix="erhe_bake_producer_") as temporary_dir:
        path = str(pathlib.Path(temporary_dir) / "producer_order.glb")
        wait_for_save(call, mutate("save_scene", {"scene_name": scene, "path": path}))
        loaded = mutate("load_scene", {"path": path})["scene_name"]
        check(S, "the scene with produced inputs opens", wait_for_scene(loaded))
        get_graph()
        copies = publications(loaded)
        check(S, "the producer and consumer both restore on their first publication",
              all(copies[name]["restored_from_bake"] and copies[name]["baked_revision"] == 1 for name in (producer, consumer)) and
              bool(before_save) and copies[consumer]["baked_input_key"] == before_save and
              controlled_mesh_facets(loaded, sink_carrier) == facets * 2 and node_details(loaded, direct_carrier).get("mesh") is not None,
              str(copies.get(consumer)))
        mutate("close_scene", {"scene_name": loaded})

    mutate("set_geometry_graph_target", {"graph_mesh": producer, "scene_name": scene})
    feedback = add_node("scene_mesh")["id"]
    set_param(feedback, {"mesh": sink_carrier + " Mesh"})
    disconnect(box, 0, producer_output, 0)
    connect(feedback, 0, producer_output, 0)
    get_graph()
    cycle = publications(scene)
    wait_frames(5)
    settled = publications(scene)
    check(S, "a cyclic source runs without keying or repeatedly publishing",
          cycle[producer]["baked_input_key"] is None and
          all(cycle[name]["baked_revision"] == settled[name]["baked_revision"] for name in (producer, consumer)),
          str(cycle[producer]))
    mutate("set_node_graph_mesh", {"scene_name": scene, "node_name": source_carrier, "graph_mesh": ""})
    mutate("set_node_graph_mesh", {"scene_name": scene, "node_name": direct_carrier, "graph_mesh": ""})
    mutate("set_node_graph_mesh", {"scene_name": scene, "node_name": sink_carrier, "graph_mesh": ""})


def section_bake_lookup_close():
    S = "bake-lookup-close"
    original_scenes = {entry["name"] for entry in call("list_scenes")["scenes"]}
    mutate("create_scene")
    scene = None
    for _ in range(3000):
        created = {entry["name"] for entry in call("list_scenes")["scenes"]} - original_scenes
        if created:
            scene = created.pop()
            break
        wait_frames(1)
    if scene is None:
        raise RuntimeError("empty scene was not created")
    name = "Smoke Close During Mesh Lookup"
    mutate("create_graph_mesh", {"scene_name": scene, "name": name})
    box = add_node("mesh_box")["id"]
    subdivide = add_node("subdivide")["id"]
    set_param(subdivide, {"iterations": 4})
    connect(box, 0, subdivide, 0)
    connect(subdivide, 0, add_node("output")["id"], 0)
    get_graph()
    key = call("get_graph_meshes", {"scene_name": scene})["graph_meshes"][0]["baked_input_key"]
    with tempfile.TemporaryDirectory(prefix="erhe_close_mesh_lookup_") as temporary_dir:
        path = str(pathlib.Path(temporary_dir) / "close_mesh_lookup.glb")
        wait_for_save(call, mutate("save_scene", {"scene_name": scene, "path": path}))
        mutate("close_scene", {"scene_name": scene})
        call("set_log_levels", {"loggers": {"editor.graph_editor": "trace"}})
        try:
            mark = log_size()
            reopened = mutate("load_scene", {"path": path})["scene_name"]
            if not wait_for_scene(reopened):
                raise RuntimeError(f"scene {reopened} did not open")
            mutate("close_scene", {"scene_name": reopened})
            for _ in range(3000):
                scenes = {entry["name"] for entry in call("list_scenes")["scenes"]}
                if reopened not in scenes and call("get_async_status").get("idle"):
                    break
                wait_frames(1)
            trace = log_tail(mark)
            check(S, "closing the scene discards its in-flight mesh bake",
                  reopened not in scenes and bool(key) and f"looking up mesh bake {key}" in trace and
                  f"discarded restored mesh bake for closed graph '{name}'" in trace)
        finally:
            call("set_log_levels", {"loggers": {"editor.graph_editor": "info"}})


def section_graph_mesh_asset():
    """Graph Mesh as a content-library asset + Geometry Graph Mesh node
    attachment: create + select, edit the selected asset, bind scene nodes,
    live re-bake propagation, shared bake, physics-through-bake, unbind, and
    scene save/load round-trip (scene file v7) without duplicating the baked
    products."""
    S = "graph-mesh-asset"

    scene_name = scene_name_of_test()

    created = mutate("create_graph_mesh", {"name": "Smoke GM", "scene_name": scene_name})
    check(S, "create_graph_mesh creates the asset", bool(created) and created.get("created"), detail=str(created))
    asset_id = created.get("id") if created else None
    graph = get_graph()
    check(S, "geometry_graph tools target the created asset",
          (graph.get("graph_mesh_name") == "Smoke GM") and (graph.get("selected") is True))

    box = add_node("mesh_box")
    out = add_node("output")
    connect(box["id"], 0, out["id"], 0)
    get_graph()  # evaluation barrier
    entries = [e for e in call("get_graph_meshes", {"scene_name": scene_name})["graph_meshes"] if e["name"] == "Smoke GM"]
    check(S, "asset publishes a bake after evaluation", len(entries) == 1 and entries[0].get("has_bake"), detail=str(entries))

    mutate("create_node", {"name": "Smoke GM Node", "scene_name": scene_name})
    check(S, "bound scene node created", wait_for_scene_node(scene_name, "Smoke GM Node"))
    bound = mutate("set_node_graph_mesh", {"node_name": "Smoke GM Node", "graph_mesh": "Smoke GM", "scene_name": scene_name})
    check(S, "set_node_graph_mesh binds", bool(bound) and bound.get("bound"), detail=str(bound))
    get_graph()
    binding = graph_mesh_binding(scene_name, "Smoke GM Node")
    check(S, "the node's binding names the asset", binding == "Smoke GM", detail=str(binding))
    check(S, "controlled mesh carries the box geometry",
          controlled_mesh_facets(scene_name, "Smoke GM Node") == 24,
          detail=str(controlled_mesh(scene_name, "Smoke GM Node")))

    # Live link: a graph edit re-bakes and re-renders every bound node.
    sub = add_node("subdivide")
    disconnect(box["id"], 0, out["id"], 0)
    connect(box["id"], 0, sub["id"], 0)
    connect(sub["id"], 0, out["id"], 0)
    get_graph()
    check(S, "graph edit re-bakes the bound node's mesh",
          controlled_mesh_facets(scene_name, "Smoke GM Node") == 96,
          detail=str(controlled_mesh(scene_name, "Smoke GM Node")))

    # A second node bound to the same asset picks up the existing bake at
    # bind time (no re-evaluation) and shares the GPU primitive.
    mutate("create_node", {"name": "Smoke GM Node 2", "scene_name": scene_name})
    check(S, "second scene node created", wait_for_scene_node(scene_name, "Smoke GM Node 2"))
    mutate("set_node_graph_mesh", {"node_name": "Smoke GM Node 2", "graph_mesh": "Smoke GM", "scene_name": scene_name})
    check(S, "second node shares the existing bake at bind time",
          controlled_mesh_facets(scene_name, "Smoke GM Node 2") == 96,
          detail=str(controlled_mesh(scene_name, "Smoke GM Node 2")))

    # Binding a prim that ALREADY IS a Mesh (and carries a rigid body, from
    # brush placement) must ADOPT them - the bake replaces the adopted
    # prim's own primitives and adds no Mesh child; with graph physics off,
    # the adopted rigid body is removed (the bake dictates the physics
    # state).
    mutate("create_shape", {"shape": "box", "name": "Smoke GM Shape", "scene_name": scene_name})
    check(S, "shape node created", wait_for_scene_node(scene_name, "Smoke GM Shape"))
    mutate("set_node_graph_mesh", {"node_name": "Smoke GM Shape", "graph_mesh": "Smoke GM", "scene_name": scene_name})
    get_graph()
    own_mesh = node_details(scene_name, "Smoke GM Shape").get("mesh")
    extra_meshes = mesh_child_count(scene_name, "Smoke GM Shape")
    phys = node_physics(scene_name, "Smoke GM Shape")
    check(S, "binding adopts the existing mesh prim (re-baked, no Mesh child added)",
          isinstance(own_mesh, dict) and own_mesh.get("facet_count") == 96 and extra_meshes == 0,
          detail=f"own={own_mesh} mesh_children={extra_meshes}")
    check(S, "graph without physics removes the adopted physics", phys is None, detail=str(phys))
    mutate("set_node_graph_mesh", {"node_name": "Smoke GM Shape", "graph_mesh": "", "scene_name": scene_name})

    # Issue #252: the window TARGET (not the global selection) drives which
    # graph the tools edit. Clearing / setting the target is explicit now.
    mutate("set_geometry_graph_target", {"graph_mesh": ""})
    check(S, "cleared target -> tools report the empty state", get_graph().get("selected") is False)
    mutate("set_geometry_graph_target", {"graph_mesh": "Smoke GM", "scene_name": scene_name})
    check(S, "asset re-targetable by name", get_graph().get("graph_mesh_name") == "Smoke GM")

    # Physics travels with the bake to every bound node.
    set_param(out["id"], {"physics": True})
    get_graph()
    phys = node_physics(scene_name, "Smoke GM Node 2")
    check(S, "physics enable materializes a rigid body on bound nodes", phys is not None, detail=str(phys))
    set_param(out["id"], {"physics": False})
    get_graph()
    phys = node_physics(scene_name, "Smoke GM Node 2")
    check(S, "physics disable removes the rigid body from bound nodes", phys is None, detail=str(phys))

    # Unbind removes the attachment and its controlled products.
    mutate("set_node_graph_mesh", {"node_name": "Smoke GM Node 2", "graph_mesh": "", "scene_name": scene_name})
    binding = graph_mesh_binding(scene_name, "Smoke GM Node 2")
    facets = controlled_mesh_facets(scene_name, "Smoke GM Node 2")
    check(S, "unbind removes the binding and the controlled mesh",
          (binding is None) and (facets is None), detail=f"binding={binding} facets={facets}")

    saved_key = next(
        entry["baked_input_key"]
        for entry in call("get_graph_meshes", {"scene_name": scene_name})["graph_meshes"]
        if entry["name"] == "Smoke GM"
    )
    # Scene save/load round-trip (erhe-authored glTF scene file; the graph
    # assets and bindings ride in the root-level ERHE_node_graphs extension).
    # The baked products must NOT be double-persisted as ordinary mesh /
    # physics records on the bound node.
    scene_path = pathlib.Path("logs/geometry_smoke/smoke_graph_mesh.glb")
    scene_path.parent.mkdir(parents=True, exist_ok=True)
    wait_for_save(call, mutate("save_scene", {"scene_name": scene_name, "path": str(scene_path)}))
    check(S, "save wrote the scene file", scene_path.is_file(), detail=str(scene_path))
    if scene_path.is_file():
        doc = read_glb_json(scene_path)
        node_graphs = doc.get("extensions", {}).get("ERHE_node_graphs", {})
        saved_assets = [g for g in node_graphs.get("graph_meshes", []) if g.get("name") == "Smoke GM" and g.get("graph")]
        check(S, "ERHE_node_graphs persists the Graph Mesh asset", len(saved_assets) == 1, detail=str(saved_assets)[:120])
        # Sections that ran before leave bound nodes in the scene: only the bindings of this asset count.
        bindings = [binding for binding in node_graphs.get("node_bindings", []) if binding.get("graph_mesh") == "Smoke GM"]
        check(S, "ERHE_node_graphs persists the node binding", len(bindings) == 1 and bindings[0].get("graph_mesh") == "Smoke GM", detail=str(bindings))
        if len(bindings) == 1:
            gltf_nodes = doc.get("nodes", [])
            node_index = bindings[0].get("node", -1)
            bound_node = gltf_nodes[node_index] if 0 <= node_index < len(gltf_nodes) else {}
            node_extensions = bound_node.get("extensions", {})
            check(S, "controlled mesh is not double-persisted", "mesh" not in bound_node, detail=str(bound_node)[:120])
            has_physics = "KHR_physics_rigid_bodies" in node_extensions
            check(S, "controlled physics is not double-persisted", not has_physics, detail=str(sorted(node_extensions.keys())))

    before = len([g for g in call("get_graph_meshes")["graph_meshes"] if g["name"] == "Smoke GM"])
    queued = mutate("load_scene", {"path": str(scene_path)})
    check(S, "load_scene queued the load", bool(queued) and queued.get("queued"), detail=str(queued))
    check(S, "loaded scene appears in list_scenes", wait_for_scene("smoke_graph_mesh"))
    get_graph()  # barrier: the loaded graph evaluates and pushes to its binding
    after = [g for g in call("get_graph_meshes")["graph_meshes"] if g["name"] == "Smoke GM"]
    check(S, "reloaded scene reconstructs the asset", len(after) >= before + 1, detail=f"{before}->{len(after)}")
    check(S, "reloaded asset re-bakes", len(after) >= 1 and all(g.get("has_bake") for g in after), detail=str(after))
    reloaded = [g for g in after if g["scene"] == "smoke_graph_mesh"]
    check(S, "the reloaded graph publishes the same input key",
          bool(saved_key) and len(reloaded) == 1 and reloaded[0]["baked_input_key"] == saved_key, detail=str(reloaded))

    # Cleanup: unbind the remaining node, drop the scene file, clear the target.
    mutate("set_node_graph_mesh", {"node_name": "Smoke GM Node", "graph_mesh": "", "scene_name": scene_name})
    mutate("set_geometry_graph_target", {"graph_mesh": ""})
    mutate("close_scene", {"scene_name": "smoke_graph_mesh"})
    scene_path.unlink(missing_ok=True)
    check(S, "empty state after cleanup", get_graph().get("selected") is False)


GRAPH_WINDOW = "Geometry Graph"
# Frames after which Geometry_graph_residency has released a graph that nothing shows or reads, with a margin.
RELEASE_FRAMES = 90


def graph_memory():
    return next(g for g in call("get_geometry_graph_memory")["graphs"] if g["graph_mesh"] == _current_graph_name)


def wait_memory(predicate, tries=3000, step=1):
    """Until the memory report of the current graph fulfils the predicate, for at most `tries` frames, read every `step` frames."""
    entry = graph_memory()
    while not predicate(entry) and (tries > 0):
        wait_frames(step)
        tries -= step
        entry = graph_memory()
    return entry


def wait_release(tries=RELEASE_FRAMES + 10):
    return wait_memory(is_released, tries, 10)


def evaluation_log(mark):
    """(evaluated, restored) node ids logged since `mark`."""
    wait_frames(2)
    lines = log_tail(mark).splitlines()
    ids = lambda word: sorted(int(line.rsplit(" ", 1)[-1]) for line in lines if f"Geometry_graph: {word} node" in line)
    return ids("evaluating"), ids("restoring")


def is_released(entry):
    return (entry["payload_count"], entry["preview_count"], entry["preview_texture_count"]) == (0, 0, 0)


def section_residency():
    S = "residency"
    call("set_log_levels", {"loggers": {"editor.graph_editor": "trace"}})
    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": False})
    fresh_graph()
    box       = add_node("mesh_box")["id"]
    subdivide = add_node("subdivide")["id"]
    transform = add_node("transform")["id"]
    output    = add_node("output")["id"]
    sphere    = add_node("mesh_sphere")["id"]
    measured  = add_node("passthrough")["id"]
    connect(box, 0, subdivide, 0)
    connect(subdivide, 0, transform, 0)
    connect(transform, 0, output, 0)
    connect(sphere, 0, measured, 0)
    node_ids = (box, subdivide, transform, sphere, measured)

    def payloads():
        graph = get_graph()
        return {node_id: node_by_id(graph, node_id)["output_payloads"] for node_id in node_ids}

    before = payloads()
    held = graph_memory()
    check(S, "get_geometry_graph holds the payloads of a hidden graph",
          held["resident"] and not held["shown"] and (held["payload_count"] > 0) and all(p[0]["vertex_count"] > 0 for p in before.values()), str(held))
    check(S, "and builds no preview for it", (held["preview_count"] == 0) and (held["preview_geometry_bytes"] == 0), str(held))

    wait_frames(RELEASE_FRAMES)
    released = graph_memory()
    check(S, "a hidden graph nobody reads releases its payloads and previews and keeps its bake",
          is_released(released) and not released["resident"] and (released["baked_revision"] == held["baked_revision"]) and current_graph_has_bake(), str(released))
    check(S, "a held graph reports its bytes, a released one only its products",
          (held["geometry_bytes"] > 0) and (held["product_bytes"] > 0) and (held["run_peak_bytes"] >= held["geometry_bytes"])
          and (released["geometry_bytes"] == 0) and (released["preview_geometry_bytes"] == 0) and (released["preview_buffer_bytes"] == 0)
          and (released["product_bytes"] > 0) and (released["product_bytes"] == released["product_geometry_bytes"] + released["product_gpu_bytes"] + released["product_raytrace_bytes"]),
          f"{held}, {released}")

    mark = log_size()
    after = payloads()
    evaluated, restored = evaluation_log(mark)
    check(S, "a read restores the same payloads, evaluates no edit and publishes no bake",
          (after == before) and (evaluated == []) and (restored == sorted(node_ids)) and (graph_memory()["baked_revision"] == held["baked_revision"]),
          f"evaluated {evaluated}, restored {restored}, {after}")

    wait_frames(RELEASE_FRAMES)
    mark = log_size()
    check(S, "released again", is_released(graph_memory()), str(graph_memory()))
    set_param(transform, {"translation": [1.0, 2.0, 3.0]})
    edited = wait_memory(lambda e: not e["evaluation_pending"])
    evaluated, restored = evaluation_log(mark)
    check(S, "an edit of a released graph restores its sources alone and builds no preview",
          (evaluated == sorted((transform, output))) and (restored == sorted((box, subdivide))) and (edited["baked_revision"] > held["baked_revision"])
          and (edited["preview_count"] == 0), f"evaluated {evaluated}, restored {restored}, {edited}")

    mark = log_size()
    set_param(transform, {"translation": [1.0, 2.0, 4.0]})
    wait_memory(lambda e: not e["evaluation_pending"])
    evaluated, restored = evaluation_log(mark)
    check(S, "the next edit right after it restores nothing", (evaluated == sorted((transform, output))) and (restored == []), f"evaluated {evaluated}, restored {restored}")

    wait_frames(RELEASE_FRAMES)
    revision = graph_memory()["baked_revision"]
    mark = log_size()
    mutate("geometry_graph_set_display_flags", {"node_id": sphere, "display": True})
    displayed = wait_memory(lambda e: not e["evaluation_pending"])
    evaluated, restored = evaluation_log(mark)
    check(S, "a display node set on a released graph is restored for the bake", (evaluated == [output]) and (sphere in restored) and (displayed["baked_revision"] > revision),
          f"evaluated {evaluated}, restored {restored}, {displayed}")
    undo()

    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": True, "focus": True})
    shown = wait_memory(lambda e: e["shown"] and not e["evaluation_pending"] and (e["preview_texture_count"] >= len(node_ids)))
    check(S, "a shown graph has every preview", shown["shown"] and (shown["preview_count"] == len(node_ids)) and (shown["preview_texture_count"] == len(node_ids)), str(shown))
    wait_frames(RELEASE_FRAMES)
    kept = graph_memory()
    check(S, "and keeps them", (kept["payload_count"] == shown["payload_count"]) and (kept["preview_texture_count"] == len(node_ids)), str(kept))
    shown_graph = get_graph()
    check(S, "a shown graph reports its bytes and the time of its nodes",
          (kept["geometry_bytes"] > 0) and (kept["preview_geometry_bytes"] == 0) and (kept["preview_buffer_bytes"] > 0) and (kept["product_bytes"] > 0)
          and all(node_by_id(shown_graph, node_id).get("evaluate_ms", 0.0) > 0.0 for node_id in node_ids)
          and all(node_by_id(shown_graph, node_id).get("preview_ms", 0.0) > 0.0 for node_id in node_ids),
          f"{kept}, {[(node_by_id(shown_graph, n).get('evaluate_ms'), node_by_id(shown_graph, n).get('preview_ms')) for n in node_ids]}")
    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": False})
    hidden = wait_release()
    check(S, "hiding the window releases the graph", is_released(hidden) and (hidden["baked_revision"] == shown["baked_revision"]), str(hidden))
    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": True, "focus": True})
    call("set_log_levels", {"loggers": {"editor.graph_editor": "info"}})


def section_render_geometry():
    """One render geometry and one preview per payload geometry (doc/editor/geometry_nodes.md "Render geometry")."""
    S = "render_geometry"
    sn = scene_name_of_test()
    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": True, "focus": True})
    fresh_graph()
    sphere = add_node("mesh_sphere")["id"]
    same   = add_node("passthrough")["id"]
    output = add_node("output")["id"]
    connect(sphere, 0, same, 0)
    settle = lambda count: wait_memory(lambda e: e["shown"] and not e["evaluation_pending"] and (e["preview_count"] == count))
    alone = settle(2)
    check(S, "a pass-through node shares the preview of its source", (alone["preview_count"] == 2) and (alone["preview_primitive_count"] == 1), str(alone))

    connect(same, 0, output, 0)
    get_graph()
    call("set_log_levels", {"loggers": {"editor.graph_editor": "trace"}})

    def copies_made(change):
        """Render geometries made by the run of `change`."""
        mark = log_size()
        change()
        get_graph()
        wait_frames(2)
        return log_tail(mark).count("render_geometry_copy=")

    made = copies_made(lambda: set_param(sphere, {"radius": 1.25}))
    check(S, "previews and output of a run share one render geometry", made == 1, str(made))
    joined = settle(2)
    check(S, "the product alone keeps it", (joined["preview_geometry_bytes"] == 0) and (joined["preview_buffer_bytes"] > 0) and (joined["product_geometry_bytes"] > 0), str(joined))
    ghosted = copies_made(lambda: mutate("geometry_graph_set_display_flags", {"node_id": same, "ghost": True}))
    ghost_bytes = graph_memory()["product_geometry_bytes"]
    check(S, "a ghost of the same payload has a geometry of its own", (ghosted == 1) and (ghost_bytes == 2 * joined["product_geometry_bytes"]), f"{ghosted} {ghost_bytes} {joined}")
    mutate("geometry_graph_set_display_flags", {"node_id": same, "ghost": False})
    get_graph()
    call("set_log_levels", {"loggers": {"editor.graph_editor": "info"}})

    bind_node(sn, "Render Geometry Node")
    position = lambda: call("get_mesh_attribute_values", {"scene_name": sn, "node_name": "Render Geometry Node", "domain": "vertex", "indices": [0]})["elements"][0]["position"]
    made = position()
    mutate("set_mesh_attribute_values", {"scene_name": sn, "node_name": "Render Geometry Node", "attribute": "position", "elements": [0], "value": [7.0, 8.0, 9.0]})
    check(S, "a vertex of the bound mesh is edited in place", position() == [7.0, 8.0, 9.0], str(position()))
    set_param(output, {"physics": True})
    get_graph()
    check(S, "the next bake does not have the edit", position() == made, f"{made} -> {position()}")
    mutate("set_node_graph_mesh", {"node_name": "Render Geometry Node", "graph_mesh": "", "scene_name": sn})

    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": False})
    wait_release()
    get_graph()
    hidden = graph_memory()
    check(S, "a hidden graph that is read has no preview", hidden["resident"] and (hidden["payload_count"] > 0) and (hidden["preview_count"] == 0), str(hidden))
    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": True, "focus": True})
    shown = settle(2)
    check(S, "showing it builds them, and publishes nothing",
          (shown["preview_count"] == 2) and (shown["preview_primitive_count"] == 1) and (shown["baked_revision"] == hidden["baked_revision"]), f"{hidden}, {shown}")

    # A group stays entered behind another dock tab: its inner previews wait for the window too.
    fresh_graph()
    crate = add_group(SMOKE_CRATE, "smoke_crate")["id"]
    wait_layout()
    enter(crate)
    settle_group = lambda: wait_memory(lambda e: e["shown"] and not e["evaluation_pending"] and (e["preview_count"] > 1))
    entered = settle_group()
    check(S, "a group shares the preview of its inner output's source", 0 < entered["preview_primitive_count"] < entered["preview_count"], str(entered))
    call("set_window_visibility", {"title": "Texture Graph", "visible": True, "focus": True})
    covered = wait_release(2 * RELEASE_FRAMES)
    check(S, "another tab in front releases the graph and keeps the group entered", is_released(covered) and not covered["shown"] and (len(level_status()) == 1), str(covered))
    get_graph()
    mark = log_size()
    call("set_log_levels", {"loggers": {"editor.graph_editor": "trace"}})
    wait_frames(20)
    evaluated, restored = evaluation_log(mark)
    held = graph_memory()
    check(S, "an entered group behind another tab that is read builds no preview and settles",
          (held["preview_count"] == 0) and not held["evaluation_pending"] and (evaluated == []) and (restored == []), f"{evaluated} {restored} {held}")
    call("set_log_levels", {"loggers": {"editor.graph_editor": "info"}})
    call("set_window_visibility", {"title": "Texture Graph", "visible": False})
    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": True, "focus": True})
    again = settle_group()
    check(S, "showing it brings the inner previews back", again["preview_count"] == entered["preview_count"], f"{entered}, {again}")
    leave()


# ---------------------------------------------------------------- preview textures

PREVIEW_ZOOMS = [0.3 * ((8.0 / 0.3) ** (i / 12)) for i in range(13)]
PREVIEW_SWEEP = PREVIEW_ZOOMS + PREVIEW_ZOOMS[-2::-1]
PREVIEW_LIMIT = 2048


def preview_state():
    """(preview_pool, previews by node id) of the current graph."""
    memory = call("get_geometry_graph_memory")
    entry = next(g for g in memory["graphs"] if g["graph_mesh"] == _current_graph_name)
    return memory["preview_pool"], entry, {p["node_id"]: p for p in entry["previews"]}


def preview_settle(timeout_s=120.0):
    """Frames until every preview has the texture it asked for and no run is pending, then a few more."""
    deadline = time.monotonic() + timeout_s
    while True:
        pool, entry, previews = preview_state()
        if (not entry["evaluation_pending"]) and previews and all(p["texture_size"] == p["requested_size"] for p in previews.values()):
            break
        if time.monotonic() > deadline:
            check("preview_textures", "previews settle", False, str(list(previews.values())[:3]))
            break
        wait_frames(1)
    wait_frames(6)
    return preview_state()


def preview_zoom(zoom):
    call("geometry_graph_set_view", {"zoom": zoom})
    wait_frames(2)
    return preview_settle()


def stretched_previews(previews):
    return [p for p in previews.values() if p["visible"] and (p["displayed_size"] > p["texture_size"]) and (p["texture_size"] < PREVIEW_LIMIT)]


def section_preview_textures():
    """The preview textures of a shown graph (doc/editor/geometry_nodes.md "Node previews")."""
    S = "preview_textures"
    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": True, "focus": True})
    fresh_graph()
    types = ["mesh_cone", "mesh_torus", "mesh_sphere", "mesh_box", "mesh_disc", "mesh_cone", "mesh_torus", "mesh_sphere", "mesh_box"]
    ids = [add_node(t)["id"] for t in types]
    wait_layout()
    for k, node_id in enumerate(ids):
        call("geometry_graph_set_node_layout", {"node_id": node_id, "position": [(k % 3) * 330, (k // 3) * 420]})
    pool, entry, previews = preview_settle()
    check(S, "every node has a preview", len(previews) == len(ids), str(len(previews)))

    created = []
    for sweep in (1, 2):
        before = preview_state()[0]["created_count"]
        worst, off, over = [], [], []
        for zoom in PREVIEW_SWEEP:
            pool, entry, previews = preview_zoom(zoom)
            worst += stretched_previews(previews)
            off += [p for p in previews.values() if (not p["visible"]) and (p["texture_size"] > 256)]
            over += [pool] if pool["free_bytes"] > pool["free_byte_limit"] else []
        created.append(preview_state()[0]["created_count"] - before)
        check(S, f"sweep {sweep}: once settled no visible preview is stretched", not worst, str(worst[:2]))
        check(S, f"sweep {sweep}: off-screen previews are 256 or less", not off, str(off[:2]))
        check(S, f"sweep {sweep}: free bytes stay within the limit", not over, str(over[:1]))
    check(S, "the second sweep creates no texture", created[1] == 0, f"created per sweep {created}")

    pool, entry, previews = preview_zoom(1.0)
    wait_frames(2)
    settled = preview_state()[0]
    wait_frames(60)
    check(S, "60 idle frames create and free nothing", preview_state()[0] == settled, f"{settled} -> {preview_state()[0]}")

    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": False})
    deadline = time.monotonic() + 60.0
    pool = preview_state()[0]
    while ((pool["used_count"] != 0) or (pool["free_count"] != 0)) and (time.monotonic() < deadline):
        wait_frames(1)
        pool = preview_state()[0]
    check(S, "hiding the window empties the pool", (pool["used_count"] == 0) and (pool["free_bytes"] == 0), str(pool))
    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": True, "focus": True})
    pool, entry, previews = preview_settle()
    check(S, "showing it again brings every preview back", (len(previews) == len(ids)) and not stretched_previews(previews), f"{len(previews)} {pool}")

    node_id = ids[0]
    used = preview_zoom(1.0)[0]["used_count"]
    call("geometry_graph_remove_node", {"node_id": node_id})
    deadline = time.monotonic() + 60.0
    pool = preview_state()[0]
    while (pool["used_count"] != used - 1) and (time.monotonic() < deadline):
        wait_frames(1)
        pool = preview_state()[0]
    check(S, "a removed node gives its texture back", pool["used_count"] == used - 1, f"{used} -> {pool['used_count']}")
    undo()
    pool, entry, previews = preview_settle()
    check(S, "undo renders it again", (node_id in previews) and (pool["used_count"] == used), f"{used} {pool['used_count']}")

    fresh_graph()
    crate = add_group(SMOKE_CRATE, "smoke_crate")["id"]
    wait_layout()
    pool, entry, previews = preview_zoom(8.0)
    big = previews[crate]["texture_size"]
    check(S, "outer node at zoom 8 has a large texture", big >= 1024, str(big))
    enter(crate)
    wait_frames(3)
    pool, entry, previews = preview_settle()
    check(S, "entering a group shrinks the outer level to 256 or less", (previews[crate]["texture_size"] <= 256) and (len(previews) > 1), str({i: p["texture_size"] for i, p in previews.items()}))
    leave()
    call("geometry_graph_set_view", {"zoom": 8.0})
    pool, entry, previews = preview_settle()
    check(S, "leaving restores it", (previews[crate]["texture_size"] >= big) and (len(previews) == 1), str({i: p["texture_size"] for i, p in previews.items()}))
    call("geometry_graph_set_view", {"zoom": 1.0})
    # Behind another tab, as in the default layout: the sections after this one build no previews.
    call("set_window_visibility", {"title": "Texture Graph", "visible": True, "focus": True})


# ---------------------------------------------------------------- embedded groups

def link(source_node, source_slot, sink_node, sink_slot):
    return {"source_node": source_node, "source_slot": source_slot, "sink_node": sink_node, "sink_slot": sink_slot}


def group_asset(label, nodes, links):
    """nodes = [(type, parameters), ...], links = [(source_index, source_slot, sink_index, sink_slot), ...]."""
    return {
        "version": 1,
        "label": label,
        "nodes": [{"type": t, "parameters": p} for (t, p) in nodes],
        "links": [link(*entry) for entry in links],
    }


# A sphere, the sphere subdivided and the radius; the pins sort by order, not by node index.
SMOKE_BALL = group_asset("Ball", [
    ("group_input",  {"name": "slices", "type": "int",   "order": 1, "default": 8}),
    ("group_input",  {"name": "radius", "type": "float", "order": 0, "default": 0.5}),
    ("mesh_sphere",  {"stacks": 6}),
    ("subdivide",    {"mode": 0, "iterations": 1}),
    ("group_output", {"name": "fine", "type": "geometry", "order": 1}),
    ("group_output", {"name": "body", "type": "geometry", "order": 0}),
    ("group_output", {"name": "size", "type": "float",    "order": 2}),
], [(1, 0, 2, 0), (0, 0, 2, 1), (2, 0, 3, 0), (3, 0, 4, 0), (2, 0, 5, 0), (1, 0, 6, 0)])

# Two balls: one fed by the group's input, one with a value of its own.
SMOKE_PAIR = group_asset("Pair", [
    ("group_input",  {"name": "slices", "type": "int", "order": 0, "default": 12}),
    ("smoke_ball",   {}),
    ("smoke_ball",   {"values": {"slices": 5}}),
    ("join",         {}),
    ("group_output", {"name": "mesh", "type": "geometry", "order": 0}),
], [(0, 0, 1, 1), (1, 0, 3, 0), (2, 0, 3, 0), (3, 0, 4, 0)])


def add_group(asset, name, groups=None):
    args = {"asset": asset, "name": name}
    if groups is not None:
        args["groups"] = groups
    return call("geometry_graph_add_group", args)


def sphere_counts(slices):
    """Vertices and facets of the sphere SMOKE_BALL makes, measured from the node itself."""
    sphere = add_node("mesh_sphere")["id"]
    set_param(sphere, {"radius": 0.5, "slices": slices, "stacks": 6})
    counts = geometry_counts(sphere)
    mutate("geometry_graph_remove_node", {"node_id": sphere})
    return counts


def group_state():
    """The graph without its session ids: what a save, a load or a paste has to keep."""
    graph = get_graph()
    index = {node["id"]: i for i, node in enumerate(graph["nodes"])}
    nodes = [
        {key: node.get(key) for key in ("type", "parameters", "output_payloads", "group", "warnings")}
        for node in graph["nodes"]
    ]
    links = sorted(
        (index[entry["source_node_id"]], entry["source_slot"], index[entry["sink_node_id"]], entry["sink_slot"])
        for entry in graph["links"]
    )
    return {"nodes": nodes, "links": links}


def first_difference(actual, expected, where="graph"):
    """The path and both values of the first place two JSON values differ in."""
    if isinstance(actual, dict) and isinstance(expected, dict) and actual.keys() == expected.keys():
        pairs = [(key, actual[key], expected[key]) for key in actual]
    elif isinstance(actual, list) and isinstance(expected, list) and len(actual) == len(expected):
        pairs = [(i, a, e) for i, (a, e) in enumerate(zip(actual, expected))]
    else:
        return "" if actual == expected else f"{where}: {actual} != {expected}"
    return next((text for key, a, e in pairs if (text := first_difference(a, e, f"{where}.{key}"))), "")


def write_glb_json(source, target, edit):
    """Writes a copy of a .glb with its JSON chunk changed by edit(document)."""
    blob = pathlib.Path(source).read_bytes()
    length = int.from_bytes(blob[12:16], "little")
    document = json.loads(blob[20:20 + length].decode("utf-8"))
    edit(document)
    text = json.dumps(document).encode("utf-8")
    text += b" " * (-len(text) % 4)
    body = len(text).to_bytes(4, "little") + b"JSON" + text + blob[20 + length:]
    pathlib.Path(target).write_bytes(b"glTF" + (2).to_bytes(4, "little") + (12 + len(body)).to_bytes(4, "little") + body)


def saved_graph(document, name):
    return next(g["graph"] for g in document["extensions"]["ERHE_node_graphs"]["graph_meshes"] if g["name"] == name)


def create_scene():
    before = scene_names()
    mutate("create_scene")
    for _ in range(6000):
        added = scene_names() - before
        if added:
            return added.pop()
        wait_frames(1)
    raise RuntimeError("create_scene made no scene")


def scene_names():
    return {scene["name"] for scene in call("list_scenes")["scenes"]}


def close_scenes_except(kept):
    """Closes every scene not in kept; a save renames a scene, so the caller cannot name it."""
    for name in scene_names() - kept:
        mutate("close_scene", {"scene_name": name})
    for _ in range(6000):
        if not (scene_names() - kept):
            return
        wait_frames(1)
    raise RuntimeError(f"scenes did not close: {scene_names() - kept}")


def load_graph_scene(S, path, graph_name):
    mutate("load_scene", {"path": str(path)})
    name = pathlib.Path(path).stem
    if not check(S, f"{pathlib.Path(path).name} loads", wait_for_scene(name)):
        return None
    mutate("set_geometry_graph_target", {"graph_mesh": graph_name, "scene_name": name})
    return name


def build_group_graph(scene_name, graph_name):
    """Two instances of smoke_ball with different values, one smoke_pair that nests it, joined into an output."""
    mutate("create_graph_mesh", {"name": graph_name, "scene_name": scene_name})
    first  = add_group(SMOKE_BALL, "smoke_ball")["id"]
    second = add_node("smoke_ball")["id"]
    pair   = add_group(SMOKE_PAIR, "smoke_pair")["id"]
    join   = add_node("join")["id"]
    output = add_node("output")["id"]
    number = add_node("float")["id"]
    set_param(number, {"value": 2.0})
    set_param(second, {"values": {"slices": 16, "radius": 0.25}})
    connect(number, 0, first, 0)
    connect(first, 0, join, 0)
    connect(second, 1, join, 0)
    connect(pair, 0, join, 0)
    connect(join, 0, output, 0)
    return first, second, pair, join


def section_group_entries():
    """Embedded groups: typed inputs, several outputs, instance values, nesting, undo, save and load,
    copy and paste, a missing definition and the refused cycles."""
    S = "group-entries"
    fresh_graph()
    node = add_group(SMOKE_BALL, "smoke_ball")
    first = node["id"]
    group = node["group"]
    check(S, "the node reports its entry, label and interface",
          group["entry"] == "smoke_ball" and group["path"] is None and group["label"] == "Ball" and not group["failed"]
          and group["interface"] == {
              "inputs":  [{"name": "radius", "type": "float", "default": 0.5}, {"name": "slices", "type": "int", "default": 8}],
              "outputs": [{"name": "body", "type": "geometry"}, {"name": "fine", "type": "geometry"}, {"name": "size", "type": "float"}]},
          str(group))
    check(S, "the pins follow the interface",
          [(pin["name"], pin["key"]) for pin in node["inputs"]] == [("radius", 2), ("slices", 3)]
          and [(pin["name"], pin["key"]) for pin in node["outputs"]] == [("body", 1), ("fine", 1), ("size", 2)], str(node))

    ball_5, ball_8, ball_12, ball_16 = (sphere_counts(slices) for slices in (5, 8, 12, 16))
    second = add_node("smoke_ball")["id"]
    set_param(second, {"values": {"slices": 16, "radius": 0.25}})
    check(S, "an instance without values takes the definition's defaults",
          geometry_counts(first, 0) == ball_8 and out_payload(first, 2) == {"type": "float", "value": 0.5},
          f"{geometry_counts(first, 0)} != {ball_8}, {out_payload(first, 2)}")
    check(S, "two instances with different values make different geometry",
          geometry_counts(second, 0) == ball_16 and ball_16 != ball_8 and out_payload(second, 2) == {"type": "float", "value": 0.25},
          f"{geometry_counts(second, 0)} != {ball_16}")
    fine = geometry_counts(first, 1)
    check(S, "the second output carries its own geometry", fine is not None and fine[1] > ball_8[1], str(fine))

    integer = add_node("integer")["id"]
    set_param(integer, {"value": 12})
    connect(integer, 0, second, 1)
    check(S, "a link wins over the instance value", geometry_counts(second, 0) == ball_12, f"{geometry_counts(second, 0)}")
    undo()
    check(S, "undo of the link restores the instance value", geometry_counts(second, 0) == ball_16)

    set_param(second, {"values": {}})
    check(S, "removing the values returns to the defaults", geometry_counts(second, 0) == ball_8)
    undo()
    check(S, "undo restores the values", geometry_counts(second, 0) == ball_16)
    redo()
    check(S, "redo removes them again", geometry_counts(second, 0) == ball_8)
    undo()
    for label, values in (("an unknown input", {"depth": 1}), ("a wrong type", {"slices": 1.5}), ("a wrong kind", {"radius": "x"})):
        error = call_expect_error("geometry_graph_set_parameter", {"node_id": second, "parameters": {"values": values}})
        check(S, f"a value for {label} is refused", error is not None and "refused" in error, str(error))
    check(S, "refused values change nothing",
          node_by_id(get_graph(), second)["parameters"]["values"] == {"slices": 16, "radius": 0.25})

    pair = add_group(SMOKE_PAIR, "smoke_pair")["id"]
    expected = (ball_12[0] + ball_5[0], ball_12[1] + ball_5[1])
    check(S, "a nested entry evaluates its instances with their own values", geometry_counts(pair) == expected,
          f"{geometry_counts(pair)} != {expected}")
    set_param(pair, {"values": {"slices": 16}})
    expected = (ball_16[0] + ball_5[0], ball_16[1] + ball_5[1])
    check(S, "the outer value reaches the linked inner instance alone", geometry_counts(pair) == expected,
          f"{geometry_counts(pair)} != {expected}")
    undo(2)
    check(S, "undo removes the instance", node_by_id(get_graph(), pair) is None)
    redo(2)
    check(S, "redo brings the instance back with its value", geometry_counts(pair) == expected, str(geometry_counts(pair)))

    group_value_types(S)
    group_refusals(S)
    group_bake_keys(S)
    group_file_instance(S)
    group_clipboard(S)
    group_scene_round_trip(S)


def group_value_types(S):
    """Every value type passes its default and its instance value through a group."""
    fresh_graph()
    material = call("get_scene_materials", {"scene_name": scene_name_of_test()})["materials"][0]["name"]
    types = [
        ("float", 1.5, 2.5), ("int", 3, 4), ("bool", False, True), ("vec3", [1.0, 2.0, 3.0], [4.0, 5.0, 6.0]),
        ("vec4", [1.0, 2.0, 3.0, 4.0], [5.0, 6.0, 7.0, 8.0]), ("material", "", material),
    ]
    inputs  = [("group_input",  {"name": name, "type": name, "order": i, "default": default}) for i, (name, default, _) in enumerate(types)]
    outputs = [("group_output", {"name": name, "type": name, "order": i}) for i, (name, _, _) in enumerate(types)]
    asset   = group_asset("Types", inputs + outputs, [(i, 0, i + len(types), 0) for i in range(len(types))])
    node    = add_group(asset, "smoke_types")["id"]
    outer   = add_group(group_asset("Outer", [("smoke_types", {"values": {"material": material}}), ("group_output", {"type": "material"})],
                                    [(0, 5, 1, 0)]), "smoke_outer_types")["id"]
    set_param(node, {"values": {name: value for name, _, value in types}})
    for i, (name, default, value) in enumerate(types):
        want = {"type": "material", "name": material} if name == "material" else {"type": name, "value": value}
        check(S, f"a {name} instance value reaches the output", out_payload(node, i) == want, str(out_payload(node, i)))
    check(S, "a material value of a nested instance resolves", out_payload(outer) == {"type": "material", "name": material}, str(out_payload(outer)))
    # A material default resolves again after a removal: of an interface node, and of one inside a group.
    interface = add_node("group_input")["id"]
    set_param(interface, {"type": "material", "default": material})
    inner = add_group(group_asset("Default", [("group_input", {"type": "material", "default": material}), ("group_output", {"type": "material"})],
                                  [(0, 0, 1, 0)]), "smoke_default_material")["id"]
    for label, removed in (("a top-level group_input", interface), ("a group", inner)):
        check(S, f"the material default of {label} resolves", out_payload(removed) == {"type": "material", "name": material}, str(out_payload(removed)))
        mutate("geometry_graph_remove_node", {"node_id": removed})
        check(S, f"{label} is removed", node_by_id(get_graph(), removed) is None)
        undo()
        check(S, f"undo of the removal resolves the material default of {label}", out_payload(removed) == {"type": "material", "name": material}, str(out_payload(removed)))
    set_param(node, {"values": {}})
    for i, (name, default, value) in enumerate(types):
        want = {"type": "empty"} if name == "material" else {"type": name, "value": default}
        check(S, f"a {name} default reaches the output", out_payload(node, i) == want, str(out_payload(node, i)))


def group_refusals(S):
    fresh_graph()
    leaf = lambda type_name: group_asset("Loop", [(type_name, {}), ("group_output", {})], [])
    cases = [
        ("an entry that contains itself", {"asset": leaf("smoke_loop"), "name": "smoke_loop"}, "contains itself"),
        ("two entries that contain each other",
         {"asset": leaf("smoke_b"), "name": "smoke_a", "groups": [{"name": "smoke_b", "asset": leaf("smoke_a")}]}, "contains itself"),
        ("two inputs of one name",
         {"asset": group_asset("Twice", [("group_input", {}), ("group_input", {"order": 1})], []), "name": "smoke_twice"}, "two inputs"),
        ("an unknown pin type", {"asset": group_asset("Odd", [("group_input", {"type": "mesh"})], []), "name": "smoke_odd"}, "not one of"),
        ("a pin type of kit shape members",
         {"asset": group_asset("Member", [("group_output", {"type": "connector"})], []), "name": "smoke_member"}, "not one of"),
        ("a default of the wrong type",
         {"asset": group_asset("Bad", [("group_input", {"type": "int", "default": "x"})], []), "name": "smoke_bad"}, "is not a int"),
        ("more than 32 inputs",
         {"asset": group_asset("Many", [("group_input", {"name": f"in{i}"}) for i in range(33)], []), "name": "smoke_many"}, "over the limit"),
    ]
    # A source type, one per kind of factory entry: a table row, an operator, an SDF function, the group nodes.
    for type_name in ("mesh_box", "float", "join", "bool", "frame", "switch_float", "conway", "conway_ambo", "sdf_grid_sphere", "sdf3d_sphere", "output", "group", "group_input", "group_output"):
        cases.append((f"an entry named {type_name}", {"asset": SMOKE_BALL, "name": type_name}, "name of a node type"))
    cases.append(("a nested entry named mesh_box", {"asset": leaf("mesh_box"), "name": "smoke_nests", "groups": [{"name": "mesh_box", "asset": SMOKE_BALL}]}, "name of a node type"))
    for label, args, text in cases:
        error = call_expect_error("geometry_graph_add_group", args)
        check(S, f"{label} is refused", error is not None and text in error, str(error))
    check(S, "refused groups add nothing", get_graph()["nodes"] == [])
    entry = next(g for g in call("get_graph_meshes", {"scene_name": scene_name_of_test()})["graph_meshes"] if g["name"] == _current_graph_name)
    check(S, "refused groups add no entry", not entry.get("embedded_groups"), str(entry))
    add_group(SMOKE_BALL, "smoke_ball")
    error = call_expect_error("geometry_graph_add_group", {"asset": SMOKE_PAIR, "name": "smoke_ball"})
    check(S, "a different asset under a taken name is refused", error is not None and "smoke_ball" in error, str(error))

    # A linked interface node keeps its type.
    group_input = add_node("group_input")["id"]
    box = add_node("mesh_box")["id"]
    set_param(group_input, {"type": "float", "default": 3.0})
    check(S, "a group input edited in a graph of its own outputs its default", out_payload(group_input) == {"type": "float", "value": 3.0})
    connect(group_input, 0, box, 0)
    error = call_expect_error("geometry_graph_set_parameter", {"node_id": group_input, "parameters": {"type": "int"}})
    check(S, "the type of a linked interface node does not change", error is not None and "linked" in error, str(error))


def group_bake_keys(S):
    """The mesh bake key tells instance values and definition texts apart."""
    def keyed_graph(asset, values):
        fresh_graph()
        node = add_group(asset, "smoke_ball")["id"]
        output = add_node("output")["id"]
        set_param(node, {"values": values})
        connect(node, 0, output, 0)
        return current_graph_publication()["baked_input_key"]
    wider = json.loads(json.dumps(SMOKE_BALL))
    wider["nodes"][2]["parameters"]["stacks"] = 9
    keys = [keyed_graph(SMOKE_BALL, {}), keyed_graph(SMOKE_BALL, {"slices": 16}), keyed_graph(wider, {})]
    check(S, "instance values and definition text change the bake key", all(keys) and len(set(keys)) == 3, str(keys))
    check(S, "the same definition and values give the same key", keyed_graph(SMOKE_BALL, {}) == keys[0])


def group_file_instance(S):
    """A group file goes through the same interface code; a file that no longer fits leaves the node failed."""
    fresh_graph()
    ball_8, ball_16 = sphere_counts(8), sphere_counts(16)
    with tempfile.TemporaryDirectory(prefix="erhe_group_file_") as temporary_dir:
        path = pathlib.Path(temporary_dir) / "ball.json"
        path.write_text(json.dumps(SMOKE_BALL), encoding="utf-8")
        pair_path = pathlib.Path(temporary_dir) / "pair.json"
        pair_path.write_text(json.dumps({**SMOKE_PAIR, "groups": [{"name": "smoke_ball", "asset": SMOKE_BALL}]}), encoding="utf-8")
        node = add_node("group")["id"]
        output = add_node("output")["id"]
        set_param(node, {"path": str(path)})
        state = node_by_id(get_graph(), node)
        check(S, "a file instance reports its path, label and interface",
              state["group"]["path"] == str(path) and state["group"]["entry"] is None and state["group"]["label"] == "Ball"
              and [pin["name"] for pin in state["outputs"]] == ["body", "fine", "size"], str(state["group"]))
        set_param(node, {"values": {"slices": 16}})
        connect(node, 0, output, 0)
        check(S, "a file instance takes its values", geometry_counts(node) == ball_16)

        retyped = json.loads(json.dumps(SMOKE_BALL))
        retyped["nodes"][0]["parameters"]["name"] = "segments"
        path.write_text(json.dumps(retyped), encoding="utf-8")
        set_param(node, {"path": str(path)})
        state = node_by_id(get_graph(), node)
        check(S, "a file whose interface no longer fits leaves the linked node failed with its pins, link and values",
              state["group"]["failed"] and [pin["name"] for pin in state["inputs"]] == ["radius", "slices"]
              and state["outputs"][0]["link_count"] == 1 and state["parameters"]["values"] == {"slices": 16}
              and state["output_payloads"][0]["type"] == "empty" and state.get("warnings"), str(state))
        path.write_text(json.dumps(SMOKE_BALL), encoding="utf-8")
        set_param(node, {"path": str(path)})
        check(S, "setting the path again recovers it", geometry_counts(node) == ball_16 and not node_by_id(get_graph(), node)["group"]["failed"])

        nested = add_node("group")["id"]
        set_param(nested, {"path": str(pair_path), "values": {"slices": 8}})
        ball_5 = sphere_counts(5)
        check(S, "a file carries the entries it nests", geometry_counts(nested) == (ball_8[0] + ball_5[0], ball_8[1] + ball_5[1]),
              str(node_by_id(get_graph(), nested)))


def group_clipboard(S):
    scene = scene_name_of_test()
    first, second, pair, join = build_group_graph(scene, "Smoke Group Source")
    copied = {node_id: node_by_id(get_graph(), node_id) for node_id in (first, second, pair, join)}
    call("geometry_graph_clipboard", {"action": "copy", "node_ids": [first, second, pair, join]})
    mutate("create_graph_mesh", {"name": "Smoke Group Target", "scene_name": scene})
    pasted = call("geometry_graph_clipboard", {"action": "paste", "position": [50.0, 50.0]})["node_ids"]
    nodes = [node_by_id(get_graph(), node_id) for node_id in pasted]
    # The link into radius came from a node that was not copied, so the first instance is compared by its definition alone.
    check(S, "a paste into another graph carries the groups, values and links",
          [node["type"] for node in nodes] == ["smoke_ball", "smoke_ball", "smoke_pair", "join"]
          and [node["parameters"] for node in nodes] == [copied[node_id]["parameters"] for node_id in (first, second, pair, join)]
          and nodes[1]["output_payloads"] == copied[second]["output_payloads"] and nodes[2]["output_payloads"] == copied[pair]["output_payloads"]
          and nodes[3]["output_payloads"] == copied[join]["output_payloads"], str(nodes))
    undo()
    check(S, "undo removes the pasted nodes", get_graph()["nodes"] == [])
    redo()
    check(S, "redo brings them back", geometry_counts(pasted[3]) is not None)

    mutate("create_graph_mesh", {"name": "Smoke Group Conflict", "scene_name": scene})
    add_group(group_asset("Other", [("mesh_box", {}), ("group_output", {})], [(0, 0, 1, 0)]), "smoke_ball")
    mark = log_size()
    error = call_expect_error("geometry_graph_clipboard", {"action": "paste"})
    check(S, "a paste is refused when a live node uses another asset of the name",
          error is not None and "differs from the one of that name" in log_tail(mark) and len(get_graph()["nodes"]) == 1, str(error))


def group_scene_round_trip(S):
    kept = scene_names()
    scene = create_scene()
    graph_name = "Smoke Group Graph"
    build_group_graph(scene, graph_name)
    # An entry no live node uses is not saved; undo still brings its instance back.
    unused = add_group(group_asset("Unused", [("mesh_box", {}), ("group_output", {})], [(0, 0, 1, 0)]), "smoke_unused")["id"]
    mutate("geometry_graph_remove_node", {"node_id": unused})
    before = group_state()
    with tempfile.TemporaryDirectory(prefix="erhe_group_scene_") as temporary_dir:
        path = pathlib.Path(temporary_dir) / "smoke_groups.glb"
        wait_for_save(call, mutate("save_scene", {"scene_name": scene, "path": str(path)}))
        if not check(S, "the scene is saved", path.is_file()):
            return
        groups = saved_graph(read_glb_json(path), graph_name).get("groups", [])
        check(S, "the graph JSON holds each used entry once, the unused one not",
              groups == [{"name": "smoke_ball", "asset": SMOKE_BALL}, {"name": "smoke_pair", "asset": SMOKE_PAIR}], str(groups))
        undo()
        check(S, "undo brings back an instance whose entry was not saved", geometry_counts(unused) == (26, 24))
        close_scenes_except(kept)

        load_graph_scene(S, path, graph_name)
        after = group_state()
        check(S, "a reload keeps the groups, values, links and output geometry", after == before, first_difference(after, before))
        close_scenes_except(kept)

        def drop_pair(document):
            graph = saved_graph(document, graph_name)
            graph["groups"] = [entry for entry in graph["groups"] if entry["name"] != "smoke_pair"]
        broken = pathlib.Path(temporary_dir) / "smoke_groups_missing.glb"
        write_glb_json(path, broken, drop_pair)
        loaded = load_graph_scene(S, broken, graph_name)
        missing = group_state()
        node = next(entry for entry in missing["nodes"] if entry["type"] == "smoke_pair")
        saved = next(entry for entry in before["nodes"] if entry["type"] == "smoke_pair")
        check(S, "a missing definition leaves a failed node with its pins, links and values",
              node["group"]["failed"] and node["group"]["entry"] == "smoke_pair" and node["parameters"] == saved["parameters"]
              and missing["links"] == before["links"] and node["output_payloads"] == [{"type": "empty"}] and bool(node["warnings"]), str(node))
        again = pathlib.Path(temporary_dir) / "smoke_groups_again.glb"
        wait_for_save(call, mutate("save_scene", {"scene_name": loaded, "path": str(again)}))
        old, new = (saved_graph(read_glb_json(file), graph_name) for file in (broken, again))
        check(S, "saving the failed node loses nothing",
              ([entry["parameters"] for entry in new["nodes"]], new["groups"]) == ([entry["parameters"] for entry in old["nodes"]], old["groups"]))
        close_scenes_except(kept)

        def close_loop(document):
            graph = saved_graph(document, graph_name)
            graph["groups"][0]["asset"]["nodes"].append({"type": "smoke_pair", "parameters": {}})
        cyclic = pathlib.Path(temporary_dir) / "smoke_groups_cyclic.glb"
        write_glb_json(path, cyclic, close_loop)
        mark = log_size()
        load_graph_scene(S, cyclic, graph_name)
        check(S, "a file whose entries contain each other loads no graph",
              get_graph()["nodes"] == [] and "contains itself" in log_tail(mark))
        close_scenes_except(kept)


# SMOKE_BALL with its pins in another order, an added input and a default of its own that shows in the counts.
SMOKE_BALL_EDITED = group_asset("Ball 2", [
    ("group_input",  {"name": "slices", "type": "int",   "order": 0, "default": 8}),
    ("group_input",  {"name": "radius", "type": "float", "order": 1, "default": 0.5}),
    ("mesh_sphere",  {}),
    ("subdivide",    {"mode": 0, "iterations": 1}),
    ("group_output", {"name": "fine", "type": "geometry", "order": 2}),
    ("group_output", {"name": "body", "type": "geometry", "order": 1}),
    ("group_output", {"name": "size", "type": "float",    "order": 0}),
    ("group_input",  {"name": "stacks", "type": "int", "order": 2, "default": 9}),
], [(1, 0, 2, 0), (0, 0, 2, 1), (7, 0, 2, 2), (2, 0, 3, 0), (3, 0, 4, 0), (2, 0, 5, 0), (1, 0, 6, 0)])


def named_links(graph):
    """The links by node id and pin name, which a reload keeps."""
    pins = {(node["id"], side, i): pin["name"] for node in graph["nodes"] for side in ("inputs", "outputs") for i, pin in enumerate(node[side])}
    return sorted((entry["source_node_id"], pins[entry["source_node_id"], "outputs", entry["source_slot"]],
                   entry["sink_node_id"], pins[entry["sink_node_id"], "inputs", entry["sink_slot"]]) for entry in graph["links"])


def save_group_file(path, asset):
    return call("geometry_graph_save_group_file", {"path": str(path), "asset": asset})["instances"]


def group_node_state(node_id):
    """A node without the group fields that name its definition: what an embed keeps."""
    node = node_by_id(get_graph(), node_id)
    return {"position": node.get("position"), "values": node["parameters"]["values"], "interface": node["group"]["interface"],
            "outputs": node["outputs"], "inputs": node["inputs"], "output_payloads": node["output_payloads"]}


def section_group_file_reload():
    """A save of a group file reaches every instance of it in every open graph once, a refused save reaches none,
    undo works across a save, and an embedded instance is left alone."""
    S = "group-file-reload"
    kept = scene_names()
    main_scene = scene_name_of_test()
    with tempfile.TemporaryDirectory(prefix="erhe_group_reload_") as temporary_dir:
        folder = pathlib.Path(temporary_dir)
        try:
            group_reload_and_refusals(S, folder, main_scene)
            group_outdated_scene(S, folder, kept)
            group_embed(S, folder)
        finally:
            close_scenes_except(kept)


def group_reload_and_refusals(S, folder, main_scene):
    ball_path, wrapper_path = folder / "ball.json", folder / "wrapper.json"
    save_group_file(ball_path, SMOKE_BALL)
    wrapper = group_asset("Wrapper", [("group", {"path": str(ball_path), "values": {"slices": 5}}), ("group_output", {"name": "mesh"})], [(0, 0, 1, 0)])
    save_group_file(wrapper_path, wrapper)
    saved = json.loads(ball_path.read_text(encoding="utf-8"))
    pins = [(link.pop("source_pin", None), link.pop("sink_pin", None)) for link in saved["links"]]
    check(S, "a save creates the file, whose links name their pins too", saved == SMOKE_BALL and all(all(pair) for pair in pins), str(pins))

    # The other graph: an instance of the wrapper file, and one inside an entry.
    other_scene = create_scene()
    mutate("create_graph_mesh", {"name": "Smoke Reload Other", "scene_name": other_scene})
    in_file = add_node("group")["id"]
    set_param(in_file, {"path": str(wrapper_path)})
    in_entry = add_group(wrapper, "smoke_wrapper")["id"]
    after_nested = add_node("passthrough")["id"]
    connect(in_file, 0, after_nested, 0)
    old_nested = geometry_counts(after_nested)

    fresh_graph()
    main_graph = _current_graph_name
    def ball(slices, stacks):
        sphere = add_node("mesh_sphere")["id"]
        set_param(sphere, {"slices": slices, "stacks": stacks})
        counts = geometry_counts(sphere)
        mutate("geometry_graph_remove_node", {"node_id": sphere})
        return counts

    expected = {(slices, stacks): ball(slices, stacks) for slices in (5, 8, 12, 16) for stacks in (6, 9)}

    number = add_node("float")["id"]
    set_param(number, {"value": 2.0})
    linked = add_node("group")["id"]
    set_param(linked, {"path": str(ball_path)})
    set_param(linked, {"values": {"slices": 16}})
    plain = add_node("group")["id"]
    set_param(plain, {"path": str(ball_path)})
    join = add_node("join")["id"]
    connect(number, 0, linked, 0)
    connect(plain, 1, join, 0)
    connect(linked, 0, join, 0)
    connect(linked, 1, join, 0)
    set_param(plain, {"values": {"slices": 12}})

    check(S, "before the save every instance has the first definition",
          geometry_counts(linked) == expected[16, 6] and geometry_counts(plain) == expected[12, 6] and old_nested == expected[5, 6])
    links = named_links(get_graph())
    depth = undo_depth()

    results = save_group_file(ball_path, SMOKE_BALL_EDITED)
    found = sorted((entry["graph_mesh"], entry["node_id"], entry["nested"], entry["reloaded"]) for entry in results)
    check(S, "one save reloads two instances and two nested ones in two graphs",
          found == sorted([(main_graph, linked, False, True), (main_graph, plain, False, True),
                           ("Smoke Reload Other", in_file, True, True), ("Smoke Reload Other", in_entry, True, True)]), str(results))
    check(S, "the save is no undo entry", undo_depth() == depth)
    graph = get_graph()
    linked_state, plain_state = node_by_id(graph, linked), node_by_id(graph, plain)
    check(S, "the pins take the new order", [pin["name"] for pin in linked_state["inputs"]] == ["slices", "radius", "stacks"]
          and [pin["name"] for pin in linked_state["outputs"]] == ["size", "body", "fine"], str(linked_state))
    check(S, "the links follow their pins by name", named_links(graph) == links, f"{named_links(graph)} != {links}")
    check(S, "values stay and the added input takes its default",
          linked_state["parameters"]["values"] == {"slices": 16} and geometry_counts(linked, 1) == expected[16, 9] and geometry_counts(plain, 1) == expected[12, 9]
          and out_payload(linked, 0) == {"type": "float", "value": 2.0} and plain_state["group"]["label"] == "Ball 2", str(linked_state))

    # Undo and redo of what came before the save.
    undo()
    check(S, "undo of a value across the save", undo_depth() == depth - 1 and geometry_counts(plain, 1) == expected[8, 9] and node_by_id(get_graph(), plain)["parameters"]["values"] == {})
    redo()
    check(S, "redo of it", geometry_counts(plain, 1) == expected[12, 9])
    undo(2)
    check(S, "undo of a link across the save finds the pin that moved", len(named_links(get_graph())) == len(links) - 1)
    redo(2)
    check(S, "redo of it", sorted(named_links(get_graph())) == links, str(named_links(get_graph())))

    mutate("set_geometry_graph_target", {"graph_mesh": "Smoke Reload Other", "scene_name": other_scene})
    check(S, "the nested instances follow the save, and the node after the group", geometry_counts(after_nested) == expected[5, 9] and geometry_counts(in_entry) == expected[5, 9],
          f"{geometry_counts(after_nested)}, {geometry_counts(in_entry)}")
    mutate("set_geometry_graph_target", {"graph_mesh": main_graph, "scene_name": main_scene})

    # A node the undo stack holds while its file is saved.
    mutate("geometry_graph_remove_node", {"node_id": linked})
    removed = save_group_file(ball_path, SMOKE_BALL)
    check(S, "a removed node is no instance", linked not in [entry["node_id"] for entry in removed], str(removed))
    undo()
    check(S, "undo brings the node back with the saved definition, its links and values",
          geometry_counts(linked) == expected[16, 6] and named_links(get_graph()) == links and not node_by_id(get_graph(), linked)["group"]["outdated"],
          f"{geometry_counts(linked)}, {named_links(get_graph())}")

    # A linked pin that goes.
    before = node_by_id(get_graph(), linked)
    renamed = json.loads(json.dumps(SMOKE_BALL_EDITED))
    renamed["nodes"][1]["parameters"]["name"] = "size"
    results = save_group_file(ball_path, renamed)
    refused = [entry for entry in results if not entry["reloaded"]]
    state = node_by_id(get_graph(), linked)
    check(S, "an instance linked at a removed pin is reported and the others reload",
          [entry["node_id"] for entry in refused] == [linked] and "radius" in refused[0]["refusal"] and len(results) == 4, str(results))
    check(S, "it keeps the old definition, links, values and result, with a warning",
          state["output_payloads"] == before["output_payloads"] and state["inputs"] == before["inputs"] and state["parameters"] == before["parameters"]
          and not state["group"]["failed"] and "radius" in (state["group"]["outdated"] or "") and state["warnings"], str(state))
    check(S, "the other instance has the new definition", geometry_counts(plain, 1) == expected[12, 9])
    set_param(linked, {"values": {"slices": 8}})
    check(S, "an outdated instance still evaluates", geometry_counts(linked) == expected[8, 6], str(geometry_counts(linked)))
    undo()
    check(S, "and undoes", geometry_counts(linked) == expected[16, 6])
    save_group_file(ball_path, SMOKE_BALL)
    state = node_by_id(get_graph(), linked)
    check(S, "a save with the pin back makes it current", state["group"]["outdated"] is None and not state.get("warnings") and named_links(get_graph()) == links, str(state))

    # Refused saves.
    text = ball_path.read_bytes()
    before = group_state()
    deep = [{"name": f"smoke_deep_{i}", "asset": group_asset("Deep", [(f"smoke_deep_{i + 1}" if i < 8 else "mesh_box", {}), ("group_output", {})], [(0, 0, 1, 0)])} for i in range(9)]
    cases = [
        ("no nodes", {"version": 1}, "nodes"),
        ("another version", {**SMOKE_BALL, "version": 2}, "version 1"),
        ("an unknown node type", group_asset("Odd", [("smoke_no_such_type", {})], []), "unknown node type"),
        ("a publishing node", group_asset("Publishes", [("mesh_box", {}), ("output", {})], [(0, 0, 1, 0)]), "output"),
        ("an entry named as a node type", {**SMOKE_BALL, "groups": [{"name": "mesh_box", "asset": SMOKE_BALL}]}, "name of a node type"),
        ("groups nested too deep", {**group_asset("Deep", [("smoke_deep_0", {}), ("group_output", {})], [(0, 0, 1, 0)]), "groups": deep}, "deeper than"),
        ("the file itself", group_asset("Self", [("group", {"path": str(ball_path)}), ("group_output", {})], [(0, 0, 1, 0)]), "contains itself"),
        ("a file that holds the file", group_asset("Loop", [("group", {"path": str(wrapper_path)}), ("group_output", {})], [(0, 0, 1, 0)]), "contains itself"),
    ]
    for label, asset, words in cases:
        error = call_expect_error("geometry_graph_save_group_file", {"path": str(ball_path), "asset": asset})
        check(S, f"a save of an asset with {label} is refused", error is not None and words in error, str(error))
    error = call_expect_error("geometry_graph_save_group_file", {"path": str(folder / "missing" / "ball.json"), "asset": SMOKE_BALL})
    check(S, "a save that cannot be written is refused", error is not None and "cannot write" in error, str(error))
    after = group_state()
    check(S, "refused saves leave the file and the instances", ball_path.read_bytes() == text and after == before and sorted(p.name for p in folder.iterdir()) == ["ball.json", "wrapper.json"],
          first_difference(after, before))


def group_outdated_scene(S, folder, kept):
    """A scene saved with an outdated instance: the file holds its interface, links and values, not its definition."""
    path = folder / "scene_ball.json"
    save_group_file(path, SMOKE_BALL)
    scene = create_scene()
    graph_name = "Smoke Outdated"
    mutate("create_graph_mesh", {"name": graph_name, "scene_name": scene})
    number = add_node("float")["id"]
    linked = add_node("group")["id"]
    set_param(linked, {"path": str(path)})
    reordered = add_node("group")["id"]
    set_param(reordered, {"path": str(path), "values": {"slices": 12}})
    after = add_node("passthrough")["id"]
    connect(number, 0, linked, 0)
    connect(reordered, 1, after, 0)
    renamed = json.loads(json.dumps(SMOKE_BALL_EDITED))
    renamed["nodes"][1]["parameters"]["name"] = "size"
    scene_path = folder / "smoke_outdated.glb"
    wait_for_save(call, mutate("save_scene", {"scene_name": scene, "path": str(scene_path)}))
    saved = group_state()
    close_scenes_except(kept)
    path.write_text(json.dumps(renamed), encoding="utf-8")  # while the scene is closed

    load_graph_scene(S, scene_path, graph_name)
    state = group_state()
    node, moved = state["nodes"][1], state["nodes"][2]
    check(S, "a scene whose file lost a linked pin loads a failed instance with its pins, links and values",
          node["group"]["failed"] and node["parameters"] == saved["nodes"][1]["parameters"] and "radius" in str(node["warnings"]), str(node))
    names = {entry[1] for entry in named_links(get_graph())}
    check(S, "an instance whose linked pins only moved follows the file", not moved["group"]["failed"] and moved["parameters"]["values"] == {"slices": 12}
          and len(get_graph()["links"]) == 2 and "fine" in names, f"{moved}, {names}")
    save_group_file(path, SMOKE_BALL)
    node = group_state()["nodes"][1]
    check(S, "a save that gives the pin back recovers the failed instance", node == saved["nodes"][1], first_difference(node, saved["nodes"][1]))

    save_group_file(path, renamed)
    again = folder / "smoke_outdated_again.glb"
    loaded = scene_path.stem
    outdated = group_state()["nodes"][1]
    check(S, "the instance is outdated", bool(outdated["group"]["outdated"]) and outdated["output_payloads"] == saved["nodes"][1]["output_payloads"], str(outdated))
    wait_for_save(call, mutate("save_scene", {"scene_name": loaded, "path": str(again)}))
    close_scenes_except(kept)
    load_graph_scene(S, again, graph_name)
    node = group_state()["nodes"][1]
    check(S, "an outdated instance comes back failed with its interface and links", node["group"]["failed"] and node["parameters"] == outdated["parameters"]
          and len(get_graph()["links"]) == 2, str(node))
    close_scenes_except(kept)


def group_embed(S, folder):
    path = folder / "pair.json"
    pair = {**SMOKE_PAIR, "groups": [{"name": "smoke_ball", "asset": SMOKE_BALL}]}
    save_group_file(path, pair)
    fresh_graph()
    # The name the file uses is taken by another asset in this graph.
    add_group(group_asset("Taken", [("mesh_box", {}), ("group_output", {})], [(0, 0, 1, 0)]), "smoke_ball")
    integer = add_node("integer")["id"]
    set_param(integer, {"value": 16})
    embedded = add_node("group")["id"]
    set_param(embedded, {"path": str(path)})
    follower = add_node("group")["id"]
    set_param(follower, {"path": str(path), "values": {"slices": 8}})
    after = add_node("passthrough")["id"]
    connect(integer, 0, embedded, 0)
    connect(embedded, 0, after, 0)
    before, links = group_node_state(embedded), named_links(get_graph())
    depth = undo_depth()
    node = call("geometry_graph_embed_group", {"node_id": embedded})
    check(S, "embed makes the node an instance of an entry", node["group"]["path"] is None and node["group"]["entry"].startswith("geometry_group_") and not node["group"]["failed"]
          and node["id"] == embedded and undo_depth() == depth + 1, str(node))
    check(S, "it keeps position, links, values and result", group_node_state(embedded) == before and named_links(get_graph()) == links, first_difference(group_node_state(embedded), before))
    entries = lambda: next(g for g in call("get_graph_meshes", {"scene_name": scene_name_of_test()})["graph_meshes"] if g["name"] == _current_graph_name).get("embedded_groups", [])
    check(S, "the entries it nests come with it beside the taken name", len(entries()) == 3, str(entries()))
    undo()
    node = node_by_id(get_graph(), embedded)
    check(S, "undo of embed gives the file instance back", node["group"]["path"] == str(path) and node["type"] == "group" and group_node_state(embedded) == before, str(node))
    redo()
    check(S, "redo of embed", node_by_id(get_graph(), embedded)["group"]["entry"] is not None and group_node_state(embedded) == before)

    single = {**group_asset("Single", [("group_input", {"name": "slices", "type": "int", "default": 12}), ("smoke_ball", {}), ("group_output", {"name": "mesh"})],
                            [(0, 0, 1, 1), (1, 0, 2, 0)]), "groups": pair["groups"]}
    results = save_group_file(path, single)
    check(S, "a save of the file leaves the embedded instance alone", [entry["node_id"] for entry in results] == [follower] and group_node_state(embedded) == before, str(results))
    ball_8, ball_16 = sphere_counts(8), sphere_counts(16)
    undo(6)  # the two measured spheres are three entries each; the embed is below them
    check(S, "the file instance follows the save", geometry_counts(follower) == ball_8, str(geometry_counts(follower)))
    undo()
    node = node_by_id(get_graph(), embedded)
    check(S, "undo of embed after a save gives an instance of the saved file", node["group"]["path"] == str(path) and geometry_counts(embedded) == ball_16
          and named_links(get_graph()) == links, f"{node}")
    redo()
    check(S, "redo gives the embedded definition back", group_node_state(embedded) == before)
    error = call_expect_error("geometry_graph_embed_group", {"node_id": embedded})
    check(S, "embed of an entry instance is refused", error is not None and "already" in error, str(error))
    empty = add_node("group")["id"]
    error = call_expect_error("geometry_graph_embed_group", {"node_id": empty})
    check(S, "embed of a node without a file is refused", error is not None and "no group file" in error, str(error))


# ---- entered groups

SMOKE_CRATE = group_asset("Crate", [
    ("group_input",  {"name": "power", "type": "float", "order": 0, "default": 1.0}),
    ("mesh_box",     {"subdivisions": [1, 1, 1]}),
    ("group_output", {"name": "body", "type": "geometry", "order": 0}),
], [(1, 0, 2, 0)])

SMOKE_SHELF = group_asset("Shelf", [
    ("smoke_crate",  {}),
    ("passthrough",  {}),
    ("group_output", {"name": "body", "type": "geometry", "order": 0}),
], [(0, 0, 1, 0), (1, 0, 2, 0)])


def enter(node_id):
    return mutate("geometry_graph_group", {"action": "enter", "node_id": node_id})["level"]


def leave(node_id=None):
    return mutate("geometry_graph_group", {"action": "leave"} if node_id is None else {"action": "leave", "node_id": node_id})["level"]


def level_status():
    return call("geometry_graph_group", {"action": "status"})["level"]


def node_of_type(type_name):
    return next(node["id"] for node in get_graph()["nodes"] if node["type"] == type_name)


def undo_names():
    return [entry if isinstance(entry, str) else str(entry.get("description", entry)) for entry in call("get_undo_redo_stack").get("undo", [])]


def bind_node(scene, name):
    mutate("create_node", {"name": name, "scene_name": scene})
    wait_for_scene_node(scene, name)
    mutate("set_node_graph_mesh", {"scene_name": scene, "node_name": name, "graph_mesh": _current_graph_name})
    get_graph()


def section_group_edit():
    """An entered group: the window edits the live subgraph of one instance, and a leave or save writes the definition."""
    S = "group-edit"
    kept = scene_names()
    with tempfile.TemporaryDirectory(prefix="erhe_group_edit_") as temporary_dir:
        folder = pathlib.Path(temporary_dir)
        try:
            group_edit_entry(S)
            group_edit_nested(S)
            group_edit_interface(S)
            group_edit_file(S, folder)
            group_edit_leaves_by_undo(S, folder)
            group_edit_nested_unsaved(S, folder)
            group_edit_discard(S, folder)
            group_edit_held(S)
            group_edit_clipboard(S)
            group_edit_save_scene(S, folder)
            group_edit_export(S, folder)
            group_edit_drag(S)
        finally:
            close_scenes_except(kept)


def three_edits():
    """A parameter, an added node and its links inside the entered SMOKE_CRATE: five undo steps, with the facet count after each."""
    box, out = node_of_type("mesh_box"), node_of_type("group_output")
    set_param(box, {"subdivisions": [3, 3, 3]})
    sub = add_node("subdivide")["id"]
    disconnect(box, 0, out, 0)
    connect(box, 0, sub, 0)
    connect(sub, 0, out, 0)
    return sub


THREE_EDITS_STEPS = 5


def walk_steps(S, label, instances, states, probe=None):
    """Undoes and redoes the steps one by one; states[i] is what every instance shows after i steps, probe() is compared too."""
    names = undo_names()[-THREE_EDITS_STEPS:]
    seen_undo, seen_redo = [], []
    for i in reversed(range(THREE_EDITS_STEPS)):
        undo()
        seen_undo.append((i, [geometry_counts(n) for n in instances]))
        if probe is not None:
            probe(i)
    check(S, f"{label}: each undo takes one edit back in every instance", all(all(c == states[i] for c in counts) for i, counts in seen_undo), f"{seen_undo}, expected {states}")
    for i in range(1, THREE_EDITS_STEPS + 1):
        redo()
        seen_redo.append((i, [geometry_counts(n) for n in instances]))
        if probe is not None:
            probe(i)
    check(S, f"{label}: each redo makes one edit again", all(all(c == states[i] for c in counts) for i, counts in seen_redo), f"{seen_redo}, expected {states}")
    check(S, f"{label}: the steps keep their names and order", undo_names()[-THREE_EDITS_STEPS:] == names, f"{names}, {undo_names()[-THREE_EDITS_STEPS:]}")


def crate_states():
    """What a crate shows after each step of three_edits(), measured from plain nodes in a graph of its own."""
    fresh_graph()
    box = add_node("mesh_box")["id"]
    set_param(box, {"subdivisions": [1, 1, 1]})
    start = geometry_counts(box)
    set_param(box, {"subdivisions": [3, 3, 3]})
    fine = geometry_counts(box)
    sub = add_node("subdivide")["id"]
    connect(box, 0, sub, 0)
    return [start, fine, fine, None, None, geometry_counts(sub)]


def group_edit_entry(S):
    scene = scene_name_of_test()
    states = crate_states()
    fresh_graph()
    first = add_group(SMOKE_CRATE, "smoke_crate")["id"]
    second = add_node("smoke_crate")["id"]
    third = add_node("mesh_box")["id"]
    output = add_node("output")["id"]
    connect(first, 0, output, 0)
    carrier = "Group Edit Carrier"
    bind_node(scene, carrier)
    facets = controlled_mesh_facets(scene, carrier)
    first_key = current_graph_publication()["baked_input_key"]
    depth = undo_depth()
    error = call_expect_error("geometry_graph_group", {"action": "enter", "node_id": third})
    check(S, "a node that is no group is not entered", error is not None and "no group node" in error, str(error))

    level = enter(first)
    graph = get_graph()
    check(S, "enter shows the subgraph of the instance", [entry["node_id"] for entry in level] == [first] and graph["level"] == level
          and [node["type"] for node in graph["nodes"]] == ["group_input", "mesh_box", "group_output"] and not level[0]["unsaved_edits"], str(level))
    check(S, "enter is no undo entry", undo_depth() == depth)
    box = node_of_type("mesh_box")
    interface_input = node_of_type("group_input")
    check(S, "an entered group input holds the payload of its instance", out_payload(interface_input) == {"type": "float", "value": 1.0}, str(out_payload(interface_input)))

    set_param(box, {"subdivisions": [3, 3, 3]})
    get_graph()
    edited_facets = controlled_mesh_facets(scene, carrier)
    check(S, "an inner edit changes the scene before the leave", edited_facets > facets, f"{facets} -> {edited_facets}")
    check(S, "the level reports unsaved edits", level_status()[0]["unsaved_edits"])
    check(S, "the graph has no bake key while the group differs from its definition", current_graph_publication()["baked_input_key"] is None)
    undo()
    get_graph()
    check(S, "undo of the inner edit", controlled_mesh_facets(scene, carrier) == facets and not level_status()[0]["unsaved_edits"] and undo_depth() == depth)
    check(S, "the undo keeps the node", node_by_id(get_graph(), box) is not None)
    check(S, "the key is back with the definition", current_graph_publication()["baked_input_key"] == first_key)

    # Steps made and undone while entered, then the leave.
    sub = three_edits()
    check(S, "each inner edit is a step", undo_depth() == depth + THREE_EDITS_STEPS, str(undo_names()[-6:]))
    undo(THREE_EDITS_STEPS)
    get_graph()
    check(S, "undo of every inner step while entered", controlled_mesh_facets(scene, carrier) == facets and not level_status()[0]["unsaved_edits"])
    redo(THREE_EDITS_STEPS)
    get_graph()
    check(S, "redo of them", controlled_mesh_facets(scene, carrier) == states[5][1], f"{controlled_mesh_facets(scene, carrier)}, {states}")

    before = group_state()
    for type_name, words in (("output", "output"), ("smoke_crate", "contain itself")):
        error = call_expect_error("geometry_graph_add_node", {"type": type_name})
        check(S, f"an added {type_name} is refused", error is not None and words in error, str(error))
    error = call_expect_error("geometry_graph_add_group", {"asset": SMOKE_SHELF, "name": "smoke_shelf", "groups": [{"name": "smoke_crate", "asset": SMOKE_CRATE}]})
    check(S, "an added group that nests the entered one is refused", error is not None and "contain itself" in error, str(error))
    check(S, "refused adds change nothing", group_state() == before and undo_depth() == depth + THREE_EDITS_STEPS)
    names = undo_names()

    level = leave()
    get_graph()
    check(S, "leave shows the graph again", level == [] and get_graph()["level"] == [] and node_by_id(get_graph(), first) is not None)
    check(S, "leave gives the second instance the edits", geometry_counts(first) == geometry_counts(second) == states[5], f"{geometry_counts(first)}, {geometry_counts(second)}, {states}")
    check(S, "leave adds and removes no step", undo_names() == names, str(undo_names()[-7:]))
    entry = node_by_id(get_graph(), first)["group"]
    check(S, "the entry has a new name", entry["entry"] != "smoke_crate" and entry["entry"] == node_by_id(get_graph(), second)["group"]["entry"] and not entry["entered"], str(entry))
    saved_key = current_graph_publication()["baked_input_key"]
    check(S, "the saved graph has a new key", bool(saved_key) and saved_key != first_key)
    walk_steps(S, "after the leave", (first, second), states)
    check(S, "the redone graph has a key", bool(current_graph_publication()["baked_input_key"]))
    undo(THREE_EDITS_STEPS)
    check(S, "undo of all gives the first entry and key back", node_by_id(get_graph(), second)["type"] == "smoke_crate" and current_graph_publication()["baked_input_key"] == first_key,
          str(node_by_id(get_graph(), second)["group"]))
    redo(THREE_EDITS_STEPS)

    depth, entry = undo_depth(), node_by_id(get_graph(), first)["group"]
    enter(first)
    leave()
    check(S, "leaving without edits records nothing and keeps the entry", undo_depth() == depth and node_by_id(get_graph(), first)["group"]["entry"] == entry["entry"])

    # The group is entered again, through the other instance: the steps act on what that window shows.
    enter(second)
    undo(4)
    get_graph()
    check(S, "an undo with the group entered through the other instance changes that one", level_status()[0]["unsaved_edits"]
          and [n["type"] for n in get_graph()["nodes"]] == ["group_input", "mesh_box", "group_output"], str(get_graph()["nodes"]))
    check(S, "the other follows at the leave", controlled_mesh_facets(scene, carrier) == states[5][1])
    leave()
    check(S, "and does", geometry_counts(first) == geometry_counts(second) == states[1], f"{geometry_counts(first)}, {geometry_counts(second)}")
    redo(4)
    check(S, "the redo steps outlive the leave", geometry_counts(first) == geometry_counts(second) == states[5], f"{geometry_counts(first)}, {geometry_counts(second)}")

    # A save that stays.
    enter(first)
    set_param(node_of_type("mesh_box"), {"subdivisions": [0, 0, 0]})
    depth = undo_depth()
    level = mutate("geometry_graph_group", {"action": "save"})["level"]
    check(S, "save stays in the group and is no step", len(level) == 1 and not level[0]["unsaved_edits"] and undo_depth() == depth, str(level))
    undo()
    check(S, "undo after the save acts on the entered group", level_status()[0]["unsaved_edits"] and node_by_id(get_graph(), node_of_type("mesh_box"))["parameters"]["subdivisions"] == [3, 3, 3])
    leave()
    check(S, "and is saved by the leave", geometry_counts(first) == geometry_counts(second) == states[5])

    # Edits of the outer graph between inner ones keep their place, and the entered instance is deleted after.
    enter(first)
    window_box = node_of_type("mesh_box")
    set_param(window_box, {"subdivisions": [2, 2, 2]})
    inner_first = undo_depth()
    leave()
    two = geometry_counts(second)
    set_param(third, {"subdivisions": [5, 5, 5]})
    outer_after = geometry_counts(third)
    enter(first)
    set_param(node_of_type("mesh_box"), {"subdivisions": [4, 4, 4]})
    leave()
    four = geometry_counts(second)
    mutate("geometry_graph_remove_node", {"node_id": first})
    check(S, "the four steps are in the order they were made", undo_depth() == inner_first + 3, str(undo_names()[-5:]))
    undo()
    check(S, "the deleted instance comes back with the group as it is", geometry_counts(first) == four and geometry_counts(first) == geometry_counts(second))
    redo()
    undo(2)
    check(S, "undo of the last inner edit after the delete is undone", geometry_counts(second) == geometry_counts(first) == two and geometry_counts(third) == outer_after)
    undo()
    check(S, "then the outer edit", geometry_counts(third) != outer_after and geometry_counts(second) == two)
    undo()
    check(S, "then the first inner edit", geometry_counts(second) == geometry_counts(first) == states[5])
    redo(4)
    check(S, "redo of all four", geometry_counts(second) == four and geometry_counts(third) == outer_after and node_by_id(get_graph(), first) is None)
    undo(4)

    # The instance that was entered is deleted while an edit made through it is unsaved: a removal saves it.
    enter(first)
    set_param(node_of_type("mesh_box"), {"subdivisions": [2, 2, 2]})
    extra = call("open_geometry_graph_window", {"graph_mesh": _current_graph_name, "scene_name": scene})
    wait_frames(3)
    leave()
    mutate("geometry_graph_remove_node", {"node_id": first})
    enter(second)
    leave()
    undo()
    undo()
    check(S, "an undo reaches the group whichever instance is there", geometry_counts(first) == geometry_counts(second) == states[5], f"{geometry_counts(first)}, {geometry_counts(second)}, {extra}")

    # A node added and undone during the session, and one deleted: both return with the group as it is then.
    enter(first)
    set_param(node_of_type("mesh_box"), {"subdivisions": [2, 2, 2]})
    leave()
    late = add_node(node_by_id(get_graph(), first)["type"])["id"]
    undo(2)
    redo(2)
    check(S, "a late instance follows the steps", geometry_counts(late) == geometry_counts(first) == two, f"{geometry_counts(late)}, {two}")


def group_edit_nested(S):
    scene = scene_name_of_test()
    states = crate_states()
    fresh_graph()
    shelf = add_group(SMOKE_SHELF, "smoke_shelf", [{"name": "smoke_crate", "asset": SMOKE_CRATE}])["id"]
    crate = add_node("smoke_crate")["id"]
    other_shelf = add_node("smoke_shelf")["id"]
    output = add_node("output")["id"]
    connect(shelf, 0, output, 0)
    carrier = "Group Nested Carrier"
    bind_node(scene, carrier)
    facets = controlled_mesh_facets(scene, carrier)
    depth = undo_depth()
    every = (crate, shelf, other_shelf)

    enter(shelf)
    inner_crate = node_of_type("smoke_crate")
    level = enter(inner_crate)
    check(S, "a nested group enters the same way", [entry["node_id"] for entry in level] == [shelf, inner_crate], str(level))
    three_edits()
    get_graph()
    edited = controlled_mesh_facets(scene, carrier)
    check(S, "a nested edit reaches the scene", edited == states[5][1], f"{facets} -> {edited}")
    error = call_expect_error("geometry_graph_group", {"action": "enter", "node_id": crate})
    check(S, "a node of another level is not entered", error is not None, str(error))
    level = leave()
    check(S, "leaving the nested group leaves the outer one without edits", len(level) == 1 and not level[0]["unsaved_edits"], str(level))
    level = leave()
    get_graph()
    check(S, "all instances follow, those in and those beside the enclosing entry", all(geometry_counts(n) == states[5] for n in every) and controlled_mesh_facets(scene, carrier) == edited,
          f"{[geometry_counts(n) for n in every]}, {edited}")
    check(S, "the nested edits are the steps", undo_depth() == depth + THREE_EDITS_STEPS, str(undo_names()[-6:]))
    walk_steps(S, "nested", every, states)

    # Steps in the outer and the nested group interleave; the outer one is entered while the nested ones are undone.
    undo(THREE_EDITS_STEPS)
    enter(shelf)
    passthrough, out = node_of_type("passthrough"), node_of_type("group_output")
    extra = add_node("subdivide")["id"]
    enter(next(node["id"] for node in get_graph()["nodes"] if node.get("group")))
    set_param(node_of_type("mesh_box"), {"subdivisions": [3, 3, 3]})
    leave()
    disconnect(passthrough, 0, out, 0)
    connect(passthrough, 0, extra, 0)
    connect(extra, 0, out, 0)
    leave()
    check(S, "an outer edit made around a nested one", geometry_counts(crate) == states[1] and geometry_counts(shelf) == geometry_counts(other_shelf) == states[5] and undo_depth() == depth + 5,
          f"{[geometry_counts(n) for n in every]}, {undo_names()[-6:]}")
    undo(3)
    check(S, "undo of the later outer edits keeps the nested one", all(geometry_counts(n) == states[1] for n in every), str([geometry_counts(n) for n in every]))
    undo()
    check(S, "undo of the nested one keeps the earlier outer edit", all(geometry_counts(n) == states[0] for n in every), str([geometry_counts(n) for n in every]))
    undo()
    check(S, "undo of all gives the first entries", node_by_id(get_graph(), shelf)["type"] == "smoke_shelf" and node_by_id(get_graph(), crate)["type"] == "smoke_crate")
    redo(5)
    check(S, "redo of all", geometry_counts(crate) == states[1] and geometry_counts(shelf) == geometry_counts(other_shelf) == states[5])

    # Edits at both levels, left at once; a new entry added inside joins the table of the Graph Mesh.
    before = undo_depth()
    enter(shelf)
    added = add_group(SMOKE_BALL, "smoke_ball_inside")["id"]
    enter(next(node["id"] for node in get_graph()["nodes"] if node.get("group") and node["id"] != added))
    set_param(node_of_type("mesh_box"), {"subdivisions": [1, 1, 1]})
    leave(shelf)
    check(S, "leaving two levels at once saves both", level_status() == [] and undo_depth() == before + 2 and geometry_counts(crate) == states[0], f"{geometry_counts(crate)}, {undo_names()[-4:]}")
    entries = next(g for g in call("get_graph_meshes", {"scene_name": scene})["graph_meshes"] if g["name"] == _current_graph_name)["embedded_groups"]
    check(S, "the entry added inside is in the table", "smoke_ball_inside" in str(entries), str(entries))
    undo(2)
    redo(2)
    enter(other_shelf)
    check(S, "a redone add of a nested instance is in every instance", any(node["type"] == "smoke_ball_inside" for node in get_graph()["nodes"]))
    leave()

    # The enclosing node is deleted after its nested group was edited.
    enter(shelf)
    enter(next(node["id"] for node in get_graph()["nodes"] if node.get("group") and node["group"]["label"] == "Crate"))
    set_param(node_of_type("mesh_box"), {"subdivisions": [3, 3, 3]})
    leave(shelf)
    mutate("geometry_graph_remove_node", {"node_id": shelf})
    check(S, "the graph shows itself after the delete", level_status() == [] and node_by_id(get_graph(), shelf) is None)
    undo()
    check(S, "undo brings the node back with the saved edits", geometry_counts(shelf) == geometry_counts(other_shelf) and geometry_counts(crate) == states[1])
    undo()
    check(S, "and then the nested edit is undone in every instance", geometry_counts(crate) == states[0] and geometry_counts(shelf) == geometry_counts(other_shelf))

    # Undo of the add of the entered node: the level goes with it.
    lone = add_node(node_by_id(get_graph(), crate)["type"])["id"]
    enter(lone)
    undo()
    wait_frames(3)
    check(S, "undo of the add of the entered node leaves the group", level_status() == [] and node_by_id(get_graph(), lone) is None, str(level_status()))
    redo()
    check(S, "redo gives the node back", geometry_counts(lone) == geometry_counts(crate))
    enter(lone)
    set_param(node_of_type("mesh_box"), {"subdivisions": [3, 3, 3]})
    undo(2)
    wait_frames(3)
    redo(2)
    check(S, "redo of an edit in a group whose node came back changes every instance", geometry_counts(lone) == geometry_counts(crate) == states[1], f"{geometry_counts(lone)}, {geometry_counts(crate)}")


def group_edit_interface(S):
    fresh_graph()
    number = add_node("float")["id"]
    first = add_group(SMOKE_CRATE, "smoke_crate")["id"]
    second = add_node("smoke_crate")["id"]
    after = add_node("passthrough")["id"]
    set_param(number, {"value": 2.0})
    connect(number, 0, second, 0)
    connect(second, 0, after, 0)
    links = named_links(get_graph())

    # A new input and a new output: the linked instance keeps its links.
    depth_before = undo_depth()
    enter(first)
    power = node_of_type("group_input")
    added = add_node("group_input")["id"]
    set_param(added, {"name": "extra", "type": "int", "order": -1, "default": 3})
    size = add_node("group_output")["id"]
    set_param(size, {"name": "size", "type": "float", "order": -1})
    connect(power, 0, size, 0)
    leave()
    graph = get_graph()
    state = node_by_id(graph, second)
    check(S, "an interface change reaches the linked instance and its links follow by name",
          [pin["name"] for pin in state["inputs"]] == ["extra", "power"] and [pin["name"] for pin in state["outputs"]] == ["size", "body"] and named_links(graph) == links
          and out_payload(second, 0) == {"type": "float", "value": 2.0}, f"{state}, {named_links(graph)}")
    steps = undo_depth() - depth_before
    undo(steps)
    check(S, "undo of the interface change", [pin["name"] for pin in node_by_id(get_graph(), second)["inputs"]] == ["power"] and named_links(get_graph()) == links and steps == 5, str(steps))
    redo(steps)
    check(S, "redo of it", len(node_by_id(get_graph(), second)["inputs"]) == 2 and named_links(get_graph()) == links)

    # Two inputs with one name: the leave is refused and the group stays entered.
    enter(first)
    depth = undo_depth()
    extra = next(node["id"] for node in get_graph()["nodes"] if node["type"] == "group_input" and node["parameters"]["name"] == "extra")
    set_param(extra, {"name": "power"})
    error = call_expect_error("geometry_graph_group", {"action": "leave"})
    level = level_status()
    check(S, "a leave with two inputs of one name is refused", error is not None and "power" in error and len(level) == 1 and level[0]["unsaved_edits"] and undo_depth() == depth + 1,
          f"{error}, {level}")
    undo()
    leave()
    check(S, "after an undo the group leaves", level_status() == [] and undo_depth() == depth)

    # A linked output of another instance goes: that instance is outdated, the entered one is fine.
    enter(first)
    mutate("geometry_graph_remove_node", {"node_id": next(
        node["id"] for node in get_graph()["nodes"] if node["type"] == "group_input" and node["parameters"]["name"] == "power")})
    leave()
    state = node_by_id(get_graph(), second)
    check(S, "an instance linked at a removed pin keeps its definition and warns", "power" in (state["group"]["outdated"] or "") and named_links(get_graph()) == links, str(state["group"]))
    undo()
    state = node_by_id(get_graph(), second)
    check(S, "undo makes it current", state["group"]["outdated"] is None and not state.get("warnings"), str(state["group"]))

    # Two edits whose middle state no group can have: the instances keep what they had and follow with the next step.
    enter(first)
    added = add_node("group_output")["id"]
    twin = next(node["id"] for node in get_graph()["nodes"] if node["type"] == "group_output" and node["parameters"]["name"] == "size")
    set_param(added, {"name": "size"})
    set_param(twin, {"name": "size_b"})
    leave()
    names = lambda: [pin["name"] for pin in node_by_id(get_graph(), second)["outputs"]]
    final = names()
    undo()
    state = node_by_id(get_graph(), second)
    check(S, "an undo to a state with two outputs of one name keeps the instances and warns", names() == final and any("size" in w for w in state.get("warnings", [])), f"{names()}, {state.get('warnings')}")
    undo()
    state = node_by_id(get_graph(), second)
    check(S, "the next undo reaches them", names() != final and not state.get("warnings"), f"{names()}, {state.get('warnings')}")
    redo(2)
    check(S, "redo passes the state too", names() == final and not node_by_id(get_graph(), second).get("warnings"))


def group_edit_file(S, folder):
    scene = scene_name_of_test()
    states = crate_states()
    path = folder / "crate.json"
    save_group_file(path, SMOKE_CRATE)
    original = path.read_bytes()
    fresh_graph()
    first, second = add_node("group")["id"], add_node("group")["id"]
    set_param(first, {"path": str(path)})
    set_param(second, {"path": str(path)})
    depth = undo_depth()
    enter(first)
    three_edits()
    check(S, "the file is not written by an edit", path.read_bytes() == original)
    error = call_expect_error("geometry_graph_save_group_file", {"path": str(path), "asset": SMOKE_CRATE})
    check(S, "another save of the file is refused while the edits are unsaved", error is not None and "unsaved edits" in error, str(error))
    leave()
    file_types = lambda: sorted(n["type"] for n in json.loads(path.read_text(encoding="utf-8"))["nodes"])
    file_box = lambda: next(n for n in json.loads(path.read_text(encoding="utf-8"))["nodes"] if n["type"] == "mesh_box")["parameters"]["subdivisions"]
    file_links = lambda: len(json.loads(path.read_text(encoding="utf-8"))["links"])
    check(S, "leave writes the file", file_box() == [3, 3, 3] and "subdivide" in file_types() and json.loads(path.read_text(encoding="utf-8"))["label"] == "Crate")
    check(S, "leave adds and removes no step", undo_depth() == depth + THREE_EDITS_STEPS, str(undo_names()[-6:]))
    contents = []
    walk_steps(S, "file", (first, second), states, lambda i: contents.append((i, file_box(), "subdivide" in file_types(), file_links())))
    expected = {0: ([1, 1, 1], False, 1), 1: ([3, 3, 3], False, 1), 2: ([3, 3, 3], True, 1), 3: ([3, 3, 3], True, 0), 4: ([3, 3, 3], True, 1), 5: ([3, 3, 3], True, 2)}
    check(S, "the file holds the group after each step", len(contents) == 10 and all(tuple(content[1:]) == expected[content[0]] for content in contents), str(contents))
    saved = path.read_bytes()
    undo(THREE_EDITS_STEPS)
    check(S, "undo of all writes the old bytes back", path.read_bytes() == original)
    redo(THREE_EDITS_STEPS)
    check(S, "redo of all writes the same bytes", path.read_bytes() == saved)
    outside = saved + b"\n"
    path.write_bytes(outside)
    before = group_state()
    error = call_expect_error("undo")
    check(S, "a step is refused when the file changed outside", error is not None and "changed on disk" in error and path.read_bytes() == outside
          and undo_depth() == depth + THREE_EDITS_STEPS and group_state() == before, str(error))
    path.write_bytes(saved)
    undo()
    check(S, "and works when the content is back", file_links() == 1 and geometry_counts(first) == geometry_counts(second) == states[4])
    redo()
    mutate("geometry_graph_remove_node", {"node_id": first})
    undo(2)
    check(S, "a deleted instance and a step after it", file_links() == 1 and geometry_counts(first) == geometry_counts(second) == states[4])
    redo()

    # A group in the group of a file: its edits are edits of the file.
    nesting = folder / "shelf.json"
    save_group_file(nesting, {**SMOKE_SHELF, "groups": [{"name": "smoke_crate", "asset": SMOKE_CRATE}]})
    shelf_text = nesting.read_bytes()
    shelves = [add_node("group")["id"], add_node("group")["id"]]
    for shelf in shelves:
        set_param(shelf, {"path": str(nesting)})
    enter(shelves[0])
    enter(node_of_type("smoke_crate"))
    three_edits()
    leave()
    check(S, "leaving a group inside a file writes the file", nesting.read_bytes() != shelf_text and not level_status()[0]["unsaved_edits"], str(level_status()))
    leave()
    walk_steps(S, "nested in a file", shelves, states)
    undo(THREE_EDITS_STEPS)
    check(S, "undo of all gives the file its bytes", nesting.read_bytes() == shelf_text)
    redo(THREE_EDITS_STEPS)

    # The window turns to another graph: the edits are saved.
    graph_name = _current_graph_name
    enter(first)
    set_param(node_of_type("mesh_box"), {"subdivisions": [3, 3, 3]})
    fresh_graph()
    written = json.loads(path.read_text(encoding="utf-8"))
    check(S, "another target saves the edits", next(n for n in written["nodes"] if n["type"] == "mesh_box")["parameters"]["subdivisions"] == [3, 3, 3] and level_status() == [])
    mutate("set_geometry_graph_target", {"graph_mesh": graph_name, "scene_name": scene})
    check(S, "both instances have them", geometry_counts(first) == geometry_counts(second))

    # A scene that closes with an entered file group.
    other = create_scene()
    mutate("create_graph_mesh", {"name": "Smoke Edit Close", "scene_name": other})
    node = add_node("group")["id"]
    set_param(node, {"path": str(path)})
    enter(node)
    set_param(node_of_type("mesh_box"), {"subdivisions": [4, 4, 4]})
    mark = log_size()
    close_scenes_except(scene_names() - {other})
    released, leaks = wait_for_scene_release(lambda: log_tail(mark), lambda: wait_frames(1), other)
    written = json.loads(path.read_text(encoding="utf-8"))
    check(S, "a scene that closes writes the edits of a group file", next(n for n in written["nodes"] if n["type"] == "mesh_box")["parameters"]["subdivisions"] == [4, 4, 4], str(written)[:400])
    check(S, "the closed scene leaves nothing behind", released, leaks)
    mutate("set_geometry_graph_target", {"graph_mesh": graph_name, "scene_name": scene})
    check(S, "the instances of the open scene follow", geometry_counts(first) == geometry_counts(second) and geometry_counts(first)[1] > 0)


def input_default(node_id):
    """The default of the first input of a group node, which every instance of its definition shows."""
    return node_by_id(get_graph(), node_id)["group"]["interface"]["inputs"][0]["default"]


def group_edit_leaves_by_undo(S, folder):
    """An open instance that an undo removes or gives another definition leaves its undone edits in every instance."""
    states = crate_states()
    fresh_graph()
    kept = add_group(SMOKE_CRATE, "smoke_crate")["id"]
    enter(kept)
    set_param(node_of_type("mesh_box"), {"subdivisions": [3, 3, 3]})
    leave()
    late = add_node(node_by_id(get_graph(), kept)["type"])["id"]
    enter(late)
    set_param(node_of_type("group_input"), {"default": 5.0})
    leave()
    check(S, "an edit through the late instance reaches the other", input_default(kept) == 5.0)
    enter(late)
    undo()
    undo()
    wait_frames(3)
    check(S, "undo of the add of an instance with undone edits gives them to the other", node_by_id(get_graph(), late) is None and input_default(kept) == 1.0 and geometry_counts(kept) == states[1],
          f"{input_default(kept)}, {geometry_counts(kept)}")
    undo()
    check(S, "the older edit is undone from there", input_default(kept) == 1.0 and geometry_counts(kept) == states[0], f"{input_default(kept)}, {geometry_counts(kept)}")
    redo(3)
    check(S, "redo of all three", input_default(kept) == input_default(late) == 5.0 and geometry_counts(kept) == geometry_counts(late) == states[1],
          f"{input_default(kept)}, {input_default(late)}, {geometry_counts(kept)}, {geometry_counts(late)}")

    # The same when the undo gives the open node the file it had before.
    first_path, second_path = folder / "path_a.json", folder / "path_b.json"
    save_group_file(first_path, SMOKE_BALL)
    save_group_file(second_path, SMOKE_CRATE)
    second_text = second_path.read_bytes()
    moved, other = add_node("group")["id"], add_node("group")["id"]
    set_param(other, {"path": str(second_path)})
    set_param(moved, {"path": str(first_path)})
    set_param(moved, {"path": str(second_path)})
    enter(moved)
    set_param(node_of_type("mesh_box"), {"subdivisions": [3, 3, 3]})
    leave()
    enter(moved)
    undo()
    undo()
    wait_frames(3)
    check(S, "undo of the path of an instance with undone edits gives them to the file and the other", level_status() == [] and node_by_id(get_graph(), moved)["group"]["path"] == str(first_path)
          and geometry_counts(other) == states[0] and second_path.read_bytes() == second_text, f"{geometry_counts(other)}, {node_by_id(get_graph(), moved)['group']}")
    redo(2)
    check(S, "redo of the path and the edit", geometry_counts(moved) == geometry_counts(other) == states[1], f"{geometry_counts(moved)}, {geometry_counts(other)}")

    # And of an Embed.
    mutate("geometry_graph_embed_group", {"node_id": moved})
    enter(moved)
    set_param(node_of_type("mesh_box"), {"subdivisions": [0, 0, 0]})
    leave()
    twin = add_node(node_by_id(get_graph(), moved)["type"])["id"]
    undo()
    enter(moved)
    undo()
    undo()
    wait_frames(3)
    check(S, "undo of an Embed under an open instance", node_by_id(get_graph(), moved)["group"]["path"] == str(second_path) and geometry_counts(moved) == states[1] and node_by_id(get_graph(), twin) is None)
    redo(3)
    check(S, "redo of it, the edit and the add", geometry_counts(moved) == geometry_counts(twin) != states[1], f"{geometry_counts(moved)}, {geometry_counts(twin)}")


def group_edit_nested_unsaved(S, folder):
    """A nested group whose edits a leave could not save guards the groups around it."""
    scene = scene_name_of_test()
    fresh_graph()
    graph_name = _current_graph_name
    path = folder / "guarded.json"
    save_group_file(path, {**SMOKE_SHELF, "groups": [{"name": "smoke_crate", "asset": SMOKE_CRATE}]})
    text = path.read_bytes()
    shelf = add_node("group")["id"]
    set_param(shelf, {"path": str(path)})
    enter(shelf)
    enter(node_of_type("smoke_crate"))
    add_node("group_output")
    set_param(max(node["id"] for node in get_graph()["nodes"]), {"name": "body"})
    create = lambda: mutate("create_graph_mesh", {"name": "Smoke Guard Other", "scene_name": scene})
    create()
    mutate("set_geometry_graph_target", {"graph_mesh": graph_name, "scene_name": scene})
    check(S, "a forced leave keeps the refused edits", level_status() == [] and node_by_id(get_graph(), shelf)["group"]["entered"])
    error = call_expect_error("geometry_graph_embed_group", {"node_id": shelf})
    check(S, "Embed is refused while a nested group holds edits", error is not None and "not saved" in error, str(error))
    error = call_expect_error("geometry_graph_save_group_file", {"path": str(path), "asset": SMOKE_CRATE})
    check(S, "a save of the file is refused while a nested group holds edits", error is not None and "unsaved edits" in error and path.read_bytes() == text, str(error))
    error = call_expect_error("geometry_graph_set_parameter", {"node_id": shelf, "parameters": {"path": str(folder / "crate.json")}})
    check(S, "so is another path", error is not None, str(error))
    enter(shelf)
    enter(next(node["id"] for node in get_graph()["nodes"] if node.get("group")))
    check(S, "the edits are there at the next enter", len([node for node in get_graph()["nodes"] if node["type"] == "group_output"]) == 2 and level_status()[1]["unsaved_edits"])
    leave_after_discard = call_expect_error("geometry_graph_group", {"action": "leave"})
    check(S, "the leave is refused still", leave_after_discard is not None)
    mutate("geometry_graph_group", {"action": "discard"})
    level = level_status()
    check(S, "discard leaves the nested group without its edits", len(level) == 1 and not level[0]["unsaved_edits"], str(level))
    leave()
    check(S, "and the file is as it was", path.read_bytes() == text)


def group_edit_discard(S, folder):
    """Discard is a step of its own, and a file that is gone or changed holds up only the steps that write it."""
    states = crate_states()
    fresh_graph()
    first = add_group(SMOKE_CRATE, "smoke_crate")["id"]
    second = add_node("smoke_crate")["id"]
    depth = undo_depth()
    enter(first)
    three_edits()
    level = mutate("geometry_graph_group", {"action": "discard"})["level"]
    check(S, "discard leaves with the saved definition", level == [] and geometry_counts(first) == geometry_counts(second) == states[0] and node_by_id(get_graph(), first)["type"] == "smoke_crate",
          f"{level}, {geometry_counts(first)}, {geometry_counts(second)}")
    check(S, "discard is one step after the edits", undo_depth() == depth + THREE_EDITS_STEPS + 1 and "iscard" in undo_names()[-1], str(undo_names()[-7:]))
    undo()
    check(S, "undo of the discard gives every instance the edits", geometry_counts(first) == geometry_counts(second) == states[5], f"{geometry_counts(first)}, {geometry_counts(second)}")
    walk_steps(S, "after a discard", (first, second), states)
    undo(THREE_EDITS_STEPS)
    enter(first)
    mutate("geometry_graph_group", {"action": "discard"})
    check(S, "discard without edits is no step", undo_depth() == depth and level_status() == [])

    path = folder / "outside.json"
    save_group_file(path, SMOKE_CRATE)
    original = path.read_bytes()
    third, fourth = add_node("group")["id"], add_node("group")["id"]
    set_param(third, {"path": str(path)})
    set_param(fourth, {"path": str(path)})
    enter(third)
    set_param(node_of_type("mesh_box"), {"subdivisions": [3, 3, 3]})
    set_param(node_of_type("group_input"), {"default": 5.0})
    outside = original + b"\n"
    path.write_bytes(outside)
    error = call_expect_error("undo")
    check(S, "a step of an entered group needs no file", error is None and node_by_id(get_graph(), node_of_type("group_input"))["parameters"]["default"] == 1.0, str(error))
    error = call_expect_error("geometry_graph_group", {"action": "leave"})
    check(S, "the leave of a file that changed is refused", error is not None and "changed on disk" in error and path.read_bytes() == outside, str(error))
    error = call_expect_error("geometry_graph_group", {"action": "discard"})
    check(S, "discard is the way out", error is None and level_status() == [] and geometry_counts(third) == geometry_counts(fourth) == states[0] and path.read_bytes() == outside, str(error))
    path.write_bytes(original)
    undo()
    check(S, "its undo writes the file", geometry_counts(third) == geometry_counts(fourth) == states[1] and path.read_bytes() != original, f"{geometry_counts(third)}, {geometry_counts(fourth)}")
    path.unlink()
    error = call_expect_error("undo")
    check(S, "a step writes a file that is gone again", error is None and path.exists() and path.read_bytes() == original and geometry_counts(third) == geometry_counts(fourth) == states[0], str(error))


def group_edit_held(S):
    """A group that the undo steps left at a state no instance can take is entered with that state as unsaved edits."""
    fresh_graph()
    first = add_group(SMOKE_CRATE, "smoke_crate")["id"]
    second = add_node("smoke_crate")["id"]
    enter(first)
    added = add_node("group_output")["id"]
    twin = next(node["id"] for node in get_graph()["nodes"] if node["type"] == "group_output" and node["parameters"]["name"] == "body")
    set_param(added, {"name": "body"})
    set_param(twin, {"name": "body_b"})
    leave()
    undo()
    call("clear_undo_history")
    names = [pin["name"] for pin in node_by_id(get_graph(), second)["outputs"]]
    error = call_expect_error("geometry_graph_group", {"action": "enter", "node_id": second})
    outputs = [node["parameters"]["name"] for node in get_graph()["nodes"] if node["type"] == "group_output"]
    level = level_status()
    check(S, "a held group is entered without the history", error is None and outputs == ["body", "body"] and len(level) == 1 and level[0]["unsaved_edits"], f"{error}, {outputs}, {level}")
    if error is not None:
        return
    renamed = next(node["id"] for node in get_graph()["nodes"] if node["type"] == "group_output")
    set_param(renamed, {"name": "body_c"})
    leave()
    results = [[pin["name"] for pin in node_by_id(get_graph(), node_id)["outputs"]] for node_id in (first, second)]
    check(S, "and leaves once it is repaired", results[0] == results[1] and sorted(results[0]) == ["body", "body_c"] and not node_by_id(get_graph(), first).get("warnings"), f"{names} -> {results}")


def group_edit_clipboard(S):
    """Copy and paste inside a group, with undo and redo after the leave."""
    states = crate_states()
    fresh_graph()
    first = add_group(SMOKE_CRATE, "smoke_crate")["id"]
    second = add_node("smoke_crate")["id"]
    outer_ball = add_group(SMOKE_BALL, "smoke_ball")["id"]
    call("geometry_graph_clipboard", {"action": "copy", "node_ids": [first]})
    enter(first)
    depth = undo_depth()
    mark = log_size()
    error = call_expect_error("geometry_graph_clipboard", {"action": "paste"})
    check(S, "a paste of the group into itself is refused", "contain itself" in log_tail(mark) and len(get_graph()["nodes"]) == 3 and undo_depth() == depth, str(error))
    box, out = node_of_type("mesh_box"), node_of_type("group_output")
    set_param(box, {"subdivisions": [3, 3, 3]})
    call("geometry_graph_clipboard", {"action": "copy", "node_ids": [box, out]})
    pasted = call("geometry_graph_clipboard", {"action": "paste", "position": [400.0, 300.0]})["node_ids"]
    check(S, "a paste inside is one step", len(pasted) == 2 and undo_depth() == depth + 2, f"{pasted}, {undo_names()[-3:]}")
    set_param(pasted[1], {"name": "copy"})
    set_param(pasted[0], {"subdivisions": [1, 1, 1]})
    leave()
    both = lambda: [[geometry_counts(node_id, slot) for slot in range(len(node_by_id(get_graph(), node_id)["outputs"]))] for node_id in (first, second)]
    after = both()
    check(S, "the pasted nodes work in every instance", after[0] == after[1] and sorted(after[0]) == sorted([states[0], states[1]]), str(after))
    undo(3)
    check(S, "undo after the leave takes the paste back", both() == [[states[1]], [states[1]]], str(both()))
    redo(3)
    check(S, "redo pastes again", both() == after, str(both()))

    # A group pasted into the group joins the table.
    call("geometry_graph_clipboard", {"action": "copy", "node_ids": [outer_ball]})
    enter(second)
    call("geometry_graph_clipboard", {"action": "paste"})
    leave()
    undo()
    enter(first)
    check(S, "undo of a pasted group", not any(node["type"] == "smoke_ball" for node in get_graph()["nodes"]))
    leave()
    redo()
    enter(first)
    check(S, "redo gives it to every instance", sum(node["type"] == "smoke_ball" for node in get_graph()["nodes"]) == 1)
    leave()


def exported_counts(path, name):
    """The vertex and index accessor counts of the meshes of the exported node and its children."""
    root = read_glb_json(path)
    counts = []
    def visit(index):
        node = root["nodes"][index]
        if "mesh" in node:
            for primitive in root["meshes"][node["mesh"]]["primitives"]:
                counts.append((root["accessors"][primitive["attributes"]["POSITION"]]["count"], root["accessors"][primitive["indices"]]["count"]))
        for child in node.get("children", []):
            visit(child)
    visit(next(i for i, node in enumerate(root["nodes"]) if node.get("name") == name))
    return counts


def group_edit_export(S, folder):
    """An export right after an inner edit holds the meshes of every instance as edited."""
    scene = scene_name_of_test()
    fresh_graph()
    first = add_group(SMOKE_CRATE, "smoke_crate")["id"]
    second = add_node("smoke_crate")["id"]
    join, output = add_node("join")["id"], add_node("output")["id"]
    connect(first, 0, join, 0)
    connect(second, 0, join, 0)
    connect(join, 0, output, 0)
    carrier = "Group Export Carrier"
    bind_node(scene, carrier)
    before, during, after = folder / "before.glb", folder / "during.glb", folder / "after.glb"
    mutate("export_gltf", {"scene_name": scene, "path": str(before)})
    enter(first)
    set_param(node_of_type("mesh_box"), {"subdivisions": [6, 6, 6]})
    mutate("export_gltf", {"scene_name": scene, "path": str(during)})
    leave()
    get_graph()
    mutate("export_gltf", {"scene_name": scene, "path": str(after)})
    counts = [exported_counts(path, carrier) for path in (before, during, after)]
    check(S, "an export while a group is entered waits for the evaluation of its edits", counts[1] == counts[2] != counts[0] and counts[0] != [], str(counts))


def group_edit_save_scene(S, folder):
    """A save writes the edits of the entered group; the file holds the definition the scene shows."""
    scene = create_scene()
    graph_name = "Smoke Edit Save"
    mutate("create_graph_mesh", {"name": graph_name, "scene_name": scene})
    group = add_group(SMOKE_CRATE, "smoke_crate")["id"]
    output = add_node("output")["id"]
    connect(group, 0, output, 0)
    enter(group)
    set_param(node_of_type("mesh_box"), {"subdivisions": [3, 3, 3]})
    path = folder / "edit_save.glb"
    wait_for_save(call, mutate("save_scene", {"scene_name": scene, "path": str(path)}))
    level = level_status()
    check(S, "a save keeps the group entered and saves its edits", len(level) == 1 and not level[0]["unsaved_edits"], str(level))
    saved = saved_graph(read_glb_json(path), graph_name)
    boxes = [n["parameters"]["subdivisions"] for g in saved["groups"] for n in g["asset"]["nodes"] if n["type"] == "mesh_box"]
    check(S, "the file holds the edited definition alone", boxes == [[3, 3, 3]], str(boxes))
    leave()
    before = group_state()
    close_scenes_except(scene_names() - {path.stem, scene})
    load_graph_scene(S, path, graph_name)
    after = group_state()
    check(S, "the loaded graph equals the saved one", after == before, first_difference(after, before))


def group_edit_drag(S):
    """The mouse: a double click enters, a drag in the group changes the scene before the release, the breadcrumb leaves."""
    scene = scene_name_of_test()
    title = "Geometry Graph"
    mutate("set_window_visibility", {"title": title, "visible": True, "focus": True})
    fresh_graph()
    shelf = add_group(SMOKE_SHELF, "smoke_shelf", [{"name": "smoke_crate", "asset": SMOKE_CRATE}])["id"]
    output = add_node("output")["id"]
    connect(shelf, 0, output, 0)
    carrier = "Group Drag Carrier"
    bind_node(scene, carrier)
    wait_frames(30)

    def items(text=""):
        return call("get_imgui_items", {"window": title, "limit": 2000, "label_contains": text})["items"]

    def wait_level(count):
        for _ in range(600):
            if len(level_status()) == count:
                return True
            wait_frames(1)
        return False

    def double_click_node(node_id):
        call("geometry_graph_set_view", {"zoom": 1.0})
        wait_frames(5)
        # A node is no ImGui item: its preview is, with a free row above it. Previews and nodes have the same order in x.
        nodes = sorted((n for n in get_graph()["nodes"] if any(payload.get("type") == "geometry" for payload in n["output_payloads"])), key=lambda n: n["position"][0])
        previews = sorted((i for i in items() if i.get("label") == "##preview_arcball"), key=lambda i: i["x"])
        index = [n["id"] for n in nodes].index(node_id)
        if not check(S, f"node '{nodes[index]['name']}' is found on the canvas", len(previews) == len(nodes), f"{previews}, {[n['name'] for n in nodes]}"):
            return
        preview = previews[index]
        call("mouse_click", {"x": preview["x"] + 0.85 * preview["width"], "y": preview["y"] - 11, "double": True})

    double_click_node(shelf)
    check(S, "a double click enters the group", wait_level(1), str(level_status()))
    double_click_node(node_of_type("smoke_crate"))
    check(S, "and the group in it", wait_level(2), str(level_status()))
    call("geometry_graph_set_view", {"zoom": 1.0})
    wait_frames(10)
    facets = controlled_mesh_facets(scene, carrier)
    depth = undo_depth()
    # The components of a drag field without a pin have no label: the row of three is Subdivisions.
    rows = {}
    for item in items():
        if item["status"]["inputable"] and not item.get("label"):
            rows.setdefault(item["y"], []).append(item)
    rows = [row for _, row in sorted(rows.items()) if len(row) == 3]
    if check(S, "the drag field is on the canvas", len(rows) == 1, str(rows)):
        x, y = rows[0][0]["center_x"], rows[0][0]["center_y"]
        call("mouse_drag", {"from": [x, y], "to": [x + 60, y], "frames": 20, "hold": True})
        get_graph()
        held = controlled_mesh_facets(scene, carrier)
        check(S, "the scene follows during the drag", held > facets and undo_depth() == depth, f"{facets} -> {held}")
        # Another operation is recorded while the button is down: it takes nothing of the drag.
        mutate("create_node", {"name": "Group Drag Bystander", "scene_name": scene})
        wait_for_scene_node(scene, "Group Drag Bystander")
        bystander_depth = undo_depth()
        call("mouse_release", {})
        get_graph()
        check(S, "the release records one step", bystander_depth == depth + 1 and undo_depth() == depth + 2 and level_status()[1]["unsaved_edits"], str(undo_names()[-3:]))
        undo()
        get_graph()
        check(S, "that step holds the whole drag", controlled_mesh_facets(scene, carrier) == facets, f"{facets} -> {controlled_mesh_facets(scene, carrier)}")
        undo()
        wait_frames(3)
        check(S, "the other step holds none of it", controlled_mesh_facets(scene, carrier) == facets)
        redo(2)
        wait_frames(3)
    wait_frames(5)
    screenshot(os.environ.get("ERHE_SMOKE_BREADCRUMB_IMAGE", "logs/smoke_breadcrumb.png"))
    call("imgui_click", {"window": title, "label": _current_graph_name, "index": 1})  # 0 is the Target row
    check(S, "the breadcrumb leaves to the graph", wait_level(0), str(level_status()))
    get_graph()
    dragged = controlled_mesh_facets(scene, carrier)
    check(S, "with the edits saved", undo_depth() == depth + 2 and dragged > facets and not node_by_id(get_graph(), shelf)["group"]["unsaved_edits"], str(undo_names()[-3:]))
    undo()
    get_graph()
    check(S, "one undo takes the whole drag back", controlled_mesh_facets(scene, carrier) == facets)

    # A double click on a group that cannot be entered says why, above the canvas.
    with tempfile.TemporaryDirectory(prefix="erhe_group_refused_") as folder:
        path = pathlib.Path(folder) / "refused.json"
        save_group_file(path, SMOKE_CRATE)
        fresh_graph()
        node = add_node("group")["id"]
        set_param(node, {"path": str(path)})
        path.write_bytes(path.read_bytes() + b"\n")
        wait_frames(30)
        double_click_node(node)
        shown = False
        for _ in range(120):
            shown = any(item.get("label") == "Dismiss" for item in items())
            if shown:
                break
            wait_frames(1)
        screenshot("logs/smoke_refused_enter.png")
        check(S, "a refused double click is shown in the window", shown and level_status() == [])
        if shown:
            call("imgui_click", {"window": title, "label": "Dismiss"})
            wait_frames(2)
            check(S, "until it is dismissed", not any(item.get("label") == "Dismiss" for item in items()))


# ---- groups: values, conversions and the palette

# One input of each value type, and one without a value.
SMOKE_VALUES = group_asset("Values", [
    ("group_input",  {"name": "radius",  "type": "float",    "order": 0, "default": 0.5}),
    ("group_input",  {"name": "slices",  "type": "int",      "order": 1, "default": 8}),
    ("group_input",  {"name": "smooth",  "type": "bool",     "order": 2, "default": False}),
    ("group_input",  {"name": "offset",  "type": "vec3",     "order": 3, "default": [0.0, 1.0, 0.0]}),
    ("group_input",  {"name": "tint",    "type": "vec4",     "order": 4, "default": [1.0, 0.5, 0.25, 1.0]}),
    ("group_input",  {"name": "surface", "type": "material", "order": 5, "default": ""}),
    ("group_input",  {"name": "extra",   "type": "geometry", "order": 6}),
    ("mesh_sphere",  {"stacks": 6}),
    ("group_output", {"name": "body", "type": "geometry", "order": 0}),
], [(0, 0, 7, 0), (1, 0, 7, 1), (7, 0, 8, 0)])


def without_input(asset, name):
    """The asset with that interface node renamed, so that links on its pin have no place."""
    renamed = json.loads(json.dumps(asset))
    next(n for n in renamed["nodes"] if n["parameters"].get("name") == name)["parameters"]["name"] = f"{name}_new"
    return renamed


def group_action(action, node_id):
    return call("geometry_graph_group", {"action": action, "node_id": node_id})


def without_position(node_id):
    """group_node_state() without what the automatic layout of new nodes changes."""
    state = group_node_state(node_id)
    del state["position"]
    return state


def group_of(node_id):
    return node_by_id(get_graph(), node_id)["group"]


def group_palette():
    """The label of each group entry in the palette, by type name."""
    category = next(c for c in call("get_geometry_graph_palette")["categories"] if c["name"] == "Groups")
    return {e["type"]: e["label"] for e in category["entries"] if e["type"] not in ("group", "group_input", "group_output", "for_each_part", "for_each_index")}


def input_values(node_id):
    """The instance values as the property system has them: {input: (sub-object index, value, source)}."""
    result = {}
    for entry in call("get_item_properties", {"item_id": node_id})["sub_objects"]:
        prop = entry["properties"][0]
        result[entry["label"]] = (entry["index"], prop["value"], prop["source"])
    return result


def set_input(node_id, name, value):
    mutate("set_item_property", {"item_id": node_id, "sub_object": input_values(node_id)[name][0], "property": "value", "value": value})


def section_group_convert():
    """What an instance offers besides entering it: values, Make Unique, Embed, Update Interface, Save As and the
    palette, each with undo and redo, at top level and inside an entered group."""
    S = "group-convert"
    kept = scene_names()
    with tempfile.TemporaryDirectory(prefix="erhe_group_convert_") as temporary_dir:
        folder = pathlib.Path(temporary_dir)
        try:
            for is_inside in (False, True):
                where = "inside a group" if is_inside else "top level"
                convert_values(S, where, is_inside)
                convert_unique_entry(S, where, is_inside)
                convert_unique_file(S, where, is_inside, folder)
                convert_update_interface(S, where, is_inside, folder)
            convert_update_entry(S)
            convert_save_as(S, folder)
            convert_palette(S, folder)
            convert_value_drag(S)
            convert_menu(S)
        finally:
            close_scenes_except(kept)


def convert_level(is_inside):
    """An empty level to work in: a new graph, or a group entered in one."""
    fresh_graph()
    if is_inside:
        enter(add_group(group_asset("Room", [("mesh_box", {}), ("group_output", {"name": "room", "type": "geometry"})], [(0, 0, 1, 0)]), "smoke_room")["id"])


def step(S, label, action, state):
    """Runs an action that is one undo entry and proves that undo and redo switch between the states around it."""
    before, depth = state(), undo_depth()
    action()
    after = state()
    check(S, f"{label} is one undo entry", undo_depth() == depth + 1 and after != before, f"{undo_depth() - depth} entries")
    undo()
    undone = state()
    check(S, f"undo of {label}", undone == before, first_difference(undone, before))
    redo()
    redone = state()
    check(S, f"redo of {label}", redone == after, first_difference(redone, after))


def convert_values(S, where, is_inside):
    convert_level(is_inside)
    material = call("get_scene_materials", {"scene_name": scene_name_of_test()})["materials"][0]["name"]
    node = add_group(SMOKE_VALUES, "smoke_values")["id"]
    values = input_values(node)
    check(S, f"{where}: an instance has a property for each value-typed input", list(values) == ["radius", "slices", "smooth", "offset", "tint", "surface"], str(values))
    state = lambda: [node_by_id(get_graph(), node)["parameters"].get("values", {}), geometry_counts(node), input_values(node)]
    start = state()
    expected = {"radius": ("0.75", 0.75), "slices": ("16", 16), "smooth": ("true", True), "offset": ("1 2 3", [1.0, 2.0, 3.0]),
                "tint": ("0.5 0.5 0.5 1", [0.5, 0.5, 0.5, 1.0]), "surface": (material, material)}
    for name, (text, value) in expected.items():
        step(S, f"{where}: setting '{name}'", lambda: set_input(node, name, text), state)
        check(S, f"{where}: the node holds the value of '{name}'", state()[0].get(name) == value, str(state()[0]))
    check(S, f"{where}: a value reaches the mesh", state()[1] != start[1], str(state()[1]))
    for name in expected:
        step(S, f"{where}: the reset of '{name}'", lambda: set_input(node, name, None), state)
    check(S, f"{where}: the resets give the defaults of the definition back", state() == start, first_difference(state(), start))
    number = add_node("integer")["id"]
    set_param(number, {"value": 12})
    set_input(node, "slices", "16")
    connect(number, 0, node, 1)
    linked = geometry_counts(node)
    disconnect(number, 0, node, 1)
    check(S, f"{where}: a link wins over the value, which stays", linked != geometry_counts(node) and state()[0] == {"slices": 16}, str(state()))


def convert_unique_entry(S, where, is_inside):
    convert_level(is_inside)
    first = add_group(SMOKE_CRATE, "smoke_crate")["id"]
    second = add_node("smoke_crate")["id"]
    set_param(second, {"values": {"power": 2.0}})
    after = add_node("passthrough")["id"]
    connect(second, 0, after, 0)
    kept_state = lambda: [without_position(second), named_links(get_graph())]
    wait_frames(30)  # the automatic layout of the new nodes
    before, position = kept_state(), group_node_state(second)["position"]
    step(S, f"{where}: make unique", lambda: group_action("make_unique", second), lambda: group_of(second))
    wait_frames(3)
    check(S, f"{where}: the copy keeps values and links", kept_state() == before, first_difference(kept_state(), before))
    check(S, f"{where}: and its position", group_node_state(second)["position"] == position, f"{position} -> {group_node_state(second)['position']}")
    copy, original = group_of(second), group_of(first)
    check(S, f"{where}: the copy is an entry with a label of its own", copy["entry"] != original["entry"] and copy["label"] == "Crate 2" and original["label"] == "Crate", f"{copy}, {original}")
    add_node(copy["entry"])
    # A node that a redo adds again in a group has a new id: the third is the last group node.
    counts = lambda: [geometry_counts(n["id"]) for n in get_graph()["nodes"] if n.get("group")]
    start = counts()

    enter(second)
    set_param(node_of_type("mesh_box"), {"subdivisions": [3, 3, 3]})
    leave(second)
    edited = counts()
    check(S, f"{where}: an edit of the copy reaches its instances alone", edited[0] == start[0] and edited[1] == edited[2] != start[1], f"{start} -> {edited}")
    enter(first)
    set_param(node_of_type("mesh_box"), {"subdivisions": [2, 2, 2]})
    leave(first)
    both = counts()
    check(S, f"{where}: an edit of the original leaves the copy alone", both[0] not in (start[0], edited[1]) and both[1:] == edited[1:], f"{edited} -> {both}")
    enter(first)
    set_param(node_of_type("mesh_box"), {"subdivisions": [3, 3, 3]})
    leave(first)
    check(S, f"{where}: with equal content they are two groups", counts() == [edited[1]] * 3 and group_of(first)["entry"] != group_of(second)["entry"], f"{group_of(first)}, {group_of(second)}")
    undo(3)  # the edits of either side, over the add of the third instance and the step itself
    check(S, f"{where}: undo of the edits", counts() == start, f"{counts()}, expected {start}")
    undo(2)
    check(S, f"{where}: undo of make unique below them", group_of(second)["entry"] == group_of(first)["entry"] and kept_state() == before, first_difference(kept_state(), before))
    redo(5)
    check(S, f"{where}: redo of all of it", counts() == [edited[1]] * 3 and group_of(second)["label"] == "Crate 2", f"{counts()}, {group_of(second)}")
    group_action("make_unique", first)
    check(S, f"{where}: the next copy has the next free label", group_of(first)["label"] == "Crate 3", str(group_of(first)))


def convert_unique_file(S, where, is_inside, folder):
    convert_level(is_inside)
    path = folder / f"unique_{int(is_inside)}.json"
    save_group_file(path, {**SMOKE_PAIR, "groups": [{"name": "smoke_ball", "asset": SMOKE_BALL}]})
    unique, embedded, follower = (add_node("group")["id"] for _ in range(3))
    for node in (unique, embedded, follower):
        set_param(node, {"path": str(path), "values": {"slices": 9}})
    before = without_position(unique)
    step(S, f"{where}: make unique of a file instance", lambda: group_action("make_unique", unique), lambda: group_of(unique))
    step(S, f"{where}: embed", lambda: call("geometry_graph_embed_group", {"node_id": embedded}), lambda: group_of(embedded))
    labels = [group_of(node)["label"] for node in (unique, embedded, follower)]
    check(S, f"{where}: embed keeps the label, make unique does not", labels == ["Pair 2", "Pair", "Pair"] and group_of(unique)["entry"] != group_of(embedded)["entry"], str(labels))
    check(S, f"{where}: the embedded copies keep values and result", without_position(unique) == before, first_difference(without_position(unique), before))
    counts = geometry_counts(unique)
    save_group_file(path, SMOKE_CRATE)
    check(S, f"{where}: a save of the file reaches neither", geometry_counts(unique) == geometry_counts(embedded) == counts != geometry_counts(follower))


def convert_update_interface(S, where, is_inside, folder):
    convert_level(is_inside)
    path = folder / f"update_{int(is_inside)}.json"
    save_group_file(path, SMOKE_BALL)
    ball = add_node("group")["id"]
    set_param(ball, {"path": str(path), "values": {"slices": 12}})
    number, count, after = add_node("float")["id"], add_node("integer")["id"], add_node("passthrough")["id"]
    set_param(number, {"value": 0.75})
    set_param(count, {"value": 10})
    connect(number, 0, ball, 0)
    connect(count, 0, ball, 1)
    connect(ball, 0, after, 0)
    error = call_expect_error("geometry_graph_group", {"action": "update_interface", "node_id": ball})
    check(S, f"{where}: update interface of a current instance is refused", error is not None and "not outdated" in error, str(error))
    # By pin name: a node that an undo adds again in a group has a new id.
    ball_links = lambda: sorted((source, sink) for source_node, source, sink_node, sink in named_links(get_graph()) if ball in (source_node, sink_node))
    before = without_position(ball)
    save_group_file(path, without_input(SMOKE_BALL, "radius"))
    state = lambda: [without_position(ball), ball_links(), bool(group_of(ball)["outdated"])]
    check(S, f"{where}: the instance is outdated", state()[2] and state()[0] == before, first_difference(state()[0], before))
    step(S, f"{where}: update interface", lambda: group_action("update_interface", ball), state)
    now, links, is_outdated = state()
    check(S, f"{where}: it drops the link on the removed pin alone", not is_outdated and len(links) == 2 and not any("radius" in entry for entry in links), str(links))
    check(S, f"{where}: and has the pins of the file, with the values", {p["name"] for p in now["inputs"]} == {"radius_new", "slices"} and now["values"] == before["values"], str(now))
    undo()
    # The same by hand: the disconnect of the one link that blocks.
    step(S, f"{where}: the disconnect that lets the instance follow", lambda: disconnect(number, 0, ball, 0), state)
    check(S, f"{where}: a disconnect retries the instance", state() == [now, links, False], first_difference(state()[0], now))
    undo()
    step(S, f"{where}: the removal of the node behind the link", lambda: mutate("geometry_graph_remove_node", {"node_id": number}), state)
    check(S, f"{where}: a removed neighbor retries the instance", not state()[2])
    undo()
    disconnect(count, 0, ball, 1)
    check(S, f"{where}: a disconnect of another link does not", state()[2] and state()[0]["interface"] == before["interface"], str(state()))
    undo()
    set_param(ball, {"values": {"slices": 7}})
    undo()
    check(S, f"{where}: the outdated instance is as it was", state()[0] == before and state()[2] and len(state()[1]) == 3, first_difference(state()[0], before))


def convert_update_entry(S):
    """An instance of an entry that an edit of another instance left behind."""
    fresh_graph()
    first = add_group(SMOKE_BALL, "smoke_ball")["id"]
    second = add_node("smoke_ball")["id"]
    number = add_node("float")["id"]
    connect(number, 0, second, 0)
    enter(first)
    radius = next(n for n in get_graph()["nodes"] if n["parameters"].get("name") == "radius")["id"]
    set_param(radius, {"name": "size"})
    set_param(node_of_type("mesh_sphere"), {"stacks": 9})
    leave()
    state = lambda: [without_position(second), named_links(get_graph()), bool(group_of(second)["outdated"])]
    check(S, "an entry instance is outdated", state()[2], str(group_of(second)))
    error = call_expect_error("geometry_graph_group", {"action": "enter", "node_id": second})
    check(S, "an outdated instance is not entered", error is not None, str(error))
    unique = json.dumps(state())
    group_action("make_unique", second)
    check(S, "make unique of an outdated instance keeps what it works with", state()[0] == json.loads(unique)[0] and not state()[2], str(state()))
    undo()
    check(S, "its undo makes it outdated again", json.dumps(state()) == unique, str(state()))
    step(S, "update interface of an entry instance", lambda: group_action("update_interface", second), state)
    check(S, "it shows the group as the other instance does", group_of(second)["entry"] == group_of(first)["entry"] and geometry_counts(second) == geometry_counts(first))


def convert_save_as(S, folder):
    fresh_graph()
    shelf = add_group(SMOKE_SHELF, "smoke_shelf", [{"name": "smoke_crate", "asset": SMOKE_CRATE}])["id"]
    path = folder / "saved_as.json"
    save = lambda target: {"action": "save_as", "path": str(target)}
    error = call_expect_error("geometry_graph_group", save(path))
    check(S, "save as outside a group is refused", error is not None and "no group is entered" in error and not path.exists(), str(error))
    enter(shelf)
    sub = add_node("subdivide")["id"]
    through = node_of_type("passthrough")
    out = node_of_type("group_output")
    disconnect(through, 0, out, 0)
    connect(through, 0, sub, 0)
    connect(sub, 0, out, 0)
    entry = level_status()[0]["entry"]
    depth = undo_depth()
    reply = call("geometry_graph_group", save(path))
    document = json.loads(path.read_text(encoding="utf-8"))
    level = level_status()[0]
    check(S, "save as writes the edits that are not saved, with the nested group", document["label"] == "Shelf" and len(document["groups"]) == 1
          and "subdivide" in [n["type"] for n in document["nodes"]] and reply["instances"] == [], str(document))
    check(S, "the entered instance stays what it is", level["entry"] == entry and level["unsaved_edits"] and undo_depth() == depth, str(level))
    error = call_expect_error("geometry_graph_group", save(folder / "missing" / "group.json"))
    check(S, "save as to a missing directory is refused", error is not None, str(error))
    leave()
    file_node = add_node("group")["id"]
    set_param(file_node, {"path": str(path)})
    check(S, "an instance of the written file is the group", geometry_counts(file_node) == geometry_counts(shelf), f"{geometry_counts(file_node)}, {geometry_counts(shelf)}")
    enter(shelf)
    set_param(node_of_type("subdivide"), {"iterations": 2})
    results = call("geometry_graph_group", save(path))["instances"]
    leave()
    check(S, "save as over a file reloads its instances", [r["node_id"] for r in results] == [file_node] and geometry_counts(file_node) == geometry_counts(shelf), str(results))
    enter(file_node)
    error = call_expect_error("geometry_graph_group", save(path))
    check(S, "save as over the entered file is refused", error is not None and "is the file of an entered group" in error, str(error))
    leave()


def convert_palette(S, folder):
    fresh_graph()
    check(S, "the palette of a new graph lists no group", group_palette() == {}, str(group_palette()))
    shelf = add_group(SMOKE_SHELF, "smoke_shelf", [{"name": "smoke_crate", "asset": SMOKE_CRATE}])["id"]
    check(S, "the palette lists the entries by label", group_palette() == {"smoke_shelf": "Shelf", "smoke_crate": "Crate"}, str(group_palette()))
    crate = add_node("smoke_crate")["id"]
    check(S, "a palette entry adds an instance", group_of(crate)["entry"] == "smoke_crate" and geometry_counts(crate) is not None)
    group_action("make_unique", crate)
    check(S, "make unique adds its entry", sorted(group_palette().values()) == ["Crate", "Crate 2", "Shelf"], str(group_palette()))
    enter(shelf)
    check(S, "a group is not offered inside itself", sorted(group_palette().values()) == ["Crate", "Crate 2"], str(group_palette()))
    error = call_expect_error("geometry_graph_add_node", {"type": "smoke_shelf"})
    check(S, "and refused there", error is not None, str(error))
    enter(node_of_type("smoke_crate"))
    check(S, "nor is one that contains the level", sorted(group_palette().values()) == ["Crate 2"], str(group_palette()))
    set_param(node_of_type("mesh_box"), {"subdivisions": [2, 2, 2]})
    leave()
    check(S, "an edited group is listed once", sorted(group_palette().values()) == ["Crate", "Crate 2"] and "smoke_crate" not in group_palette(), str(group_palette()))
    leave()
    path = folder / "palette.json"
    save_group_file(path, {**SMOKE_PAIR, "groups": [{"name": "smoke_ball", "asset": SMOKE_BALL}]})
    file_node = add_node("group")["id"]
    set_param(file_node, {"path": str(path)})
    enter(file_node)
    check(S, "a group file lists its own entries", list(group_palette().values()) == ["Ball"], str(group_palette()))
    leave()
    fresh_graph()
    check(S, "another graph has its own list", group_palette() == {}, str(group_palette()))
    # Two groups of one label.
    add_group(SMOKE_CRATE, "smoke_crate")
    add_group({**SMOKE_BALL, "label": "Crate"}, "smoke_other")
    labels = list(group_palette().values())
    check(S, "equal labels are told apart", len(labels) == 2 and len(set(labels)) == 2 and all(label.startswith("Crate (") for label in labels), str(labels))


def convert_value_drag(S):
    """The mouse in Node Properties: a drag of a value changes the scene before the release and is one undo entry."""
    scene = scene_name_of_test()
    title = "Node Properties"
    mutate("set_window_visibility", {"title": "Geometry Graph", "visible": True, "focus": True})
    mutate("set_window_visibility", {"title": title, "visible": True, "focus": True})
    material = call("get_scene_materials", {"scene_name": scene})["materials"][0]["name"]

    def items():
        return call("get_imgui_items", {"window": title, "limit": 2000})["items"]

    for is_inside in (False, True):
        where = "inside a group" if is_inside else "top level"
        fresh_graph()
        if not is_inside:
            values = add_group(SMOKE_VALUES, "smoke_values")["id"]
        else:
            values = add_group(group_asset("Case", [("smoke_values", {}), ("group_output", {"name": "body", "type": "geometry"})], [(0, 0, 1, 0)]), "smoke_case",
                               [{"name": "smoke_values", "asset": SMOKE_VALUES}])["id"]
        output = add_node("output")["id"]
        connect(values, 0, output, 0)
        carrier = f"Group Value Carrier {int(is_inside)}"
        bind_node(scene, carrier)
        if is_inside:
            enter(values)
            values = node_of_type("smoke_values")
        set_param(values, {"values": {"surface": material}})
        number = add_node("float")["id"]
        set_param(number, {"value": 0.75})
        connect(number, 0, values, 0)
        call("geometry_graph_select_nodes", {"node_ids": [values]})
        wait_frames(30)
        if not is_inside:
            screenshot(os.environ.get("ERHE_SMOKE_VALUES_IMAGE", "logs/smoke_values.png"))
        before = node_by_id(get_graph(), values)["parameters"].get("values")
        facets, depth = controlled_mesh_facets(scene, carrier), undo_depth()
        shown = items()
        field = next((i for i in shown if i.get("label") == "slices"), None)
        linked = [(i.get("value"), i["status"]["disabled"], i["status"]["inputable"]) for i in shown if i.get("label") == "radius"]
        check(S, f"{where}: a linked input has no field, but the value as a text", linked == [("0.750", True, False)], str(linked))
        if not check(S, f"{where}: the row of 'slices' is shown", field is not None, str([i.get("label") for i in shown])):
            continue
        x, y = field["center_x"], field["center_y"]
        call("mouse_drag", {"from": [x, y], "to": [x + 40, y], "frames": 20, "hold": True})
        get_graph()
        held = controlled_mesh_facets(scene, carrier)
        check(S, f"{where}: the scene follows during the drag", held > facets and undo_depth() == depth, f"{facets} -> {held}")
        call("mouse_release", {})
        get_graph()
        check(S, f"{where}: the drag is one undo entry", undo_depth() == depth + 1, str(undo_names()[-3:]))
        dragged = node_by_id(get_graph(), values)["parameters"]["values"]
        undo()
        get_graph()
        check(S, f"{where}: one undo takes it back", controlled_mesh_facets(scene, carrier) == facets and node_by_id(get_graph(), values)["parameters"].get("values") == before, f"{dragged}")
        redo()
        get_graph()
        check(S, f"{where}: and redo makes it again", controlled_mesh_facets(scene, carrier) == held, str(node_by_id(get_graph(), values)["parameters"]))


def convert_menu(S):
    """The mouse on the canvas: the context menu of a group node, the default of a group_input, and Save As... of a headless run."""
    title = "Geometry Graph"
    fresh_graph()
    node = add_group(SMOKE_CRATE, "smoke_crate")["id"]
    mutate("set_window_visibility", {"title": "Node Properties", "visible": False})
    mutate("set_window_visibility", {"title": title, "visible": True, "focus": True})
    wait_frames(30)

    def items(window=title):
        return call("get_imgui_items", {"window": window, "limit": 2000})["items"]

    def wait_until(condition):
        for _ in range(600):
            if condition():
                return True
            wait_frames(1)
        return False

    def open_menu():
        call("geometry_graph_set_view", {"zoom": 1.0})
        wait_frames(5)
        preview = next(i for i in items() if i.get("label") == "##preview_arcball")
        call("mouse_click", {"x": preview["x"] + 0.85 * preview["width"], "y": preview["y"] - 11, "button": "right"})
        wait_frames(5)

    open_menu()
    labels = {i.get("label") for i in call("get_imgui_items", {"limit": 4000})["items"]}
    check(S, "the context menu offers what applies", {"Enter Group", "Make Unique"} <= labels and not {"Embed", "Update Interface"} & labels, str(sorted(label for label in labels if label)))
    screenshot("logs/smoke_group_menu.png")
    call("imgui_click", {"label": "Make Unique"})
    check(S, "Make Unique of the menu", wait_until(lambda: group_of(node)["label"] == "Crate 2"), str(group_of(node)))
    # Back in the row above the canvas, and Leave Group of the canvas menu.
    enter(node)
    wait_frames(5)
    screenshot("logs/smoke_group_back.png")
    call("imgui_click", {"label": "< Back"})
    check(S, "Back leaves the group", wait_until(lambda: level_status() == []), str(level_status()))
    wait_frames(5)
    screenshot("logs/smoke_group_left.png")
    enter(node)
    open_menu()
    call("imgui_click", {"label": "Leave Group"})
    check(S, "Leave Group of the menu leaves the group", wait_until(lambda: level_status() == []), str(level_status()))
    call("geometry_graph_set_view", {"zoom": 1.0})
    wait_frames(5)
    # The create menu, on the free canvas left of the node.
    preview = next(i for i in items() if i.get("label") == "##preview_arcball")
    call("mouse_click", {"x": preview["x"] - 150, "y": preview["y"], "button": "right"})
    wait_frames(5)
    call("imgui_click", {"label": "Groups"})
    wait_frames(5)
    screenshot("logs/smoke_create_menu.png")
    call("imgui_click", {"label": "Crate 2"})
    check(S, "the create menu adds an instance of a group", wait_until(lambda: len(get_graph()["nodes"]) == 2)
          and group_of(get_graph()["nodes"][1]["id"])["label"] == "Crate 2", str(get_graph()["nodes"]))
    undo()
    open_menu()
    call("imgui_click", {"label": "Enter Group"})
    check(S, "Enter Group of the menu", wait_until(lambda: len(level_status()) == 1), str(level_status()))
    call("imgui_click", {"window": title, "label": "Save As..."})
    check(S, "a headless run tells that it has no file dialog", wait_until(lambda: any(i.get("label") == "Dismiss" for i in items())))
    screenshot("logs/smoke_save_as.png")
    call("imgui_click", {"window": title, "label": "Dismiss"})
    # The default of the interface node, dragged in Node Properties.
    power = node_of_type("group_input")
    mutate("set_window_visibility", {"title": "Node Properties", "visible": True, "focus": True})
    call("geometry_graph_select_nodes", {"node_ids": [power]})
    wait_frames(30)
    screenshot("logs/smoke_group_input.png")
    fields = [i for i in items("Node Properties") if i["status"]["inputable"]]
    shown = [(i.get("label"), i["y"]) for i in fields]
    field = sorted((i for i in fields if i.get("label", "").startswith("Parameters")), key=lambda i: i["y"])[2]  # below the name and the order
    depth, before = undo_depth(), node_by_id(get_graph(), power)["parameters"]["default"]
    call("mouse_drag", {"from": [field["center_x"], field["center_y"]], "to": [field["center_x"] + 40, field["center_y"]], "frames": 10})
    get_graph()
    after = node_by_id(get_graph(), power)["parameters"]["default"]
    check(S, "a drag of the default is one undo entry", after != before and undo_depth() == depth + 1, f"{before} -> {after}, {shown}")
    undo()
    check(S, "and one undo takes it back", node_by_id(get_graph(), power)["parameters"]["default"] == before)
    redo()
    leave()
    check(S, "the instance has the new default", group_of(node)["interface"]["inputs"][0]["default"] == after, str(group_of(node)["interface"]))


# ---- groups: Group Selected and Ungroup

def graph_shape():
    """The shown graph without its ids: each node with where it is, and the links of each input pin in the order the pin has them."""
    graph = get_graph()
    key = {node["id"]: json.dumps([node["type"], node["name"], node["parameters"], node.get("position"), node.get("group", {}).get("label")], sort_keys=True)
           for node in graph["nodes"]}
    sinks = {}
    for entry in graph["links"]:
        sinks.setdefault(f"{key[entry['sink_node_id']]} {entry['sink_slot']}", []).append(
            [key[entry["source_node_id"]], entry["source_slot"], entry.get("mid_points"), entry.get("curve")])
    return {"nodes": sorted(key.values()), "links": sinks}


def output_mesh(scene, carrier, evaluated=True):
    """Every vertex and facet of the mesh a node has from the graph, in order; evaluated: once the graph is, whose payloads the
    question brings back."""
    if evaluated:
        get_graph()
    children = [child for child in node_details(scene, carrier).get("children", []) if not child.endswith(" Ghost Mesh")]
    for name in [carrier] + children:
        try:
            info = call("get_mesh_geometry_info", {"scene_name": scene, "node_name": name})
        except RuntimeError:
            continue
        counts = info.get("counts", info)
        mesh = {}
        for domain, count in (("vertex", counts["vertices"]), ("facet", counts["facets"])):
            mesh[domain] = [call("get_mesh_attribute_values", {"scene_name": scene, "node_name": name, "domain": domain, "indices": list(range(first, min(first + 4096, count)))})
                            for first in range(0, count, 4096)]
        return mesh
    return None


def place(node_id, x, y):
    mutate("geometry_graph_set_node_layout", {"node_id": node_id, "position": [x, y]})


def group_selected(node_ids, label=None):
    return call("geometry_graph_group_selected", {"node_ids": node_ids} if label is None else {"node_ids": node_ids, "label": label})


def ungroup(node_id):
    return call("geometry_graph_ungroup", {"node_id": node_id})["node_ids"]


def group_with_label(label):
    return next(node["id"] for node in get_graph()["nodes"] if node.get("group", {}).get("label") == label)


def pin_names(node):
    return [pin["name"] for pin in node["inputs"]], [pin["name"] for pin in node["outputs"]]


def wait_layout():
    """Until the automatic layout that the edits asked for is applied and framed; the window must be drawn."""
    for _ in range(900):
        if not get_graph()["layout_pending"]:
            return True
        wait_frames(1)
    return False


def grouping_level(is_inside):
    """A level with a selection that has every kind of boundary: returns the nodes by name, placed on the canvas."""
    fresh_graph()
    scene = scene_name_of_test()
    carrier = f"Grouping Carrier {_current_graph_name}"
    room = None
    if is_inside:
        room = add_group(group_asset("Room", [("mesh_box", {}), ("group_output", {"name": "room", "type": "geometry"})], [(0, 0, 1, 0)]), "smoke_room")["id"]
        output = add_node("output")["id"]
        connect(room, 0, output, 0)
        bind_node(scene, carrier)
        enter(room)
        sink = node_of_type("group_output")
        mutate("geometry_graph_remove_node", {"node_id": node_of_type("mesh_box")})
    else:
        mutate("set_window_visibility", {"title": "Geometry Graph", "visible": True, "focus": True})
        sink = add_node("output")["id"]
    n = {"sink": sink, "room": room}
    for name, type_name in (("number", "float"), ("slices", "integer"), ("box", "mesh_box"), ("torus", "mesh_torus"), ("sphere", "mesh_sphere"),
                            ("sphere2", "mesh_sphere"), ("inner", "join"), ("fine", "subdivide"), ("outer", "join")):
        n[name] = add_node(type_name)["id"]
    n["crate"] = add_group(SMOKE_CRATE, "smoke_crate")["id"]
    set_param(n["number"], {"value": 0.75})
    set_param(n["slices"], {"value": 7})
    # Small meshes: every vertex is read after each step.
    set_param(n["torus"], {"major_steps": 5, "minor_steps": 3})
    set_param(n["box"], {"subdivisions": [0, 0, 0]})
    set_param(n["sphere"], {"stacks": 5})
    set_param(n["sphere2"], {"slices": 5, "stacks": 4})
    set_param(n["fine"], {"iterations": 1})
    set_input(n["crate"], "power", "2.5")
    for link_ in (("number", "sphere", 0), ("slices", "sphere", 1), ("number", "sphere2", 0),
                  ("sphere2", "inner", 0), ("box", "inner", 0), ("crate", "inner", 0), ("inner", "fine", 0),
                  ("torus", "outer", 0), ("fine", "outer", 0), ("box", "outer", 0), ("sphere", "outer", 0), ("outer", "sink", 0)):
        connect(n[link_[0]], 0, n[link_[1]], link_[2])
    if not is_inside:
        bind_node(scene, carrier)
    n["placed"] = wait_layout()
    for name, x, y in (("number", 0, 0), ("slices", 0, 300), ("box", 0, 600), ("torus", 0, 1100), ("sphere", 500, 0), ("sphere2", 500, 450),
                       ("crate", 500, 950), ("inner", 950, 450), ("fine", 1300, 500), ("outer", 1800, 300), ("sink", 2200, 300)):
        place(n[name], x, y)
    mutate("geometry_graph_set_link_mid_points", {"source_node_id": n["box"], "sink_node_id": n["inner"], "mid_points": [[450, 900], [800, 800]]})
    mutate("geometry_graph_set_link_mid_points", {"source_node_id": n["sphere2"], "sink_node_id": n["inner"], "mid_points": [[850, 480]]})
    mutate("geometry_graph_set_link_curve", {"source_node_id": n["fine"], "sink_node_id": n["outer"], "tension": 0.5})
    mutate("geometry_graph_set_link_mid_points", {"source_node_id": n["box"], "sink_node_id": n["outer"], "mid_points": [[1500, 1200]]})
    wait_frames(3)
    n["selection"] = [n[name] for name in ("fine", "crate", "sphere", "inner", "sphere2")]
    n["carrier"] = carrier
    return n


def section_group_ungroup():
    """Group Selected and Ungroup: the output mesh and the graph through each action, undo and redo, at top level and in
    an entered group; refusals, values and constants, nested and open groups, and the keys."""
    S = "group-ungroup"
    kept = scene_names()
    try:
        for is_inside in (False, True):
            ungroup_round_trip(S, "inside a group" if is_inside else "top level", is_inside)
        ungroup_values(S)
        ungroup_refusals(S)
        ungroup_interface_nodes(S)
        with tempfile.TemporaryDirectory(prefix="erhe_ungroup_") as temporary_dir:
            ungroup_file(S, pathlib.Path(temporary_dir))
            ungroup_link_order(S, pathlib.Path(temporary_dir))
            ungroup_held_values(S, pathlib.Path(temporary_dir))
        ungroup_paste_routing(S)
        ungroup_defaults(S)
        ungroup_open_group(S)
        ungroup_keys(S)
    finally:
        close_scenes_except(kept)


def ungroup_round_trip(S, where, is_inside):
    scene = scene_name_of_test()
    n = grouping_level(is_inside)
    check(S, f"{where}: the layout of the scripted graph is over", n["placed"])
    mesh = output_mesh(scene, n["carrier"])
    before, depth = graph_shape(), undo_depth()
    check(S, f"{where}: the graph has a mesh", mesh is not None and mesh["vertex"])
    same_mesh = lambda: output_mesh(scene, n["carrier"]) == mesh

    instance = group_selected(n["selection"])
    wait_frames(3)  # the canvas draws the new node
    grouped = graph_shape()
    check(S, f"{where}: Group Selected is one undo entry and keeps the mesh", undo_depth() == depth + 1 and same_mesh(), str(undo_names()[-2:]))
    check(S, f"{where}: the pins of the group", pin_names(instance) == (["radius", "slices", "in"], ["geometry", "out"]), str(pin_names(instance)))
    check(S, f"{where}: its label and place", instance["group"]["label"] == "Group" and instance["position"] == [900, 475] and instance["left_out"] == [], str(instance))
    links = [entry for entry in get_graph()["links"] if entry["sink_node_id"] == n["outer"]]
    check(S, f"{where}: the outer join has its links in the old order",
          [(entry["source_node_id"], entry["source_slot"]) for entry in links] == [(n["torus"], 0), (instance["id"], 1), (n["box"], 0), (instance["id"], 0)], str(links))
    undo()
    check(S, f"{where}: undo of Group Selected", graph_shape() == before and same_mesh(), first_difference(graph_shape(), before))
    redo()
    check(S, f"{where}: redo of Group Selected", graph_shape() == grouped and same_mesh(), first_difference(graph_shape(), grouped))

    enter(group_with_label("Group"))
    wait_frames(3)
    inner = get_graph()
    interface = sorted((node["position"][0], node["parameters"]["order"], node["parameters"]["name"]) for node in inner["nodes"] if node["type"] in ("group_input", "group_output"))
    check(S, f"{where}: the nodes are in the group with their parameters",
          sorted(node["type"] for node in inner["nodes"] if node["type"] not in ("group_input", "group_output")) == ["join", "mesh_sphere", "mesh_sphere", "smoke_crate", "subdivide"]
          and next(node for node in inner["nodes"] if node["type"] == "smoke_crate")["parameters"]["values"] == {"power": 2.5}
          and [entry[2] for entry in interface] == ["radius", "slices", "in", "geometry", "out"] and interface[0][0] < 500 and interface[-1][0] > 1300, str(interface))
    leave()

    added = ungroup(group_with_label("Group"))
    wait_frames(3)
    check(S, f"{where}: Ungroup gives the first graph with new nodes", graph_shape() == before and same_mesh() and undo_depth() == depth + 2 and len(added) == 5,
          first_difference(graph_shape(), before))
    undo()
    check(S, f"{where}: undo of Ungroup", graph_shape() == grouped and same_mesh(), first_difference(graph_shape(), grouped))
    redo()
    check(S, f"{where}: redo of Ungroup", graph_shape() == before and same_mesh(), first_difference(graph_shape(), before))
    undo()
    if is_inside:
        leave()
        check(S, f"{where}: the leave keeps the mesh and the steps", same_mesh() and undo_depth() == depth + 1)
        undo()
        check(S, f"{where}: undo of Group Selected after the leave", same_mesh())
        enter(n["room"])
        check(S, f"{where}: the group is as it was", graph_shape() == before, first_difference(graph_shape(), before))
        leave()
        redo(2)
        check(S, f"{where}: redo of both after the leave", same_mesh())
        enter(n["room"])
        check(S, f"{where}: the group is ungrouped", graph_shape() == before, first_difference(graph_shape(), before))
        undo()
        check(S, f"{where}: undo of Ungroup in the group entered again", graph_shape() == grouped and same_mesh(), first_difference(graph_shape(), grouped))
        node = add_node("mesh_box")["id"]
        nested = group_selected([node, group_with_label("Group")], "Wing")
        check(S, f"{where}: a group in a new group", nested["group"]["label"] == "Wing" and same_mesh(), str(nested["group"]))
        undo(2)
        leave()
        check(S, f"{where}: and undone", same_mesh())
    else:
        # A second instance, and labels.
        first = group_with_label("Group")
        twin = add_node(node_by_id(get_graph(), first)["type"])["id"]
        twin_counts = geometry_counts(twin)
        second = group_selected([n["torus"]])
        third  = group_selected([n["slices"]], "Group")
        check(S, f"{where}: a label is free in the graph", [second["group"]["label"], third["group"]["label"]] == ["Group 2", "Group 3"], f"{second['group']}, {third['group']}")
        nested = group_selected([first, second["id"]], "Wing")
        check(S, f"{where}: groups in the selection nest", nested["group"]["label"] == "Wing" and same_mesh(), str(nested["group"]))
        ungroup(nested["id"])
        labels = sorted(node["group"]["label"] for node in get_graph()["nodes"] if node.get("group"))
        check(S, f"{where}: Ungroup keeps them instances", labels == ["Group", "Group", "Group 2", "Group 3"] and same_mesh(), str(labels))
        ungroup(group_with_label("Group 2"))
        ungroup(next(node["id"] for node in get_graph()["nodes"] if node.get("group", {}).get("label") == "Group" and node["id"] != twin))
        check(S, f"{where}: Ungroup leaves another instance alone", geometry_counts(twin) == twin_counts and same_mesh(), str(node_by_id(get_graph(), twin)))


# A nested instance and a sphere fed by one input, a value that no pin takes but an output, and an unused one.
SMOKE_FEEDS = group_asset("Feeds", [
    ("group_input",  {"name": "slices",  "type": "int",      "order": 0, "default": 9}),
    ("group_input",  {"name": "radius",  "type": "float",    "order": 1, "default": 0.5}),
    ("group_input",  {"name": "surface", "type": "material", "order": 2, "default": ""}),
    ("group_input",  {"name": "offset",  "type": "vec3",     "order": 3, "default": [1.0, 2.0, 3.0]}),
    ("smoke_ball",   {"values": {"radius": 0.25}}),
    ("mesh_sphere",  {"stacks": 6}),
    ("join",         {}),
    ("group_output", {"name": "body",    "type": "geometry", "order": 0}),
    ("group_output", {"name": "count",   "type": "int",      "order": 1}),
    ("group_output", {"name": "surface", "type": "material", "order": 2}),
], [(0, 0, 4, 1), (0, 0, 5, 1), (1, 0, 5, 0), (4, 0, 6, 0), (5, 0, 6, 0), (6, 0, 7, 0), (0, 0, 8, 0), (2, 0, 9, 0)])


def ungroup_values(S):
    scene = scene_name_of_test()
    fresh_graph()
    feeds = add_group(SMOKE_FEEDS, "smoke_feeds", [{"name": "smoke_ball", "asset": SMOKE_BALL}])["id"]
    other = add_node("smoke_feeds")["id"]
    sphere = add_node("mesh_sphere")["id"]
    output = add_node("output")["id"]
    join = add_node("join")["id"]
    set_param(sphere, {"stacks": 6})
    set_input(feeds, "slices", "11")
    connect(feeds, 1, sphere, 1)
    connect(feeds, 0, join, 0)
    connect(sphere, 0, join, 0)
    connect(join, 0, output, 0)
    carrier = "Ungroup Values Carrier"
    bind_node(scene, carrier)
    mesh, before, other_counts, depth = output_mesh(scene, carrier), graph_shape(), geometry_counts(other), undo_depth()
    added = ungroup(feeds)
    graph = get_graph()
    nodes = [node_by_id(graph, node_id) for node_id in added]
    constants = sorted((node["type"], node["parameters"]["value"]) for node in nodes if node["type"] in ("float", "integer", "vector", "material"))
    ball = next(node for node in nodes if node["type"] == "smoke_ball")
    count = next(node["id"] for node in nodes if node["type"] == "integer")
    check(S, "each value has one constant, and the unused and empty ones none", constants == [("float", 0.5), ("integer", 11)], str(constants))
    check(S, "a nested instance takes it as its value", ball["parameters"]["values"] == {"radius": 0.25, "slices": 11}, str(ball["parameters"]))
    check(S, "the constant feeds the sphere in the group and the one behind the output",
          sorted((entry["sink_node_id"], entry["sink_slot"]) for entry in graph["links"] if entry["source_node_id"] == count)
          == sorted([(sphere, 1), (next(node["id"] for node in nodes if node["type"] == "mesh_sphere"), 1)]), str(graph["links"]))
    check(S, "the values give the same mesh", output_mesh(scene, carrier) == mesh)
    check(S, "the other instance is as it was", geometry_counts(other) == other_counts and undo_depth() == depth + 1)
    undo()
    check(S, "undo gives the instance its values back", graph_shape() == before and output_mesh(scene, carrier) == mesh, first_difference(graph_shape(), before))

    # A linked input wired straight to an output, and a material value.
    number = add_node("integer")["id"]
    set_param(number, {"value": 6})
    connect(number, 0, feeds, 0)
    material = call("get_scene_materials", {"scene_name": scene})["materials"][0]["name"]
    set_input(feeds, "surface", material)
    user = add_group(SMOKE_VALUES, "smoke_values")["id"]
    connect(feeds, 2, user, 5)
    mesh = output_mesh(scene, carrier)
    added = ungroup(feeds)
    graph = get_graph()
    constants = sorted((node["type"], node["parameters"].get("material")) for node in graph["nodes"] if node["id"] in added and node["type"] in ("float", "integer", "material"))
    check(S, "a linked input passes its source on", constants == [("float", None), ("material", material)] and [number, 0, sphere, 1] in
          [[e["source_node_id"], e["source_slot"], e["sink_node_id"], e["sink_slot"]] for e in graph["links"]] and output_mesh(scene, carrier) == mesh, f"{constants}, {graph['links']}")
    source = next(entry["source_node_id"] for entry in graph["links"] if (entry["sink_node_id"], entry["sink_slot"]) == (user, 5))
    check(S, "and the material comes from its constant", node_by_id(graph, source)["type"] == "material", str(node_by_id(graph, source)))


SMOKE_FLAG = group_asset("Flag", [
    ("group_input",  {"name": "flag", "type": "bool", "order": 0, "default": True}),
    ("group_output", {"name": "flag", "type": "bool", "order": 0}),
], [(0, 0, 1, 0)])

SMOKE_TINT = group_asset("Tint", [
    ("group_input",  {"name": "tint", "type": "vec4", "order": 0, "default": [1.0, 0.5, 0.25, 1.0]}),
    ("group_output", {"name": "tint", "type": "vec4", "order": 0}),
], [(0, 0, 1, 0)])


def ungroup_refusals(S):
    fresh_graph()
    first = add_node("mesh_box")["id"]
    middle = add_node("subdivide")["id"]
    last = add_node("join")["id"]
    output = add_node("output")["id"]
    failed = add_node("group")["id"]
    flag = add_group(SMOKE_FLAG, "smoke_flag")["id"]
    tint = add_group(SMOKE_TINT, "smoke_tint")["id"]
    values = add_group(SMOKE_VALUES, "smoke_values")["id"]
    connect(first, 0, middle, 0)
    connect(first, 0, last, 0)
    connect(middle, 0, last, 0)
    connect(last, 0, output, 0)
    connect(flag, 0, values, 2)
    connect(tint, 0, values, 4)
    wait_layout()
    before, depth = graph_shape(), undo_depth()

    def refused(name, tool, args, *texts):
        error = call_expect_error(tool, args)
        check(S, f"refused: {name}", error is not None and all(text in error for text in texts) and undo_depth() == depth and graph_shape() == before,
              f"{error}, {undo_depth() - depth}, {first_difference(graph_shape(), before)}")

    refused("a node between two selected ones", "geometry_graph_group_selected", {"node_ids": [first, last]}, f"(id {middle})", "between")
    refused("an output node", "geometry_graph_group_selected", {"node_ids": [last, output]}, f"(id {output})", "output")
    refused("a failed group in the selection", "geometry_graph_group_selected", {"node_ids": [first, failed]}, f"(id {failed})")
    refused("an empty selection", "geometry_graph_group_selected", {"node_ids": []}, "no node is selected")
    refused("an unknown node", "geometry_graph_group_selected", {"node_ids": [first, 999999999]}, "999999999")
    refused("Ungroup of another node", "geometry_graph_ungroup", {"node_id": first}, "no group node")
    refused("Ungroup of a failed group", "geometry_graph_ungroup", {"node_id": failed})
    refused("a value no constant node holds", "geometry_graph_ungroup", {"node_id": tint}, "vec4", "'tint'")

    added = ungroup(flag)
    graph = get_graph()
    constant = node_by_id(graph, added[0])
    check(S, "a bool value goes to a bool node", len(added) == 1 and constant["type"] == "bool" and constant["parameters"] == {"value": True} and
          [added[0], 0, values, 2] in [[e["source_node_id"], e["source_slot"], e["sink_node_id"], e["sink_slot"]] for e in graph["links"]], str(constant))
    undo()
    check(S, "undo of it", graph_shape() == before, first_difference(graph_shape(), before))


def ungroup_interface_nodes(S):
    fresh_graph()
    ball = add_group(SMOKE_BALL, "smoke_ball")["id"]
    counts = [geometry_counts(ball, 0), geometry_counts(ball, 1)]
    enter(ball)
    graph = get_graph()
    interface = sorted(node["id"] for node in graph["nodes"] if node["type"] in ("group_input", "group_output"))
    error = call_expect_error("geometry_graph_group_selected", {"node_ids": interface})
    check(S, "pins of the entered group alone make no group", error is not None and "stay in it" in error, str(error))
    instance = group_selected([node["id"] for node in graph["nodes"]], "Core")
    check(S, "they stay outside the new group", sorted(instance["left_out"]) == interface and len(get_graph()["nodes"]) == len(interface) + 1
          and pin_names(instance) == (["radius", "slices"], ["geometry", "out"]), f"{instance['left_out']}, {pin_names(instance)}")
    error = call_expect_error("geometry_graph_add_node", {"type": "smoke_ball"})
    check(S, "the new group is inside the entered one", error is not None and "itself" in error, str(error))
    leave()
    check(S, "the instance gives the same", [geometry_counts(ball, 0), geometry_counts(ball, 1)] == counts, str(counts))
    undo()
    check(S, "also after the undo", [geometry_counts(ball, 0), geometry_counts(ball, 1)] == counts and [node["type"] for node in get_graph()["nodes"]] == ["smoke_ball"])


def ungroup_file(S, folder):
    scene = scene_name_of_test()
    path = folder / "pair.json"
    save_group_file(path, {**SMOKE_PAIR, "groups": [{"name": "smoke_ball", "asset": SMOKE_BALL}]})
    text = path.read_bytes()
    fresh_graph()
    add_group(SMOKE_BALL_EDITED, "smoke_ball")  # another group of the name the file uses
    node = add_node("group")["id"]
    set_param(node, {"path": str(path)})
    output = add_node("output")["id"]
    connect(node, 0, output, 0)
    carrier = "Ungroup File Carrier"
    bind_node(scene, carrier)
    mesh, before = output_mesh(scene, carrier), graph_shape()
    wing = group_selected([node], "Wing")
    check(S, "an instance of a file goes into a group", output_mesh(scene, carrier) == mesh and pin_names(wing) == ([], ["mesh"]), str(pin_names(wing)))
    undo()
    added = ungroup(node)
    graph = get_graph()
    balls = [node_by_id(graph, node_id) for node_id in added if node_by_id(graph, node_id).get("group")]
    check(S, "Ungroup of a file instance", output_mesh(scene, carrier) == mesh and path.read_bytes() == text, str(graph["nodes"]))
    check(S, "the groups of the file join the graph under content names", len(balls) == 2 and all(ball["type"].startswith("geometry_group_") for ball in balls), str(balls))
    check(S, "a nested value goes to the group that takes it", sorted(ball["parameters"]["values"].get("slices") for ball in balls) == [5, 12], str(balls))
    undo()
    check(S, "undo gives the file instance back", graph_shape() == before and output_mesh(scene, carrier) == mesh, first_difference(graph_shape(), before))


def order_of(sink, slot=0):
    """The sources of an input pin, in the order the pin has them."""
    return [link_["source_node_id"] for link_ in get_graph()["links"] if (link_["sink_node_id"], link_["sink_slot"]) == (sink, slot)]


SMOKE_STACK = group_asset("Stack", [("mesh_box", {}), ("mesh_sphere", {"slices": 5, "stacks": 4}), ("join", {}), ("group_output", {"name": "body", "type": "geometry"})],
                          [(0, 0, 2, 0), (1, 0, 2, 0), (2, 0, 3, 0)])


def ungroup_link_order(S, folder):
    """The order of the links on a pin that takes several decides the order of the vertices."""
    scene = scene_name_of_test()
    path = folder / "stack.json"
    save_group_file(path, SMOKE_STACK)
    for where in ("an entry", "a file"):
        fresh_graph()
        if where == "an entry":
            first, second = add_group(SMOKE_STACK, "smoke_stack")["id"], add_node("smoke_stack")["id"]
        else:
            first, second = add_node("group")["id"], add_node("group")["id"]
            for node_id in (first, second):
                set_param(node_id, {"path": str(path)})
        connect(second, 0, add_node("output")["id"], 0)
        carrier = f"Order Carrier {_current_graph_name}"
        bind_node(scene, carrier)
        old = output_mesh(scene, carrier)
        enter(first)
        box, join = node_of_type("mesh_box"), node_of_type("join")
        disconnect(box, 0, join, 0)
        connect(box, 0, join, 0)
        leave()
        new = output_mesh(scene, carrier)
        check(S, f"link order in {where}: a leave saves an order that changed alone", new != old)
        undo(2)
        check(S, f"link order in {where}: undo", output_mesh(scene, carrier) == old)
        redo(2)
        check(S, f"link order in {where}: redo", new != old and output_mesh(scene, carrier) == new)
        undo(2)
    # At top level, by the undo of a removed link, a removed node and both.
    fresh_graph()
    a, b, c = add_node("mesh_box")["id"], add_node("mesh_sphere")["id"], add_node("mesh_torus")["id"]
    set_param(b, {"slices": 6, "stacks": 4})
    set_param(c, {"major_steps": 5, "minor_steps": 3})
    pair = add_group(SMOKE_PAIR_OUT, "smoke_pair_out")["id"]
    join = add_node("join")["id"]
    for source, slot in ((pair, 1), (a, 0), (pair, 0), (b, 0), (c, 0)):
        connect(source, slot, join, 0)
    connect(join, 0, add_node("output")["id"], 0)
    carrier = "Order Carrier Top"
    bind_node(scene, carrier)
    old, order = output_mesh(scene, carrier), order_of(join)
    disconnect(a, 0, join, 0)
    undo()
    check(S, "link order: undo of a removed link", output_mesh(scene, carrier) == old and order_of(join) == order, f"{order_of(join)}, {order}")
    for name, node_id in (("source", a), ("source with two links on the pin", pair), ("sink", join)):
        mutate("geometry_graph_remove_node", {"node_id": node_id})
        undo()
        check(S, f"link order: undo of a removed {name}", output_mesh(scene, carrier) == old and order_of(join) == order, f"{order_of(join)}, {order}")
        redo()
        undo()
        check(S, f"link order: undo of its redo, {name}", output_mesh(scene, carrier) == old and order_of(join) == order, f"{order_of(join)}, {order}")


SMOKE_PAIR_OUT = group_asset("Pair Out", [("mesh_box", {"subdivisions": [2, 1, 1]}), ("mesh_sphere", {"slices": 5, "stacks": 3}), ("group_output", {"name": "a", "order": 0}), ("group_output", {"name": "b", "order": 1})],
                             [(0, 0, 2, 0), (1, 0, 3, 0)])


def ungroup_held_values(S, folder):
    """The value of an input comes back with the input."""
    path = folder / "ball.json"
    save_group_file(path, SMOKE_BALL)
    for where in ("an entry", "a file"):
        fresh_graph()
        if where == "an entry":
            first, second = add_group(SMOKE_BALL, "smoke_ball")["id"], add_node("smoke_ball")["id"]
        else:
            first, second = add_node("group")["id"], add_node("group")["id"]
            for node_id in (first, second):
                set_param(node_id, {"path": str(path)})
        set_input(first, "slices", "11")
        set_input(second, "slices", "13")
        values = lambda: [node_by_id(get_graph(), node_id)["parameters"]["values"] for node_id in (first, second)]
        old, counts = values(), [geometry_counts(first), geometry_counts(second)]
        enter(first)
        slices = next(node["id"] for node in get_graph()["nodes"] if node["type"] == "group_input" and node["parameters"]["name"] == "slices")
        mutate("geometry_graph_remove_node", {"node_id": slices})
        leave()
        check(S, f"values of {where}: the input went with its value", all("slices" not in v for v in values()), str(values()))
        undo()
        check(S, f"values of {where}: undo gives both back", values() == old and [geometry_counts(first), geometry_counts(second)] == counts, f"{values()}, {old}")
        redo()
        undo()
        check(S, f"values of {where}: also after a redo", values() == old, f"{values()}, {old}")
        undo(2)
        check(S, f"values of {where}: their own steps take them back", all("slices" not in v for v in values()), str(values()))
        redo(3)
        undo()
        check(S, f"values of {where}: and make them again", values() == old, f"{values()}, {old}")


def ungroup_paste_routing(S):
    """The wires of a paste in an entered group belong to the paste."""
    fresh_graph()
    enter(add_group(SMOKE_CRATE, "smoke_crate")["id"])
    box = add_node("mesh_box")["id"]
    fine = add_node("subdivide")["id"]
    connect(box, 0, fine, 0)
    check(S, "paste in a group: the layout is over", wait_layout())
    place(box, 0, 1000)
    place(fine, 400, 1000)
    mutate("geometry_graph_set_link_mid_points", {"source_node_id": box, "sink_node_id": fine, "mid_points": [[210, 1330]]})
    mutate("geometry_graph_set_link_curve", {"source_node_id": box, "sink_node_id": fine, "tension": 0.5})
    wait_frames(3)  # a copy reads the canvas
    call("geometry_graph_clipboard", {"action": "copy", "node_ids": [box, fine]})
    pasted = call("geometry_graph_clipboard", {"action": "paste", "position": [100, 2000]})["node_ids"]

    def wires():
        graph = get_graph()
        return sorted([node_by_id(graph, e["source_node_id"])["position"], e.get("mid_points"), e.get("curve")] for e in graph["links"]
                      if node_by_id(graph, e["sink_node_id"])["type"] == "subdivide")

    expected = [[[0, 1000], [[210, 1330]], [0.5, 0.0, 0.0]], [[100, 2000], [[310, 2330]], [0.5, 0.0, 0.0]]]
    check(S, "paste in a group: the wire", wires() == expected, str(wires()))
    set_param(pasted[0], {"power": 2.0})
    undo()
    check(S, "paste in a group: undo of a later edit keeps the wire", wires() == expected, str(wires()))
    undo()
    redo()
    check(S, "paste in a group: redo of the paste keeps the wire", wires() == expected, str(wires()))
    leave()


def ungroup_defaults(S):
    """The inputs of a new group default to what the grouped nodes had."""
    scene = scene_name_of_test()
    fresh_graph()
    number, slices, sphere, output = add_node("float")["id"], add_node("integer")["id"], add_node("mesh_sphere")["id"], add_node("output")["id"]
    set_param(number, {"value": 0.75})
    set_param(slices, {"value": 7})
    set_param(sphere, {"stacks": 6})
    connect(number, 0, sphere, 0)
    connect(slices, 0, sphere, 1)
    connect(sphere, 0, output, 0)
    carrier = "Default Carrier"
    bind_node(scene, carrier)
    mesh = output_mesh(scene, carrier)
    instance = group_selected([sphere])
    check(S, "defaults: the instance gives the same mesh", output_mesh(scene, carrier) == mesh)
    twin = add_node(instance["type"])["id"]
    disconnect(instance["id"], 0, output, 0)
    connect(twin, 0, output, 0)
    check(S, "defaults: an unlinked instance gives the same mesh", output_mesh(scene, carrier) == mesh)
    # A material keeps its name, a vector its parts.
    material = call("get_scene_materials", {"scene_name": scene})["materials"][0]["name"]
    surface, vector, user = add_node("material")["id"], add_node("vector")["id"], add_group(SMOKE_VALUES, "smoke_values")["id"]
    set_param(surface, {"material": material})
    set_param(vector, {"value": [1.0, 2.0, 3.0]})
    names = pin_names(node_by_id(get_graph(), user))[0]
    slots = [next(pin["slot"] for pin in node_by_id(get_graph(), user)["inputs"] if pin["key"] == key) for key in
             (get_pin_key(surface), get_pin_key(vector))]
    connect(surface, 0, user, slots[0])
    connect(vector, 0, user, slots[1])
    get_graph()
    enter(group_selected([user])["id"])
    defaults = {node["parameters"]["type"]: node["parameters"]["default"] for node in get_graph()["nodes"] if node["type"] == "group_input"}
    leave()
    check(S, "defaults: a material and a vector", defaults == {"material": material, "vec3": [1.0, 2.0, 3.0]}, f"{defaults}, {names}")


def get_pin_key(node_id):
    return node_by_id(get_graph(), node_id)["outputs"][0]["key"]


def ungroup_open_group(S):
    """A group that holds unsaved edits while the window shows the level around it."""
    scene = scene_name_of_test()
    fresh_graph()
    graph_name = _current_graph_name
    crate = add_group(SMOKE_CRATE, "smoke_crate")["id"]
    other = add_node("smoke_crate")["id"]
    output = add_node("output")["id"]
    connect(crate, 0, output, 0)
    carrier = "Ungroup Open Carrier"
    bind_node(scene, carrier)
    old_counts = geometry_counts(crate)
    enter(crate)
    set_param(node_of_type("mesh_box"), {"subdivisions": [3, 3, 3]})
    set_param(add_node("group_output")["id"], {"name": "body"})
    # Two outputs of one name: the window turns to another graph, and the group stays open with its edits.
    mutate("create_graph_mesh", {"name": f"{graph_name} Other", "scene_name": scene})
    mutate("set_geometry_graph_target", {"graph_mesh": graph_name, "scene_name": scene})
    is_unsaved = lambda node_id: node_by_id(get_graph(), node_id)["group"]["unsaved_edits"]
    depth = undo_depth()
    error = call_expect_error("geometry_graph_ungroup", {"node_id": crate})
    check(S, "Ungroup of a group with unsaved edits is refused", error is not None and "not saved" in error and is_unsaved(crate) and undo_depth() == depth, str(error))
    before = graph_shape()
    error = call_expect_error("geometry_graph_group_selected", {"node_ids": [crate, other]})
    check(S, "so is Group Selected", error is not None and "not saved" in error and f"(id {crate})" in error and is_unsaved(crate) and undo_depth() == depth and graph_shape() == before, str(error))
    undo(2)  # the other graph, and the name of the second output, which is "out" again
    enter(crate)
    leave()
    new_counts, mesh = geometry_counts(crate), output_mesh(scene, carrier)
    check(S, "a leave saves them", not is_unsaved(crate) and new_counts != old_counts and geometry_counts(other) == new_counts, f"{new_counts}, {geometry_counts(other)}")
    wing = group_selected([crate], "Wing")
    check(S, "Group Selected takes the group then", output_mesh(scene, carrier) == mesh)
    enter(wing["id"])
    check(S, "the new group holds the edited group", geometry_counts(next(node["id"] for node in get_graph()["nodes"] if node.get("group"))) == new_counts)
    leave()
    undo()
    check(S, "its undo keeps the edits", geometry_counts(crate) == new_counts and output_mesh(scene, carrier) == mesh)


def ungroup_keys(S):
    title = "Geometry Graph"
    fresh_graph()
    mutate("set_window_visibility", {"title": title, "visible": True, "focus": True})
    box = add_node("mesh_box")["id"]
    fine = add_node("subdivide")["id"]
    output = add_node("output")["id"]
    connect(box, 0, fine, 0)
    connect(fine, 0, output, 0)
    wait_layout()
    shape = graph_shape()

    def items(text=""):
        return call("get_imgui_items", {"window": title, "limit": 2000, "label_contains": text})["items"]

    def wait_until(condition):
        for _ in range(600):
            if condition():
                return True
            wait_frames(1)
        return False

    def groups():
        return [node["id"] for node in get_graph()["nodes"] if node.get("group")]

    def click_node(index, button):
        """On the free row above the preview; previews and nodes have the same order in x."""
        # In a small window the floating Node Properties covers the nodes.
        mutate("set_window_visibility", {"title": "Node Properties", "visible": False})
        call("geometry_graph_set_view", {"zoom": 1.0})
        wait_frames(10)
        preview = sorted((i for i in items() if i.get("label") == "##preview_arcball"), key=lambda i: i["x"])[index]
        call("mouse_click", {"x": preview["x"] + 0.85 * preview["width"], "y": preview["y"] - 11, "button": button})
        wait_frames(5)

    click_node(0, "left")
    call("geometry_graph_select_nodes", {"node_ids": [box, fine]})
    wait_frames(5)
    depth = undo_depth()
    call("key_press", {"key": "g", "modifiers": ["ctrl"]})
    check(S, "Ctrl+G groups the selected nodes", wait_until(lambda: len(groups()) == 1) and undo_depth() == depth + 1 and len(get_graph()["nodes"]) == 2, str(get_graph()["nodes"]))
    wait_frames(5)
    click_node(0, "right")
    labels = {i.get("label") for i in call("get_imgui_items", {"limit": 4000})["items"]}
    check(S, "the node menu has both", {"Group Selected", "Ungroup"} <= labels, str(sorted(label for label in labels if label)))
    screenshot("logs/smoke_ungroup_menu.png")
    call("imgui_click", {"label": "Ungroup"})
    check(S, "Ungroup of the menu", wait_until(lambda: not groups()) and graph_shape() == shape, first_difference(graph_shape(), shape))
    # Both nodes are selected by now: the menu groups them again.
    wait_frames(5)
    click_node(0, "right")
    call("imgui_click", {"label": "Group Selected"})
    check(S, "the nodes of an Ungroup are selected, and the menu groups them", wait_until(lambda: len(groups()) == 1) and len(get_graph()["nodes"]) == 2, str(get_graph()["nodes"]))
    undo()
    # The background menu, on the free canvas below the nodes.
    box = node_of_type("mesh_box")
    call("geometry_graph_select_nodes", {"node_ids": [box]})
    mutate("set_window_visibility", {"title": "Node Properties", "visible": False})
    call("geometry_graph_set_view", {"zoom": 1.0})
    wait_frames(10)
    canvas = next(i for i in items() if i.get("label") == title)
    call("mouse_click", {"x": canvas["x"] + 0.5 * canvas["width"], "y": canvas["y"] + canvas["height"] - 80, "button": "right"})
    wait_frames(5)
    labels = {i.get("label") for i in call("get_imgui_items", {"limit": 4000})["items"]}
    check(S, "the menu of the canvas has Group Selected", "Group Selected" in labels and "Ungroup" not in labels, str(sorted(label for label in labels if label)))
    call("key_press", {"key": "escape"})
    wait_frames(5)
    # Ctrl+D goes through the paste, which gives each new link the wire of its original, moved with the nodes.
    fine = node_of_type("subdivide")
    mutate("geometry_graph_set_link_mid_points", {"source_node_id": box, "sink_node_id": fine, "mid_points": [[210, 330]]})
    mutate("geometry_graph_set_link_curve", {"source_node_id": box, "sink_node_id": fine, "tension": 0.5})
    wait_frames(3)
    click_node(0, "left")
    call("geometry_graph_select_nodes", {"node_ids": [box, fine]})
    wait_frames(5)
    call("key_press", {"key": "d", "modifiers": ["ctrl"]})
    is_pasted = wait_until(lambda: len(get_graph()["nodes"]) == 5)
    wait_frames(5)
    graph = get_graph()
    wires = [(node_by_id(graph, e["source_node_id"])["position"], e.get("mid_points"), e.get("curve")) for e in graph["links"]
             if node_by_id(graph, e["sink_node_id"])["type"] == "subdivide"]
    offsets = [[wire[1][0][axis] - wire[0][axis] for axis in (0, 1)] if wire[1] else None for wire in wires]
    check(S, "a pasted link has the wire of its original", is_pasted and len(wires) == 2 and None not in offsets
          and all(abs(offsets[0][axis] - offsets[1][axis]) < 0.01 for axis in (0, 1)) and wires[0][0] != wires[1][0] and wires[0][2] == wires[1][2] == [0.5, 0.0, 0.0], str(wires))
    undo()
    # A text field with focus keeps the key.
    mutate("set_window_visibility", {"title": "Node Properties", "visible": True, "focus": True})
    number = add_node("group_input")["id"]
    wait_frames(30)
    call("geometry_graph_select_nodes", {"node_ids": [number]})
    wait_frames(10)
    depth = undo_depth()
    fields = [i for i in call("get_imgui_items", {"window": "Node Properties", "limit": 2000})["items"] if i["status"]["inputable"]]
    name_field = min(fields, key=lambda i: i["y"])
    call("mouse_click", {"x": name_field["center_x"], "y": name_field["center_y"]})
    wait_frames(3)
    call("key_press", {"key": "g", "modifiers": ["ctrl"]})
    wait_frames(10)
    # Were the key to reach the graph, the refusal to group an interface node of no group would show above the canvas.
    check(S, "a text field with focus keeps Ctrl+G", not groups() and undo_depth() == depth and not any(i.get("label") == "Dismiss" for i in items()), f"{name_field}, {undo_names()[-2:]}")
    call("key_press", {"key": "escape"})
    wait_frames(3)
    call("key_press", {"key": "g", "modifiers": ["ctrl"]})
    check(S, "without that focus the key reaches the graph", wait_until(lambda: any(i.get("label") == "Dismiss" for i in items())))
    call("imgui_click", {"window": title, "label": "Dismiss"})
    mutate("set_window_visibility", {"title": title, "visible": True, "focus": True})
    wait_frames(10)
    # A refused key press says why above the canvas.
    click_node(0, "left")
    call("geometry_graph_select_nodes", {"node_ids": [box, node_of_type("output")]})
    wait_frames(5)
    depth = undo_depth()
    call("key_press", {"key": "g", "modifiers": ["ctrl"]})
    check(S, "a refused Ctrl+G is shown in the window", wait_until(lambda: any(i.get("label") == "Dismiss" for i in items())) and undo_depth() == depth and not groups())
    screenshot("logs/smoke_refused_group.png")
    call("imgui_click", {"window": title, "label": "Dismiss"})


def evaluated_names(mark, word="evaluating"):
    """The names of the nodes a run evaluated (or restored) since mark, in order; get_graph() waited for the run."""
    prefix = f"Geometry_graph: {word} node '"
    return [line.split(prefix, 1)[1].rsplit("'", 1)[0] for line in log_tail(mark).splitlines() if prefix in line]


# Two chains that share nothing: a -> sphere -> subdivide, b -> torus -> ambo.
SMOKE_CHAINS = group_asset("Chains", [
    ("group_input",  {"name": "a", "type": "int", "order": 0, "default": 8}),
    ("group_input",  {"name": "b", "type": "int", "order": 1, "default": 9}),
    ("mesh_sphere",  {"stacks": 6}),
    ("subdivide",    {"mode": 0, "iterations": 1}),
    ("mesh_torus",    {}),
    ("conway_ambo",  {}),
    ("group_output", {"name": "a", "type": "geometry", "order": 0}),
    ("group_output", {"name": "b", "type": "geometry", "order": 1}),
], [(0, 0, 2, 1), (2, 0, 3, 0), (3, 0, 6, 0), (1, 0, 4, 2), (4, 0, 5, 0), (5, 0, 7, 0)])

# The same one level deeper.
SMOKE_OUTER_CHAINS = group_asset("Outer Chains", [
    ("group_input",  {"name": "a", "type": "int", "order": 0, "default": 8}),
    ("group_input",  {"name": "b", "type": "int", "order": 1, "default": 9}),
    ("smoke_chains", {}),
    ("group_output", {"name": "a", "type": "geometry", "order": 0}),
    ("group_output", {"name": "b", "type": "geometry", "order": 1}),
], [(0, 0, 2, 0), (1, 0, 2, 1), (2, 0, 3, 0), (2, 1, 4, 0)])


def section_group_incremental():
    """A change runs only the inner nodes that depend on it, at every nesting level, also for an edit
    that lands while a run is in flight, for undo and redo, and after a residency release."""
    S = "group-incremental"
    call("set_log_levels", {"loggers": {"editor.graph_editor": "trace"}})
    try:
        chain_a = ["Group Input", "Group Output", "Mesh Sphere", "Subdivide"]
        chain_b = ["Ambo", "Group Input", "Group Output", "Mesh Torus"]
        cases = (
            ("one level", [("smoke_chains", SMOKE_CHAINS)], ["Chains"]),
            # The outer group outputs both read the nested group, which ran.
            ("two levels", [("smoke_chains", SMOKE_CHAINS), ("smoke_outer", SMOKE_OUTER_CHAINS)],
             ["Chains", "Group Input", "Group Output", "Group Output", "Outer Chains"]),
        )
        for label, assets, around in cases:
            fresh_graph()
            mark = log_size()
            entries = [{"name": name, "asset": asset} for name, asset in assets[:-1]]
            group = add_group(assets[-1][1], assets[-1][0], entries)["id"]
            start = (geometry_counts(group, 0), geometry_counts(group, 1))
            names = sorted(evaluated_names(mark))
            first_around = around + (["Group Input"] if len(assets) > 1 else [])
            check(S, f"{label}: the first run evaluates every inner node once", names == sorted(chain_a + chain_b + first_around) and None not in start, f"{names}, {start}")

            def edit(name, action, expected):
                edit_mark = log_size()
                action()
                counts = (geometry_counts(group, 0), geometry_counts(group, 1))
                ran = sorted(evaluated_names(edit_mark))
                check(S, f"{label}: {name}", ran == sorted(expected), f"evaluated {ran}, not {sorted(expected)}")
                return counts

            wider = edit("the value of a runs the nodes that depend on a alone", lambda: set_param(group, {"values": {"a": 16}}), chain_a + around)
            check(S, f"{label}: only output a changed", wider[0] != start[0] and wider[1] == start[1], f"{start} -> {wider}")
            both = edit("the value of b runs the nodes that depend on b alone", lambda: set_param(group, {"values": {"a": 16, "b": 12}}), chain_b + around)
            check(S, f"{label}: only output b changed", both[0] == wider[0] and both[1] != wider[1], f"{wider} -> {both}")
            top = [around[-1]]
            edit("an edit that changes no value runs no inner node", lambda: set_param(group, {"values": {"a": 16, "b": 12}}), top)
            undo()
            get_graph()  # the run of this undo ends before the next edit is measured
            check(S, f"{label}: undo of b restores its output", edit("undo of b runs b alone", undo, chain_b + around) == wider)
            check(S, f"{label}: redo of b gives its output", edit("redo of b runs b alone", redo, chain_b + around) == both)

            integer = add_node("integer")["id"]
            set_param(integer, {"value": 16})
            get_graph()
            edit("a link that carries the value a has runs no inner node", lambda: connect(integer, 0, group, 0), top)
            linked = edit("a changed linked input runs its nodes alone", lambda: set_param(integer, {"value": 8}), ["Integer"] + chain_a + around)
            check(S, f"{label}: the linked input reached the inner node", linked == (start[0], both[1]), f"{linked}")

            mark = log_size()
            mutate("geometry_graph_remove_node", {"node_id": group})
            get_graph()
            undo()
            check(S, f"{label}: an instance that comes back by undo evaluates whole and gives the same output",
                  (geometry_counts(group, 0), geometry_counts(group, 1)) == linked
                  and set(chain_a + chain_b) <= set(evaluated_names(mark)), str(evaluated_names(mark)))

            group_release(S, label, group, chain_a, chain_b)
        group_geometry_input(S)
        group_edit_in_flight(S)
        group_failed_run(S)
    finally:
        call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": True, "focus": True})
        call("set_log_levels", {"loggers": {"editor.graph_editor": "info"}})


def group_release(S, label, group, chain_a, chain_b):
    """A hidden graph releases the payloads of its subgraphs; a read and an edit restore what they need."""
    call("set_window_visibility", {"title": GRAPH_WINDOW, "visible": False})
    before = node_by_id(get_graph(), group)["output_payloads"]
    held = graph_memory()
    check(S, f"{label}: a held graph keeps the payloads of its subgraphs", held["inner_payload_count"] > 0, str(held))
    wait_release()
    released = graph_memory()
    check(S, f"{label}: a release reaches the subgraphs", is_released(released) and released["inner_payload_count"] == 0, str(released))
    mark = log_size()
    after = node_by_id(get_graph(), group)["output_payloads"]
    check(S, f"{label}: a read restores the subgraphs and evaluates nothing",
          after == before and evaluated_names(mark) == [] and {"Mesh Sphere", "Subdivide", "Mesh Torus", "Ambo"} <= set(evaluated_names(mark, "restoring"))
          and graph_memory()["inner_payload_count"] == held["inner_payload_count"] and graph_memory()["baked_revision"] == held["baked_revision"],
          f"evaluated {evaluated_names(mark)}, restored {evaluated_names(mark, 'restoring')}, {graph_memory()}")

    wait_release()
    mark = log_size()
    check(S, f"{label}: released again", is_released(graph_memory()), str(graph_memory()))
    set_param(group, {"values": {"b": 14}})
    wait_memory(lambda entry: not entry["evaluation_pending"])
    evaluated, restored = evaluated_names(mark), evaluated_names(mark, "restoring")
    check(S, f"{label}: an edit of a released graph evaluates its chain and restores the other",
          "Mesh Torus" in evaluated and "Mesh Sphere" not in evaluated and "Mesh Sphere" in restored and "Mesh Torus" not in restored,
          f"evaluated {evaluated}, restored {restored}")
    undo()
    get_graph()


def group_geometry_input(S):
    """A geometry input that was released and restored is no change; its evaluated source is one."""
    asset = group_asset("Shaper", [
        ("group_input",  {"name": "in", "type": "geometry", "order": 0}),
        ("group_input",  {"name": "slices", "type": "int", "order": 1, "default": 9}),
        ("subdivide",    {"mode": 0, "iterations": 1}),
        ("mesh_torus",   {}),
        ("join",         {}),
        ("group_output", {"name": "out", "type": "geometry"}),
    ], [(0, 0, 2, 0), (1, 0, 3, 2), (2, 0, 4, 0), (3, 0, 4, 0), (4, 0, 5, 0)])
    fresh_graph()
    box = add_node("mesh_box")["id"]
    group = add_group(asset, "smoke_shaper")["id"]
    connect(box, 0, group, 0)
    get_graph()
    wait_release()
    mark = log_size()
    check(S, "geometry input: released", is_released(graph_memory()), str(graph_memory()))
    set_param(group, {"values": {"slices": 12}})
    wait_memory(lambda entry: not entry["evaluation_pending"])
    evaluated, restored = evaluated_names(mark), evaluated_names(mark, "restoring")
    check(S, "geometry input: a restored source is no changed input",
          "Subdivide" in restored and "Subdivide" not in evaluated and "Mesh Box" in restored and "Mesh Torus" in evaluated, f"evaluated {evaluated}, restored {restored}")
    mark = log_size()
    set_param(box, {"size": [2.0, 1.0, 1.0]})
    get_graph()
    evaluated = evaluated_names(mark)
    check(S, "geometry input: an edited source runs what depends on it alone", "Subdivide" in evaluated and "Mesh Torus" not in evaluated, str(evaluated))


def group_edit_in_flight(S):
    """An edit, and another definition, that land while a run is in flight are evaluated next."""
    heavy = json.loads(json.dumps(SMOKE_CHAINS))
    heavy["nodes"][3]["parameters"]["iterations"] = 3  # outlasts the next call, which is_superseded() verifies
    other = json.loads(json.dumps(SMOKE_CHAINS))
    other["nodes"][3] = {"type": "passthrough", "parameters": {}}

    def start_run(group, values):
        """Starts a run whose sphere chain is slow, and returns the log position before it."""
        mark = log_size()
        set_param(group, {"values": values})
        return mark

    def is_superseded(mark):
        # The run states that an edit landed before it finished.
        return "input key omitted for superseded run" in log_tail(mark)

    def in_flight_graph(node):
        output = add_node("output")["id"]
        connect(node, 0, output, 0)
        get_graph()

    fresh_graph()
    group = add_group(heavy, "smoke_heavy")["id"]
    in_flight_graph(group)
    mark = start_run(group, {"a": 24})
    set_param(group, {"values": {"a": 24, "b": 20}})
    counts = (geometry_counts(group, 0), geometry_counts(group, 1))
    check(S, "in flight: the second value landed during the run", is_superseded(mark), log_tail(mark)[-500:])
    names = evaluated_names(mark)
    check(S, "in flight: each chain ran once", names.count("Mesh Sphere") == 1 and names.count("Mesh Torus") == 1, str(names))
    fresh_graph()
    reference = add_group(heavy, "smoke_heavy")["id"]
    set_param(reference, {"values": {"a": 24, "b": 20}})
    expected = (geometry_counts(reference, 0), geometry_counts(reference, 1))
    check(S, "in flight: the output is that of both values", counts == expected and None not in expected, f"{counts} != {expected}")

    with tempfile.TemporaryDirectory(prefix="erhe_group_in_flight_") as temporary_dir:
        paths = []
        for name, asset in (("heavy", heavy), ("other", other)):
            paths.append(pathlib.Path(temporary_dir) / f"{name}.json")
            paths[-1].write_text(json.dumps(asset), encoding="utf-8")
        fresh_graph()
        group = add_node("group")["id"]
        set_param(group, {"path": str(paths[0])})
        in_flight_graph(group)
        mark = start_run(group, {"a": 24})
        set_param(group, {"path": str(paths[1])})
        counts = (geometry_counts(group, 0), geometry_counts(group, 1))
        check(S, "in flight: the other definition landed during the run", is_superseded(mark), log_tail(mark)[-500:])
        sphere = add_node("mesh_sphere")["id"]
        set_param(sphere, {"slices": 24, "stacks": 6})
        check(S, "in flight: the output is that of the new definition", counts[0] == geometry_counts(sphere) and counts[1] is not None, f"{counts}, {geometry_counts(sphere)}")


def group_failed_run(S):
    """An inner change taken by a run that failed before it reached the group is evaluated when the group next runs,
    also when runs without the group come in between."""
    scene = scene_name_of_test()
    count = {"name": "count", "type": "int", "default": 8}
    outputs = [("group_output", {"name": "driven"}), ("group_output", {"name": "still", "order": 1})]
    nesting = group_asset("Nesting", [("group_input", count), ("smoke_failed_run", {})] + outputs, [(0, 0, 1, 0), (1, 0, 2, 0), (1, 1, 3, 0)])
    for level, is_nested in (("one level", False), ("two levels", True)):
        driver = f"Failed Run Driver, {level}"  # one per graph, since each graph follows its own
        mutate("create_node", {"name": driver, "scene_name": scene})
        wait_for_scene_node(scene, driver)
        asset = group_asset("Driven", [("mesh_box", {}), ("transform_from_node", {"transform_node": driver}), ("group_input", count), ("mesh_sphere", {})] + outputs,
                            [(0, 0, 1, 0), (1, 0, 4, 0), (2, 0, 3, 1), (3, 0, 5, 0)])
        fresh_graph()
        failing = add_node("math")["id"]  # before the group: a run evaluates unlinked nodes in this order
        number = add_node("float")["id"]
        sphere = add_node("mesh_sphere")["id"]
        slow = add_node("subdivide")["id"]
        after = add_node("passthrough")["id"]
        set_param(sphere, {"slices": 20})
        connect(sphere, 0, slow, 0)
        group = (add_group(nesting, "smoke_nesting_failed_run", [{"name": "smoke_failed_run", "asset": asset}])
                 if is_nested else add_group(asset, "smoke_failed_run"))["id"]
        connect(group, 0, after, 0)
        connect(after, 0, add_node("output")["id"], 0)
        get_graph()

        def fail_a_run(translation):
            # The slow run is in flight while both changes land, so one run takes both.
            set_param(slow, {"mode": 0, "iterations": 3})
            mutate("set_node_transform", {"node_name": driver, "scene_name": scene, "translation": translation})
            call("debug_fail_geometry_graph_node", {"node_id": failing})
            set_param(failing, {"a": -1.0})
            get_graph()

        mark = log_size()
        fail_a_run([1.0, 0, 0])
        tail = log_tail(mark)
        check(S, f"failed run, {level}: the run with the inner change fails before the group",
              tail.count("Geometry graph evaluation failed") == 1 and "Transform From Node" not in evaluated_names(mark), f"{evaluated_names(mark)}, {tail[-400:]}")
        set_param(slow, {"iterations": 0})
        set_param(failing, {"a": 1.0})
        get_graph()
        set_param(number, {"value": 3.0})
        get_graph()
        check(S, f"failed run, {level}: the runs after it leave the group out", "Transform From Node" not in evaluated_names(mark), str(evaluated_names(mark)))
        mark = log_size()
        set_param(group, {"values": {"count": 12}})
        get_graph()
        check(S, f"failed run, {level}: the next run of the group evaluates the inner change", "Transform From Node" in evaluated_names(mark), str(evaluated_names(mark)))

        # The same change pending while the graph is released: a read makes it current for the nodes after the group too.
        fail_a_run([2.0, 0, 0])
        set_param(slow, {"iterations": 0})
        set_param(failing, {"a": 1.0})
        get_graph()
        wait_release()
        released = graph_memory()
        mark = log_size()
        get_graph()
        evaluated = evaluated_names(mark)
        check(S, f"failed run, {level}: a restore of the released graph evaluates the inner change and the node after the group",
              is_released(released) and "Transform From Node" in evaluated and "Passthrough" in evaluated and "Output" in evaluated
              and graph_memory()["baked_revision"] > released["baked_revision"], f"evaluated {evaluated}, {released}, {graph_memory()}")


def section_group_scene_inputs():
    """Nodes that read the scene work in a group and in a nested group, and key the graph as they do at top level."""
    S = "group-scene-inputs"
    scene = scene_name_of_test()
    material = call("get_scene_materials", {"scene_name": scene})["materials"][0]["name"]
    shape = mutate("create_shape", {"scene_name": scene, "shape": "box", "name": "Group Source", "add_brush": True, "size": [1.0, 1.0, 1.0]})
    wait_for_scene_node(scene, shape["node_name"])
    driver = "Group Driver"
    mutate("create_node", {"name": driver, "scene_name": scene})
    wait_for_scene_node(scene, driver)
    source = lambda label, type_name, parameters, pin: (
        type_name, group_asset(label, [(type_name, parameters), ("group_output", {"type": pin})], [(0, 0, 1, 0)]))
    kinds = [
        source("Scene Mesh Source", "scene_mesh", {"mesh": shape["name"]}, "geometry"),
        source("Brush Source", "brush", {"brush": shape["name"]}, "geometry"),
        source("Material Source", "material", {"material": material}, "material"),
        ("transform_from_node", group_asset(
            "Driven", [("mesh_box", {}), ("transform_from_node", {"transform_node": driver}), ("mesh_sphere", {}), ("group_output", {"name": "driven"}), ("group_output", {"name": "still", "order": 1})],
            [(0, 0, 1, 0), (1, 0, 3, 0), (2, 0, 4, 0)])),
    ]
    call("set_log_levels", {"loggers": {"editor.graph_editor": "trace"}})
    try:
        for type_name, asset in kinds:
            pin = "material" if type_name == "material" else "geometry"
            nesting = group_asset(f"Nesting {type_name}", [(f"smoke_{type_name}", {}), ("group_output", {"type": pin})], [(0, 0, 1, 0)])
            entry = [{"name": f"smoke_{type_name}", "asset": asset}]
            for level, name, definition, groups in (("a group", f"smoke_{type_name}", asset, None), ("a nested group", f"smoke_nesting_{type_name}", nesting, entry)):
                fresh_graph()
                group = add_group(definition, name, groups)["id"]
                output = add_node("output")["id"]
                payload = out_payload(group)
                if pin == "material":
                    check(S, f"{type_name} resolves in {level}", payload == {"type": "material", "name": material}, str(payload))
                    box = add_node("mesh_box")["id"]
                    connect(box, 0, output, 0)
                    check(S, f"{type_name} in {level} leaves the graph without a key, as at top level",
                          current_graph_publication()["has_bake"] and current_graph_publication()["baked_input_key"] is None)
                    continue
                check(S, f"{type_name} gives its geometry in {level}", payload.get("facet_count", 0) > 0, str(payload))
                connect(group, 0, output, 0)
                key = current_graph_publication()["baked_input_key"]
                check(S, f"{type_name} in {level} keys the graph, as at top level", bool(key))
                if type_name != "transform_from_node":
                    continue
                mark = log_size()
                mutate("set_node_transform", {"node_name": driver, "scene_name": scene, "translation": [3, 0, 0]})
                moved = current_graph_publication()["baked_input_key"]
                names = evaluated_names(mark)
                check(S, f"moving the driver of {level} runs its chain alone and changes the key",
                      "Transform From Node" in names and "Mesh Box" not in names and "Mesh Sphere" not in names and bool(moved) and moved != key, f"{names}, {key} -> {moved}")
                mutate("undo")
                check(S, f"undo of the move in {level} gives the key back", current_graph_publication()["baked_input_key"] == key)
        group_producer_input(S, scene)
    finally:
        call("set_log_levels", {"loggers": {"editor.graph_editor": "info"}})


def group_producer_input(S, scene):
    """A scene mesh that another graph produces reaches a source node inside a nested group."""
    carrier = "Group Producer Carrier"
    mutate("create_node", {"name": carrier, "scene_name": scene})
    wait_for_scene_node(scene, carrier)
    fresh_graph()
    producer = _current_graph_name
    box = add_node("mesh_box")["id"]
    connect(box, 0, add_node("output")["id"], 0)
    get_graph()
    mutate("set_node_graph_mesh", {"scene_name": scene, "node_name": carrier, "graph_mesh": producer})
    fresh_graph()
    consumer = _current_graph_name
    inner = group_asset("Produced", [("scene_mesh", {"mesh": carrier + " Mesh"}), ("group_output", {})], [(0, 0, 1, 0)])
    nesting = group_asset("Nesting Produced", [("smoke_produced", {}), ("group_output", {})], [(0, 0, 1, 0)])
    group = add_group(nesting, "smoke_nesting_produced", [{"name": "smoke_produced", "asset": inner}])["id"]
    before = geometry_counts(group)
    mutate("set_geometry_graph_target", {"graph_mesh": producer, "scene_name": scene})
    set_param(box, {"subdivisions": [3, 3, 3]})
    get_graph()
    mutate("set_geometry_graph_target", {"graph_mesh": consumer, "scene_name": scene})
    after = geometry_counts(group)
    check(S, "an edit of the producing graph reaches a source in a nested group", None not in (before, after) and after[1] > before[1], f"{before} -> {after}")
    mutate("set_node_graph_mesh", {"scene_name": scene, "node_name": carrier, "graph_mesh": ""})


def section_group_usd():
    """A USD scene keeps embedded groups, instance values, links and output geometry."""
    S = "group-usd"
    cube = pathlib.Path(REPO_ROOT) / "src/erhe/usd/test/data/cube.usda"
    error = call_expect_error("describe_usd_file", {"path": str(cube)})
    if error is not None and "USD support not built" in error:
        skip(S, "this editor is built without USD (ERHE_USD_LIBRARY=none)")
        return
    if not check(S, "describe_usd_file reads the fixture", error is None, str(error)):
        return
    kept = scene_names()
    mutate("load_scene", {"path": str(cube)})
    if not check(S, "the USD fixture loads", wait_for_scene("cube")):
        return
    graph_name = "Smoke_Group_Graph"
    first, second, _, join = build_group_graph("cube", graph_name)
    # A USD record holds one source per input pin (Usd_node_graph_pin), so no pin of this graph takes two links.
    disconnect(first, 0, join, 0)
    disconnect(second, 1, join, 0)
    passthrough = add_node("passthrough")["id"]
    connect(second, 1, passthrough, 0)
    whole = add_node("integer")["id"]
    set_param(whole, {"value": 2})
    connect(whole, 0, second, 0)  # int to float
    before = group_state()
    with tempfile.TemporaryDirectory(prefix="erhe_group_usd_") as temporary_dir:
        path = pathlib.Path(temporary_dir) / "smoke_groups.usda"
        status = wait_for_save(call, mutate("save_scene", {"scene_name": "cube", "path": str(path)}))
        if not check(S, "the scene is saved as USD", path.is_file() and status.get("format") == "usd", str(status)):
            return
        check(S, "the file holds erhe:graph:groups", "erhe:graph:groups" in path.read_text(encoding="utf-8"))
        close_scenes_except(kept)
        load_graph_scene(S, path, graph_name)
        after = group_state()
        check(S, "a reload keeps the groups, values, links and output geometry", after == before, first_difference(after, before))
        close_scenes_except(kept)


# One input that a bool may feed, shared by an int and a float sink; the nested ball takes the int as its slices.
SMOKE_WIDEN = group_asset("Widen", [
    ("group_input",  {"name": "count", "type": "int", "order": 0, "default": 3}),
    ("math",         {"operation": 2, "b": 0.5}),
    ("smoke_ball",   {"values": {"radius": 0.25}}),
    ("group_output", {"name": "half",  "type": "float",    "order": 0}),
    ("group_output", {"name": "count", "type": "float",    "order": 1}),
    ("group_output", {"name": "ball",  "type": "geometry", "order": 2}),
], [(0, 0, 1, 0), (0, 0, 2, 1), (1, 0, 3, 0), (0, 0, 4, 0), (2, 0, 5, 0)])


def section_link_types():
    """An int output feeds a float input and a bool output an int input: values, undo, copy and paste, groups, save and
    load; the types that do not link, and node types nothing makes, by name."""
    S = "link-types"

    def value(node_id, slot=0):
        return (out_payload(node_id, slot) or {}).get("value")

    kept = scene_names()
    scene = create_scene()
    graph_name = "Smoke Link Types"
    mutate("create_graph_mesh", {"name": graph_name, "scene_name": scene})
    count, half, limit, choice = (add_node(name)["id"] for name in ("integer", "math", "compare", "switch_float"))
    set_param(count, {"value": 7})
    set_param(half, {"operation": 2, "a": 1.0, "b": 0.5})
    connect(count, 0, half, 0)
    check(S, "an int feeds a float input", value(half) == 3.5 and out_payload(count) == {"type": "int", "value": 7}, f"{out_payload(half)}, {out_payload(count)}")
    undo()
    check(S, "undo takes the link and its value back", value(half) == 0.5 and get_graph()["links"] == [], str(get_graph()["links"]))
    redo()
    check(S, "redo gives them again", value(half) == 3.5)
    set_param(limit, {"operation": 2, "a": 1.0, "b": 2.0})
    connect(limit, 0, choice, 0)
    connect(count, 0, choice, 1)
    connect(half, 0, choice, 2)
    check(S, "a compare that is false selects option 0", value(choice) == 7.0, str(out_payload(choice)))
    set_param(limit, {"a": 3.0})
    check(S, "a compare that is true selects option 1", value(choice) == 3.5, str(out_payload(choice)))

    flag, vector, whole = (add_node(name)["id"] for name in ("bool", "vector", "switch_int"))
    depth, links = undo_depth(), len(get_graph()["links"])
    for label, source, sink, slot in (("float -> int", half, whole, 0), ("bool -> float", flag, half, 1), ("vec3 -> float", vector, half, 1)):
        error = connect_expect_error(source, 0, sink, slot)
        check(S, f"{label} is refused", error is not None and "pin key mismatch" in error, str(error))
    check(S, "a refused link leaves no entry", undo_depth() == depth and len(get_graph()["links"]) == links)
    error = call_expect_error("geometry_graph_add_node", {"type": "no_such_node"})
    check(S, "an unknown node type is refused by name", error is not None and "no_such_node" in error and undo_depth() == depth, str(error))

    call("geometry_graph_clipboard", {"action": "copy", "node_ids": [count, half, limit, choice]})
    pasted = call("geometry_graph_clipboard", {"action": "paste", "position": [50.0, 900.0]})["node_ids"]
    copies = {node_by_id(get_graph(), node_id)["type"]: node_id for node_id in pasted}
    check(S, "a paste keeps the links", len(get_graph()["links"]) == 2 * links and value(copies.get("switch_float", 0)) == 3.5, str(get_graph()["links"]))
    undo()

    # Group Selected: the new pins have the types of the outer sources, which feed sinks of two types.
    set_param(whole, {"index": 0})
    connect(count, 0, whole, 1)
    wait_layout()
    before = graph_shape()
    instance = group_selected([half, whole, choice])
    pins = [(pin["name"], pin["key"]) for pin in instance["inputs"]]
    check(S, "a grouped selection has an int and a bool pin", sorted(key for _, key in pins) == [3, 4], str(pins))
    check(S, "and no output, since nothing outside reads one", instance["outputs"] == [], str(instance["outputs"]))
    ungroup(instance["id"])
    check(S, "Ungroup gives the graph back", graph_shape() == before, first_difference(graph_shape(), before))

    # A group whose int pin a bool feeds and whose inner sinks are float.
    widen = add_group(SMOKE_WIDEN, "smoke_widen", [{"name": "smoke_ball", "asset": SMOKE_BALL}])["id"]
    check(S, "a group's int pin feeds float pins in it", (value(widen, 0), value(widen, 1)) == (1.5, 3.0), str(node_by_id(get_graph(), widen)["output_payloads"]))
    connect(count, 0, widen, 0)
    check(S, "a linked int does so too", (value(widen, 0), value(widen, 1)) == (3.5, 7.0))
    ungroup(widen)
    check(S, "Ungroup links the int to the float", [count, 0] in [[e["source_node_id"], e["source_slot"]] for e in get_graph()["links"]
          if node_by_id(get_graph(), e["sink_node_id"])["type"] == "math" and e["sink_node_id"] != half], str(get_graph()["links"]))
    undo()
    connect(flag, 0, widen, 0)
    set_param(flag, {"value": True})
    check(S, "a linked bool is 1", (value(widen, 0), value(widen, 1)) == (0.5, 1.0), str(node_by_id(get_graph(), widen)["output_payloads"]))
    depth, before = undo_depth(), graph_shape()
    error = call_expect_error("geometry_graph_ungroup", {"node_id": widen})
    check(S, "Ungroup that would link the bool to a float is refused", error is not None and "bool" in error and "float" in error and undo_depth() == depth
          and graph_shape() == before, str(error))

    # A bool value of an instance becomes the int value of the nested one.
    outer = group_asset("Flagged", [("group_input", {"name": "flag", "type": "bool", "default": True}), ("smoke_widen", {}), ("group_output", {"type": "float"})],
                        [(0, 0, 1, 0), (1, 1, 2, 0)])
    flagged = add_group(outer, "smoke_flagged", [{"name": "smoke_ball", "asset": SMOKE_BALL}, {"name": "smoke_widen", "asset": SMOKE_WIDEN}])["id"]
    check(S, "a bool value of an instance feeds a nested int pin", value(flagged) == 1.0, str(out_payload(flagged)))
    added = ungroup(flagged)
    check(S, "Ungroup hands it to the nested instance as 1", len(added) == 1 and node_by_id(get_graph(), added[0])["parameters"]["values"] == {"count": 1},
          str([node_by_id(get_graph(), node_id)["parameters"] for node_id in added]))
    undo()

    before = group_state()
    with tempfile.TemporaryDirectory(prefix="erhe_link_types_") as temporary_dir:
        path = pathlib.Path(temporary_dir) / "smoke_link_types.glb"
        wait_for_save(call, mutate("save_scene", {"scene_name": scene, "path": str(path)}))
        close_scenes_except(kept)
        load_graph_scene(S, path, graph_name)
        after = group_state()
        check(S, "a reload keeps the converting links and their values", after == before, first_difference(after, before))
        close_scenes_except(kept)

        def rename_type(document):
            saved_graph(document, graph_name)["nodes"][0]["type"] = "no_such_node"
        broken = pathlib.Path(temporary_dir) / "smoke_link_types_unknown.glb"
        write_glb_json(path, broken, rename_type)
        mark = log_size()
        load_graph_scene(S, broken, graph_name)
        check(S, "a file with an unknown node type is refused by name", get_graph()["nodes"] == [] and "unknown node type 'no_such_node'" in log_tail(mark))
        close_scenes_except(kept)


def main():
    sections = [
        # First, while the scene holds few graphs: these save, load or list all of them, or draw many frames.
        section_bake_transform_inputs,
        section_bake_producer_inputs,
        section_graph_mesh_asset,
        section_group_incremental,
        section_residency,
        section_render_geometry,
        section_preview_textures,
        # The others.
        section_every_node_type,
        section_general_nodes,
        section_part_nodes,
        section_for_each,
        section_shape_group,
        section_parameter_sweeps,
        section_incremental,
        section_structural_churn,
        section_output_edge_cases,
        section_mesh_report,
        section_mesh_measure,
        section_tags,
        section_selections,
        section_selection_consumers,
        section_modifiers,
        section_region_nodes,
        section_region_solids,
        section_multilink_partial_disconnect,
        section_invalid_connects,
        section_link_types,
        section_group_asset_errors,
        section_group_entries,
        section_group_file_reload,
        section_group_edit,
        section_group_convert,
        section_group_ungroup,
        section_group_scene_inputs,
        section_group_usd,
        section_parameter_abuse,
        section_output_physics_edges,
        section_bake_input_key,
        section_bake_geometry_inputs,
        section_bake_group_inputs,
        section_bake_input_key_in_flight,
        section_bake_lookup_close,
        section_stress,
        section_linked_inputs,
        section_extra_rows, # last: it leaves the graph window drawn, which lays nodes out
    ]
    parser = argparse.ArgumentParser(description="Geometry nodes smoke test")
    parser.add_argument("--editor", default=editor_build.default_editor(), help="headless editor to launch")
    parser.add_argument("--port", type=int, default=0, help="drive an editor that runs on this port; none is launched or stopped")
    parser.add_argument("--only", default="", help="comma separated section names")
    parser.add_argument("--stress", action="store_true", help="also measure box subdivisions of 5 and 6 levels (section stress)")
    parser.add_argument("--shots", action="store_true", help="write images of the UI steps to logs/smoke_*.png")
    verify_jobs.add_arguments(parser)
    args = parser.parse_args()
    if (args.port != 0) and (args.jobs > 1):
        parser.error("--jobs needs a separate editor for each job; omit --port")
    if args.only:
        wanted = {f"section_{name}" for name in args.only.split(",")}
        unknown = wanted - {section.__name__ for section in sections}
        if unknown:
            print(f"unknown sections: {sorted(unknown)}")
            return 2
        sections = [section for section in sections if section.__name__ in wanted]
    groups = [(section.__name__.removeprefix("section_"), section) for section in sections]
    if verify_jobs.is_parent(args) and (len(groups) > 1):
        args.jobs = min(args.jobs, len(groups))
        return verify_jobs.run_jobs(args, "geometry_nodes_smoke")
    groups = verify_jobs.select_groups(args, groups)
    global CLIENT, LOG_PATH, STRESS, SHOTS
    STRESS = args.stress
    SHOTS = args.shots
    workdir = os.path.abspath(args.cwd) if args.cwd is not None else REPO_ROOT
    args.editor = os.path.join(REPO_ROOT, args.editor)
    os.chdir(workdir)
    LOG_PATH = pathlib.Path(editor_build.log_path(workdir))
    editor = None
    if args.port != 0:
        CLIENT = McpClient(args.port)
    else:
        editor = Editor(args.editor, workdir)
        CLIENT = editor.client
    try:
        def run_section(name, section):
            print(f"\n=== {name} ===")
            try:
                section()
            except Exception as error:  # keep sweeping; report the wreck
                check(name, "section completed without exception", False, repr(error))

        verify_jobs.run_groups("geometry_nodes_smoke", groups, run_section, workdir)
        if verify_jobs.is_last_job(args):
            screenshot("logs/smoke_final.png")
    finally:
        if editor is not None:
            try:
                editor.stop_or_raise()
            except RuntimeError as error:
                check("exit", "the editor ended without an error", False, str(error))

    print("\n===== SUMMARY =====")
    failed = [r for r in RESULTS if not r[2]]
    print(f"total={len(RESULTS)} pass={len(RESULTS) - len(failed)} fail={len(failed)}")
    for section, name, _, detail in failed:
        print(f"  FAIL {section}: {name} -- {detail}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
