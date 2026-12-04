#!/usr/bin/env python3
"""SDF function nodes of the geometry graph (doc/editor/geometry_nodes.md "SDF",
doc/plans/geometry_graph/sdf3d.md phase 4).

Launches its own headless editor (doc/agents/editor_runs.md) with the
deterministic clock and the default layout, waits only on MCP replies, and
stops the editor by the pid it launched.

Group nodes (--only-nodes): for every type of the palette category
"SDF Function" (one per erhe::sdf descriptor): add the node; its output pin
carries an sdf_function payload; each function input is connected from a box
or sphere function node (a multi-link input from both); the first parameter
is edited, the output's probe distances change, and undo / redo restore both
the parameters and the output. A float value node drives the sphere's radius
pin. Multi-link accumulation on a boolean's b input is the union of the
links. The scene is saved and loaded back: the reloaded graph has the same
node types, parameters, links and outputs.

Later groups: rasterize, preview, profiles, grids.

Usage: python3 scripts/sdf_function_verify.py [--editor <path>] [--only-nodes]
Exit code 0 = every check passed.
"""

import argparse
import math
import os
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import prepared_asset_verify as pav  # noqa: E402
from erhe_mcp import wait_for_save  # noqa: E402
from prepared_asset_verify import Editor, check  # noqa: E402

DEFAULT_EDITOR = "build_vs2026_vulkan_headless/bin/Debug/editor.exe" if sys.platform == "win32" else "build_ninja_linux_vulkan_headless/bin/editor"
SDF_FUNCTION_KEY = 12
FLOAT_KEY        = 2
CATEGORY         = "SDF Function"
GRAPH_NAME       = "SDF Function Nodes"
TOLERANCE        = 1.0e-5


class Graph:
    """The geometry_graph_* tools on the Graph Mesh the window targets."""

    def __init__(self, editor):
        self.editor = editor

    def add(self, type_name):
        return self.editor.call("geometry_graph_add_node", {"type": type_name})

    def connect(self, source, source_slot, sink, sink_slot):
        self.editor.call("geometry_graph_connect", {
            "source_node_id": source, "source_slot": source_slot, "sink_node_id": sink, "sink_slot": sink_slot
        })

    def set_parameters(self, node_id, parameters):
        return self.editor.call("geometry_graph_set_parameter", {"node_id": node_id, "parameters": parameters})

    def get(self):
        """Waits for the graph evaluation to finish (get_geometry_graph is the barrier)."""
        return self.editor.call("get_geometry_graph")

    def node(self, node_id):
        for node in self.get()["nodes"]:
            if node["id"] == node_id:
                return node
        return None


def output_payload(node):
    payloads = node.get("output_payloads", []) if node else []
    return payloads[0] if payloads else {}


def probes(node):
    return output_payload(node).get("probe_distances", [])


def same_values(a, b, tolerance=TOLERANCE):
    if isinstance(a, list) and isinstance(b, list):
        return (len(a) == len(b)) and all(same_values(x, y, tolerance) for x, y in zip(a, b))
    if isinstance(a, dict) and isinstance(b, dict):
        return (a.keys() == b.keys()) and all(same_values(a[k], b[k], tolerance) for k in a)
    if isinstance(a, bool) or isinstance(b, bool):
        return a == b
    if isinstance(a, (int, float)) and isinstance(b, (int, float)):
        return math.isclose(a, b, abs_tol=tolerance)
    return a == b


def edited_value(value):
    """Another value of the parameter's JSON kind, inside every exemplar range."""
    if isinstance(value, bool):
        return not value
    if isinstance(value, int):
        return value + 1 if value == 0 else value - 1
    if isinstance(value, float):
        return value + 0.1
    if isinstance(value, list):
        return [value[0] + 0.1] + value[1:]
    return value


def wait_scene(editor, name, timeout=300.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if name in editor.scene_names():
            editor.wait_idle()
            return True
    return False


def new_scene(editor):
    before = set(editor.scene_names())
    editor.call("create_scene")
    deadline = time.monotonic() + 300.0
    while time.monotonic() < deadline:
        added = [name for name in editor.scene_names() if name not in before]
        if added:
            editor.wait_idle()
            return added[0]
    raise RuntimeError("create_scene: no new scene")


def palette_types(editor):
    for category in editor.call("get_geometry_graph_palette")["categories"]:
        if category["name"] == CATEGORY:
            return [entry["type"] for entry in category["entries"]]
    return []


def graph_signature(graph):
    """Node types, parameters and outputs in node order, and links by node position."""
    nodes = graph["nodes"]
    index = {node["id"]: i for i, node in enumerate(nodes)}
    signature_nodes = [(node["type"], node["parameters"], output_payload(node)) for node in nodes]
    links = sorted(
        (index[link["source_node_id"]], link["source_slot"], index[link["sink_node_id"]], link["sink_slot"])
        for link in graph["links"]
    )
    return signature_nodes, links


def run_nodes(editor):
    editor.call("reset_editor_state")
    editor.wait_idle()
    scene = new_scene(editor)
    editor.call("create_graph_mesh", {"name": GRAPH_NAME, "scene_name": scene})
    graph = Graph(editor)

    types = palette_types(editor)
    check(f"palette category '{CATEGORY}' lists the function nodes", len(types) > 0, f"{types}")
    if ("sdf3d_sphere" not in types) or ("sdf3d_box" not in types):
        check("palette has sdf3d_sphere and sdf3d_box (input sources)", False, f"{types}")
        return

    box    = graph.add("sdf3d_box")["id"]
    sphere = graph.add("sdf3d_sphere")["id"]

    for type_name in types:
        added = graph.add(type_name)
        node_id = added["id"]
        outputs = added["outputs"]
        check(f"{type_name}: node type and one sdf_function output",
              (added.get("type") == type_name) and (len(outputs) == 1) and (outputs[0]["key"] == SDF_FUNCTION_KEY),
              f"type={added.get('type')} outputs={outputs}")

        function_inputs = [pin for pin in added["inputs"] if pin["key"] == SDF_FUNCTION_KEY]
        for pin in function_inputs:
            source = box if pin["slot"] == 0 else sphere
            graph.connect(source, 0, node_id, pin["slot"])
            if pin["multi_link"]:
                graph.connect(box if source == sphere else sphere, 0, node_id, pin["slot"])
        node = graph.node(node_id)
        expected_links = [2 if pin["multi_link"] else 1 for pin in function_inputs]
        actual_links = [pin["link_count"] for pin in node["inputs"] if pin["key"] == SDF_FUNCTION_KEY]
        payload = output_payload(node)
        check(f"{type_name}: inputs connected, output is a function",
              (actual_links == expected_links) and (payload.get("type") == "sdf_function") and (len(probes(node)) == 4),
              f"links={actual_links} payload={payload}")

        parameters = node["parameters"]
        if not parameters:
            continue
        name = next(iter(parameters))
        before_parameters = parameters
        before_probes = probes(node)
        edited = graph.set_parameters(node_id, {name: edited_value(parameters[name])})
        after_node = graph.node(node_id)
        after_parameters = after_node["parameters"]
        after_probes = probes(after_node)
        check(f"{type_name}: editing '{name}' changes the parameter and the function",
              (not same_values(after_parameters[name], before_parameters[name])) and (not same_values(after_probes, before_probes)),
              f"{before_parameters[name]} -> {edited['parameters'][name]}, probes {before_probes} -> {after_probes}")
        editor.call("undo")
        undone = graph.node(node_id)
        check(f"{type_name}: undo restores parameters and output",
              same_values(undone["parameters"], before_parameters) and same_values(probes(undone), before_probes),
              f"{undone['parameters']} {probes(undone)}")
        editor.call("redo")
        redone = graph.node(node_id)
        check(f"{type_name}: redo reapplies parameters and output",
              same_values(redone["parameters"], after_parameters) and same_values(probes(redone), after_probes),
              f"{redone['parameters']} {probes(redone)}")

    # A float value node drives the sphere's radius pin; the probe at the origin reads -radius.
    sphere_node = graph.node(sphere)
    radius_pins = [pin for pin in sphere_node["inputs"] if pin["key"] == FLOAT_KEY]
    if radius_pins:
        value = graph.add("float")["id"]
        graph.set_parameters(value, {"value": 0.7})
        graph.connect(value, 0, sphere, radius_pins[0]["slot"])
        driven = graph.node(sphere)
        check("sdf3d_sphere: a connected value pin overrides the radius parameter",
              same_values(probes(driven)[0], -0.7), f"probes={probes(driven)}")
    else:
        check("sdf3d_sphere has a float value pin", False, f"{sphere_node['inputs']}")

    # Multi-link union: with a unconnected (distance 100), a union boolean outputs b = min(box, sphere).
    if "sdf3d_boolean" in types:
        boolean = graph.add("sdf3d_boolean")
        b_pins = [pin for pin in boolean["inputs"] if (pin["key"] == SDF_FUNCTION_KEY) and pin["multi_link"]]
        if b_pins:
            graph.connect(box, 0, boolean["id"], b_pins[0]["slot"])
            graph.connect(sphere, 0, boolean["id"], b_pins[0]["slot"])
            expected = [min(a, b) for a, b in zip(probes(graph.node(box)), probes(graph.node(sphere)))]
            actual = probes(graph.node(boolean["id"]))
            check("multi-link input accumulates as a union", same_values(actual, expected), f"{actual} vs {expected}")
        else:
            check("sdf3d_boolean has a multi-link input", False, f"{boolean['inputs']}")

    # Save and load: the reloaded graph has the same nodes, parameters, links and outputs.
    saved_signature = graph_signature(graph.get())
    work_directory = tempfile.mkdtemp(prefix="sdf_function_verify_")
    try:
        path = os.path.join(work_directory, "sdf_function_verify.glb")
        job = wait_for_save(editor.call, editor.call("save_scene", {"scene_name": scene, "path": path}))
        check("save_scene writes the scene", isinstance(job, dict) and (job.get("state") == "done") and os.path.isfile(path), f"{job}")
        editor.call("load_scene", {"path": path})
        loaded = wait_scene(editor, "sdf_function_verify")
        check("load_scene opens the saved scene", loaded, f"{editor.scene_names()}")
        if loaded:
            editor.call("set_geometry_graph_target", {"graph_mesh": GRAPH_NAME, "scene_name": "sdf_function_verify"})
            reloaded = graph.get()
            loaded_signature = graph_signature(reloaded)
            check("reloaded graph matches the saved one (types, parameters, links, outputs)",
                  (len(reloaded["nodes"]) == len(saved_signature[0])) and same_values(loaded_signature[0], saved_signature[0])
                  and (loaded_signature[1] == saved_signature[1]),
                  f"nodes {len(saved_signature[0])} -> {len(reloaded['nodes'])}, links {len(saved_signature[1])} -> {len(loaded_signature[1])}")
    finally:
        shutil.rmtree(work_directory, ignore_errors=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=DEFAULT_EDITOR)
    parser.add_argument("--only-nodes", action="store_true", help="run only the nodes group")
    args = parser.parse_args()
    run_all = not args.only_nodes

    editor = Editor(args.editor)
    try:
        if run_all or args.only_nodes:
            run_nodes(editor)
    finally:
        editor.stop()
    failed = [label for label, ok in pav.RESULTS if not ok]
    print(f"\n{len(pav.RESULTS) - len(failed)}/{len(pav.RESULTS)} checks passed")
    for label in failed:
        print(f"  FAILED: {label}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
