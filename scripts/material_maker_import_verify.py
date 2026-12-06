#!/usr/bin/env python3
"""Checks of the Material Maker graph import (doc/editor/texture_graph.md
"Material Maker import", doc/plans/material_maker_import.md D10, D11).

Launches its own headless editor (doc/testing.md "Verify scripts") and drives
texture_graph_import_material_maker over MCP. Groups (all by default, or the
ones named by --only-<group>):

- import: each fixture of src/editor/texture_graph/test/fixtures/ imports
  into a new Graph Texture whose node and link counts match the reply's
  report; the Material Maker canvas positions reach the nodes; a fixture
  with unported nodes imports as partial with its left-out nodes listed; a
  second import of one file gets a new name; a file that is no graph is
  refused and adds nothing (no asset, no undo entry); the attribution given
  is the asset's.
- undo: one import is one undo entry; undo takes the Graph Texture out of
  the content library and redo brings it back with its nodes.
- roundtrip: an imported graph with an attribution saved to a .glb and
  loaded back has the same nodes (types, parameters, positions), links and
  attribution. A graph given an embedded node descriptor (a `descriptors`
  entry and a node of its type written into a saved .gltf) loads with the
  node, exports an image of it, is copied into a second Graph Texture
  (texture_graph_clipboard), survives undo and redo of the paste, and
  keeps both graphs' descriptors and nodes through a .glb save and load; the
  node pasted into a USD scene keeps them through a .usda save and load.
- inline: a graph with inline shader nodes (inline.ptex: two nodes of one
  shader model, one node of another file; inline_bad.ptex: GLSL that does
  not compile) imports with the node of its own type and the graph owning
  one shared descriptor; the channel images exported with
  texture_graph_export_material have content, and the descriptor survives
  a .glb save and load. With the bad GLSL the node still imports, the
  export of the channel that needs it fails with the compile error, and
  another node of the graph still renders (S6).
- render: <material-maker>/material_maker/examples/rusted_metal.ptex (or,
  without a Material Maker checkout, the basic fixture) imported and
  exported with texture_graph_export_material: every channel image has
  content and the attribution file is written beside the images. The
  images stay in --out for reading.

<material-maker> is --material-maker, else $MATERIAL_MAKER_DIR, else
~/git/material-maker; the render group falls back to the fixture with a
message when it is absent.

The editor runs in --workdir (default: the repository root), where it
reads config/ and res/ and writes logs/log.txt. Editor-driving scripts run
where config/editor/ is the committed one (doc/plans/material_maker_import.md
"Build trees"): a worktree, or a directory holding a committed config/ copy
beside a res/ link. One line is printed per check, then the summary.
"""

import argparse
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from erhe_mcp import McpClient  # noqa: E402
from prepared_asset_verify import decode_png, distinct_colors  # noqa: E402

REPO_ROOT    = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FIXTURE_DIR  = os.path.join(REPO_ROOT, "src", "editor", "texture_graph", "test", "fixtures")
FIXTURES     = ("basic", "conversions", "engine_nodes", "left_out", "nested")
GROUPS       = ("import", "undo", "roundtrip", "inline", "render")
RENDER_SIZE  = 256

if sys.platform == "win32":
    DEFAULT_EDITOR = "build_vs2026_vulkan_headless/bin/Debug/editor.exe"
elif sys.platform == "darwin":
    DEFAULT_EDITOR = "build_xcode_metal_headless/bin/Debug/editor"
else:
    DEFAULT_EDITOR = "build_ninja_linux_vulkan_headless/bin/editor"

RESULTS = []


def check(label, condition, detail=""):
    RESULTS.append((label, bool(condition)))
    suffix = f" ({detail})" if detail else ""
    print(f"{'PASS' if condition else 'FAIL'}: {label}{suffix}", flush=True)
    return bool(condition)


class Editor:
    """One headless editor launched in workdir; stopped by its own pid."""

    def __init__(self, exe, workdir):
        self.exe = exe if os.path.isabs(exe) else os.path.join(REPO_ROOT, exe)
        if not os.path.isfile(self.exe):
            raise RuntimeError(f"no editor at {self.exe}")
        self.log_path = os.path.join(workdir, "logs", "log.txt")
        os.makedirs(os.path.dirname(self.log_path), exist_ok=True)
        open(self.log_path, "w").close()
        env = dict(os.environ, ERHE_AI_DRIVER="1")
        env.setdefault("ERHE_DETERMINISTIC_CLOCK", "1")
        env.setdefault("ERHE_DEFAULT_LAYOUT", "1")
        flags = subprocess.CREATE_NO_WINDOW if sys.platform == "win32" else 0
        self.process = subprocess.Popen([self.exe], cwd=workdir, env=env, creationflags=flags,
                                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        pattern = re.compile(r"MCP server: listening on 127\.0\.0\.1:(\d+) \(pid (\d+)")
        deadline = time.monotonic() + 300.0
        while time.monotonic() < deadline:
            if self.process.poll() is not None:
                raise RuntimeError(f"editor exited with {self.process.returncode} during startup; see {self.log_path}")
            text = self.read_log()
            ports = [int(m.group(1)) for m in pattern.finditer(text) if int(m.group(2)) == self.process.pid]
            if ports and ("Main loop: completed frame 12" in text):
                self.client = McpClient(ports[0])
                return
            # Before the MCP server answers, the log is the only report: wait on the process itself.
            try:
                self.process.wait(timeout=0.1)
            except subprocess.TimeoutExpired:
                pass
        self.process.kill()
        raise RuntimeError("editor did not become ready")

    def read_log(self):
        try:
            with open(self.log_path, "r", encoding="utf-8", errors="replace") as handle:
                return handle.read()
        except OSError:
            return ""

    def call(self, tool, arguments=None, timeout_s=10.0):
        return self.client.call(tool, arguments or {}, timeout_s)

    def refusal(self, tool, arguments):
        """The error text of a call that must fail; None when it succeeded."""
        try:
            self.call(tool, arguments)
        except RuntimeError as error:
            return str(error)
        return None

    def wait_frames(self, frames=1):
        self.call("wait_frames", {"frames": frames})

    def wait_idle(self, timeout=600.0):
        """Returns once get_async_status reads settled in three consecutive frames."""
        deadline = time.monotonic() + timeout
        idle_count = 0
        while time.monotonic() < deadline:
            status = self.call("get_async_status")
            settled = status.get("idle", False) and all(
                status.get(field, 0) == 0 for field in ("pending_scene_commits", "queued_operations", "asset_loads")
            )
            idle_count = (idle_count + 1) if settled else 0
            if idle_count >= 3:
                return
        raise RuntimeError("editor not idle")

    def scene_names(self):
        return [scene["name"] for scene in self.call("list_scenes")["scenes"]]

    def wait_scene(self, name, timeout=600.0):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if name in self.scene_names():
                self.wait_idle()
                return
        raise RuntimeError(f"no scene {name}; scenes {self.scene_names()}")

    def new_scene(self):
        before = set(self.scene_names())
        self.call("create_scene")
        deadline = time.monotonic() + 300.0
        while time.monotonic() < deadline:
            added = [name for name in self.scene_names() if name not in before]
            if added:
                self.wait_idle()
                return added[0]
        raise RuntimeError("create_scene: no new scene")

    def close(self, scene):
        self.call("close_scene", {"scene_name": scene})
        deadline = time.monotonic() + 120.0
        while scene in self.scene_names():
            if time.monotonic() > deadline:
                raise RuntimeError(f"scene {scene} did not close")
        self.wait_idle()

    def save(self, scene, path):
        job = self.client.save("save_scene", {"scene_name": scene, "path": path})
        if job.get("state") != "done":
            raise RuntimeError(f"save_scene {path} failed: {json.dumps(job)[:400]}")

    def load(self, path):
        reply = self.call("load_scene", {"path": path})
        self.wait_scene(reply["scene_name"])
        return reply["scene_name"]

    def graph_textures(self, scene):
        return {g["name"]: g for g in self.call("get_graph_textures", {"scene_name": scene})["graph_textures"]}

    def node_graph(self, scene, name):
        for graph in self.call("get_scene_node_graphs", {"scene_name": scene})["node_graphs"]:
            if (graph.get("format") == "erhe_texture_graph") and (graph.get("name") == name):
                return graph
        return None

    def undo_count(self):
        return len(self.call("get_undo_redo_stack").get("undo", []))

    def import_ptex(self, scene, path, name=None, attribution=None):
        arguments = {"scene_name": scene, "path": path}
        if name is not None:
            arguments["name"] = name
        if attribution is not None:
            arguments["attribution"] = attribution
        reply = self.call("texture_graph_import_material_maker", arguments, timeout_s=120.0)
        self.wait_idle()
        return reply

    def stop(self):
        if self.process.poll() is None:
            self.process.send_signal(signal.SIGTERM)
            try:
                self.process.wait(120)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()


def fixture(name):
    return os.path.join(FIXTURE_DIR, f"{name}.ptex")


def read_ptex(path):
    """The .ptex JSON; Godot's JSON lets a comma stand before a closing bracket."""
    with open(path, "r", encoding="utf-8") as handle:
        text = handle.read()
    return json.loads(re.sub(r",(\s*[\]}])", r"\1", text))


# --- Groups --------------------------------------------------------------------------

def run_import(editor, work_dir):
    scene = editor.new_scene()
    for name in FIXTURES:
        reply = editor.import_ptex(scene, fixture(name))
        report = reply["report"]
        check(f"import {name}: imported, status {reply['status']}", reply.get("imported") is True)
        check(f"import {name}: node and link counts are the report's",
              (reply["node_count"] == report["node_count"]) and (reply["link_count"] == report["link_count"]),
              f"nodes {reply['node_count']}/{report['node_count']}, links {reply['link_count']}/{report['link_count']}")
        check(f"import {name}: the asset is in the content library", name in editor.graph_textures(scene))
        check(f"import {name}: status follows the report", reply["status"] == ("complete" if report["complete"] else "partial"))
        graph = editor.node_graph(scene, name)
        nodes = graph["nodes"] if graph else []
        positions = [(n.get("x"), n.get("y")) for n in nodes]
        check(f"import {name}: every node has a canvas position", nodes and all(None not in p for p in positions))

    # The Material Maker positions of the basic fixture reach the nodes.
    source_positions = {
        (float(n["node_position"]["x"]), float(n["node_position"]["y"]))
        for n in read_ptex(fixture("basic"))["nodes"] if n.get("type") in ("material", "perlin", "colorize")
    }
    imported_positions = {(float(n["x"]), float(n["y"])) for n in editor.node_graph(scene, "basic")["nodes"]}
    check("import basic: the material, perlin and colorize nodes sit at their Material Maker positions",
          source_positions <= imported_positions, f"missing {sorted(source_positions - imported_positions)}")

    reply = editor.import_ptex(scene, fixture("left_out"), name="left_out")
    check("import left_out again: partial with left-out nodes",
          (reply["status"] == "partial") and (len(reply["report"]["left_out"]) > 0), f"{len(reply['report']['left_out'])} left out")
    check("import left_out again: a used name gets a new one", reply["name"] == "left_out 2", reply["name"])

    attribution = {"name": "Basic", "author": "Fixture Author", "license": "CC0", "url": "https://example.invalid/basic"}
    reply = editor.import_ptex(scene, fixture("basic"), name="Attributed", attribution=attribution)
    check("import with attribution: the asset carries it", editor.graph_textures(scene)["Attributed"].get("attribution") == attribution)

    not_a_graph = os.path.join(work_dir, "not_a_graph.ptex")
    with open(not_a_graph, "w", encoding="utf-8") as handle:
        handle.write("this is not JSON")
    count_before = len(editor.graph_textures(scene))
    undo_before = editor.undo_count()
    error = editor.refusal("texture_graph_import_material_maker", {"scene_name": scene, "path": not_a_graph})
    check("import refused: a file that is no JSON is refused", (error is not None) and ("refused" in error), error or "succeeded")
    check("import refused: no asset and no undo entry added",
          (len(editor.graph_textures(scene)) == count_before) and (editor.undo_count() == undo_before))
    error = editor.refusal("texture_graph_import_material_maker", {"scene_name": scene, "path": os.path.join(work_dir, "missing.ptex")})
    check("import refused: a missing file is refused", error is not None, error or "succeeded")
    editor.close(scene)


def run_undo(editor):
    scene = editor.new_scene()
    undo_before = editor.undo_count()
    reply = editor.import_ptex(scene, fixture("nested"), name="Undo")
    check("undo: one import is one undo entry", editor.undo_count() == undo_before + 1,
          f"{undo_before} -> {editor.undo_count()}")
    editor.call("undo")
    editor.wait_idle()
    check("undo: the Graph Texture left the content library", "Undo" not in editor.graph_textures(scene))
    editor.call("redo")
    editor.wait_idle()
    graph_textures = editor.graph_textures(scene)
    check("redo: the Graph Texture is back with its nodes",
          ("Undo" in graph_textures) and (graph_textures["Undo"]["node_count"] == reply["node_count"]),
          json.dumps(graph_textures.get("Undo")))
    editor.close(scene)


def normalized_graph(graph):
    """Nodes and links as sorted JSON lines; material_output's 'scene' names the scene that holds it, which a load renames."""
    def node_line(node):
        parameters = dict(node.get("parameters") or {})
        if node.get("type") == "material_output":
            parameters.pop("scene", None)
        return json.dumps({"name": node.get("name"), "type": node.get("type"), "parameters": parameters,
                           "x": node.get("x"), "y": node.get("y")}, sort_keys=True)
    nodes = sorted(node_line(n) for n in graph["nodes"])
    links = sorted(json.dumps(link, sort_keys=True) for link in graph["links"])
    return nodes, links


def run_roundtrip(editor, work_dir):
    scene = editor.new_scene()
    attribution = {"name": "Nested", "author": "Fixture Author", "license": "CC-BY 4.0", "url": "https://example.invalid/nested"}
    editor.import_ptex(scene, fixture("nested"), name="Roundtrip", attribution=attribution)
    before = editor.node_graph(scene, "Roundtrip")
    path = os.path.join(work_dir, "roundtrip.glb")
    editor.save(scene, path)
    editor.close(scene)
    loaded = editor.load(path)
    after = editor.node_graph(loaded, "Roundtrip")
    check("roundtrip: the Graph Texture is in the loaded scene", after is not None)
    if after is not None:
        nodes_before, links_before = normalized_graph(before)
        nodes_after,  links_after  = normalized_graph(after)
        differing = sorted(set(nodes_before) ^ set(nodes_after))
        check("roundtrip: nodes (types, parameters, positions) are the same", nodes_before == nodes_after,
              f"{len(nodes_before)} / {len(nodes_after)} nodes" + (f"; first difference {differing[:2]}" if differing else ""))
        check("roundtrip: links are the same", links_before == links_after, f"{len(links_before)} / {len(links_after)} links")
    check("roundtrip: the attribution is the same",
          editor.graph_textures(loaded).get("Roundtrip", {}).get("attribution") == attribution)
    editor.close(loaded)


EMBEDDED_TYPE = "inline_test"
EMBEDDED_DESCRIPTOR = {
    "name": EMBEDDED_TYPE,
    "shader_model": {
        "name": "Inline Test",
        "global": "",
        "instance": "",
        "code": "",
        "inputs": [],
        "outputs": [{"rgba": "vec4($uv.x * $gain, $uv.y, 0.25, 1.0)", "type": "rgba"}],
        "parameters": [{"name": "gain", "label": "Gain", "type": "float", "default": 1.0, "min": 0.0, "max": 2.0, "step": 0.01}],
    },
}


def find_key(value, key):
    """The first value of key in a nested JSON value."""
    if isinstance(value, dict):
        if key in value:
            return value[key]
        children = value.values()
    elif isinstance(value, list):
        children = value
    else:
        return None
    for child in children:
        found = find_key(child, key)
        if found is not None:
            return found
    return None


def graph_lines(graph):
    """Node types with parameters and the link count; node names and positions differ between formats."""
    if graph is None:
        return None
    return sorted(json.dumps({"type": n.get("type"), "parameters": n.get("parameters")}, sort_keys=True) for n in graph["nodes"]), len(graph["links"])


def texture_graph_nodes(editor, scene, name):
    editor.call("set_texture_graph_target", {"scene_name": scene, "graph_texture": name})
    editor.wait_frames(2)
    return editor.call("get_texture_graph")["nodes"]


def export_has_content(editor, node_id, path):
    reply = editor.call("texture_graph_export_png", {"node_id": node_id, "path": path, "width": 64, "height": 64}, timeout_s=120.0)
    if not os.path.isfile(path):
        return False, json.dumps(reply)[:200]
    colors = distinct_colors(path)
    return colors > 1, f"{colors} colors"


def run_roundtrip_embedded(editor, work_dir):
    scene = editor.new_scene()
    editor.import_ptex(scene, fixture("basic"), name="Embedded")
    gltf_path = os.path.join(work_dir, "embedded.gltf")
    editor.save(scene, gltf_path)
    editor.close(scene)
    with open(gltf_path, "r", encoding="utf-8") as handle:
        gltf = json.load(handle)
    graph_textures = find_key(gltf, "graph_textures")
    entry = next((g for g in (graph_textures or []) if g.get("name") == "Embedded"), None)
    if not check("roundtrip embedded: the saved .gltf carries the Graph Texture", entry is not None):
        return
    entry["graph"]["descriptors"] = [EMBEDDED_DESCRIPTOR]
    entry["graph"]["nodes"].append({"type": EMBEDDED_TYPE, "parameters": {"gain": 0.75}, "x": 0.0, "y": -400.0})
    with open(gltf_path, "w", encoding="utf-8") as handle:
        json.dump(gltf, handle)

    loaded = editor.load(gltf_path)
    before = editor.node_graph(loaded, "Embedded")
    check("roundtrip embedded: the loaded graph owns the descriptor",
          editor.graph_textures(loaded).get("Embedded", {}).get("embedded_descriptors") == [EMBEDDED_TYPE],
          json.dumps(editor.graph_textures(loaded).get("Embedded", {}).get("embedded_descriptors")))
    embedded_nodes = [n for n in (before or {"nodes": []})["nodes"] if n.get("type") == EMBEDDED_TYPE]
    check("roundtrip embedded: the node of the embedded type is in the graph with its parameter",
          (len(embedded_nodes) == 1) and (embedded_nodes[0]["parameters"].get("gain") == 0.75),
          json.dumps(embedded_nodes)[:200])
    nodes = texture_graph_nodes(editor, loaded, "Embedded")
    node = next((n for n in nodes if n.get("type") == EMBEDDED_TYPE), None)
    if not check("roundtrip embedded: the window shows the node", node is not None):
        editor.close(loaded)
        return
    ok, detail = export_has_content(editor, node["id"], os.path.join(work_dir, "embedded_node.png"))
    check("roundtrip embedded: an image of the node exports with content", ok, detail)

    # Copy into a second graph, which lacks the descriptor; undo and redo the paste.
    editor.call("texture_graph_clipboard", {"action": "copy", "node_ids": [node["id"]]})
    editor.call("create_graph_texture", {"scene_name": loaded, "name": "Target"})
    editor.wait_idle()
    texture_graph_nodes(editor, loaded, "Target")
    undo_before = editor.undo_count()
    pasted = editor.call("texture_graph_clipboard", {"action": "paste", "position": [100.0, 100.0]})
    editor.wait_idle()
    target = editor.graph_textures(loaded).get("Target", {})
    check("roundtrip embedded: the paste adds the node and the descriptor to the second graph",
          (len(pasted.get("node_ids", [])) == 1) and (target.get("node_count") == 1) and (target.get("embedded_descriptors") == [EMBEDDED_TYPE]),
          json.dumps(target))
    check("roundtrip embedded: the paste is one undo entry", editor.undo_count() == undo_before + 1)
    editor.call("undo")
    editor.wait_idle()
    check("roundtrip embedded: undo takes the pasted node out",
          editor.graph_textures(loaded).get("Target", {}).get("node_count") == 0)
    editor.call("redo")
    editor.wait_idle()
    nodes = texture_graph_nodes(editor, loaded, "Target")
    node = next((n for n in nodes if n.get("type") == EMBEDDED_TYPE), None)
    check("roundtrip embedded: redo brings the node back with its parameter",
          (node is not None) and (node.get("parameters", {}).get("gain") == 0.75), json.dumps(node)[:200])
    if node is not None:
        ok, detail = export_has_content(editor, node["id"], os.path.join(work_dir, "pasted_node.png"))
        check("roundtrip embedded: an image of the pasted node exports with content", ok, detail)

    expected = {name: graph_lines(editor.node_graph(loaded, name)) for name in ("Embedded", "Target")}
    path = os.path.join(work_dir, "embedded_roundtrip.glb")
    editor.save(loaded, path)
    reloaded = editor.load(path)
    graph_textures = editor.graph_textures(reloaded)
    for name in ("Embedded", "Target"):
        check(f"roundtrip embedded .glb: '{name}' keeps its descriptor",
              graph_textures.get(name, {}).get("embedded_descriptors") == [EMBEDDED_TYPE],
              json.dumps(graph_textures.get(name, {}).get("embedded_descriptors")))
        after = graph_lines(editor.node_graph(reloaded, name))
        check(f"roundtrip embedded .glb: '{name}' has the same nodes and links", after == expected[name],
              f"{len(expected[name][0]) if expected[name] else None} / {len(after[0]) if after else None} nodes")
    editor.close(reloaded)
    editor.close(loaded)

    # USD: only a USD-backed scene saves as USDA, so the node is pasted (still on the clipboard) into a USD scene.
    usd_source = os.path.join(REPO_ROOT, "src", "erhe", "usd", "test", "data", "cube.usda")
    try:
        probe = json.dumps(editor.call("describe_usd_file", {"path": usd_source}))
    except RuntimeError as error:
        probe = str(error)
    if "USD support not built" in probe:
        print("roundtrip embedded: the editor is built without USD (ERHE_USD_LIBRARY=none); the .usda leg is skipped", flush=True)
        return
    usd_scene = editor.load(usd_source)
    editor.call("create_graph_texture", {"scene_name": usd_scene, "name": "UsdTarget"})
    editor.wait_idle()
    texture_graph_nodes(editor, usd_scene, "UsdTarget")
    pasted = editor.call("texture_graph_clipboard", {"action": "paste", "position": [0.0, 0.0]})
    editor.wait_idle()
    check("roundtrip embedded: the node pastes into a Graph Texture of another scene", len(pasted.get("node_ids", [])) == 1)
    expected_usd = graph_lines(editor.node_graph(usd_scene, "UsdTarget"))
    usda_path = os.path.join(work_dir, "embedded_roundtrip.usda")
    editor.save(usd_scene, usda_path)
    editor.close(usd_scene)
    text = open(usda_path, "r", encoding="utf-8").read() if os.path.isfile(usda_path) else ""
    check("roundtrip embedded .usda: the graph prim carries erhe:graph:descriptors", "erhe:graph:descriptors" in text)
    reloaded = editor.load(usda_path)
    target = editor.graph_textures(reloaded).get("UsdTarget", {})
    check("roundtrip embedded .usda: 'UsdTarget' keeps its descriptor", target.get("embedded_descriptors") == [EMBEDDED_TYPE],
          json.dumps(target.get("embedded_descriptors")))
    after = graph_lines(editor.node_graph(reloaded, "UsdTarget"))
    check("roundtrip embedded .usda: 'UsdTarget' has the same nodes and links", after == expected_usd, f"{expected_usd} / {after}")
    editor.close(reloaded)


def export_material_images(editor, reply, out_dir):
    if os.path.isdir(out_dir):
        shutil.rmtree(out_dir)
    export = editor.call("texture_graph_export_material",
                         {"node_id": reply["material_output_node_id"], "dir": out_dir, "width": 64, "height": 64}, timeout_s=300.0)
    return {os.path.basename(path): distinct_colors(path) for path in export.get("files", [])}


def run_inline(editor, work_dir):
    scene = editor.new_scene()
    reply = editor.import_ptex(scene, fixture("inline"), name="Inline")
    check("inline: imported whole, nothing left out", (reply["status"] == "complete") and (len(reply["report"]["left_out"]) == 0),
          json.dumps(reply["report"]["left_out"])[:200])
    graph = editor.node_graph(scene, "Inline")
    types = [n.get("type") for n in (graph or {"nodes": []})["nodes"]]
    check("inline: both inline nodes are in the graph with their own type", types.count("mm_inline_inline_a") == 2, str(types))
    descriptors = editor.graph_textures(scene).get("Inline", {}).get("embedded_descriptors")
    check("inline: the graph owns one descriptor, shared by both nodes", descriptors == ["mm_inline_inline_a"], json.dumps(descriptors))
    images = export_material_images(editor, reply, os.path.join(work_dir, "inline_images"))
    check("inline: the exported channel images have content", len(images) > 0 and all(c > 1 for c in images.values()), json.dumps(images))
    check("inline: the albedo of the inline node is exported", any("albedo" in name.lower() for name in images), json.dumps(images))

    # The imported graph survives a .glb save and load: the descriptor travels with the graph.
    glb_path = os.path.join(work_dir, "inline.glb")
    editor.save(scene, glb_path)
    editor.close(scene)
    loaded = editor.load(glb_path)
    check("inline: a saved and loaded scene still owns the descriptor",
          editor.graph_textures(loaded).get("Inline", {}).get("embedded_descriptors") == ["mm_inline_inline_a"])
    editor.close(loaded)

    scene = editor.new_scene()
    reply = editor.import_ptex(scene, fixture("inline_bad"), name="InlineBad")
    check("inline bad: the node imports (it is only left out when the model is refused)",
          len(reply["report"]["left_out"]) == 0, json.dumps(reply["report"]["left_out"])[:200])
    error = editor.refusal("texture_graph_export_material", {
        "node_id": reply["material_output_node_id"], "dir": os.path.join(work_dir, "inline_bad_images"), "width": 64, "height": 64})
    check("inline bad: the export of the channel that needs it fails with the compile error, no crash",
          (error is not None) and ("no_such_function" in error), (error or "succeeded")[:200])
    nodes = texture_graph_nodes(editor, scene, "InlineBad")
    perlin = next((n for n in nodes if n.get("type") == "perlin"), None)
    if check("inline bad: the window shows the graph's other node", perlin is not None):
        ok, detail = export_has_content(editor, perlin["id"], os.path.join(work_dir, "inline_bad_perlin.png"))
        check("inline bad: the rest of the graph still renders with content", ok, detail)
    editor.close(scene)


def run_render(editor, material_maker_dir, out_dir):
    source = os.path.join(material_maker_dir, "material_maker", "examples", "rusted_metal.ptex")
    if not os.path.isfile(source):
        print(f"render: no {source} (set --material-maker or MATERIAL_MAKER_DIR); exporting the basic fixture instead", flush=True)
        source = fixture("basic")
    stem = os.path.splitext(os.path.basename(source))[0]
    scene = editor.new_scene()
    attribution = {"name": stem, "author": "Material Maker examples", "license": "MIT", "url": "https://github.com/RodZill4/material-maker"}
    reply = editor.import_ptex(scene, source, attribution=attribution)
    report = reply["report"]
    print(f"render: {stem}: {reply['status']}, {report['node_count']} of {report['source_node_count']} nodes, "
          f"{len(report['left_out'])} left out ({', '.join(sorted({n['mm_type'] for n in report['left_out']}))}), "
          f"{len(report['left_out_links'])} links left out, {len(report['approximate'])} approximate", flush=True)
    node_id = reply.get("material_output_node_id")
    if not check(f"render {stem}: the import has a Material Output node", node_id is not None):
        return
    if os.path.isdir(out_dir):
        shutil.rmtree(out_dir)
    export = editor.call("texture_graph_export_material",
                         {"node_id": node_id, "dir": out_dir, "width": RENDER_SIZE, "height": RENDER_SIZE}, timeout_s=300.0)
    files = export.get("files", [])
    check(f"render {stem}: channel images exported", len(files) > 0, ", ".join(os.path.basename(f) for f in files))
    for path in files:
        width, height, _ = decode_png(path)
        colors = distinct_colors(path)
        check(f"render {stem}: {os.path.basename(path)} is {RENDER_SIZE} x {RENDER_SIZE} and has content",
              (width == RENDER_SIZE) and (height == RENDER_SIZE) and (colors > 1), f"{colors} colors")
    attribution_file = export.get("attribution_file", "")
    text = ""
    if attribution_file and os.path.isfile(attribution_file):
        with open(attribution_file, "r", encoding="utf-8") as handle:
            text = handle.read()
    check(f"render {stem}: the attribution file is written beside the images",
          ("Author: Material Maker examples" in text) and ("License: MIT" in text), attribution_file or "none")
    print(f"render: images in {out_dir}", flush=True)
    editor.close(scene)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=DEFAULT_EDITOR)
    parser.add_argument("--workdir", default=REPO_ROOT, help="the editor's working directory (config/, res/, logs/)")
    parser.add_argument("--material-maker", default=os.environ.get("MATERIAL_MAKER_DIR", os.path.expanduser("~/git/material-maker")))
    parser.add_argument("--out", default=os.path.join(REPO_ROOT, "logs", "material_maker_import_verify"))
    for group in GROUPS:
        parser.add_argument(f"--only-{group}", action="store_true", help=f"run the {group} group")
    args = parser.parse_args()
    selected = [g for g in GROUPS if getattr(args, f"only_{g}")] or list(GROUPS)

    work_dir = tempfile.mkdtemp(prefix="material_maker_import_verify_")
    editor = Editor(args.editor, os.path.abspath(args.workdir))
    try:
        if "import" in selected:
            run_import(editor, work_dir)
        if "undo" in selected:
            run_undo(editor)
        if "roundtrip" in selected:
            run_roundtrip(editor, work_dir)
            run_roundtrip_embedded(editor, work_dir)
        if "inline" in selected:
            run_inline(editor, work_dir)
        if "render" in selected:
            run_render(editor, args.material_maker, os.path.abspath(args.out))
    finally:
        editor.stop()
        shutil.rmtree(work_dir, ignore_errors=True)
    failed = [label for label, ok in RESULTS if not ok]
    print(f"checks={len(RESULTS)} pass={len(RESULTS) - len(failed)} fail={len(failed)}", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
