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
is edited, the output's probe distances or ids change, and undo / redo restore both
the parameters and the output; no node reports a warning. A float set past
its range is clamped. A float value node drives the sphere's radius
pin. Multi-link accumulation on a boolean's b input is the union of the
links. Every type also feeds one shared sdf_rasterize -> sdf_mesh -> output
chain (auto box) and the mesh is non-empty; a type whose function is
unbounded and leaves no surface in the fallback box is skipped and named.
The scene is saved and loaded back: the reloaded graph has the same node
types, parameters, links and outputs.

Group rasterize (--only-rasterize, OpenVDB builds): sdf_rasterize with the
auto box (a too-small explicit box is ignored while auto is on), the
"unbounded function" warning from sdf3d_plane, clipped and its warning with a
too-small explicit box, a box within twice the narrow band (no output, a
warning), the voxel-count cap (no output, a warning, the editor
keeps running), the unbounded warning kept through an edit of an unrelated
node, undo / redo of a box edit, and one render_scene_image of a
smooth union of a box and a translated sphere through sdf_mesh.

Group preview (--only-preview, OpenVDB builds): a smooth union feeds both
sdf_raymarch and sdf_rasterize -> sdf_mesh -> output; render_scene_image
with only the raymarch (the mesh cut from the output) and with only the mesh
(the raymarch input cut), each also as a linear base color debug render
whose uncovered pixels are NaN; the two silhouettes (decoded in pure Python)
overlap by at least 97 % (intersection over union). A sphere radius edit
changes the raymarched image and its undo gives the first image again.

Group profiles (--only-profiles): sdf2d_circle -> sdf3d_revolution and sdf2d_box ->
sdf3d_extrusion each give a non-empty mesh through sdf_rasterize -> sdf_mesh;
a boolean of two profiles feeds a revolution; the 2D nodes report dimension 2.
The D6 rule: a 2D function on a 3D-only input shows the warning on the node
(get_geometry_graph) and gives an empty output; a 2D and a 3D function linked
to one multi-link input, or to the two inputs of a boolean, do the same; the
D6 warnings stay through an edit of a node that does not feed them. An
sdf_raymarch fed a 2D profile shows its warning and draws nothing (a linear
debug render covers no pixel), while a sphere on the same sink draws.

Group grids (--only-grids, OpenVDB builds): an sdf_sphere grid feeds
sdf_function_from_grid, whose function reports the narrow band
(clamp_distance) and shows no preview warning (its thumbnail is raymarched);
sdf3d_smoothboolean of it and an sdf3d_box feeds sdf_rasterize -> sdf_mesh
-> output and the mesh is non-empty, its trusted band the band less 5 k / 4;
a smoothness k beyond the band gives the smooth boolean the band warning and
no output (doc/erhe/sdf.md "Trusted band"), and undo takes the warning away.
The band reaches a smooth boolean through a multi-link b input and through
sdf3d_translate; sdf3d_rounded narrows it, or with a radius beyond it warns
and gives no output. An sdf_raymarch fed a grid function shows no warning
on the sink and draws. The D18 cases of doc/plans/geometry_graph/nanovdb_preview.md
follow: one capture_screenshot of the graph window (the grid thumbnail,
r2_thumbnail.png in --preview-dir); a voxelized box grid function through
sdf_raymarch against the same grid through sdf_mesh, and a smooth boolean of
a grid function and a sphere through sdf_raymarch against sdf_rasterize ->
sdf_mesh, each with silhouettes overlapping by at least 97 % (the helpers of
the preview group; r2_case2_*.png, r2_case3_*.png); a smooth union of two
grid functions of different voxel sizes that draws with no sink warning; and
the "uploaded sdf_buffer" / "released sdf_buffer" lines of the log after
a marker: no upload for a parameter edit downstream of the grid, one upload
and one release for a voxel size edit upstream, and the first image back
after its undo.

Group curves (--only-curves): create_curve makes a closed square of corner
points in its local xy plane and sdf2d_from_curve binds it by name
(geometry_graph_set_parameter "curve"); the output is a 2D function with no
warning, and sdf3d_extrusion -> sdf_rasterize -> sdf_mesh -> output gives a
non-empty mesh. set_curve to a larger square changes the probe distances
with no graph call (the node re-captures on curve_changed; the check polls
get_geometry_graph until the change shows), and undo restores them. An open
curve gives the warning and no output. A 100-point star takes the 64-sample
arc-length path (its tips are cut, so its bounds drop); a curve off its
local xy plane warns and gives its projection. Deleting the bound curve
gives the "not found" warning and no output, and undo binds it again. The
scene saved and loaded back binds the curve by name with the same probe
distances.

Group responsive (--only-responsive, OpenVDB builds; D27 of
doc/plans/geometry_graph/nanovdb_preview.md): a grid tree (sdf_sphere ->
sdf_function_from_grid) is built with tools that do not wait for the
evaluation, then get_async_status is polled, each reply timed, until the
"built thumbnail program" line of the tree's thumbnail appears in
the log (120 s). One get_geometry_graph sent on its own thread at
the start defers until the run is done (R6): get_async_status answers
meanwhile, and its reply follows the line and carries the grid function
without warnings. No reply takes longer than 1 s, the line names a
worker thread (a device with worker contexts: every Vulkan build), and the
thumbnail then draws (one capture_screenshot, responsive_thumbnail.png in
--preview-dir). The compile milliseconds are printed. The group needs a
cold start, checked before the editor launches: no spirv_cache/ and no
pipeline_cache/ in the repository root and MESA_SHADER_CACHE_DISABLE=true.
The tree then feeds an sdf_raymarch bound to a scene node and draws in
render_scene_image. The group runs first in its editor, which has met no
format, so a task logs "built lit variant" for the tree's lit
program and the capture renders again (D24, D26). get_async_status then
reports raymarch_variants 0.

Group materials (--only-materials; doc/editor/geometry_nodes.md "Viewport preview"): sdf_raymarch has
a function input and eight material inputs; with none linked,
get_geometry_graph reports the scene's default material for all eight ids. A
`material` node outputs the material it names; linked to `material 0` it
shades every unlinked id, and a second one of another BxDF model on
`material 3` gives the BxDF model warning that names both. The sink is bound to a
scene node (its materials join the forward material set). Removing the sink
and undoing the removal reports the same eight names. The scene saved and
loaded back keeps the material nodes' materials by name and the sink's names.

Group shadows (--only-shadows; doc/editor/geometry_nodes.md "Viewport preview"): an sdf3d_sphere
on an sdf_raymarch bound to a node above a ground box, and a mesh sphere of
the same size, shown one at a time under the hard shadow filter, for a
directional, a spot and a point light (render_scene_image). 1. The ground
pixels the SDF shadows (at most half as bright as without a caster) differ
from the mesh sphere's in at most 2 % of the mesh shadow; the PNGs
shadows_<light>_sdf_vs_mesh.png in --preview-dir show both side by side.
2. Seen close up, under 0.1 % of the SDF pixels that face the light
(n . l > 0.1, twice the receiver plane's grazing limit) have a shadow
visibility (shader_debug 30 of that light) below 0.5. 3. Moving the bound node 0.4 in x moves the
directional shadow's centroid by 0.4 (within 0.1). 4. With the three lights
at once in the viewport showing the scene, nothing changing keeps every
shadow pass (draw counts unchanged, passes cached), and the viewport
captured with and without the shadow map cache is identical above the
status bar (scripts/shadow_map_cache_check.py's condition).

Group lit (--only-lit; doc/editor/geometry_nodes.md "Viewport preview"): the lit raymarched
viewport, every image by render_scene_image. 1. An sdf3d_sphere on the sink
against a mesh sphere through the output node, same material and lights: the
mean absolute linear color difference is at most 8 / 255 over the pixels both
cover, two pixels inside the silhouette. 2. Two sdf3d_color subtrees with a red
and a blue material: both colors cover pixels. 3. A base color edit of a linked
material changes the image and adds no evaluation run (the editor.graph_editor
trace lines "evaluating node"). 4. Adding a light changes the image once
nothing is pending. 5. A mesh box between a shadow casting light and the SDF
darkens pixels of the SDF. In 4 and 5 the SDF covers, after the change, within
2 % of the pixels it covered before (a coverage render, shader_debug 37), so
a vanished function does not pass. 6. An undone parameter edit gives the first
image again, bit for bit: each render_scene_image is a fresh one-frame chain
with no temporal effect, and the undo restores the source the cached program
was built for. 7. A grid tree (sdf_function_from_grid, OpenVDB builds) draws lit. 8. A
material with a base color texture (a glTF's uniform color PNG) shows
the texture on the SDF: the image differs from the one without it, its mean
color lies within 8 / 255 of the texture's, and binding adds no evaluation run;
a Graph Texture of the same color in the slot shows the same color.

Group pick (--only-pick; doc/editor/geometry_nodes.md "Viewport preview"): the shadows
group's scene (the mesh sphere hidden) in its viewport, each case by pick_at,
called again frame by frame until the id pass's readback names the expected
node or a timeout passes. 1. The pixel at the SDF sphere's centre hovers the
content slot with the bound node, its position within 0.01 of the sphere's
surface. 2. A pixel beside the sphere hovers the ground. 3. A mesh box between
the camera and the SDF hovers the box. 4. A pick at the sphere then selects the
bound node (mouse_click, the selection tool's click). 5. With the bound node
hidden the pixel hovers the ground behind it.

Group output (--only-output; doc/editor/geometry_nodes.md "SDF"): an
sdf3d_sphere feeds an sdf_function_output of a Graph Mesh that no scene node
uses (get_graph_meshes reports the publication). The node publishes the
sphere's function under its name after evaluation; a radius edit republishes
the new tree; a rename publishes under the new name and withdraws the old one
(two messages); removing the node withdraws the publication and undo restores
it; deleting the Graph Mesh takes it and its publication out of the scene and
undo brings both back. The scene saved and loaded back publishes again with
no window targeting the reloaded Graph Mesh. A Graph Mesh whose output node
names a material of a new scene bakes with it, and closing that scene leaves
no item alive (the scene-close leak watchdog reports all released).

Usage: python3 scripts/sdf_function_verify.py [--editor <path>] [--only-nodes] [--only-rasterize] [--only-preview] [--only-profiles] [--only-grids] [--only-curves] [--only-responsive] [--only-materials] [--only-shadows] [--only-lit] [--only-pick] [--only-output] [--image <png>] [--preview-dir <dir>]
Exit code 0 = every check passed.
"""

import argparse
import math
import os
import re
import shutil
import struct
import sys
import tempfile
import threading
import time
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402

import prepared_asset_verify as pav  # noqa: E402
from erhe_mcp import wait_for_save  # noqa: E402
from prepared_asset_verify import Editor, check  # noqa: E402

DEFAULT_EDITOR = editor_build.default_editor()
SDF_FUNCTION_KEY = 12
FLOAT_KEY        = 2
BOOL_KEY         = 4
SDF_KEY          = 11
MATERIAL_KEY     = 8
MATERIAL_PINS    = 8
CATEGORY         = "SDF Function"
GRAPH_NAME       = "SDF Function Nodes"
TOLERANCE        = 1.0e-5
PROFILE_INPUT_TYPES = ("sdf3d_revolution", "sdf3d_extrusion")
# The five probe points see no difference between the x and y extrusion of the default box profile, so its edit check uses d.
EDITED_PARAMETER = {"sdf3d_extrusion": "d"}
CURVE_BOUND_TYPES = ("sdf2d_from_curve",)
SINK_TYPES = ("sdf_function_output",)  # no function output: the output group covers it


BARRIER_TIMEOUT = 120.0


class Graph:
    """The geometry_graph_* tools on the Graph Mesh the window targets."""

    def __init__(self, editor):
        self.editor = editor

    def call(self, tool, arguments=None):
        return self.editor.call(tool, arguments)

    def add(self, type_name):
        return self.call("geometry_graph_add_node", {"type": type_name})

    def connect(self, source, source_slot, sink, sink_slot):
        self.call("geometry_graph_connect", {
            "source_node_id": source, "source_slot": source_slot, "sink_node_id": sink, "sink_slot": sink_slot
        })

    def set_parameters(self, node_id, parameters):
        return self.call("geometry_graph_set_parameter", {"node_id": node_id, "parameters": parameters})

    def get(self):
        """Waits for the graph evaluation to finish (get_geometry_graph is the barrier); a run that
        builds raymarch programs cold takes several seconds per program."""
        return self.editor.call("get_geometry_graph", timeout_s=BARRIER_TIMEOUT)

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


def probe_samples(node):
    """Distances and material ids at the probe points: an id-only edit (sdf3d_color) changes the function too."""
    payload = output_payload(node)
    return [payload.get("probe_distances", []), payload.get("probe_ids", [])]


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


def stepped(value):
    """A step of 0.1 away from a range end: a value set past the range is clamped."""
    return value - 0.1 if value > 0.5 else value + 0.1


def edited_value(value):
    """Another value of the parameter's JSON kind, inside every exemplar range."""
    if isinstance(value, bool):
        return not value
    if isinstance(value, int):
        return value + 1 if value == 0 else value - 1
    if isinstance(value, float):
        return stepped(value)
    if isinstance(value, list):
        return [stepped(value[0])] + value[1:]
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


def palette_types(editor, category_name=CATEGORY):
    for category in editor.call("get_geometry_graph_palette")["categories"]:
        if category["name"] == category_name:
            return [entry["type"] for entry in category["entries"]]
    return []


def has_rasterize(editor):
    return "sdf_grid_from_function" in palette_types(editor, "SDF Conversion")


class Mesh_chain:
    """function -> sdf_rasterize -> sdf_mesh -> output."""

    def __init__(self, graph):
        self.graph      = graph
        self.rasterize  = graph.add("sdf_grid_from_function")["id"]
        self.mesh       = graph.add("sdf_grid_to_mesh")["id"]
        self.output     = graph.add("output")["id"]
        graph.connect(self.rasterize, 0, self.mesh, 0)
        graph.connect(self.mesh, 0, self.output, 0)

    def feed(self, function_node):
        self.graph.connect(function_node, 0, self.rasterize, 0)

    def release(self, function_node):
        """Cuts the link of feed(): a later edit of the function then evaluates no mesh."""
        self.graph.call("geometry_graph_disconnect", {"source_node_id": function_node, "source_slot": 0, "sink_node_id": self.rasterize, "sink_slot": 0})

    def state(self):
        """(rasterize node, sdf payload, clipped payload, mesh payload) after evaluation."""
        graph = self.graph.get()
        nodes = {node["id"]: node for node in graph["nodes"]}
        rasterize = nodes[self.rasterize]
        payloads = rasterize.get("output_payloads", [{}, {}])
        return rasterize, payloads[0], payloads[1], output_payload(nodes[self.mesh])


def vertex_count(payload):
    return payload.get("vertex_count", 0) if payload.get("type") == "geometry" else 0


def warnings_of(node):
    return node.get("warnings", [])


def has_warning(node, prefix):
    return any(warning.startswith(prefix) for warning in warnings_of(node))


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

    categories = {
        category["name"]: {entry["type"]: entry for entry in category["entries"]}
        for category in editor.call("get_geometry_graph_palette")["categories"]
    }
    expected_entries = [
        ("Mesh Primitives", "mesh_sphere", "Mesh Sphere", None),
        ("Mesh Combine", "mesh_boolean", "Mesh Boolean", None),
        (CATEGORY, "sdf3d_sphere", "SDF Function Sphere", "Primitives"),
        (CATEGORY, "sdf3d_boolean", "SDF Function Boolean", "Booleans"),
        (CATEGORY, "sdf3d_twist", "SDF Function Twist", "Domain operations"),
        ("Output", "sdf_raymarch", "SDF Raymarch", None),
    ]
    if has_rasterize(editor):
        expected_entries += [
            ("Grid SDF", "sdf_grid_sphere", "Grid SDF Sphere", None),
            ("Grid SDF", "sdf_grid_boolean", "Grid SDF Boolean", None),
            ("SDF Conversion", "sdf_grid_from_function", "SDF Function to Grid", None),
        ]
    for category, type_name, label, menu_group in expected_entries:
        entry = categories.get(category, {}).get(type_name, {})
        check(f"{type_name}: create menu category, label and subgroup match",
              entry.get("label") == label and entry.get("menu_group") == menu_group, str(entry))

    types = palette_types(editor)
    check(f"palette category '{CATEGORY}' lists the function nodes", len(types) > 0, f"{types}")
    if ("sdf3d_sphere" not in types) or ("sdf3d_box" not in types):
        check("palette has sdf3d_sphere and sdf3d_box (input sources)", False, f"{types}")
        return

    box    = graph.add("sdf3d_box")["id"]
    sphere = graph.add("sdf3d_sphere")["id"]
    # The profile sources of the nodes whose input takes a 2D function only (D6).
    profile_box    = graph.add("sdf2d_box")["id"]    if "sdf2d_box"    in types else None
    profile_circle = graph.add("sdf2d_circle")["id"] if "sdf2d_circle" in types else None
    chain  = Mesh_chain(graph) if has_rasterize(editor) else None
    unbounded_skipped = []

    for type_name in types:
        if type_name in CURVE_BOUND_TYPES:
            continue  # its output needs a bound scene curve: the curves group covers it
        if type_name in SINK_TYPES:
            continue
        added = graph.add(type_name)
        node_id = added["id"]
        outputs = added["outputs"]
        check(f"{type_name}: node type and one sdf_function output",
              (added.get("type") == type_name) and (len(outputs) == 1) and (outputs[0]["key"] == SDF_FUNCTION_KEY),
              f"type={added.get('type')} outputs={outputs}")

        function_inputs = [pin for pin in added["inputs"] if pin["key"] == SDF_FUNCTION_KEY]
        first_source, second_source = (profile_box, profile_circle) if (type_name in PROFILE_INPUT_TYPES) else (box, sphere)
        for pin in function_inputs:
            source = first_source if pin["slot"] == 0 else second_source
            graph.connect(source, 0, node_id, pin["slot"])
            if pin["multi_link"]:
                graph.connect(first_source if source == second_source else second_source, 0, node_id, pin["slot"])
        node = graph.node(node_id)
        expected_links = [2 if pin["multi_link"] else 1 for pin in function_inputs]
        actual_links = [pin["link_count"] for pin in node["inputs"] if pin["key"] == SDF_FUNCTION_KEY]
        payload = output_payload(node)
        check(f"{type_name}: inputs connected, output is a function",
              (actual_links == expected_links) and (payload.get("type") == "sdf_function") and (len(probes(node)) == 5),
              f"links={actual_links} payload={payload}")
        check(f"{type_name}: no warnings with matching inputs", not warnings_of(node), f"warnings={warnings_of(node)}")

        # sdf_rasterize takes 3D functions only: a profile output has no mesh chain.
        if (chain is not None) and (payload.get("dimension", 3) == 3):
            chain.feed(node_id)
            _, sdf_payload, _, mesh_payload = chain.state()
            if (not payload.get("bounded", True)) and (vertex_count(mesh_payload) == 0):
                unbounded_skipped.append(type_name)
            else:
                check(f"{type_name}: sdf_rasterize -> sdf_mesh -> output gives a non-empty mesh",
                      vertex_count(mesh_payload) > 0, f"sdf={sdf_payload} mesh={mesh_payload}")
            chain.release(node_id)

        parameters = node["parameters"]
        if not parameters:
            continue
        name = EDITED_PARAMETER.get(type_name, next(iter(parameters)))
        before_parameters = parameters
        before_probes = probe_samples(node)
        edited = graph.set_parameters(node_id, {name: edited_value(parameters[name])})
        after_node = graph.node(node_id)
        after_parameters = after_node["parameters"]
        after_probes = probe_samples(after_node)
        check(f"{type_name}: editing '{name}' changes the parameter and the function",
              (not same_values(after_parameters[name], before_parameters[name])) and (not same_values(after_probes, before_probes)),
              f"{before_parameters[name]} -> {edited['parameters'][name]}, probes {before_probes} -> {after_probes}")
        editor.call("undo")
        undone = graph.node(node_id)
        check(f"{type_name}: undo restores parameters and output",
              same_values(undone["parameters"], before_parameters) and same_values(probe_samples(undone), before_probes),
              f"{undone['parameters']} {probe_samples(undone)}")
        editor.call("redo")
        redone = graph.node(node_id)
        check(f"{type_name}: redo reapplies parameters and output",
              same_values(redone["parameters"], after_parameters) and same_values(probe_samples(redone), after_probes),
              f"{redone['parameters']} {probe_samples(redone)}")

    if chain is not None:
        print(f"  mesh chain skipped (unbounded, no surface in the fallback box): {unbounded_skipped or 'none'}")

    # A loaded float is clamped to the descriptor range (sdf3d_sphere r: 0 .. 1).
    clamped = graph.add("sdf3d_sphere")["id"]
    graph.set_parameters(clamped, {"r": 50.0})
    clamped_r = graph.node(clamped)["parameters"].get("r")
    check("sdf3d_sphere: a set radius past the range is clamped to its maximum",
          same_values(clamped_r, 1.0), f"r={clamped_r}")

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


def run_rasterize(editor, image_path):
    editor.call("reset_editor_state")
    editor.wait_idle()
    if not has_rasterize(editor):
        check("palette category 'SDF' lists sdf_rasterize (an OpenVDB build)", False, f"{palette_types(editor, 'SDF')}")
        return
    scene = new_scene(editor)
    editor.call("create_graph_mesh", {"name": GRAPH_NAME, "scene_name": scene})
    graph = Graph(editor)

    added = graph.add("sdf_grid_from_function")
    check("sdf_rasterize: one function input, sdf and clipped bool outputs",
          ([pin["key"] for pin in added["inputs"]] == [SDF_FUNCTION_KEY])
          and ([pin["key"] for pin in added["outputs"]] == [SDF_KEY, BOOL_KEY]),
          f"inputs={added['inputs']} outputs={added['outputs']}")

    # Auto box: the sphere (r 0.4) meshes unclipped; a too-small explicit box is ignored while auto is on.
    sphere = graph.add("sdf3d_sphere")["id"]
    chain = Mesh_chain(graph)
    chain.feed(sphere)
    graph.set_parameters(chain.rasterize, {"size": [0.6, 0.6, 0.6]})
    node, sdf, clipped, mesh = chain.state()
    check("auto box: sphere rasterizes, not clipped, no warning",
          (sdf.get("type") == "sdf") and (sdf.get("active_voxel_count", 0) > 0) and (clipped.get("value") is False)
          and (vertex_count(mesh) > 0) and (not warnings_of(node)),
          f"sdf={sdf} clipped={clipped} mesh={mesh} warnings={warnings_of(node)}")
    auto_voxels = sdf.get("active_voxel_count", 0)

    # Clipped: the same too-small box, auto off.
    graph.set_parameters(chain.rasterize, {"auto_box": False})
    node, sdf, clipped, mesh = chain.state()
    check("explicit too-small box: clipped is true, with the warning, the cut shape still meshes",
          (clipped.get("value") is True) and has_warning(node, "Shape clipped by the box") and (vertex_count(mesh) > 0),
          f"clipped={clipped} mesh={mesh} warnings={warnings_of(node)}")

    # A box axis within twice the narrow band (0.3 m at voxel size 0.05) is refused with a warning.
    graph.set_parameters(chain.rasterize, {"size": [0.6, 0.25, 0.6]})
    small_node, small_sdf, small_clipped, small_mesh = chain.state()
    check("box smaller than the narrow band: no output, a warning",
          (small_sdf.get("type") == "empty") and (small_clipped.get("type") == "empty") and (vertex_count(small_mesh) == 0)
          and has_warning(small_node, "Box smaller than the narrow band"),
          f"sdf={small_sdf} warnings={warnings_of(small_node)}")
    graph.set_parameters(chain.rasterize, {"size": [0.6, 0.6, 0.6]})
    node, sdf, clipped, mesh = chain.state()

    # Undo / redo of a box edit.
    before_parameters = node["parameters"]
    before_outputs = (sdf, clipped, mesh)
    graph.set_parameters(chain.rasterize, {"size": [2.0, 2.0, 2.0]})
    node, sdf, clipped, mesh = chain.state()
    after_parameters = node["parameters"]
    after_outputs = (sdf, clipped, mesh)
    check("box edit: a covering box unclips the sphere",
          (clipped.get("value") is False) and (sdf.get("active_voxel_count") == auto_voxels) and (not warnings_of(node)),
          f"clipped={clipped} voxels={sdf.get('active_voxel_count')} (auto {auto_voxels}) warnings={warnings_of(node)}")
    editor.call("undo")
    node, sdf, clipped, mesh = chain.state()
    check("undo restores the box and the clipped output",
          same_values(node["parameters"], before_parameters) and same_values((sdf, clipped, mesh), before_outputs),
          f"{node['parameters']} clipped={clipped}")
    editor.call("redo")
    node, sdf, clipped, mesh = chain.state()
    check("redo reapplies the box edit",
          same_values(node["parameters"], after_parameters) and same_values((sdf, clipped, mesh), after_outputs),
          f"{node['parameters']} clipped={clipped}")

    # Voxel cap: a 10 m box at the smallest voxel size gives no output and a warning, never a fatal.
    graph.set_parameters(chain.rasterize, {"voxel_size": 0.005, "size": [10.0, 10.0, 10.0]})
    node, sdf, clipped, mesh = chain.state()
    check("voxel cap: no output, a warning",
          (sdf.get("type") == "empty") and (clipped.get("type") == "empty") and (vertex_count(mesh) == 0)
          and has_warning(node, "Box too large for the voxel size"),
          f"sdf={sdf} clipped={clipped} warnings={warnings_of(node)}")
    graph.set_parameters(chain.rasterize, {"voxel_size": 0.05, "size": [2.0, 2.0, 2.0], "auto_box": True})
    node, sdf, clipped, mesh = chain.state()
    check("back under the cap the node rasterizes again",
          (sdf.get("type") == "sdf") and (vertex_count(mesh) > 0) and (not warnings_of(node)),
          f"sdf={sdf} warnings={warnings_of(node)}")

    # Unbounded: sdf3d_plane with auto falls back to the explicit box and is cut flat by it.
    plane = graph.add("sdf3d_plane")["id"]
    chain.feed(plane)
    node, sdf, clipped, mesh = chain.state()
    plane_payload = output_payload(graph.node(plane))
    check("sdf3d_plane: unbounded warning, the box is used, cut shape meshes and is clipped",
          (plane_payload.get("bounded") is False) and has_warning(node, "Unbounded function, using the box")
          and (clipped.get("value") is True) and (vertex_count(mesh) > 0),
          f"bounded={plane_payload.get('bounded')} clipped={clipped} mesh={mesh} warnings={warnings_of(node)}")
    # A run in which the rasterize node stays clean keeps its warning: edit the unlinked sphere.
    graph.set_parameters(sphere, {"r": 0.35})
    node, _, _, _ = chain.state()
    check("an edit of an unrelated node keeps the unbounded warning",
          has_warning(node, "Unbounded function, using the box"), f"warnings={warnings_of(node)}")

    # Smooth union of a box and a translated sphere, rendered through sdf_mesh.
    box = graph.add("sdf3d_box")["id"]
    ball = graph.add("sdf3d_sphere")["id"]
    graph.set_parameters(ball, {"r": 0.25})
    move = graph.add("sdf3d_translate")["id"]
    graph.set_parameters(move, {"x": 0.3, "y": 0.25, "z": 0.0})
    graph.connect(ball, 0, move, 0)
    union = graph.add("sdf3d_smoothboolean")
    function_slots = [pin["slot"] for pin in union["inputs"] if pin["key"] == SDF_FUNCTION_KEY]
    graph.connect(box, 0, union["id"], function_slots[0])
    graph.connect(move, 0, union["id"], function_slots[1])
    graph.set_parameters(chain.rasterize, {"voxel_size": 0.01})
    chain.feed(union["id"])
    node, sdf, clipped, mesh = chain.state()
    check("smooth union: meshes unclipped", (clipped.get("value") is False) and (vertex_count(mesh) > 0),
          f"clipped={clipped} mesh={mesh} warnings={warnings_of(node)}")
    # A scene node sources its mesh from the Graph Mesh; a point light shows the shape.
    editor.call("create_node", {"name": "sdf union", "scene_name": scene})
    editor.wait_idle()
    editor.call("set_node_graph_mesh", {"scene_name": scene, "node_name": "sdf union", "graph_mesh": GRAPH_NAME})
    editor.call("create_light", {"scene_name": scene, "type": "point", "position": [1.5, 2.0, 2.0], "intensity": 20.0, "cast_shadow": False})
    graph.get()
    editor.wait_idle()
    os.makedirs(os.path.dirname(os.path.abspath(image_path)), exist_ok=True)
    if os.path.isfile(image_path):
        os.remove(image_path)
    camera = {"eye": [1.2, 0.9, 1.5], "target": [0.1, 0.05, 0.0], "fov_y_degrees": 40.0, "near": 0.05, "far": 50.0}
    editor.call("render_scene_image", {"scene": scene, "camera": camera, "width": 480, "height": 360, "output": "png", "path": image_path})
    check("render_scene_image writes the smooth union PNG", os.path.isfile(image_path) and (os.path.getsize(image_path) > 0), image_path)
    print(f"  smooth union image: {image_path}")


def decode_png(path):
    """(width, height, rows of RGBA tuples) of an 8-bit RGB / RGBA PNG, in pure Python."""
    with open(path, "rb") as file:
        data = file.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG")
    position = 8
    width = height = color_type = 0
    idat = b""
    while position < len(data):
        length = struct.unpack(">I", data[position:position + 4])[0]
        kind = data[position + 4:position + 8]
        body = data[position + 8:position + 8 + length]
        position += 12 + length
        if kind == b"IHDR":
            width, height, bit_depth, color_type = struct.unpack(">IIBB", body[:10])
            if (bit_depth != 8) or (color_type not in (2, 6)):
                raise ValueError(f"{path}: bit depth {bit_depth}, color type {color_type} not handled")
        elif kind == b"IDAT":
            idat += body
        elif kind == b"IEND":
            break
    channels = 4 if color_type == 6 else 3
    stride = width * channels
    raw = zlib.decompress(idat)
    rows = []
    previous = bytearray(stride)
    offset = 0
    for _ in range(height):
        filter_type = raw[offset]
        line = bytearray(raw[offset + 1:offset + 1 + stride])
        offset += 1 + stride
        for i in range(stride):
            left = line[i - channels] if i >= channels else 0
            up = previous[i]
            up_left = previous[i - channels] if i >= channels else 0
            if filter_type == 1:
                line[i] = (line[i] + left) & 0xFF
            elif filter_type == 2:
                line[i] = (line[i] + up) & 0xFF
            elif filter_type == 3:
                line[i] = (line[i] + ((left + up) >> 1)) & 0xFF
            elif filter_type == 4:
                estimate = left + up - up_left
                distances = (abs(estimate - left), abs(estimate - up), abs(estimate - up_left))
                predictor = left if distances[0] <= min(distances[1], distances[2]) else (up if distances[1] <= distances[2] else up_left)
                line[i] = (line[i] + predictor) & 0xFF
        rows.append(bytes(line))
        previous = line
    pixels = []
    for line in rows:
        pixels.append([tuple(line[x * channels:x * channels + 3]) for x in range(width)])
    return width, height, pixels


def pfm_coverage(path):
    """The set of (x, y) a surface covers in a render_scene_image linear debug render (NaN marks the background)."""
    with open(path, "rb") as file:
        data = file.read()
    header = []
    position = 0
    while len(header) < 3:
        end = data.index(b"\n", position)
        header.append(data[position:end].decode("ascii").strip())
        position = end + 1
    width, height = (int(value) for value in header[1].split())
    byte_order = "<" if float(header[2]) < 0.0 else ">"
    values = struct.unpack(f"{byte_order}{width * height * 3}f", data[position:position + (width * height * 12)])
    covered = set()
    for index in range(width * height):
        if not math.isnan(values[index * 3]):
            covered.add((index % width, index // width))
    return covered


def render_scene(editor, graph, scene, camera, image_dir, name, coverage=False):
    """The decoded PNG of render_scene_image; with coverage also the covered pixels of a base color debug render."""
    path = os.path.join(image_dir, name)
    if os.path.isfile(path):
        os.remove(path)
    graph.get()
    editor.wait_idle()
    editor.call("render_scene_image", {"scene": scene, "camera": camera, "width": 480, "height": 360, "output": "png", "path": path})
    ok = os.path.isfile(path) and (os.path.getsize(path) > 0)
    check(f"render_scene_image writes {name}", ok, path)
    pixels = decode_png(path)[2] if ok else None
    if not coverage:
        return pixels
    # Linear with a debug mode and no MSAA: the pixels no surface covers are NaN.
    pfm_path = os.path.splitext(path)[0] + ".pfm"
    if os.path.isfile(pfm_path):
        os.remove(pfm_path)
    editor.call("render_scene_image", {"scene": scene, "camera": camera, "width": 480, "height": 360, "output": "linear",
                                       "shader_debug": 37, "msaa_samples": 0, "path": pfm_path})
    pfm_ok = os.path.isfile(pfm_path)
    check(f"render_scene_image writes {os.path.basename(pfm_path)}", pfm_ok, pfm_path)
    return pixels, (pfm_coverage(pfm_path) if pfm_ok else None)


def check_silhouette_overlap(label, raymarch_set, mesh_set):
    """The raymarched and the meshed silhouettes overlap (intersection / union) by at least 97 %; returns the overlap."""
    if (raymarch_set is None) or (mesh_set is None):
        check(f"{label}: raymarched and meshed silhouettes overlap by at least 97 %", False, "no coverage image")
        return 0.0
    union_count = len(raymarch_set | mesh_set)
    overlap = (len(raymarch_set & mesh_set) / union_count) if union_count else 0.0
    print(f"  {label} silhouettes: raymarch {len(raymarch_set)} px, mesh {len(mesh_set)} px, overlap (intersection / union) {100.0 * overlap:.2f} %")
    check(f"{label}: raymarched and meshed silhouettes overlap by at least 97 %",
          (len(raymarch_set) > 1000) and (overlap >= 0.97),
          f"raymarch={len(raymarch_set)} mesh={len(mesh_set)} overlap={overlap:.4f}")
    return overlap


def run_preview(editor, image_dir):
    """sdf_raymarch beside sdf_rasterize -> sdf_mesh: the raymarched and the meshed silhouettes agree."""
    editor.call("reset_editor_state")
    editor.wait_idle()
    check("palette category 'Output' lists sdf_raymarch", "sdf_raymarch" in palette_types(editor, "Output"))
    if not has_rasterize(editor):
        check("palette category 'SDF' lists sdf_rasterize (an OpenVDB build)", False, f"{palette_types(editor, 'SDF')}")
        return
    scene = new_scene(editor)
    editor.call("create_graph_mesh", {"name": GRAPH_NAME, "scene_name": scene})
    graph = Graph(editor)

    added = graph.add("sdf_raymarch")
    check("sdf_raymarch: a function input, eight material inputs, no outputs",
          ([pin["key"] for pin in added["inputs"]] == [SDF_FUNCTION_KEY] + [MATERIAL_KEY] * MATERIAL_PINS) and (not added["outputs"]),
          f"inputs={added['inputs']} outputs={added['outputs']}")
    raymarch = added["id"]

    # Smooth union of a box and a translated sphere, as in the rasterize group.
    box = graph.add("sdf3d_box")["id"]
    ball = graph.add("sdf3d_sphere")["id"]
    graph.set_parameters(ball, {"r": 0.25})
    move = graph.add("sdf3d_translate")["id"]
    graph.set_parameters(move, {"x": 0.3, "y": 0.25, "z": 0.0})
    graph.connect(ball, 0, move, 0)
    union = graph.add("sdf3d_smoothboolean")
    function_slots = [pin["slot"] for pin in union["inputs"] if pin["key"] == SDF_FUNCTION_KEY]
    graph.connect(box, 0, union["id"], function_slots[0])
    graph.connect(move, 0, union["id"], function_slots[1])
    chain = Mesh_chain(graph)
    graph.set_parameters(chain.rasterize, {"voxel_size": 0.01})
    graph.set_parameters(raymarch, {"voxel_size": 0.01})
    chain.feed(union["id"])
    graph.connect(union["id"], 0, raymarch, 0)
    node, sdf, clipped, mesh = chain.state()
    check("smooth union: meshes unclipped", (clipped.get("value") is False) and (vertex_count(mesh) > 0),
          f"clipped={clipped} mesh={mesh} warnings={warnings_of(node)}")
    check("sdf_raymarch: no warning", not warnings_of(graph.node(raymarch)), f"{warnings_of(graph.node(raymarch))}")

    editor.call("create_node", {"name": "sdf union", "scene_name": scene})
    editor.wait_idle()
    editor.call("set_node_graph_mesh", {"scene_name": scene, "node_name": "sdf union", "graph_mesh": GRAPH_NAME})
    editor.call("create_light", {"scene_name": scene, "type": "point", "position": [1.5, 2.0, 2.0], "intensity": 20.0, "cast_shadow": False})
    graph.get()
    editor.wait_idle()

    os.makedirs(image_dir, exist_ok=True)
    camera = {"eye": [1.2, 0.9, 1.5], "target": [0.1, 0.05, 0.0], "fov_y_degrees": 40.0, "near": 0.05, "far": 50.0}

    def render(name, coverage=False):
        return render_scene(editor, graph, scene, camera, image_dir, name, coverage)

    # Raymarch only: the mesh chain is cut from the output, which then bakes empty.
    graph.editor.call("geometry_graph_disconnect", {"source_node_id": chain.mesh, "source_slot": 0, "sink_node_id": chain.output, "sink_slot": 0})
    raymarch_image, raymarch_set = render("6b_raymarch.png", coverage=True)

    # A parameter edit and its undo give the same image.
    graph.set_parameters(ball, {"r": 0.35})
    edited_image = render("6b_edited.png")
    editor.call("undo")
    undone_image = render("6b_undone.png")
    check("a parameter edit changes the raymarched image", (edited_image is not None) and (edited_image != raymarch_image))
    check("undo of the edit gives the first image again", (undone_image is not None) and (undone_image == raymarch_image))

    # Mesh only.
    graph.editor.call("geometry_graph_disconnect", {"source_node_id": union["id"], "source_slot": 0, "sink_node_id": raymarch, "sink_slot": 0})
    graph.connect(chain.mesh, 0, chain.output, 0)
    mesh_image, mesh_set = render("6b_mesh.png", coverage=True)
    if (raymarch_set is None) or (mesh_set is None):
        return
    check_silhouette_overlap("smooth union", raymarch_set, mesh_set)
    # Both shown: the two shapes depth-test against each other (an image to look at).
    graph.connect(union["id"], 0, raymarch, 0)
    render("6b_both.png")
    print(f"  preview images: {image_dir}")


def is_empty_output(node):
    return output_payload(node).get("type") != "sdf_function"


RAYMARCH_GRAPH_NAME = "SDF Raymarch Check"
RAYMARCH_CAMERA     = {"eye": [1.2, 0.9, 1.5], "target": [0.0, 0.0, 0.0], "fov_y_degrees": 40.0, "near": 0.05, "far": 50.0}


def raymarch_coverage(editor, scene, image_dir, name, timeout_s=10.0):
    """The pixels a linear base color debug render of the scene covers (no MSAA: uncovered pixels are NaN)."""
    os.makedirs(image_dir, exist_ok=True)
    path = os.path.join(image_dir, name)
    if os.path.isfile(path):
        os.remove(path)
    editor.wait_idle()
    editor.call("render_scene_image", {"scene": scene, "camera": RAYMARCH_CAMERA, "width": 320, "height": 240, "output": "linear",
                                       "shader_debug": 37, "msaa_samples": 0, "path": path}, timeout_s=timeout_s)
    return pfm_coverage(path) if os.path.isfile(path) else None


def check_raymarch_sink_refuses(editor, image_dir, label, build_function, expected_warning):
    """sdf_raymarch fed what it cannot show: the warning on the sink and nothing drawn; then a sphere draws."""
    scene = new_scene(editor)
    editor.call("create_graph_mesh", {"name": RAYMARCH_GRAPH_NAME, "scene_name": scene})
    graph = Graph(editor)
    raymarch = graph.add("sdf_raymarch")["id"]
    function = build_function(graph)
    graph.connect(function, 0, raymarch, 0)
    editor.call("create_node", {"name": "raymarch check", "scene_name": scene})
    editor.wait_idle()
    editor.call("set_node_graph_mesh", {"scene_name": scene, "node_name": "raymarch check", "graph_mesh": RAYMARCH_GRAPH_NAME})
    node, warned = wait_node(editor, graph, raymarch, lambda n: has_warning(n, expected_warning))
    check(f"sdf_raymarch fed {label}: the sink shows '{expected_warning}'", warned, f"{warnings_of(node)}")
    covered = raymarch_coverage(editor, scene, image_dir, "raymarch_refused.pfm")
    check(f"sdf_raymarch fed {label}: draws nothing", (covered is not None) and (len(covered) == 0),
          f"{None if covered is None else len(covered)} pixels")
    # The same sink and camera draw a sphere, so the empty image above is the refusal.
    editor.call("geometry_graph_disconnect", {"source_node_id": function, "source_slot": 0, "sink_node_id": raymarch, "sink_slot": 0})
    sphere = graph.add("sdf3d_sphere")["id"]
    graph.connect(sphere, 0, raymarch, 0)
    node, cleared = wait_node(editor, graph, raymarch, lambda n: not warnings_of(n))
    covered = raymarch_coverage(editor, scene, image_dir, "raymarch_sphere.pfm")
    check(f"... a sphere on the same sink draws", cleared and (covered is not None) and (len(covered) > 100),
          f"warnings={warnings_of(node)} pixels={None if covered is None else len(covered)}")


def run_profiles(editor, image_dir):
    editor.call("reset_editor_state")
    editor.wait_idle()
    scene = new_scene(editor)
    editor.call("create_graph_mesh", {"name": GRAPH_NAME, "scene_name": scene})
    graph = Graph(editor)

    types = palette_types(editor)
    needed = ("sdf2d_circle", "sdf2d_box", "sdf3d_revolution", "sdf3d_extrusion", "sdf3d_sphere", "sdf3d_rotate", "sdf3d_boolean")
    if not all(name in types for name in needed):
        check("palette has the profile nodes", False, f"{types}")
        return
    if not has_rasterize(editor):
        check("sdf_rasterize is in the palette (OpenVDB build)", False, "profiles group needs the OpenVDB build")
        return
    chain = Mesh_chain(graph)

    circle = graph.add("sdf2d_circle")["id"]
    graph.set_parameters(circle, {"r": 0.1})
    box    = graph.add("sdf2d_box")["id"]
    check("2D nodes report dimension 2",
          (output_payload(graph.node(circle)).get("dimension") == 2) and (output_payload(graph.node(box)).get("dimension") == 2),
          f"{output_payload(graph.node(circle))} {output_payload(graph.node(box))}")

    # circle -> revolution -> mesh: a ring of radius 0.25 around the z axis
    revolution = graph.add("sdf3d_revolution")["id"]
    graph.connect(circle, 0, revolution, 0)
    node = graph.node(revolution)
    check("sdf3d_revolution of a circle: a 3D function, no warning",
          (output_payload(node).get("dimension") == 3) and not warnings_of(node), f"{output_payload(node)} {warnings_of(node)}")
    chain.feed(revolution)
    _, sdf_payload, _, mesh_payload = chain.state()
    check("sdf2d_circle -> sdf3d_revolution -> sdf_rasterize -> sdf_mesh -> output gives a non-empty mesh",
          vertex_count(mesh_payload) > 0, f"sdf={sdf_payload} mesh={mesh_payload}")

    # box -> extrusion -> mesh
    extrusion = graph.add("sdf3d_extrusion")["id"]
    graph.connect(box, 0, extrusion, 0)
    node = graph.node(extrusion)
    check("sdf3d_extrusion of a box: a 3D function, no warning",
          (output_payload(node).get("dimension") == 3) and not warnings_of(node), f"{output_payload(node)} {warnings_of(node)}")
    chain.feed(extrusion)
    _, sdf_payload, _, mesh_payload = chain.state()
    check("sdf2d_box -> sdf3d_extrusion -> sdf_rasterize -> sdf_mesh -> output gives a non-empty mesh",
          vertex_count(mesh_payload) > 0, f"sdf={sdf_payload} mesh={mesh_payload}")

    # the dimension-any nodes keep the dimension of their inputs: boolean(circle, box) -> revolution
    boolean = graph.add("sdf3d_boolean")
    graph.connect(circle, 0, boolean["id"], 0)
    graph.connect(box,    0, boolean["id"], 1)
    node = graph.node(boolean["id"])
    check("sdf3d_boolean of two profiles is a 2D function, no warning",
          (output_payload(node).get("dimension") == 2) and not warnings_of(node), f"{output_payload(node)} {warnings_of(node)}")
    graph.connect(boolean["id"], 0, revolution, 0)
    chain.feed(revolution)
    _, sdf_payload, _, mesh_payload = chain.state()
    check("sdf3d_boolean(circle, box) -> sdf3d_revolution -> mesh is non-empty", vertex_count(mesh_payload) > 0, f"sdf={sdf_payload} mesh={mesh_payload}")
    for type_name in ("sdf3d_rounded", "sdf3d_translate"):
        added = graph.add(type_name)["id"]
        graph.connect(box, 0, added, 0)
        node = graph.node(added)
        check(f"{type_name} of a profile is a 2D function, no warning",
              (output_payload(node).get("dimension") == 2) and not warnings_of(node), f"{output_payload(node)} {warnings_of(node)}")

    # D6: a 2D function on a 3D-only input
    rotate = graph.add("sdf3d_rotate")["id"]
    graph.connect(circle, 0, rotate, 0)
    node = graph.node(rotate)
    check("a 2D function on sdf3d_rotate (3D only) shows the D6 warning",
          any(("needs" in warning) and ("3D" in warning) for warning in warnings_of(node)), f"{warnings_of(node)}")
    check("... and the output is empty", is_empty_output(node), f"{output_payload(node)}")
    chain.feed(rotate)
    _, _, _, mesh_payload = chain.state()
    check("... and the mesh chain gives no mesh", vertex_count(mesh_payload) == 0, f"{mesh_payload}")

    # D6: a 3D function on a profile-only input
    sphere = graph.add("sdf3d_sphere")["id"]
    wrong_revolution = graph.add("sdf3d_revolution")["id"]
    graph.connect(sphere, 0, wrong_revolution, 0)
    node = graph.node(wrong_revolution)
    check("a 3D function on sdf3d_revolution (2D only) shows the D6 warning",
          any(("needs" in warning) and ("2D" in warning) for warning in warnings_of(node)), f"{warnings_of(node)}")
    check("... and the output is empty", is_empty_output(node), f"{output_payload(node)}")

    # D6: a 2D and a 3D function linked to one multi-link input
    mixed = graph.add("sdf3d_boolean")["id"]
    graph.connect(circle, 0, mixed, 1)
    graph.connect(sphere, 0, mixed, 1)
    node = graph.node(mixed)
    check("a 2D and a 3D function on one multi-link input show the mix warning",
          any("mixes 2D and 3D" in warning for warning in warnings_of(node)), f"{warnings_of(node)}")
    check("... and the output is empty", is_empty_output(node), f"{output_payload(node)}")
    chain.feed(mixed)
    _, _, _, mesh_payload = chain.state()
    check("... and the mesh chain gives no mesh", vertex_count(mesh_payload) == 0, f"{mesh_payload}")

    # D6: a boolean given a 2D a and a 3D b
    split = graph.add("sdf3d_boolean")["id"]
    graph.connect(circle, 0, split, 0)
    graph.connect(sphere, 0, split, 1)
    node = graph.node(split)
    check("a 2D input a and a 3D input b of one boolean show the mix warning",
          any("mixes 2D and 3D" in warning for warning in warnings_of(node)) and is_empty_output(node), f"{warnings_of(node)} {output_payload(node)}")

    # A run in which the warned nodes stay clean keeps their warnings: edit the box profile, which feeds none of them.
    box_parameters = graph.node(box)["parameters"]
    name = next(iter(box_parameters))
    graph.set_parameters(box, {name: edited_value(box_parameters[name])})
    nodes = {node["id"]: node for node in graph.get()["nodes"]}
    kept = all(warnings_of(nodes[node_id]) for node_id in (rotate, wrong_revolution, mixed, split))
    check("an edit of an unrelated node keeps the D6 warnings", kept,
          f"{[warnings_of(nodes[node_id]) for node_id in (rotate, wrong_revolution, mixed, split)]}")

    check_raymarch_sink_refuses(editor, image_dir, "a 2D profile", lambda g: g.add("sdf2d_circle")["id"], "Input function needs a 3D function")


CURVE_WAIT_TIMEOUT = 60.0


def corner_square(half):
    corners = ((-half, -half), (half, -half), (half, half), (-half, half))
    return [{"position": [x, y, 0.0], "in": [0.0, 0.0, 0.0], "out": [0.0, 0.0, 0.0], "kind": "corner"} for x, y in corners]


def star_points(tips, outer, inner, z=0.0):
    """A closed star of 2 * tips corner points, the first a tip on +x."""
    points = []
    for i in range(2 * tips):
        angle = (2.0 * math.pi * i) / (2 * tips)
        radius = outer if (i % 2) == 0 else inner
        points.append({"position": [radius * math.cos(angle), radius * math.sin(angle), z], "in": [0.0, 0.0, 0.0],
                       "out": [0.0, 0.0, 0.0], "kind": "corner"})
    return points


def wait_node(editor, graph, node_id, condition, timeout=CURVE_WAIT_TIMEOUT):
    """Polls get_geometry_graph (the evaluation barrier) frame by frame until condition(node) holds."""
    deadline = time.monotonic() + timeout
    node = graph.node(node_id)
    while not condition(node):
        if time.monotonic() >= deadline:
            return node, False
        editor.wait_frames(1)
        node = graph.node(node_id)
    return node, True


def run_curves(editor):
    """sdf2d_from_curve: a scene curve as a 2D profile, re-captured on each path change."""
    editor.call("reset_editor_state")
    editor.wait_idle()
    scene = new_scene(editor)
    editor.call("create_graph_mesh", {"name": GRAPH_NAME, "scene_name": scene})
    graph = Graph(editor)

    types = palette_types(editor)
    if ("sdf2d_from_curve" not in types) or ("sdf3d_extrusion" not in types):
        check("palette has sdf2d_from_curve and sdf3d_extrusion", False, f"{types}")
        return
    if not has_rasterize(editor):
        check("sdf_rasterize is in the palette (OpenVDB build)", False, "curves group needs the OpenVDB build")
        return

    square = editor.call("create_curve", {"scene_name": scene, "name": "profile square", "closed": True, "points": corner_square(0.3)})
    profile = graph.add("sdf2d_from_curve")["id"]
    graph.set_parameters(profile, {"curve": "profile square"})
    node, _ = wait_node(editor, graph, profile, lambda n: output_payload(n).get("type") == "sdf_function")
    payload = output_payload(node)
    check("sdf2d_from_curve of a closed square: a 2D function, no warning",
          (payload.get("type") == "sdf_function") and (payload.get("dimension") == 2) and not warnings_of(node),
          f"{payload} {warnings_of(node)}")
    check("... its parameters name the curve", node["parameters"].get("curve") == "profile square", f"{node['parameters']}")
    # Half size 0.3: the origin lies 0.3 inside, (0.7, 0.05) 0.4 outside.
    first = probes(node)
    check("... probe distances of the square", (len(first) == 5) and same_values(first[0], -0.3) and same_values(first[4], 0.4), f"{first}")

    extrusion = graph.add("sdf3d_extrusion")["id"]
    graph.connect(profile, 0, extrusion, 0)
    chain = Mesh_chain(graph)
    chain.feed(extrusion)
    _, sdf_payload, _, mesh_payload = chain.state()
    check("sdf2d_from_curve -> sdf3d_extrusion -> sdf_rasterize -> sdf_mesh -> output gives a non-empty mesh",
          vertex_count(mesh_payload) > 0, f"sdf={sdf_payload} mesh={mesh_payload}")

    original_key = graph_mesh_entry(editor, scene, GRAPH_NAME)["baked_input_key"]
    check("the mesh from the curve profile publishes an input key", bool(original_key))

    # A path edit re-captures with no graph call; undo restores the first square.
    editor.call("set_curve", {"scene_name": scene, "curve_id": square["id"], "points": corner_square(0.5)})
    node, changed = wait_node(editor, graph, profile, lambda n: not same_values(probes(n), first))
    check("set_curve to a larger square changes the probe distances", changed and same_values(probes(node)[0], -0.5), f"{first} -> {probes(node)}")
    edited_key = graph_mesh_entry(editor, scene, GRAPH_NAME)["baked_input_key"]
    check("the curve path edit changes the published mesh key", bool(edited_key) and edited_key != original_key)
    editor.call("undo")
    node, restored = wait_node(editor, graph, profile, lambda n: same_values(probes(n), first))
    check("undo of set_curve restores the probe distances", restored, f"{probes(node)} vs {first}")
    check("undo of set_curve restores the published mesh key",
          bool(original_key) and graph_mesh_entry(editor, scene, GRAPH_NAME)["baked_input_key"] == original_key)

    # An open curve: the warning and no output.
    editor.call("create_curve", {"scene_name": scene, "name": "profile open", "points": corner_square(0.3)[:3]})
    open_profile = graph.add("sdf2d_from_curve")["id"]
    graph.set_parameters(open_profile, {"curve": "profile open"})
    node, _ = wait_node(editor, graph, open_profile, lambda n: any("is open" in warning for warning in warnings_of(n)))
    check("an open curve shows the warning", any("is open" in warning for warning in warnings_of(node)), f"{warnings_of(node)}")
    check("... and the output is empty", is_empty_output(node), f"{output_payload(node)}")

    # More than 64 draw points: 64 equal arc-length samples. A 50-tip star has tips at y 0.399; the
    # samples land on the tips at 0 and 180 degrees only, so the top of the profile's bounds drops to about 0.37.
    editor.call("create_curve", {"scene_name": scene, "name": "profile star", "closed": True, "points": star_points(50, 0.4, 0.2)})
    star = graph.add("sdf2d_from_curve")["id"]
    graph.set_parameters(star, {"curve": "profile star"})
    node, _ = wait_node(editor, graph, star, lambda n: output_payload(n).get("type") == "sdf_function")
    payload = output_payload(node)
    bounds_max = payload.get("bounds_max", [0.0, 0.0, 0.0])
    check("a curve of 100 draw points takes the arc-length resample path (a 2D function, tips cut)",
          (payload.get("dimension") == 2) and not warnings_of(node) and math.isclose(bounds_max[0], 0.4, abs_tol=1.0e-4)
          and (0.3 < bounds_max[1] < 0.385),
          f"{payload} {warnings_of(node)}")

    # A curve off its local xy plane: the warning and the projection as the output.
    tilted = corner_square(0.3)
    tilted[2]["position"][2] = 0.1
    editor.call("create_curve", {"scene_name": scene, "name": "profile tilted", "closed": True, "points": tilted})
    tilted_profile = graph.add("sdf2d_from_curve")["id"]
    graph.set_parameters(tilted_profile, {"curve": "profile tilted"})
    node, warned = wait_node(editor, graph, tilted_profile, lambda n: any("leaves its local xy plane" in warning for warning in warnings_of(n)))
    check("an out-of-plane curve warns and gives its projection", warned and not is_empty_output(node), f"{warnings_of(node)} {output_payload(node)}")

    # Deleting the bound curve: the missing-target state.
    editor.call("delete_nodes", {"scene_name": scene, "ids": [square["id"]]})
    node, missing = wait_node(editor, graph, profile, lambda n: any("not found" in warning for warning in warnings_of(n)))
    check("deleting the bound curve shows the missing curve", missing, f"{warnings_of(node)}")
    check("... and the output is empty", is_empty_output(node), f"{output_payload(node)}")
    check("an unresolved curve leaves the mesh publication unkeyed",
          graph_mesh_entry(editor, scene, GRAPH_NAME)["baked_input_key"] is None)
    editor.call("undo")
    node, rebound = wait_node(editor, graph, profile, lambda n: (not warnings_of(n)) and same_values(probes(n), first))
    check("undo of the delete binds the curve again", rebound, f"{warnings_of(node)} {probes(node)}")

    # Save and load: the loaded graph binds the curve by name again.
    saved_key = graph_mesh_entry(editor, scene, GRAPH_NAME)["baked_input_key"]
    work_directory = tempfile.mkdtemp(prefix="sdf_curve_verify_")
    try:
        path = os.path.join(work_directory, "sdf_curve_verify.glb")
        job = wait_for_save(editor.call, editor.call("save_scene", {"scene_name": scene, "path": path}))
        check("save_scene writes the scene with a bound sdf2d_from_curve", isinstance(job, dict) and (job.get("state") == "done") and os.path.isfile(path), f"{job}")
        editor.call("load_scene", {"path": path})
        loaded = wait_scene(editor, "sdf_curve_verify")
        check("load_scene opens the saved scene", loaded, f"{editor.scene_names()}")
        if loaded:
            editor.call("set_geometry_graph_target", {"graph_mesh": GRAPH_NAME, "scene_name": "sdf_curve_verify"})
            bound = [n for n in graph.get()["nodes"] if (n["type"] == "sdf2d_from_curve") and (n["parameters"].get("curve") == "profile square")]
            check("the loaded graph has the bound sdf2d_from_curve", len(bound) == 1, f"{[n['parameters'] for n in graph.get()['nodes']]}")
            if bound:
                node, restored = wait_node(editor, graph, bound[0]["id"], lambda n: (not warnings_of(n)) and same_values(probes(n), first))
                check("... it binds the loaded curve: the same probe distances, no warning", restored, f"{warnings_of(node)} {probes(node)}")
                loaded_key = graph_mesh_entry(editor, "sdf_curve_verify", GRAPH_NAME)["baked_input_key"]
                check("the reloaded curves produce the same mesh input key", bool(saved_key) and loaded_key == saved_key)
    finally:
        shutil.rmtree(work_directory, ignore_errors=True)


BAND_WARNING         = "Parameters use up the narrow band"
GRID_CAMERA          = {"eye": [1.2, 0.9, 1.5], "target": [0.1, 0.05, 0.0], "fov_y_degrees": 40.0, "near": 0.05, "far": 50.0}
LOG_WAIT_TIMEOUT     = 60.0


def log_offset():
    """The size of the log: the marker a later log_counts() reads from."""
    try:
        return os.path.getsize(pav.LOG_PATH)
    except OSError:
        return 0


def log_counts(offset):
    """(uploaded, released) sdf_buffer lines the editor wrote after the marker (Sdf_raymarch_renderer, D8)."""
    try:
        with open(pav.LOG_PATH, "rb") as handle:
            handle.seek(offset)
            text = handle.read().decode("utf-8", errors="replace")
    except OSError:
        return 0, 0
    return text.count("uploaded sdf_buffer"), text.count("released sdf_buffer")


def wait_log_counts(editor, offset, uploaded=0, released=0, timeout=LOG_WAIT_TIMEOUT):
    """Waits, frame by frame, until at least that many upload and release lines follow the marker; returns the counts."""
    deadline = time.monotonic() + timeout
    counts = log_counts(offset)
    while ((counts[0] < uploaded) or (counts[1] < released)) and (time.monotonic() < deadline):
        editor.wait_frames(2)
        counts = log_counts(offset)
    return counts


def bind_graph_to_scene_node(editor, scene, graph_name, node_name, with_light=False):
    editor.call("create_node", {"name": node_name, "scene_name": scene})
    editor.wait_idle()
    editor.call("set_node_graph_mesh", {"scene_name": scene, "node_name": node_name, "graph_mesh": graph_name})
    if with_light:
        editor.call("create_light", {"scene_name": scene, "type": "point", "position": [1.5, 2.0, 2.0], "intensity": 20.0, "cast_shadow": False})
    editor.wait_idle()


def compare_raymarch_and_mesh(editor, graph, scene, image_dir, label, function_node, raymarch, mesh_node, output, image_prefix):
    """function -> sdf_raymarch against mesh_node -> output, each drawn alone: the silhouettes overlap."""
    graph.connect(mesh_node, 0, output, 0)
    mesh_image, mesh_set = render_scene(editor, graph, scene, GRID_CAMERA, image_dir, f"{image_prefix}_mesh.png", coverage=True)
    graph.editor.call("geometry_graph_disconnect", {"source_node_id": mesh_node, "source_slot": 0, "sink_node_id": output, "sink_slot": 0})
    graph.connect(function_node, 0, raymarch, 0)
    node, _ = wait_node(editor, graph, raymarch, lambda n: not warnings_of(n))
    check(f"{label}: sdf_raymarch shows no warning", not warnings_of(node), f"{warnings_of(node)}")
    raymarch_image, raymarch_set = render_scene(editor, graph, scene, GRID_CAMERA, image_dir, f"{image_prefix}_raymarch.png", coverage=True)
    check_silhouette_overlap(label, raymarch_set, mesh_set)


def new_graph_scene(editor, graph_name, node_name):
    scene = new_scene(editor)
    editor.call("create_graph_mesh", {"name": graph_name, "scene_name": scene})
    bind_graph_to_scene_node(editor, scene, graph_name, node_name, with_light=True)
    return scene, Graph(editor)


def run_grids(editor, image_dir):
    """sdf_function_from_grid: a grid as a function in a smooth boolean, rasterized back to a mesh."""
    grids_start = log_offset()
    editor.call("reset_editor_state")
    editor.wait_idle()
    check("palette category 'SDF Conversion' lists sdf_function_from_grid", "sdf_function_from_grid" in palette_types(editor, "SDF Conversion"),
          f"{palette_types(editor, 'SDF')}")
    if not has_rasterize(editor):
        check("palette category 'SDF' lists sdf_rasterize (an OpenVDB build)", False, f"{palette_types(editor, 'SDF')}")
        return
    scene = new_scene(editor)
    editor.call("create_graph_mesh", {"name": GRAPH_NAME, "scene_name": scene})
    graph = Graph(editor)

    added = graph.add("sdf_function_from_grid")
    check("sdf_function_from_grid: one sdf input, one function output",
          ([pin["key"] for pin in added["inputs"]] == [SDF_KEY]) and ([pin["key"] for pin in added["outputs"]] == [SDF_FUNCTION_KEY]),
          f"inputs={added['inputs']} outputs={added['outputs']}")
    from_grid = added["id"]

    # Voxel size 0.05 and the default band of 3 voxels: the band is 0.15.
    sphere = graph.add("sdf_grid_sphere")["id"]
    graph.set_parameters(sphere, {"radius": 0.4, "voxel_size": 0.05})
    graph.connect(sphere, 0, from_grid, 0)
    node = graph.node(from_grid)
    function = output_payload(node)
    band = function.get("clamp_distance", 0.0)
    check("the function reports the narrow band, bounded and inexact",
          (function.get("type") == "sdf_function") and math.isclose(band, 0.15, abs_tol=1.0e-4)
          and (function.get("bounded") is True) and (function.get("exact") is False),
          f"{function}")
    check("the grid function shows no preview warning", not warnings_of(node), f"{warnings_of(node)}")
    # D18 case 1: the node thumbnail is raymarched once its buffer is uploaded; one screenshot of the graph window.
    wait_log_counts(editor, grids_start, uploaded=1)
    editor.call("geometry_graph_set_view", {"zoom": 1.0})
    editor.wait_frames(10)
    os.makedirs(image_dir, exist_ok=True)
    thumbnail_path = os.path.join(image_dir, "r2_thumbnail.png")
    editor.call("capture_screenshot", {"path": thumbnail_path})
    check("capture_screenshot writes the graph window with the grid thumbnail",
          os.path.isfile(thumbnail_path) and (os.path.getsize(thumbnail_path) > 0), thumbnail_path)

    box = graph.add("sdf3d_box")["id"]
    added_union = graph.add("sdf3d_smoothboolean")
    union = added_union["id"]
    function_slots = [pin["slot"] for pin in added_union["inputs"] if pin["key"] == SDF_FUNCTION_KEY]
    graph.connect(from_grid, 0, union, function_slots[0])
    graph.connect(box, 0, union, function_slots[1])
    graph.set_parameters(union, {"k": 0.05})
    chain = Mesh_chain(graph)
    chain.feed(union)
    rasterize, sdf, clipped, mesh = chain.state()
    union_node = graph.node(union)
    check("smooth boolean of the grid function and a box meshes",
          (sdf.get("type") == "sdf") and (vertex_count(mesh) > 0) and (clipped.get("value") is False),
          f"sdf={sdf} clipped={clipped} mesh={mesh} warnings={warnings_of(rasterize)}")
    check("k inside the band: the smooth boolean shows no warning",
          not warnings_of(union_node),
          f"{warnings_of(union_node)}")
    check("... its trusted band is the band less 5 k / 4",
          math.isclose(output_payload(union_node).get("clamp_distance", 0.0), 0.15 - (1.25 * 0.05), abs_tol=1.0e-4),
          f"{output_payload(union_node)}")

    # k = 0.4 uses the band (0.15) up: a warning and no output (doc/erhe/sdf.md "Trusted band").
    graph.set_parameters(union, {"k": 0.4})
    union_node = graph.node(union)
    check("k beyond the band: the smooth boolean warns and gives no output",
          has_warning(union_node, BAND_WARNING) and is_empty_output(union_node), f"{warnings_of(union_node)} {output_payload(union_node)}")
    rasterize, sdf, clipped, mesh = chain.state()
    check("... and the mesh chain gives no mesh", vertex_count(mesh) == 0, f"mesh={mesh}")
    editor.call("undo")
    union_node = graph.node(union)
    check("undo of the k edit takes the band warning away",
          (not has_warning(union_node, BAND_WARNING)) and math.isclose(union_node["parameters"].get("k", 0.0), 0.05, abs_tol=1.0e-5)
          and not is_empty_output(union_node),
          f"parameters={union_node['parameters']} warnings={warnings_of(union_node)}")

    # The band reaches the smooth boolean through a multi-link b input (a union) and through sdf3d_translate.
    ball = graph.add("sdf3d_sphere")["id"]
    multi_union = graph.add("sdf3d_smoothboolean")
    multi_slots = [pin["slot"] for pin in multi_union["inputs"] if pin["key"] == SDF_FUNCTION_KEY]
    graph.connect(ball, 0, multi_union["id"], multi_slots[0])
    graph.connect(box, 0, multi_union["id"], multi_slots[1])
    graph.connect(from_grid, 0, multi_union["id"], multi_slots[1])
    graph.set_parameters(multi_union["id"], {"k": 0.4})
    node = graph.node(multi_union["id"])
    check("a grid function on a multi-link b input: k beyond the band warns",
          has_warning(node, BAND_WARNING) and is_empty_output(node), f"{warnings_of(node)} {output_payload(node)}")
    move = graph.add("sdf3d_translate")["id"]
    graph.set_parameters(move, {"x": 0.1})
    graph.connect(from_grid, 0, move, 0)
    moved_union = graph.add("sdf3d_smoothboolean")
    moved_slots = [pin["slot"] for pin in moved_union["inputs"] if pin["key"] == SDF_FUNCTION_KEY]
    graph.connect(ball, 0, moved_union["id"], moved_slots[0])
    graph.connect(move, 0, moved_union["id"], moved_slots[1])
    graph.set_parameters(moved_union["id"], {"k": 0.4})
    node = graph.node(moved_union["id"])
    check("a grid function through sdf3d_translate: k beyond the band warns",
          has_warning(node, BAND_WARNING) and is_empty_output(node), f"{warnings_of(node)} {output_payload(node)}")
    check("... sdf3d_translate keeps the band", math.isclose(output_payload(graph.node(move)).get("clamp_distance", 0.0), 0.15, abs_tol=1.0e-4),
          f"{output_payload(graph.node(move))}")

    # sdf3d_rounded: a radius inside the band narrows it, one beyond it gives no output.
    rounded = graph.add("sdf3d_rounded")["id"]
    graph.connect(from_grid, 0, rounded, 0)
    graph.set_parameters(rounded, {"r": 0.05})
    node = graph.node(rounded)
    check("sdf3d_rounded of the grid function inside the band: output, band 0.1, no band warning",
          (not is_empty_output(node)) and (not has_warning(node, BAND_WARNING))
          and math.isclose(output_payload(node).get("clamp_distance", 0.0), 0.1, abs_tol=1.0e-4),
          f"{warnings_of(node)} {output_payload(node)}")
    graph.set_parameters(rounded, {"r": 0.2})
    node = graph.node(rounded)
    check("sdf3d_rounded of the grid function beyond the band: the warning and no output",
          has_warning(node, BAND_WARNING) and is_empty_output(node), f"{warnings_of(node)} {output_payload(node)}")

    def grid_function(target):
        grid = target.add("sdf_grid_sphere")["id"]
        target.set_parameters(grid, {"radius": 0.4, "voxel_size": 0.05})
        function_node = target.add("sdf_function_from_grid")["id"]
        target.connect(grid, 0, function_node, 0)
        return function_node

    scene = new_scene(editor)
    editor.call("create_graph_mesh", {"name": RAYMARCH_GRAPH_NAME, "scene_name": scene})
    raymarch_graph = Graph(editor)
    raymarch = raymarch_graph.add("sdf_raymarch")["id"]
    raymarch_graph.connect(grid_function(raymarch_graph), 0, raymarch, 0)
    editor.call("create_node", {"name": "raymarch check", "scene_name": scene})
    editor.wait_idle()
    editor.call("set_node_graph_mesh", {"scene_name": scene, "node_name": "raymarch check", "graph_mesh": RAYMARCH_GRAPH_NAME})
    node, _ = wait_node(editor, raymarch_graph, raymarch, lambda n: not warnings_of(n))
    covered = raymarch_coverage(editor, scene, image_dir, "raymarch_grid.pfm")
    check("sdf_raymarch fed a grid function: no warning on the sink, it draws",
          (not warnings_of(node)) and (covered is not None) and (len(covered) > 100),
          f"warnings={warnings_of(node)} pixels={None if covered is None else len(covered)}")

    # D18 case 2: a voxelized box as a grid function, raymarched and meshed through sdf_mesh.
    scene, g2 = new_graph_scene(editor, "SDF Grid Overlap", "grid overlap")
    box_geometry = g2.add("mesh_box")["id"]
    voxelize = g2.add("sdf_grid_from_mesh")["id"]
    g2.set_parameters(voxelize, {"voxel_size": 0.05})
    g2.connect(box_geometry, 0, voxelize, 0)
    box_function = g2.add("sdf_function_from_grid")["id"]
    g2.connect(voxelize, 0, box_function, 0)
    raymarch2 = g2.add("sdf_raymarch")["id"]
    g2.set_parameters(raymarch2, {"voxel_size": 0.02})
    grid_mesh = g2.add("sdf_grid_to_mesh")["id"]
    output2 = g2.add("output")["id"]
    g2.connect(voxelize, 0, grid_mesh, 0)
    check("voxelize -> sdf_function_from_grid: the function has the narrow band and no warning",
          (output_payload(g2.node(box_function)).get("type") == "sdf_function") and not warnings_of(g2.node(box_function)),
          f"{output_payload(g2.node(box_function))} {warnings_of(g2.node(box_function))}")
    compare_raymarch_and_mesh(editor, g2, scene, image_dir, "case 2, voxelized box", box_function, raymarch2, grid_mesh, output2, "r2_case2")

    # D18 case 3: sdf3d_smoothboolean of the grid function and an sdf3d_sphere, raymarched and rasterized.
    scene, g3 = new_graph_scene(editor, "SDF Grid Smooth", "grid smooth")
    grid3 = grid_function(g3)
    ball3 = g3.add("sdf3d_sphere")["id"]
    g3.set_parameters(ball3, {"r": 0.25})
    move3 = g3.add("sdf3d_translate")["id"]
    g3.set_parameters(move3, {"x": 0.3, "y": 0.25, "z": 0.0})
    g3.connect(ball3, 0, move3, 0)
    smooth3 = g3.add("sdf3d_smoothboolean")
    slots3 = [pin["slot"] for pin in smooth3["inputs"] if pin["key"] == SDF_FUNCTION_KEY]
    g3.connect(grid3, 0, smooth3["id"], slots3[0])
    g3.connect(move3, 0, smooth3["id"], slots3[1])
    g3.set_parameters(smooth3["id"], {"k": 0.05})
    raymarch3 = g3.add("sdf_raymarch")["id"]
    g3.set_parameters(raymarch3, {"voxel_size": 0.02})
    chain3 = Mesh_chain(g3)
    g3.set_parameters(chain3.rasterize, {"voxel_size": 0.02})
    chain3.feed(smooth3["id"])
    check("case 3: the smooth boolean of a grid function and a sphere has an output",
          not is_empty_output(g3.node(smooth3["id"])), f"{warnings_of(g3.node(smooth3['id']))}")
    compare_raymarch_and_mesh(editor, g3, scene, image_dir, "case 3, grid function smooth boolean sphere", smooth3["id"], raymarch3,
                              chain3.mesh, chain3.output, "r2_case3")

    # D18 case 4: a smooth union of two grid functions of different voxel sizes draws, with no warning on the sink.
    scene, g4 = new_graph_scene(editor, "SDF Grid Two", "grid two")
    grid4a = grid_function(g4)
    grid4b_source = g4.add("sdf_grid_sphere")["id"]
    g4.set_parameters(grid4b_source, {"radius": 0.3, "voxel_size": 0.04})
    grid4b = g4.add("sdf_function_from_grid")["id"]
    g4.connect(grid4b_source, 0, grid4b, 0)
    move4 = g4.add("sdf3d_translate")["id"]
    g4.set_parameters(move4, {"x": 0.4})
    g4.connect(grid4b, 0, move4, 0)
    union4 = g4.add("sdf3d_smoothboolean")
    slots4 = [pin["slot"] for pin in union4["inputs"] if pin["key"] == SDF_FUNCTION_KEY]
    g4.connect(grid4a, 0, union4["id"], slots4[0])
    g4.connect(move4, 0, union4["id"], slots4[1])
    g4.set_parameters(union4["id"], {"k": 0.05})
    raymarch4 = g4.add("sdf_raymarch")["id"]
    g4.connect(union4["id"], 0, raymarch4, 0)
    node, _ = wait_node(editor, g4, raymarch4, lambda n: not warnings_of(n))
    covered = raymarch_coverage(editor, scene, image_dir, "r2_case4.pfm")
    check("case 4: a smooth union of two grid functions of different voxel sizes draws, no warning on the sink",
          (not warnings_of(node)) and (covered is not None) and (len(covered) > 500),
          f"warnings={warnings_of(node)} pixels={None if covered is None else len(covered)}")

    # D18 case 5: the upload and release lines of the sdf_buffer.
    upload_start = log_offset()
    scene, g5 = new_graph_scene(editor, "SDF Grid Upload", "grid upload")
    source5 = g5.add("sdf_grid_sphere")["id"]
    g5.set_parameters(source5, {"radius": 0.4, "voxel_size": 0.05})
    grid5 = g5.add("sdf_function_from_grid")["id"]
    g5.connect(source5, 0, grid5, 0)
    move5 = g5.add("sdf3d_translate")["id"]
    g5.connect(grid5, 0, move5, 0)
    raymarch5 = g5.add("sdf_raymarch")["id"]
    g5.set_parameters(raymarch5, {"voxel_size": 0.02})
    g5.connect(move5, 0, raymarch5, 0)
    node, _ = wait_node(editor, g5, raymarch5, lambda n: not warnings_of(n))
    counts = wait_log_counts(editor, upload_start, uploaded=1)
    first_image = render_scene(editor, g5, scene, GRID_CAMERA, image_dir, "r2_case5_first.png")
    check("case 5: the first run uploads the sdf_buffer once", counts[0] >= 1, f"uploaded={counts[0]} released={counts[1]}")
    editor.wait_frames(pav.NEGATIVE_WINDOW_FRAMES)
    marker = log_offset()
    g5.set_parameters(move5, {"x": 0.1})
    moved_image = render_scene(editor, g5, scene, GRID_CAMERA, image_dir, "r2_case5_moved.png")
    editor.wait_frames(pav.NEGATIVE_WINDOW_FRAMES)
    counts = log_counts(marker)
    print(f"  case 5, parameter edit downstream of the grid: uploaded={counts[0]} released={counts[1]}")
    check("case 5: a parameter edit downstream of the grid adds no upload line", (counts[0] == 0) and (moved_image != first_image),
          f"uploaded={counts[0]} released={counts[1]}")
    editor.call("undo")
    marker = log_offset()
    g5.set_parameters(source5, {"voxel_size": 0.04})
    wait_log_counts(editor, marker, uploaded=1)
    render_scene(editor, g5, scene, GRID_CAMERA, image_dir, "r2_case5_voxel.png")
    wait_log_counts(editor, marker, uploaded=1, released=1)
    editor.wait_frames(pav.NEGATIVE_WINDOW_FRAMES)
    counts = log_counts(marker)
    print(f"  case 5, voxel size edit upstream of the grid: uploaded={counts[0]} released={counts[1]}")
    check("case 5: a voxel size edit upstream adds one upload line and one release line", counts == (1, 1),
          f"uploaded={counts[0]} released={counts[1]}")
    marker = log_offset()
    editor.call("undo")
    undone_image = render_scene(editor, g5, scene, GRID_CAMERA, image_dir, "r2_case5_undone.png")
    wait_log_counts(editor, marker, uploaded=1, released=1)
    editor.wait_frames(pav.NEGATIVE_WINDOW_FRAMES)
    counts = log_counts(marker)
    print(f"  case 5, undo of the voxel size edit: uploaded={counts[0]} released={counts[1]}")
    check("case 5: undo of the voxel size edit uploads the first grid again and releases the edited one", counts == (1, 1),
          f"uploaded={counts[0]} released={counts[1]}")
    check("case 5: undo of the voxel size edit gives the first image again", undone_image == first_image)


RESPONSIVE_TIMEOUT   = 120.0
RESPONSIVE_MAX_REPLY = 1.0
# Under this the thumbnail compile came from a warm cache and the group proves nothing.
THUMBNAIL_BUILT      = re.compile(r"built thumbnail program ([0-9a-f]{16}) in (\d+) ms on (the main thread|a worker thread)")
VIEWPORT_BUILT       = re.compile(r"built lit program ([0-9a-f]{16}) key")
CAPTURE_RENDERS_AGAIN = "a raymarch draw waits for its pipeline variant, the view renders again"


def log_text_after(offset):
    try:
        with open(pav.LOG_PATH, "rb") as handle:
            handle.seek(offset)
            return handle.read().decode("utf-8", errors="replace")
    except OSError:
        return ""


def cold_start_problems():
    """What keeps the editor about to launch from compiling cold (D27); empty when it compiles cold."""
    problems = [f"{name}/ exists" for name in ("spirv_cache", "pipeline_cache") if os.path.isdir(os.path.join(pav.REPO_ROOT, name))]
    if os.environ.get("MESA_SHADER_CACHE_DISABLE") != "true":
        problems.append("MESA_SHADER_CACHE_DISABLE is not true")
    return problems


def material_names(node):
    return node.get("material_names", []) if node else []


def run_materials(editor):
    editor.call("reset_editor_state")
    editor.wait_idle()
    scene = new_scene(editor)
    editor.call("create_graph_mesh", {"name": GRAPH_NAME, "scene_name": scene})
    graph = Graph(editor)

    added = graph.add("sdf_raymarch")
    raymarch = added["id"]
    expected_inputs = [(SDF_FUNCTION_KEY, "function")] + [(MATERIAL_KEY, f"material {i}") for i in range(MATERIAL_PINS)]
    actual_inputs = [(pin["key"], pin["name"]) for pin in added["inputs"]]
    check("sdf_raymarch: a function input, then single-link inputs material 0 .. material 7",
          (actual_inputs == expected_inputs) and not any(pin["multi_link"] for pin in added["inputs"]),
          f"inputs={actual_inputs}")
    sphere = graph.add("sdf3d_sphere")["id"]
    graph.connect(sphere, 0, raymarch, 0)
    unlinked = material_names(graph.node(raymarch))
    check("an unlinked sink reports the default material for all eight ids",
          unlinked == ["Default"] * MATERIAL_PINS, f"{unlinked}")

    lit_name   = "sdf materials lit"
    unlit_name = "sdf materials unlit"
    editor.call("create_material", {"scene_name": scene, "name": lit_name,   "base_color": [0.8, 0.2, 0.2], "bxdf_model": "isotropic_brdf"})
    editor.call("create_material", {"scene_name": scene, "name": unlit_name, "base_color": [0.2, 0.2, 0.8], "bxdf_model": "unlit"})
    editor.wait_idle()

    lit = graph.add("material")["id"]
    graph.set_parameters(lit, {"material": lit_name})
    lit_payload = output_payload(graph.node(lit))
    check("material node outputs the material it names",
          (lit_payload.get("type") == "material") and (lit_payload.get("name") == lit_name), f"{lit_payload}")
    graph.connect(lit, 0, raymarch, 1)
    node = graph.node(raymarch)
    check("material 0 shades every unlinked id; one BxDF model gives no warning",
          (material_names(node) == [lit_name] * MATERIAL_PINS) and not warnings_of(node),
          f"names={material_names(node)} warnings={warnings_of(node)}")

    unlit = graph.add("material")["id"]
    graph.set_parameters(unlit, {"material": unlit_name})
    graph.connect(unlit, 0, raymarch, 1 + 3)
    node = graph.node(raymarch)
    expected_names = [lit_name] * MATERIAL_PINS
    expected_names[3] = unlit_name
    check("get_geometry_graph reports the sink's eight material names", material_names(node) == expected_names,
          f"{material_names(node)}")
    mixed = [w for w in warnings_of(node) if w.startswith("Material 3 ")]
    check("two BxDF models on one sink give the BxDF model warning naming both",
          (len(mixed) == 1) and (unlit_name in mixed[0]) and ("(unlit)" in mixed[0]) and (lit_name in mixed[0]) and ("(isotropic_brdf)" in mixed[0]),
          f"warnings={warnings_of(node)}")

    # Bound to a scene node: the mesh system makes the materials members of the forward set.
    editor.call("create_node", {"name": "sdf materials", "scene_name": scene})
    editor.wait_idle()
    editor.call("set_node_graph_mesh", {"scene_name": scene, "node_name": "sdf materials", "graph_mesh": GRAPH_NAME})
    editor.wait_idle()

    editor.call("geometry_graph_remove_node", {"node_id": raymarch})
    removed = graph.node(raymarch)
    check("geometry_graph_remove_node removes the sink", removed is None)
    editor.call("undo")
    restored = graph.node(raymarch)
    check("undoing the removal reports the same eight names",
          material_names(restored) == expected_names, f"{material_names(restored)}")
    editor.wait_idle()

    work_directory = tempfile.mkdtemp(prefix="sdf_function_verify_materials_")
    try:
        path = os.path.join(work_directory, "sdf_function_materials.glb")
        job = wait_for_save(editor.call, editor.call("save_scene", {"scene_name": scene, "path": path}))
        check("save_scene writes the scene", isinstance(job, dict) and (job.get("state") == "done") and os.path.isfile(path), f"{job}")
        editor.call("load_scene", {"path": path})
        loaded = wait_scene(editor, "sdf_function_materials")
        check("load_scene opens the saved scene", loaded, f"{editor.scene_names()}")
        if loaded:
            editor.call("set_geometry_graph_target", {"graph_mesh": GRAPH_NAME, "scene_name": "sdf_function_materials"})
            reloaded = graph.get()["nodes"]
            material_nodes = sorted(
                (node["parameters"].get("material"), output_payload(node).get("name"))
                for node in reloaded if node["type"] == "material"
            )
            check("material nodes round-trip through save and load by name",
                  material_nodes == sorted([(lit_name, lit_name), (unlit_name, unlit_name)]), f"{material_nodes}")
            sinks = [node for node in reloaded if node["type"] == "sdf_raymarch"]
            check("the reloaded sink reports the same eight names",
                  (len(sinks) == 1) and (material_names(sinks[0]) == expected_names),
                  f"{[material_names(node) for node in sinks]}")
    finally:
        shutil.rmtree(work_directory, ignore_errors=True)


OUTPUT_GRAPH_NAME     = "SDF Function Output"
OUTPUT_WAIT_TIMEOUT   = 60.0
OUTPUT_CLOSE_MATERIAL = "Output Close Material"


def graph_mesh_entry(editor, scene, graph_name):
    for entry in editor.call("get_graph_meshes", {"scene_name": scene})["graph_meshes"]:
        if entry["name"] == graph_name:
            return entry
    return None


def published(entry):
    """{name: probe samples} of a get_graph_meshes entry's sdf_function_outputs."""
    if entry is None:
        return {}
    return {
        output["name"]: [output["function"].get("probe_distances", []), output["function"].get("probe_ids", [])]
        for output in entry.get("sdf_function_outputs", [])
    }


def wait_graph_mesh(editor, scene, graph_name, condition, timeout=OUTPUT_WAIT_TIMEOUT):
    """Reads get_graph_meshes frame by frame until the condition holds on the entry (None when the
    Graph Mesh is not in the scene); returns the last entry."""
    deadline = time.monotonic() + timeout
    entry = graph_mesh_entry(editor, scene, graph_name)
    while not condition(entry) and (time.monotonic() < deadline):
        editor.wait_frames(1)
        entry = graph_mesh_entry(editor, scene, graph_name)
    return entry


def revision(entry):
    return entry.get("sdf_function_output_revision", 0) if entry else 0


def run_output(editor):
    editor.call("reset_editor_state")
    editor.wait_idle()
    scene = new_scene(editor)
    editor.call("create_graph_mesh", {"name": OUTPUT_GRAPH_NAME, "scene_name": scene})
    graph = Graph(editor)

    check("palette category 'SDF Function' lists sdf_function_output", "sdf_function_output" in palette_types(editor))
    sphere_added = graph.add("sdf3d_sphere")
    sphere = sphere_added["id"]
    added = graph.add("sdf_function_output")
    sink = added["id"]
    check("sdf_function_output: one sdf_function input, no output",
          ([pin["key"] for pin in added["inputs"]] == [SDF_FUNCTION_KEY]) and (len(added["outputs"]) == 0),
          f"inputs={added['inputs']} outputs={added['outputs']}")
    graph.set_parameters(sink, {"name": "shape"})
    graph.connect(sphere, 0, sink, 0)
    sphere_samples = probe_samples(graph.node(sphere))
    entry = wait_graph_mesh(editor, scene, OUTPUT_GRAPH_NAME, lambda e: "shape" in published(e))
    check("the node publishes the sphere under its name after evaluation, with no scene node using the Graph Mesh",
          same_values(published(entry), {"shape": sphere_samples}) and (revision(entry) >= 1),
          f"published={published(entry)} sphere={sphere_samples} revision={revision(entry)}")
    first_revision = revision(entry)

    parameter = next(iter(sphere_added["parameters"]))
    graph.set_parameters(sphere, {parameter: edited_value(sphere_added["parameters"][parameter])})
    edited_samples = probe_samples(graph.node(sphere))
    entry = wait_graph_mesh(editor, scene, OUTPUT_GRAPH_NAME, lambda e: revision(e) > first_revision)
    check(f"an edit of the sphere's {parameter} republishes the new tree (one message)",
          same_values(published(entry), {"shape": edited_samples}) and not same_values(edited_samples, sphere_samples)
          and (revision(entry) == first_revision + 1),
          f"published={published(entry)} edited={edited_samples} revision {first_revision} -> {revision(entry)}")
    edited_revision = revision(entry)

    graph.set_parameters(sink, {"name": "renamed"})
    entry = wait_graph_mesh(editor, scene, OUTPUT_GRAPH_NAME, lambda e: "renamed" in published(e))
    check("a rename publishes under the new name and withdraws the old one (two messages)",
          same_values(published(entry), {"renamed": edited_samples}) and (revision(entry) == edited_revision + 2),
          f"published={published(entry)} revision {edited_revision} -> {revision(entry)}")
    renamed_revision = revision(entry)

    editor.call("geometry_graph_remove_node", {"node_id": sink})
    entry = wait_graph_mesh(editor, scene, OUTPUT_GRAPH_NAME, lambda e: not published(e))
    check("removing the node withdraws the publication (one message)",
          (published(entry) == {}) and (revision(entry) == renamed_revision + 1),
          f"published={published(entry)} revision {renamed_revision} -> {revision(entry)}")
    editor.call("undo")
    entry = wait_graph_mesh(editor, scene, OUTPUT_GRAPH_NAME, lambda e: "renamed" in published(e))
    check("undoing the removal publishes the same function again",
          same_values(published(entry), {"renamed": edited_samples}), f"published={published(entry)}")

    editor.call("delete_nodes", {"scene_name": scene, "names": [OUTPUT_GRAPH_NAME]})
    editor.wait_idle()
    entry = wait_graph_mesh(editor, scene, OUTPUT_GRAPH_NAME, lambda e: e is None)
    check("deleting the Graph Mesh takes its publication out of the scene", entry is None, f"{entry}")
    editor.call("undo")
    editor.wait_idle()
    entry = wait_graph_mesh(editor, scene, OUTPUT_GRAPH_NAME, lambda e: "renamed" in published(e))
    check("undoing the deletion brings the Graph Mesh back with its publication",
          same_values(published(entry), {"renamed": edited_samples}), f"{entry}")

    work_directory = tempfile.mkdtemp(prefix="sdf_function_verify_output_")
    try:
        path = os.path.join(work_directory, "sdf_function_output.glb")
        job = wait_for_save(editor.call, editor.call("save_scene", {"scene_name": scene, "path": path}))
        check("save_scene writes the scene", isinstance(job, dict) and (job.get("state") == "done") and os.path.isfile(path), f"{job}")
        editor.call("load_scene", {"path": path})
        loaded = wait_scene(editor, "sdf_function_output")
        check("load_scene opens the saved scene", loaded, f"{editor.scene_names()}")
        if loaded:
            entry = wait_graph_mesh(editor, "sdf_function_output", OUTPUT_GRAPH_NAME, lambda e: "renamed" in published(e))
            check("the loaded Graph Mesh evaluates and publishes with no window targeting it",
                  same_values(published(entry), {"renamed": edited_samples}), f"{entry}")
    finally:
        shutil.rmtree(work_directory, ignore_errors=True)

    run_output_material_close(editor)


def run_output_material_close(editor):
    """A Graph Mesh whose output node names a material of its scene; closing the scene frees everything
    (doc/editor/asset_manager.md "The ownership flip": the courtesy unload waits for the Scene_root)."""
    scene = new_scene(editor)
    editor.call("create_graph_mesh", {"name": OUTPUT_GRAPH_NAME, "scene_name": scene})
    editor.call("create_material", {"scene_name": scene, "name": OUTPUT_CLOSE_MATERIAL})
    editor.wait_idle()
    graph = Graph(editor)
    box = graph.add("mesh_box")["id"]
    mesh_output = graph.add("output")["id"]
    graph.set_parameters(mesh_output, {"material": OUTPUT_CLOSE_MATERIAL})
    graph.connect(box, 0, mesh_output, 0)
    graph.get()
    entry = wait_graph_mesh(editor, scene, OUTPUT_GRAPH_NAME, lambda e: (e or {}).get("baked_material") == OUTPUT_CLOSE_MATERIAL)
    check("the Graph Mesh bakes with the material its output node names",
          (entry or {}).get("baked_material") == OUTPUT_CLOSE_MATERIAL, f"{entry}")

    log_offset = len(pav.read_log())
    editor.call("close_scene", {"scene_name": scene})
    deadline = time.monotonic() + OUTPUT_WAIT_TIMEOUT
    while (scene in editor.scene_names()) and (time.monotonic() < deadline):
        editor.wait_frames(1)
    released_line = f"tracked items of closed scene '{scene}' released"
    leak_line     = f"of closed scene '{scene}' is still alive"
    new_log = pav.read_log()[log_offset:]
    while (released_line not in new_log) and (leak_line not in new_log) and (time.monotonic() < deadline):
        editor.wait_frames(10)
        new_log = pav.read_log()[log_offset:]
    leaks = [line for line in new_log.splitlines() if "scene-close leak" in line]
    check("closing the scene leaves no item alive and the leak watchdog reports all released",
          (released_line in new_log) and not leaks, "\n".join(leaks[:5]))


LIT_CAMERA        = {"eye": [0.0, 0.4, 2.2], "target": [0.0, 0.0, 0.0], "fov_y_degrees": 40.0, "near": 0.05, "far": 50.0}
LIT_SIZE          = (320, 240)
LIT_COVERAGE_MODE = 37
LIT_TOLERANCE     = 8.0 / 255.0
LIT_COVERAGE_BAND = 0.02 # the SDF's covered pixels after a light or caster change, relative to before
EVALUATING_LINE   = "Geometry_graph: evaluating node"
LIT_POINT_LIGHT   = {"type": "point", "position": [1.5, 2.0, 2.0], "intensity": 20.0, "cast_shadow": False}


def read_pfm_values(path):
    """(width, height, flat tuple of RGB floats) of a render_scene_image linear render."""
    with open(path, "rb") as file:
        data = file.read()
    header = []
    position = 0
    while len(header) < 3:
        end = data.index(b"\n", position)
        header.append(data[position:end].decode("ascii").strip())
        position = end + 1
    width, height = (int(value) for value in header[1].split())
    byte_order = "<" if float(header[2]) < 0.0 else ">"
    return width, height, struct.unpack(f"{byte_order}{width * height * 3}f", data[position:position + (width * height * 12)])


def interior_pixels(covered, margin):
    """The covered pixels whose whole (2 margin + 1) square neighborhood is covered."""
    return {(x, y) for (x, y) in covered
            if all(((x + dx), (y + dy)) in covered for dx in range(-margin, margin + 1) for dy in range(-margin, margin + 1))}


class Lit_scene:
    """A scene with a Graph Mesh bound to a node, the Graph window targeting it, and the lit render helpers."""

    def __init__(self, editor, image_dir, name, scene=None):
        self.editor    = editor
        self.image_dir = image_dir
        self.name      = name
        self.scene     = scene if scene is not None else new_scene(editor)
        editor.call("create_graph_mesh", {"name": name, "scene_name": self.scene})
        self.graph     = Graph(editor)

    def material(self, name, base_color, bxdf="isotropic_brdf"):
        self.editor.call("create_material", {"scene_name": self.scene, "name": name, "base_color": base_color, "bxdf_model": bxdf})
        self.editor.wait_idle()
        node = self.graph.add("material")["id"]
        self.graph.set_parameters(node, {"material": name})
        return node

    def sink(self, function_node, material_nodes, voxel_size=0.01):
        sink = self.graph.add("sdf_raymarch")["id"]
        self.graph.set_parameters(sink, {"voxel_size": voxel_size})
        self.graph.connect(function_node, 0, sink, 0)
        for index, material_node in enumerate(material_nodes):
            self.graph.connect(material_node, 0, sink, 1 + index)
        return sink

    def bind(self, node_name="lit node"):
        self.editor.call("create_node", {"name": node_name, "scene_name": self.scene})
        self.editor.wait_idle()
        self.editor.call("set_node_graph_mesh", {"scene_name": self.scene, "node_name": node_name, "graph_mesh": self.name})

    def light(self, **arguments):
        self.editor.call("create_light", dict(arguments, scene_name=self.scene))

    def settle(self):
        self.graph.get()
        self.editor.wait_idle()

    def render(self, name, output="png", shader_debug=None):
        path = os.path.join(self.image_dir, f"lit_{self.name.replace(' ', '_')}_{name}")
        if os.path.isfile(path):
            os.remove(path)
        self.settle()
        arguments = {"scene": self.scene, "camera": LIT_CAMERA, "width": LIT_SIZE[0], "height": LIT_SIZE[1], "output": output, "path": path}
        if output == "linear":
            arguments["msaa_samples"] = 0
        if shader_debug is not None:
            arguments["shader_debug"] = shader_debug
        self.editor.call("render_scene_image", arguments, timeout_s=120.0)
        check(f"render_scene_image writes {os.path.basename(path)}", os.path.isfile(path) and (os.path.getsize(path) > 0), path)
        return path

    def pixels(self, name):
        return decode_png(self.render(name))[2]

    def covered(self, name):
        """The covered pixels of a linear debug render (NaN is the background)."""
        width, height, values = read_pfm_values(self.render(name, "linear", LIT_COVERAGE_MODE))
        return {(i % width, i // width) for i in range(width * height) if not math.isnan(values[i * 3])}

    def linear(self, name):
        return read_pfm_values(self.render(name, "linear"))[2]


def png_difference(first, second, threshold=0):
    """(mean absolute difference in 1/255 units over all pixels, pixel count differing by more than threshold)."""
    total = 0.0
    count = 0
    pixel_count = 0
    for row_a, row_b in zip(first, second):
        for pixel_a, pixel_b in zip(row_a, row_b):
            difference = sum(abs(pixel_a[c] - pixel_b[c]) for c in range(3)) / 3.0
            total += difference
            pixel_count += 1
            if difference > threshold:
                count += 1
    return total / max(pixel_count, 1), count


def evaluation_runs(offset):
    """The node evaluations (editor.graph_editor trace lines) the editor logged after the marker."""
    return log_text_after(offset).count(EVALUATING_LINE)


def check_sdf_coverage(label, before, after):
    """The SDF still covers the image after a change: its covered pixel count stays within the band."""
    band = max(1, int(len(before) * LIT_COVERAGE_BAND))
    print(f"  {label}: the SDF covers {len(before)} pixels before, {len(after)} after")
    check(f"{label}: the SDF covers the image after the change (covered pixels within 2 % of before)",
          (len(before) > 500) and (abs(len(after) - len(before)) <= band), f"before={len(before)} after={len(after)}")


def lit_sphere_scene(editor, image_dir, name, shadow=False, light=True):
    """A r 0.5 sdf3d_sphere on the sink, material 0 an orange isotropic_brdf, one point light."""
    scene = Lit_scene(editor, image_dir, name)
    material = scene.material(f"{name} material", [0.7, 0.5, 0.3])
    sphere = scene.graph.add("sdf3d_sphere")["id"]
    scene.graph.set_parameters(sphere, {"r": 0.5})
    sink = scene.sink(sphere, [material])
    scene.bind()
    if light:
        scene.light(**dict(LIT_POINT_LIGHT, cast_shadow=shadow))
    scene.settle()
    return scene, sphere, sink, material


def lit_case_1(editor, image_dir):
    scene = Lit_scene(editor, image_dir, "lit case 1")
    material_name = "lit case 1 material"
    material = scene.material(material_name, [0.7, 0.5, 0.3])
    sphere = scene.graph.add("sdf3d_sphere")["id"]
    scene.graph.set_parameters(sphere, {"r": 0.5})
    sink = scene.sink(sphere, [material])
    mesh_sphere = scene.graph.add("mesh_sphere")["id"]
    scene.graph.set_parameters(mesh_sphere, {"radius": 0.5, "slices": 128, "stacks": 128})
    output = scene.graph.add("output")["id"]
    scene.graph.set_parameters(output, {"material": material_name})
    scene.bind()
    scene.light(**LIT_POINT_LIGHT)
    scene.light(type="directional", intensity=2.0, cast_shadow=False)
    sdf_linear = scene.linear("sdf.pfm")
    sdf_covered = scene.covered("sdf_coverage.pfm")
    # The mesh alone: the sink loses its function, the mesh sphere feeds the output.
    editor.call("geometry_graph_disconnect", {"source_node_id": sphere, "source_slot": 0, "sink_node_id": sink, "sink_slot": 0})
    scene.graph.connect(mesh_sphere, 0, output, 0)
    mesh_linear = scene.linear("mesh.pfm")
    mesh_covered = scene.covered("mesh_coverage.pfm")
    both = interior_pixels(sdf_covered, 2) & interior_pixels(mesh_covered, 2)
    width = LIT_SIZE[0]
    total = 0.0
    for (x, y) in both:
        i = ((y * width) + x) * 3
        total += sum(abs(sdf_linear[i + c] - mesh_linear[i + c]) for c in range(3)) / 3.0
    mean = total / max(len(both), 1)
    print(f"  lit 1: {len(both)} pixels both cover (2 px inside), mean absolute linear difference {mean * 255.0:.3f} / 255")
    check("lit 1: the SDF sphere matches the mesh sphere (mean linear difference <= 8 / 255 over the pixels both cover)",
          (len(both) > 100) and (mean <= LIT_TOLERANCE), f"pixels={len(both)} mean={mean * 255.0:.3f}/255")


def lit_case_2(editor, image_dir):
    scene = Lit_scene(editor, image_dir, "lit case 2")
    red = scene.material("lit red", [0.9, 0.05, 0.05])
    blue = scene.material("lit blue", [0.05, 0.05, 0.9])

    def colored_sphere(x, material_id):
        sphere = scene.graph.add("sdf3d_sphere")["id"]
        scene.graph.set_parameters(sphere, {"r": 0.35})
        move = scene.graph.add("sdf3d_translate")["id"]
        scene.graph.set_parameters(move, {"x": x, "y": 0.0, "z": 0.0})
        scene.graph.connect(sphere, 0, move, 0)
        color = scene.graph.add("sdf3d_color")["id"]
        scene.graph.set_parameters(color, {"id": material_id})
        scene.graph.connect(move, 0, color, 0)
        return color

    left = colored_sphere(-0.4, 0)
    right = colored_sphere(0.4, 1)
    union = scene.graph.add("sdf3d_boolean")
    slots = [pin["slot"] for pin in union["inputs"] if pin["key"] == SDF_FUNCTION_KEY]
    scene.graph.connect(left, 0, union["id"], slots[0])
    scene.graph.connect(right, 0, union["id"], slots[1])
    scene.sink(union["id"], [red, blue])
    scene.bind()
    scene.light(**LIT_POINT_LIGHT)
    red_count = 0
    blue_count = 0
    for row in scene.pixels("colors.png"):
        for (r, g, b) in row:
            if (r > g + 40) and (r > b + 40):
                red_count += 1
            if (b > g + 40) and (b > r + 40):
                blue_count += 1
    print(f"  lit 2: red pixels {red_count}, blue pixels {blue_count}")
    check("lit 2: the red and the blue material both cover pixels", (red_count > 500) and (blue_count > 500), f"red={red_count} blue={blue_count}")


def lit_case_3_and_4_and_6(editor, image_dir):
    scene, sphere, sink, _ = lit_sphere_scene(editor, image_dir, "lit case 3")
    material_name = "lit case 3 material"
    first = scene.pixels("first.png")
    # 3. A base color edit changes the image and runs no evaluation.
    offset = log_offset()
    editor.call("edit_material", {"scene_name": scene.scene, "material_name": material_name, "base_color": [0.1, 0.6, 0.9]})
    editor.wait_idle()
    edited = scene.pixels("base_color_edit.png")
    runs = evaluation_runs(offset)
    mean, _ = png_difference(first, edited)
    print(f"  lit 3: base color edit mean difference {mean:.2f} / 255, evaluation runs {runs}")
    check("lit 3: a base color edit of the linked material changes the image", mean > 8.0, f"mean difference {mean:.2f}/255")
    check("lit 3: ... and adds no evaluation run", runs == 0, f"{runs} evaluating node lines")
    editor.call("edit_material", {"scene_name": scene.scene, "material_name": material_name, "base_color": [0.7, 0.5, 0.3]})
    editor.wait_idle()
    # 4. A light added with nothing pending changes the image.
    before = scene.pixels("before_light.png")
    before_covered = scene.covered("before_light_coverage.pfm")
    scene.light(type="spot", position=[-1.5, 1.0, 2.0], intensity=10.0, cast_shadow=False)
    scene.settle()
    after = scene.pixels("after_light.png")
    after_covered = scene.covered("after_light_coverage.pfm")
    mean, count = png_difference(before, after)
    print(f"  lit 4: adding a light changes {count} pixels, mean difference {mean:.2f} / 255")
    check("lit 4: adding a light changes the image", (mean > 0.5) and (count > 200), f"mean={mean:.2f}/255 pixels={count}")
    check_sdf_coverage("lit 4", before_covered, after_covered)
    # 6. An undone parameter edit gives the first image again.
    offset = log_offset()
    scene.graph.set_parameters(sphere, {"r": 0.3})
    scene.settle()
    check("lit 6: the control: a parameter edit does log evaluation runs (the trace is on)", evaluation_runs(offset) > 0, f"{evaluation_runs(offset)} lines")
    smaller = scene.pixels("smaller.png")
    edit_mean, edit_count = png_difference(after, smaller)
    editor.call("undo")
    scene.settle()
    undone = scene.pixels("undone.png")
    undone_mean, undone_count = png_difference(after, undone)
    print(f"  lit 6: the r edit changes {edit_count} pixels (mean {edit_mean:.2f}); after undo {undone_count} pixels differ (mean {undone_mean:.4f})")
    check("lit 6: the parameter edit changes the image", edit_count > 500, f"{edit_count} pixels")
    # Exact: a fresh one-frame capture with no temporal effect, the same source and so the same cached program.
    check("lit 6: the undone edit gives the first image again", undone_count == 0, f"{undone_count} pixels differ, mean {undone_mean:.4f}/255")


def lit_case_5(editor, image_dir):
    scene, _, _, _ = lit_sphere_scene(editor, image_dir, "lit case 5", shadow=True)
    editor.call("create_material", {"scene_name": scene.scene, "name": "lit case 5 box", "base_color": [0.5, 0.5, 0.5]})
    editor.wait_idle()
    free = scene.pixels("no_box.png")
    free_covered = scene.covered("no_box_coverage.pfm")
    # On the line from the sphere to the light, outside the camera's view, so the box casts and is not seen.
    editor.call("create_shape", {"scene_name": scene.scene, "shape": "box", "name": "lit case 5 caster", "size": [0.5, 0.5, 0.5],
                                 "position": [1.0, 1.35, 1.35], "motion_mode": "none", "material_name": "lit case 5 box"})
    scene.settle()
    shadowed = scene.pixels("box.png")
    shadowed_covered = scene.covered("box_coverage.pfm")
    darker = 0
    brighter = 0
    for row_a, row_b in zip(free, shadowed):
        for pixel_a, pixel_b in zip(row_a, row_b):
            difference = sum(pixel_b) - sum(pixel_a)
            if difference < -48:
                darker += 1
            elif difference > 48:
                brighter += 1
    print(f"  lit 5: the box darkens {darker} pixels and brightens {brighter}")
    check("lit 5: a mesh box between the light and the SDF shadows it", (darker > 200) and (brighter < (darker // 10)), f"darker={darker} brighter={brighter}")
    check_sdf_coverage("lit 5", free_covered, shadowed_covered)


def lit_case_7(editor, image_dir):
    if not has_rasterize(editor):
        check("lit 7: an OpenVDB build (sdf_rasterize is in the palette)", False, f"{palette_types(editor, 'SDF')}")
        return
    start = log_offset()
    scene = Lit_scene(editor, image_dir, "lit case 7")
    material = scene.material("lit case 7 material", [0.7, 0.5, 0.3])
    grid = scene.graph.add("sdf_grid_sphere")["id"]
    scene.graph.set_parameters(grid, {"radius": 0.4, "voxel_size": 0.05})
    from_grid = scene.graph.add("sdf_function_from_grid")["id"]
    scene.graph.connect(grid, 0, from_grid, 0)
    sink = scene.sink(from_grid, [material])
    scene.bind()
    scene.light(**LIT_POINT_LIGHT)
    node, _ = wait_node(editor, scene.graph, sink, lambda n: not warnings_of(n))
    wait_log_counts(editor, start, uploaded=1)
    pixels = scene.pixels("grid.png")
    covered = scene.covered("grid_coverage.pfm")
    luminances = [sum(pixels[y][x]) / 3.0 for (x, y) in covered]
    spread = (max(luminances) - min(luminances)) if luminances else 0.0
    red_over_blue = (sum(pixels[y][x][0] - pixels[y][x][2] for (x, y) in covered) / max(len(covered), 1))
    print(f"  lit 7: grid tree covers {len(covered)} pixels, luminance spread {spread:.1f} / 255, mean red minus blue {red_over_blue:.1f}")
    check("lit 7: a grid tree shows no warning and covers pixels", (not warnings_of(node)) and (len(covered) > 1000),
          f"warnings={warnings_of(node)} covered={len(covered)}")
    check("lit 7: the grid tree is shaded (luminance spread over the sphere) in the material's hue",
          (spread >= 60.0) and (red_over_blue > 10.0), f"spread={spread:.1f} red-blue={red_over_blue:.1f}")


def write_texture_source(directory, color):
    """texture_source.gltf: one box out of the view whose material samples a uniform color PNG, so the texture is in the content library."""
    builder = pav.Gltf_builder()
    with open(os.path.join(directory, "uniform.png"), "wb") as handle:
        handle.write(pav.png_bytes(8, 8, [[c for x in range(8) for c in (color[0], color[1], color[2], 255)] for y in range(8)]))
    document = {
        "asset": {"version": "2.0", "generator": "sdf_function_verify.py"},
        "scene": 0, "scenes": [{"nodes": [0]}],
        "nodes": [{"name": "Texture Box", "mesh": 0, "translation": [20.0, 20.0, -20.0]}],
        "meshes": [{"name": "box", "primitives": [builder.primitive(pav.make_box(0.5, 0.5, 0.5), 0)]}],
        "materials": [{"name": "Uniform", "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}}],
        "textures": [{"source": 0, "sampler": 0}],
        "samplers": [{"magFilter": 9728, "minFilter": 9728, "wrapS": 10497, "wrapT": 10497}],
        "images": [{"uri": "uniform.png"}],
        "accessors": builder.accessors, "bufferViews": builder.views
    }
    binary = builder.padded_binary()
    document["buffers"] = [{"uri": "texture_source.bin", "byteLength": len(binary)}]
    with open(os.path.join(directory, "texture_source.bin"), "wb") as handle:
        handle.write(binary)
    path = os.path.join(directory, "texture_source.gltf")
    with open(path, "w", encoding="utf-8") as handle:
        pav.json.dump(document, handle)
    return path


def lit_case_8(editor, image_dir):
    texture_color = (51, 178, 76)
    work_directory = tempfile.mkdtemp(prefix="sdf_function_verify_lit_")
    try:
        source_scene = editor.open_foreign(write_texture_source(work_directory, texture_color))
        textures = editor.call("get_scene_textures", {"scene_name": source_scene}).get("textures", [])
        check("lit 8: the glTF's texture is in the content library", len(textures) >= 1, f"{textures}")
        if not textures:
            return
        scene = Lit_scene(editor, image_dir, "lit case 8", scene=source_scene)
        material_name = "lit case 8 material"
        material = scene.material(material_name, [1.0, 1.0, 1.0], bxdf="unlit")
        sphere = scene.graph.add("sdf3d_sphere")["id"]
        scene.graph.set_parameters(sphere, {"r": 0.5})
        scene.sink(sphere, [material])
        scene.bind()
        scene.light(**LIT_POINT_LIGHT)
        plain = scene.pixels("plain.png")
        covered = scene.covered("coverage.pfm")
        offset = log_offset()
        editor.call("edit_material", {"scene_name": scene.scene, "material_name": material_name,
                                      "texture_samplers": {"base_color": {"texture": textures[0]["name"]}}})
        editor.wait_idle()
        textured = scene.pixels("textured.png")
        runs = evaluation_runs(offset)
        mean, count = png_difference(plain, textured, 8)
        # The linear render (no tone mapping) against the sRGB-decoded texture.
        points = list(interior_pixels(covered, 2))

        def mean_linear(name):
            linear = scene.linear(name)
            return [sum(linear[(((y * LIT_SIZE[0]) + x) * 3) + c] for (x, y) in points) / max(len(points), 1) for c in range(3)]

        mean_color = mean_linear("textured.pfm")
        expected = [((v / 255.0) / 12.92) if (v / 255.0) <= 0.04045 else ((((v / 255.0) + 0.055) / 1.055) ** 2.4) for v in texture_color]
        worst = max(abs(mean_color[c] - expected[c]) for c in range(3))
        print(f"  lit 8: textured image differs from the plain one by {mean:.2f} / 255 ({count} pixels differ by more than 8); "
              f"mean linear color {[round(v, 4) for v in mean_color]} against the texture {[round(v, 4) for v in expected]} "
              f"(worst {worst * 255.0:.2f} / 255); evaluation runs {runs}")
        check("lit 8: the textured material differs from the same material without the texture", (mean > 8.0) and (count > 500), f"mean={mean:.2f} pixels={count}")
        check("lit 8: the mean linear color of the SDF lies within 8 / 255 of the texture's", (len(points) > 100) and (worst <= LIT_TOLERANCE),
              f"mean={mean_color} texture={expected} worst={worst * 255.0:.2f}/255")
        check("lit 8: binding the texture adds no evaluation run", runs == 0, f"{runs} evaluating node lines")

        # A Graph Texture of the same color in the slot shows the same.
        graph_texture = "lit case 8 graph texture"
        editor.call("create_graph_texture", {"scene_name": scene.scene, "name": graph_texture})
        uniform = editor.call("texture_graph_add_node", {"type": "uniform"})["id"]
        editor.call("texture_graph_set_parameter", {"node_id": uniform, "parameters": {"color": [v / 255.0 for v in texture_color] + [1.0]}})
        output = editor.call("texture_graph_add_node", {"type": "output"})["id"]
        editor.call("texture_graph_connect", {"source_node_id": uniform, "source_slot": 0, "sink_node_id": output, "sink_slot": 2})
        editor.call("set_material_texture_source", {"scene_name": scene.scene, "material_name": material_name, "slot": "base_color", "graph_texture": graph_texture})
        editor.wait_idle()
        graph_color = mean_linear("graph_textured.pfm")
        worst = max(abs(graph_color[c] - expected[c]) for c in range(3))
        check("lit 8: with a Graph Texture of that color in the slot the mean linear color lies within 8 / 255 of it too", worst <= LIT_TOLERANCE,
              f"mean={graph_color} expected={expected} worst={worst * 255.0:.2f}/255")
    finally:
        shutil.rmtree(work_directory, ignore_errors=True)


def run_lit(editor, image_dir):
    editor.call("reset_editor_state")
    editor.wait_idle()
    os.makedirs(image_dir, exist_ok=True)
    editor.call("set_log_levels", {"loggers": {"editor.graph_editor": "trace"}})
    try:
        lit_case_1(editor, image_dir)
        lit_case_2(editor, image_dir)
        lit_case_3_and_4_and_6(editor, image_dir)
        lit_case_5(editor, image_dir)
        lit_case_7(editor, image_dir)
        lit_case_8(editor, image_dir)
    finally:
        editor.call("set_log_levels", {"loggers": {"editor.graph_editor": "info"}})


def run_responsive(editor, image_dir, cold_problems):
    """D27: the grid tree's thumbnail program is built off the main thread while the main thread answers.
    Runs first in its editor: no program of the tree is built and no raymarch format is met yet."""
    check("the editor started cold (no SPIR-V or pipeline cache, Mesa shader cache off)", not cold_problems, "; ".join(cold_problems))
    editor.call("reset_editor_state")
    editor.wait_idle()
    if not has_rasterize(editor):
        check("palette category 'SDF' lists sdf_rasterize (an OpenVDB build)", False, f"{palette_types(editor, 'SDF')}")
        return
    scene = new_scene(editor)
    editor.call("create_graph_mesh", {"name": GRAPH_NAME, "scene_name": scene})
    # Only a shown graph has previews (doc/editor/geometry_nodes.md "Residency").
    editor.call("set_window_layout", {"placements": [{"window": "$primary_viewport"}, {"window": "Geometry Graph", "target": "$primary_viewport", "direction": "left", "fraction": 0.5}]})
    editor.wait_idle()
    marker = log_offset()

    # The non-barrier tools only: none of them waits for the evaluation run.
    from_grid = editor.call("geometry_graph_add_node", {"type": "sdf_function_from_grid"})["id"]
    sphere    = editor.call("geometry_graph_add_node", {"type": "sdf_grid_sphere"})["id"]
    editor.call("geometry_graph_set_parameter", {"node_id": sphere, "parameters": {"radius": 0.4, "voxel_size": 0.05}})
    editor.call("geometry_graph_connect", {"source_node_id": sphere, "source_slot": 0, "sink_node_id": from_grid, "sink_slot": 0})

    # R6: the get_geometry_graph barrier, sent during the compile, defers while the main thread answers.
    barrier = {}

    def send_barrier():
        start = time.monotonic()
        try:
            barrier["graph"] = editor.call("get_geometry_graph", timeout_s=RESPONSIVE_TIMEOUT)
        except Exception as error:  # noqa: BLE001 - reported by the checks below
            barrier["error"] = str(error)
        barrier["seconds"] = time.monotonic() - start
        barrier["log"] = log_text_after(marker)

    barrier_thread = threading.Thread(target=send_barrier, daemon=True)
    barrier_thread.start()

    longest = 0.0
    replies = 0
    replies_during_barrier = 0
    match = None
    deadline = time.monotonic() + RESPONSIVE_TIMEOUT
    while ((match is None) or barrier_thread.is_alive()) and (time.monotonic() < deadline):
        barrier_pending = barrier_thread.is_alive()
        start = time.monotonic()
        editor.call("get_async_status")
        elapsed = time.monotonic() - start
        longest = max(longest, elapsed)
        replies += 1
        if barrier_pending and barrier_thread.is_alive():
            replies_during_barrier += 1
        match = THUMBNAIL_BUILT.search(log_text_after(marker))
    barrier_thread.join(timeout=1.0)
    print(f"responsive: {replies} get_async_status replies, the longest {longest * 1000.0:.1f} ms")
    print(f"responsive: get_geometry_graph answered after {barrier.get('seconds', -1.0) * 1000.0:.1f} ms, "
          f"{replies_during_barrier} get_async_status replies meanwhile")
    check("the grid tree's thumbnail program is built within 120 s", match is not None)
    if match is None:
        return
    check("get_geometry_graph sent during the compile answers", "graph" in barrier, barrier.get("error", "no reply"))
    check("get_async_status answers while get_geometry_graph defers", replies_during_barrier > 0,
          f"{replies_during_barrier} replies")
    check("get_geometry_graph answers after the run that built the thumbnail program",
          THUMBNAIL_BUILT.search(barrier.get("log", "")) is not None)
    barrier_node = next((n for n in barrier.get("graph", {}).get("nodes", []) if n["id"] == from_grid), None)
    check("the barrier's reply carries the evaluated grid function", (barrier_node is not None) and not warnings_of(barrier_node),
          f"{warnings_of(barrier_node) if barrier_node is not None else 'node missing'}")
    print(f"responsive: thumbnail program {match.group(1)} built in {match.group(2)} ms on {match.group(3)}")
    check(f"no get_async_status reply took longer than {RESPONSIVE_MAX_REPLY} s", longest <= RESPONSIVE_MAX_REPLY,
          f"longest {longest:.3f} s over {replies} replies")
    check("the thumbnail program is built on a worker thread", match.group(3) == "a worker thread", match.group(0))

    # The thumbnail draws: its buffer is uploaded when the run finishes (grids case 1).
    counts = wait_log_counts(editor, marker, uploaded=1)
    check("the grid tree's sdf_buffer is uploaded", counts[0] >= 1, f"uploaded={counts[0]}")
    node = Graph(editor).node(from_grid)
    check("the grid function shows no preview warning", (node is not None) and not warnings_of(node), f"{warnings_of(node)}")
    editor.call("geometry_graph_set_view", {"zoom": 1.0})
    editor.wait_frames(10)
    os.makedirs(image_dir, exist_ok=True)
    thumbnail_path = os.path.join(image_dir, "responsive_thumbnail.png")
    editor.call("capture_screenshot", {"path": thumbnail_path})
    check("capture_screenshot writes the graph window with the grid thumbnail",
          os.path.isfile(thumbnail_path) and (os.path.getsize(thumbnail_path) > 0), thumbnail_path)

    # D24, D26: the tree in a viewport. With no format met, the viewport program pre-creates no variant: the
    # render_scene_image draw requests it, a task builds it, and the capture renders again.
    graph = Graph(editor)
    viewport_marker = log_offset()
    raymarch = graph.add("sdf_raymarch")["id"]
    graph.connect(from_grid, 0, raymarch, 0)
    editor.call("create_node", {"name": "responsive raymarch", "scene_name": scene})
    editor.wait_idle()
    editor.call("set_node_graph_mesh", {"scene_name": scene, "node_name": "responsive raymarch", "graph_mesh": GRAPH_NAME})
    node, _ = wait_node(editor, graph, raymarch, lambda n: not warnings_of(n))
    # A cold variant takes seconds (RADV without its shader cache); the capture defers until it exists.
    covered = raymarch_coverage(editor, scene, image_dir, "responsive_viewport.pfm", timeout_s=RESPONSIVE_TIMEOUT)
    check("the grid tree's sdf_raymarch draws in render_scene_image",
          (not warnings_of(node)) and (covered is not None) and (len(covered) > 100),
          f"warnings={warnings_of(node)} pixels={None if covered is None else len(covered)}")
    viewport_text = log_text_after(viewport_marker)
    viewport_match = VIEWPORT_BUILT.search(viewport_text)
    check("the grid tree's viewport program is built", viewport_match is not None)
    if viewport_match is not None:
        variant_built = f"built lit variant {viewport_match.group(1)}" in viewport_text
        check(f"no format met: a task builds viewport variant {viewport_match.group(1)}", variant_built)
        check("... and render_scene_image renders again once it exists (D26)", CAPTURE_RENDERS_AGAIN in viewport_text)
    status = editor.call("get_async_status")
    check("get_async_status reports raymarch_variants 0", status.get("raymarch_variants") == 0, f"{status.get('raymarch_variants')}")


SHADOW_GRAPH_NAME = "SDF Shadow Check"
SHADOW_CENTER     = (0.0, 0.6, 0.0)
SHADOW_RADIUS     = 0.35
SHADOW_CAMERA     = {"eye": [0.4, 2.4, 2.8], "target": [0.3, 0.2, -0.2], "fov_y_degrees": 50.0, "near": 0.05, "far": 50.0}
SHADOW_LIGHTS = (
    # (tag, create_light arguments, direction the light shines in; None: from the position toward the sphere)
    ("directional", {"type": "directional", "intensity": 3.0, "position": [0.0, 4.0, 0.0]}, (0.6, -1.0, -0.3)),
    ("spot",        {"type": "spot", "intensity": 40.0, "range": 12.0, "position": [-1.2, 2.6, 0.4],
                     "outer_spot_angle": 0.7, "inner_spot_angle": 0.5}, None),
    ("point",       {"type": "point", "intensity": 20.0, "range": 10.0, "position": [-1.0, 1.7, 0.5]}, None),
)


def normalized(v):
    length = math.sqrt(sum(c * c for c in v))
    return tuple(c / length for c in v)


def quat_toward(direction):
    """The rotation [x, y, z, w] taking a light's -Z to direction."""
    d = normalized(direction)
    # q from (0, 0, -1) to d: axis (0, 0, -1) x d, angle acos(-d.z)
    axis = (d[1], -d[0], 0.0)
    dot = -d[2]
    w = 1.0 + dot
    q = (axis[0], axis[1], axis[2], w)
    if w < 1.0e-6:
        return [1.0, 0.0, 0.0, 0.0]
    length = math.sqrt(sum(c * c for c in q))
    return [c / length for c in q]


def read_pfm(path):
    """(width, height, rows of (r, g, b)) of a render_scene_image linear PFM, top row first."""
    with open(path, "rb") as file:
        data = file.read()
    header = []
    position = 0
    while len(header) < 3:
        end = data.index(b"\n", position)
        header.append(data[position:end].decode("ascii").strip())
        position = end + 1
    width, height = (int(value) for value in header[1].split())
    byte_order = "<" if float(header[2]) < 0.0 else ">"
    values = struct.unpack(f"{byte_order}{width * height * 3}f", data[position:position + (width * height * 12)])
    rows = []
    for row in range(height):
        base = row * width * 3
        rows.append([(values[base + x * 3], values[base + x * 3 + 1], values[base + x * 3 + 2]) for x in range(width)])
    rows.reverse()  # PFM rows run bottom to top
    return width, height, rows


def write_png(path, pixels):
    """An 8-bit RGB PNG of rows of (r, g, b)."""
    height = len(pixels)
    width = len(pixels[0])
    raw = bytearray()
    for row in pixels:
        raw.append(0)
        for pixel in row:
            raw.extend(bytes(pixel[:3]))

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    with open(path, "wb") as file:
        file.write(b"\x89PNG\r\n\x1a\n")
        file.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)))
        file.write(chunk(b"IDAT", zlib.compress(bytes(raw), 6)))
        file.write(chunk(b"IEND", b""))


def luminance(pixel):
    return (0.2126 * pixel[0]) + (0.7152 * pixel[1]) + (0.0722 * pixel[2])


class Shadow_scene:
    """Ground, an SDF sphere bound to a node and a mesh sphere of the same size, shown one at a time."""

    def __init__(self, editor, image_dir):
        self.editor    = editor
        self.image_dir = image_dir
        self.scene     = new_scene(editor)
        editor.call("create_graph_mesh", {"name": SHADOW_GRAPH_NAME, "scene_name": self.scene})
        self.graph = Graph(editor)
        raymarch = self.graph.add("sdf_raymarch")["id"]
        sphere = self.graph.add("sdf3d_sphere")["id"]
        self.graph.set_parameters(sphere, {"r": SHADOW_RADIUS})
        self.graph.connect(sphere, 0, raymarch, 0)
        editor.call("create_node", {"name": "sdf caster", "scene_name": self.scene, "position": list(SHADOW_CENTER)})
        editor.wait_idle()
        editor.call("set_node_graph_mesh", {"scene_name": self.scene, "node_name": "sdf caster", "graph_mesh": SHADOW_GRAPH_NAME})
        editor.call("create_shape", {"scene_name": self.scene, "shape": "box", "name": "ground", "size": [8.0, 0.1, 8.0],
                                     "position": [0.0, -0.05, 0.0], "motion_mode": "none"})
        editor.call("create_shape", {"scene_name": self.scene, "shape": "uv_sphere", "name": "mesh caster", "radius": SHADOW_RADIUS,
                                     "slice_count": 96, "stack_count": 48, "position": list(SHADOW_CENTER), "motion_mode": "none"})
        node, _ = wait_node(editor, self.graph, raymarch, lambda n: not warnings_of(n))
        check("shadows: sdf_raymarch shows no warning", not warnings_of(node), f"{warnings_of(node)}")
        # The hard filter: a pixel is shadowed or lit, as Sdf_shadow.matches_mesh classifies it.
        editor.call("set_graphics_preset", {"shadow_filter": "hard"})
        editor.wait_idle()

    def show(self, sdf, mesh):
        for name, shown in (("sdf caster", sdf), ("mesh caster", mesh)):
            self.editor.call("set_item_property", {"item_name": name, "scene_name": self.scene, "property": "visible",
                                                   "value": "true" if shown else "false"})

    def render(self, name, camera=SHADOW_CAMERA):
        """The PNG pixels and the world position rows (shader_debug 36) of the scene."""
        self.graph.get()
        self.editor.wait_idle()
        png_path = os.path.join(self.image_dir, f"{name}.png")
        pfm_path = os.path.join(self.image_dir, f"{name}_world.pfm")
        for path in (png_path, pfm_path):
            if os.path.isfile(path):
                os.remove(path)
        self.editor.call("render_scene_image", {"scene": self.scene, "camera": camera, "width": 480, "height": 360,
                                                "output": "png", "path": png_path}, timeout_s=60.0)
        self.editor.call("render_scene_image", {"scene": self.scene, "camera": camera, "width": 480, "height": 360,
                                                "output": "linear", "shader_debug": 36, "msaa_samples": 0, "path": pfm_path}, timeout_s=60.0)
        ok = os.path.isfile(png_path) and os.path.isfile(pfm_path)
        check(f"shadows: render_scene_image writes {name}.png and its world positions", ok, png_path)
        if not ok:
            return None, None
        return decode_png(png_path)[2], read_pfm(pfm_path)[2]


def ground_mask(*worlds):
    """The pixels every world position render shows the ground top (y = 0) at."""
    height = len(worlds[0])
    width = len(worlds[0][0])
    mask = set()
    for y in range(height):
        for x in range(width):
            if all(abs(world[y][x][1]) < 0.005 for world in worlds):
                mask.add((x, y))
    return mask


def shadowed_pixels(pixels, base, mask):
    """The ground pixels at most half as bright as the scene without a caster, where that scene is lit."""
    shadowed = set()
    for (x, y) in mask:
        lit = luminance(base[y][x])
        if (lit > 24.0) and (luminance(pixels[y][x]) < (0.5 * lit)):
            shadowed.add((x, y))
    return shadowed


# Twice the receiver plane's grazing limit (doc/erhe/shadows.md "Receiver depth gradient"): a convex surface is lit there.
SHADOW_FACING_COS   = 0.1
SHADOW_CLOSE_CAMERA = {"eye": [0.15, 0.8, 1.15], "target": [0.0, 0.6, 0.0], "fov_y_degrees": 45.0, "near": 0.05, "far": 50.0}


def self_shadow_acne(s, tag, light_name, light_arguments, position, direction):
    """The close-up SDF pixels facing the light, and those the light's shadow visibility (shader_debug 30) marks shadowed."""
    paths = {name: os.path.join(s.image_dir, f"shadows_{tag}_close_{name}") for name in ("lit.png", "world.pfm", "visibility.pfm")}
    for path in paths.values():
        if os.path.isfile(path):
            os.remove(path)
    common = {"scene": s.scene, "camera": SHADOW_CLOSE_CAMERA, "width": 640, "height": 640}
    s.graph.get()
    s.editor.wait_idle()
    s.editor.call("render_scene_image", dict(common, output="png", path=paths["lit.png"]), timeout_s=60.0)
    s.editor.call("render_scene_image", dict(common, output="linear", shader_debug=36, msaa_samples=0, color_format="rgba32f",
                                             path=paths["world.pfm"]), timeout_s=60.0)
    s.editor.call("render_scene_image", dict(common, output="linear", shader_debug=30, msaa_samples=0, shadow_debug_light=light_name,
                                             path=paths["visibility.pfm"]), timeout_s=60.0)
    ok = all(os.path.isfile(path) for path in paths.values())
    check(f"shadows ({tag}): render_scene_image writes the close-up lit, world position and visibility images", ok, paths["lit.png"])
    if not ok:
        return [], []
    world = read_pfm(paths["world.pfm"])[2]
    visibility = read_pfm(paths["visibility.pfm"])[2]
    facing = []
    dark = []
    for y in range(len(world)):
        for x in range(len(world[y])):
            p = world[y][x]
            offset = tuple(p[i] - SHADOW_CENTER[i] for i in range(3))
            distance = math.sqrt(sum(c * c for c in offset))
            if (not math.isfinite(distance)) or (abs(distance - SHADOW_RADIUS) > 0.01):
                continue
            normal = tuple(c / distance for c in offset)
            to_light = normalized(tuple(-c for c in direction)) if light_arguments["type"] == "directional" \
                else normalized(tuple(position[i] - p[i] for i in range(3)))
            if sum(normal[i] * to_light[i] for i in range(3)) <= SHADOW_FACING_COS:
                continue
            facing.append((x, y))
            if visibility[y][x][0] < 0.5:
                dark.append((x, y))
    return facing, dark


def run_shadows(editor, image_dir):
    """The SDF casts and receives shadows."""
    editor.call("reset_editor_state")
    editor.wait_idle()
    os.makedirs(image_dir, exist_ok=True)
    s = Shadow_scene(editor, image_dir)
    shadow_images = []
    for tag, light_arguments, direction in SHADOW_LIGHTS:
        light_name = f"shadow {tag}"
        editor.call("create_light", dict(light_arguments, scene_name=s.scene, name=light_name, cast_shadow=True))
        position = light_arguments["position"]
        if direction is None:
            direction = tuple(SHADOW_CENTER[i] - position[i] for i in range(3))
        editor.call("set_node_transform", {"scene_name": s.scene, "node_name": light_name, "space": "world",
                                           "translation": position, "rotation_xyzw": quat_toward(direction)})
        s.show(sdf=False, mesh=False)
        base, base_world = s.render(f"shadows_{tag}_none")
        s.show(sdf=True, mesh=False)
        sdf, sdf_world = s.render(f"shadows_{tag}_sdf")
        s.show(sdf=False, mesh=True)
        mesh, mesh_world = s.render(f"shadows_{tag}_mesh")
        if (base is None) or (sdf is None) or (mesh is None):
            editor.call("delete_nodes", {"scene_name": s.scene, "names": [light_name]})
            continue
        side_by_side = [sdf[y] + mesh[y] for y in range(len(sdf))]
        combined = os.path.join(image_dir, f"shadows_{tag}_sdf_vs_mesh.png")
        write_png(combined, side_by_side)
        shadow_images.append(combined)

        # 1. The 2 % rule of Sdf_shadow.matches_mesh on the ground pixels all three renders show.
        mask = ground_mask(base_world, sdf_world, mesh_world)
        sdf_shadow = shadowed_pixels(sdf, base, mask)
        mesh_shadow = shadowed_pixels(mesh, base, mask)
        differing = len(sdf_shadow ^ mesh_shadow)
        ratio = (differing / len(mesh_shadow)) if mesh_shadow else 1.0
        print(f"  {tag}: ground {len(mask)} px, shadow sdf {len(sdf_shadow)} px, mesh {len(mesh_shadow)} px, "
              f"differing {differing} px = {100.0 * ratio:.2f} % of the mesh shadow")
        check(f"shadows ({tag}): the SDF sphere's shadow matches the mesh sphere's (differing <= 2 %)",
              (len(mesh_shadow) > 200) and (ratio <= 0.02), f"sdf={len(sdf_shadow)} mesh={len(mesh_shadow)} differing={differing}")

        # 2. Self shadowing: no acne where the SDF sphere faces the light, seen close up.
        s.show(sdf=True, mesh=False)
        facing, dark = self_shadow_acne(s, tag, light_name, light_arguments, position, direction)
        dark_ratio = (len(dark) / len(facing)) if facing else 1.0
        print(f"  {tag}: close up, facing the light (n . l > {SHADOW_FACING_COS}) {len(facing)} px, "
              f"visibility < 0.5 {len(dark)} px = {100.0 * dark_ratio:.3f} %")
        check(f"shadows ({tag}): the SDF is free of self shadowing acne where it faces the light (< 0.1 % shadowed)",
              (len(facing) > 2000) and (dark_ratio < 0.001), f"facing={len(facing)} shadowed={len(dark)}")

        # 3. Moving the bound node moves the shadow (the directional light: the shadow moves with it).
        if tag == "directional":
            s.show(sdf=True, mesh=False)
            editor.call("set_node_transform", {"scene_name": s.scene, "node_name": "sdf caster", "space": "world",
                                               "translation": [SHADOW_CENTER[0] + 0.4, SHADOW_CENTER[1], SHADOW_CENTER[2]]})
            moved, moved_world = s.render(f"shadows_{tag}_sdf_moved")
            editor.call("set_node_transform", {"scene_name": s.scene, "node_name": "sdf caster", "space": "world",
                                               "translation": list(SHADOW_CENTER)})
            if moved is not None:
                moved_mask = ground_mask(base_world, moved_world)
                moved_shadow = shadowed_pixels(moved, base, moved_mask)

                def centroid_x(pixels_set, world):
                    return (sum(world[y][x][0] for (x, y) in pixels_set) / len(pixels_set)) if pixels_set else float("nan")

                shift = centroid_x(moved_shadow, moved_world) - centroid_x(sdf_shadow, sdf_world)
                print(f"  {tag}: the node moved +0.4 in x, the shadow's centroid moved {shift:+.3f} in x ({len(moved_shadow)} px)")
                check("shadows: moving the bound node moves its shadow with it (+0.4 x, within 0.1)",
                      math.isfinite(shift) and (abs(shift - 0.4) < 0.1), f"shift={shift}")
        editor.call("delete_nodes", {"scene_name": s.scene, "names": [light_name]})
    for path in shadow_images:
        print(f"  shadow image: {path}")

    # 4. The kept-pass condition of scripts/shadow_map_cache_check.py in a viewport showing the scene.
    s.show(sdf=True, mesh=False)
    for tag, light_arguments, direction in SHADOW_LIGHTS:
        light_name = f"kept {tag}"
        editor.call("create_light", dict(light_arguments, scene_name=s.scene, name=light_name, cast_shadow=True))
        position = light_arguments["position"]
        if direction is None:
            direction = tuple(SHADOW_CENTER[i] - position[i] for i in range(3))
        editor.call("set_node_transform", {"scene_name": s.scene, "node_name": light_name, "space": "world",
                                           "translation": position, "rotation_xyzw": quat_toward(direction)})
    viewports = [viewport for viewport in editor.call("get_viewports")["viewports"] if viewport.get("scene") == s.scene]
    check("shadows: a viewport shows the shadow scene", bool(viewports), f"{editor.call('get_viewports')}")
    if viewports:
        # In front of the graph window, so the viewport renders.
        editor.call("set_window_visibility", {"title": viewports[0]["title"], "visible": True, "focus": True})
    editor.call("set_shadow_map_cache_enabled", {"enabled": True})
    s.graph.get()
    editor.wait_idle()
    editor.wait_frames(8)

    def pass_state():
        lights = editor.call("get_scene_lights", {"scene_name": s.scene}).get("lights", [])
        return {light["name"]: (light.get("shadow_cached"), light.get("shadow_draw_count"),
                                light.get("shadow_cube_cached_faces"), light.get("shadow_cube_face_draw_counts"))
                for light in lights if light.get("shadow_mapped")}

    before = pass_state()
    editor.wait_frames(8)
    after = pass_state()
    print(f"  kept passes: before {before}")
    print(f"               after  {after}")
    kept = (len(after) == len(SHADOW_LIGHTS)) and all(
        (after[name] == before.get(name)) and
        ((state[0] == 1) or (state[2] == 0x3f))
        for name, state in after.items()
    )
    check("shadows: with nothing changing every shadow pass is kept with an SDF caster in the scene (draw counts unchanged, passes cached)",
          kept, f"before={before} after={after}")
    # And the maps the cache kept equal the ones drawn without it.
    with_cache = os.path.join(image_dir, "shadows_kept_cache.png")
    without_cache = os.path.join(image_dir, "shadows_kept_no_cache.png")
    editor.call("capture_screenshot", {"path": with_cache})
    editor.call("set_shadow_map_cache_enabled", {"enabled": False})
    editor.wait_frames(8)
    editor.call("capture_screenshot", {"path": without_cache})
    editor.call("set_shadow_map_cache_enabled", {"enabled": True})
    differing = screenshot_difference(editor, with_cache, without_cache)
    print(f"  kept passes: viewport captures with and without the cache differ in {differing} pixels (above the status bar)")
    check("shadows: the viewport with the cache equals the viewport without it", differing == 0, f"{differing} pixels")


PICK_EYE          = (0.0, 1.6, 2.8)
PICK_GROUND_POINT = (1.2, 0.0, 0.0)  # a ground point beside the sphere, nothing in front of it
PICK_BOX_SIZE     = 0.2
PICK_TOLERANCE    = 0.01             # the hit's distance from the sphere's surface
PICK_TIMEOUT      = 60.0
PICK_NORMAL_TOLERANCE = 0.01         # length of the difference of the unit normals
PICK_OFF_CENTRE   = (0.2, 0.75, 0.15) # a point inside the sphere off its centre; its pixel hits the sphere off-centre
PICK_SCALE        = (1.0, 2.0, 1.0)
PICK_SCALED_POINT = (0.15, 0.95, 0.0) # inside the scaled sphere, off its centre


def pick_pixel(viewport, world):
    """The pick_at pixel a world point projects to: its window point less the viewport's origin, as
    mesh_modeling_verify.py picks."""
    import curve_verify as cv  # noqa: E402 - the viewport projection
    ndc = cv.ndc_of(viewport, world)
    return (0.5 + 0.5 * ndc[0]) * viewport["width"], (0.5 - 0.5 * ndc[1]) * viewport["height"]


def pick_content(editor, viewport, pixel, condition):
    """pick_at at pixel, again frame by frame (the id pass's readback lands frames later) until condition(content
    slot) holds or PICK_TIMEOUT passes; the last content slot."""
    arguments = {"viewport": viewport["title"], "x": float(pixel[0]), "y": float(pixel[1])}
    deadline = time.monotonic() + PICK_TIMEOUT
    while True:
        content = editor.call("pick_at", arguments)["slots"][0]
        if condition(content) or (time.monotonic() >= deadline):
            return content
        editor.wait_frames(2)


def run_pick(editor, image_dir):
    """The SDF in the id pass: hover and pick."""
    import curve_verify as cv  # noqa: E402 - the scene camera and viewport helpers
    editor.call("reset_editor_state")
    editor.wait_idle()
    os.makedirs(image_dir, exist_ok=True)
    s = Shadow_scene(editor, image_dir)
    s.show(sdf=True, mesh=False)
    cv.set_camera(editor, s.scene, PICK_EYE, SHADOW_CENTER)
    viewport = cv.viewport_of(editor, s.scene)
    s.graph.get()
    editor.wait_idle()
    centre = pick_pixel(viewport, SHADOW_CENTER)
    print(f"  pick: viewport {viewport['title']} {viewport['width']}x{viewport['height']}, sphere centre at pixel {centre[0]:.1f}, {centre[1]:.1f}")

    def names(name):
        return lambda content: content.get("valid") and (content.get("node") == name)

    # 1. The sphere's centre pixel hovers the bound node, on the sphere's surface.
    content = pick_content(editor, viewport, centre, names("sdf caster"))
    error = None
    if content.get("position") is not None:
        error = abs(math.dist(content["position"], SHADOW_CENTER) - SHADOW_RADIUS)
    print(f"  pick: centre pixel content {content}, surface distance error {error}")
    check("pick: the pixel at the SDF sphere's centre hovers the content slot with the bound node",
          content.get("valid") and (content.get("node") == "sdf caster") and ("mesh" not in content), f"{content}")
    check(f"pick: the hover position lies within {PICK_TOLERANCE} of the sphere's surface",
          (error is not None) and (error <= PICK_TOLERANCE), f"error={error}")
    check_pick_normal(content, sphere_normal, "the sphere's centre pixel")

    # 1b. Off the centre: the normal turns with the surface.
    content = pick_content(editor, viewport, pick_pixel(viewport, PICK_OFF_CENTRE), names("sdf caster"))
    check_pick_normal(content, sphere_normal, "an off-centre pixel of the sphere")

    # 2. Beside the sphere: the ground.
    content = pick_content(editor, viewport, pick_pixel(viewport, PICK_GROUND_POINT), names("ground"))
    check("pick: a pixel beside the sphere hovers the ground", content.get("node") == "ground", f"{content}")

    # 3. A mesh box between the camera and the SDF.
    box_center = [PICK_EYE[i] + 0.5 * (SHADOW_CENTER[i] - PICK_EYE[i]) for i in range(3)]
    editor.call("create_shape", {"scene_name": s.scene, "shape": "box", "name": "pick box", "size": [PICK_BOX_SIZE] * 3,
                                 "position": box_center, "motion_mode": "none"})
    editor.wait_idle()
    content = pick_content(editor, viewport, centre, names("pick box"))
    check("pick: a mesh box between the camera and the SDF hovers the box", content.get("node") == "pick box", f"{content}")
    editor.call("delete_nodes", {"scene_name": s.scene, "names": ["pick box"]})
    editor.wait_idle()

    # 4. A pick at the sphere selects the bound node: the pointer moves there (a wheel turn of zero), its hover names
    # the node, then the click.
    editor.call("select_items", {"scene_name": s.scene, "ids": []})
    editor.wait_idle()
    window_point = (viewport["x"] + centre[0], viewport["y"] + centre[1])
    editor.call("mouse_wheel", {"x": window_point[0], "y": window_point[1], "dy": 0.0})
    editor.wait_idle()
    content = pick_content(editor, viewport, centre, names("sdf caster"))
    check("pick: the sphere hovers the bound node again with the box gone", content.get("node") == "sdf caster", f"{content}")
    editor.call("mouse_click", {"x": window_point[0], "y": window_point[1]})
    deadline = time.monotonic() + PICK_TIMEOUT
    selected = []
    while True:
        selected = [item.get("name") for item in editor.call("get_selection").get("items", [])]
        if ("sdf caster" in selected) or (time.monotonic() >= deadline):
            break
        editor.wait_frames(1)
    check("pick: a click at the sphere selects the bound node", selected == ["sdf caster"], f"selection {selected}")

    # 5. The bound node hidden: the ground behind it.
    editor.call("set_item_property", {"item_name": "sdf caster", "scene_name": s.scene, "property": "visible", "value": "false"})
    editor.wait_idle()
    content = pick_content(editor, viewport, centre, names("ground"))
    check("pick: with the bound node hidden the sphere's pixel hovers the ground behind it", content.get("node") == "ground", f"{content}")

    # 6. The bound node scaled [1, 2, 1]: the ellipsoid's normal, through the inverse transpose.
    editor.call("set_item_property", {"item_name": "sdf caster", "scene_name": s.scene, "property": "visible", "value": "true"})
    editor.call("set_node_transform", {"scene_name": s.scene, "node_name": "sdf caster", "scale": list(PICK_SCALE)})
    editor.wait_idle()

    def on_ellipsoid(content):
        if not (content.get("valid") and (content.get("node") == "sdf caster") and (content.get("position") is not None)):
            return False
        q = [(content["position"][i] - SHADOW_CENTER[i]) / PICK_SCALE[i] for i in range(3)]
        return abs(math.sqrt(sum(c * c for c in q)) - SHADOW_RADIUS) <= PICK_TOLERANCE

    content = pick_content(editor, viewport, pick_pixel(viewport, PICK_SCALED_POINT), on_ellipsoid)
    check("pick: the scaled node's pixel hovers its ellipsoid surface", on_ellipsoid(content), f"{content}")
    check_pick_normal(content, ellipsoid_normal, "an ellipsoid pixel of the node scaled [1, 2, 1]")
    editor.call("set_node_transform", {"scene_name": s.scene, "node_name": "sdf caster", "scale": [1.0, 1.0, 1.0]})
    editor.wait_idle()


def sphere_normal(position):
    return normalized([position[i] - SHADOW_CENTER[i] for i in range(3)])


def ellipsoid_normal(position):
    """The normal of the sphere scaled by PICK_SCALE at the surface point radially nearest position."""
    q = normalized([(position[i] - SHADOW_CENTER[i]) / PICK_SCALE[i] for i in range(3)])
    return normalized([q[i] / PICK_SCALE[i] for i in range(3)])


def check_pick_normal(content, expected_normal_of, where):
    """pick_at reports a unit normal within PICK_NORMAL_TOLERANCE of the analytic one at the hover position."""
    normal = content.get("normal")
    error = None
    if (normal is not None) and (content.get("position") is not None):
        error = math.dist(normal, expected_normal_of(content["position"]))
    print(f"  pick: {where}: position {content.get('position')} normal {normal}, normal error {error}")
    check(f"pick: {where} reports a normal within {PICK_NORMAL_TOLERANCE} of the analytic one",
          (error is not None) and (error <= PICK_NORMAL_TOLERANCE), f"normal={normal} error={error}")


def png_rows(path):
    """(width, channels, unfiltered rows) of an 8-bit RGB / RGBA PNG."""
    with open(path, "rb") as file:
        data = file.read()
    position = 8
    width = height = 0
    channels = 4
    idat = b""
    while position < len(data):
        length = struct.unpack(">I", data[position:position + 4])[0]
        kind = data[position + 4:position + 8]
        body = data[position + 8:position + 8 + length]
        position += 12 + length
        if kind == b"IHDR":
            width, height, _, color_type = struct.unpack(">IIBB", body[:10])
            channels = 4 if color_type == 6 else 3
        elif kind == b"IDAT":
            idat += body
        elif kind == b"IEND":
            break
    raw = zlib.decompress(idat)
    stride = width * channels
    rows = []
    previous = bytearray(stride)
    offset = 0
    for _ in range(height):
        filter_type = raw[offset]
        line = bytearray(raw[offset + 1:offset + 1 + stride])
        offset += 1 + stride
        if filter_type == 1:
            for i in range(channels, stride):
                line[i] = (line[i] + line[i - channels]) & 0xFF
        elif filter_type == 2:
            for i in range(stride):
                line[i] = (line[i] + previous[i]) & 0xFF
        elif filter_type == 3:
            for i in range(stride):
                left = line[i - channels] if i >= channels else 0
                line[i] = (line[i] + ((left + previous[i]) >> 1)) & 0xFF
        elif filter_type == 4:
            for i in range(stride):
                left = line[i - channels] if i >= channels else 0
                up = previous[i]
                up_left = previous[i - channels] if i >= channels else 0
                estimate = left + up - up_left
                pa, pb, pc = abs(estimate - left), abs(estimate - up), abs(estimate - up_left)
                line[i] = (line[i] + (left if (pa <= pb and pa <= pc) else (up if pb <= pc else up_left))) & 0xFF
        rows.append(bytes(line))
        previous = line
    return width, channels, rows


def screenshot_difference(editor, path_a, path_b):
    """Differing pixels of two capture_screenshot PNGs above the status bar (its frame times differ); -1 on a size mismatch."""
    if not (os.path.isfile(path_a) and os.path.isfile(path_b)):
        return -1
    hosts = editor.call("get_imgui_hosts").get("hosts", [])
    host = next((entry for entry in hosts if entry.get("default")), None)
    windows = editor.call("get_imgui_windows").get("windows", [])
    bar = next((entry for entry in windows if "StatusBar" in str(entry.get("name", ""))), None)
    fraction = (float(bar["y"]) / float(host["height"])) if (host is not None) and (bar is not None) and (float(host.get("height", 0.0)) > 0.0) else 1.0
    width_a, channels_a, rows_a = png_rows(path_a)
    width_b, channels_b, rows_b = png_rows(path_b)
    if (width_a != width_b) or (len(rows_a) != len(rows_b)):
        return -1
    differing = 0
    for row in range(int(math.floor(len(rows_a) * fraction))):
        line_a = rows_a[row]
        line_b = rows_b[row]
        if line_a == line_b:
            continue
        for x in range(width_a):
            if line_a[x * channels_a:x * channels_a + 3] != line_b[x * channels_b:x * channels_b + 3]:
                differing += 1
    return differing


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=DEFAULT_EDITOR)
    parser.add_argument("--only-nodes", action="store_true", help="run only the nodes group")
    parser.add_argument("--only-rasterize", action="store_true", help="run only the rasterize group")
    parser.add_argument("--only-profiles", action="store_true", help="run only the profiles group")
    parser.add_argument("--only-preview", action="store_true", help="run only the preview group")
    parser.add_argument("--only-grids", action="store_true", help="run only the grids group")
    parser.add_argument("--only-curves", action="store_true", help="run only the curves group")
    parser.add_argument("--only-responsive", action="store_true", help="run only the responsive group")
    parser.add_argument("--only-materials", action="store_true", help="run only the materials group")
    parser.add_argument("--only-shadows", action="store_true", help="run only the shadows group")
    parser.add_argument("--only-lit", action="store_true", help="run only the lit group")
    parser.add_argument("--only-pick", action="store_true", help="run only the pick group")
    parser.add_argument("--only-output", action="store_true", help="run only the output group")
    parser.add_argument("--preview-dir", default=tempfile.gettempdir(),
                        help="where the preview group writes its render_scene_image PNGs")
    parser.add_argument("--image", default=os.path.join(tempfile.gettempdir(), "sdf_function_verify_smooth_union.png"),
                        help="where the rasterize group writes its render_scene_image PNG")
    args = parser.parse_args()
    run_all = not (args.only_nodes or args.only_rasterize or args.only_preview or args.only_profiles or args.only_grids or args.only_curves or args.only_responsive or args.only_materials or args.only_shadows or args.only_lit or args.only_pick or args.only_output)

    cold_problems = cold_start_problems()
    editor = Editor(args.editor)
    try:
        if run_all or args.only_responsive:
            run_responsive(editor, args.preview_dir, cold_problems)
        if run_all or args.only_nodes:
            run_nodes(editor)
        if run_all or args.only_rasterize:
            run_rasterize(editor, args.image)
        if run_all or args.only_preview:
            run_preview(editor, args.preview_dir)
        if run_all or args.only_profiles:
            run_profiles(editor, args.preview_dir)
        if run_all or args.only_grids:
            run_grids(editor, args.preview_dir)
        if run_all or args.only_curves:
            run_curves(editor)
        if run_all or args.only_materials:
            run_materials(editor)
        if run_all or args.only_shadows:
            run_shadows(editor, args.preview_dir)
        if run_all or args.only_lit:
            run_lit(editor, args.preview_dir)
        if run_all or args.only_pick:
            run_pick(editor, args.preview_dir)
        if run_all or args.only_output:
            run_output(editor)
    finally:
        editor.stop()
    failed = [label for label, ok in pav.RESULTS if not ok]
    print(f"\n{len(pav.RESULTS) - len(failed)}/{len(pav.RESULTS)} checks passed")
    for label in failed:
        print(f"  FAILED: {label}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
