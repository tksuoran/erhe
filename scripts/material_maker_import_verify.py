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
- material: basic.ptex imported with material "create" adds a Material named
  as the Graph Texture in the same undo entry; once the bakes are done the
  Material's base color, normal and metallic_roughness slots sample the
  material_output node's bakes (hidden textures listed by
  get_scene_textures). Undo takes the Graph Texture, the Material and the
  bakes out of the content library; redo brings all back with the slots
  bound to the same bakes, and a size edit of the node re-bakes into them.
  Deleting the Graph Texture (delete_nodes) takes its bakes out of the
  content library; undo brings them back as its children (by texture id);
  after a compression (no undo entry) redo takes the bakes and the
  compressed copies out again, and undo brings all back under it.
  A graph without a material node (conversions.ptex) creates none and the
  report notes it; with two material nodes (left_out.ptex) the first drives
  the Material and the other gets a note. material "none" replies with
  material null and adds no Material.
- assign: basic.ptex imported with material "create" and assign_to {node,
  primitive: 0} onto a cube: get_node_details names the Material on the
  primitive, a render shows the mesh with the baked material, and undo
  restores the former material and removes the assets in the one undo entry
  (redo reassigns). primitive "all" assigns every primitive. assign_to with
  material "none", or a graph without a material node, imports and notes
  that the target is ignored; a missing node or an out-of-range primitive is
  refused with nothing imported.
- roundtrip: an imported graph with an attribution saved to a .glb and
  loaded back has the same nodes (types, parameters, positions), links and
  attribution. A graph given an embedded node descriptor (a `descriptors`
  entry and a node of its type written into a saved .gltf) loads with the
  node, exports an image of it, is copied into a second Graph Texture
  (texture_graph_clipboard), survives undo and redo of the paste, and
  keeps both graphs' descriptors and nodes through a .glb save and load; the
  node pasted into a USD scene keeps them through a .usda save and load. A
  paste of a different descriptor under a name a live node uses is
  refused, and succeeds once that node is deleted. A graph given embedded
  groups (a `groups` table whose outer asset, used by two group nodes, nests
  an inner one of an embedded descriptor) loads with both instances of the
  shared asset loaded, exports an image of one, copies a group node into a
  second Graph Texture with the entries it needs, and keeps both graphs'
  groups, nodes and links through a .glb save and load, and the pasted node
  in a USD scene through a .usda save and load (`erhe:graph:groups`).
- embedded_edit: groups.ptex (one asset, Shared, used by two group nodes)
  imports with its groups kept; texture_graph_group_asset opens the asset
  through one instance (status names the owning Graph Texture and the
  entry), an inner node parameter is changed and save writes it into the
  table: the entry is renamed by its new content, both instances reload with
  it and keep their own parameter values, and the other instance's asset
  shows the change. A second Graph Texture importing the file keeps the
  original entry. A nested entry opened from its outer asset's document
  saves with the outer entry renamed too and its instance reloaded. A .glb
  save and load keeps the edit; save_as writes a file
  that a path group node loads; closing the scene while the asset is open
  closes the document.
- ungroup: ellipse.ptex imported with its groups kept; texture_graph_ungroup
  on the Ellipse node is one undo entry: the group node is gone, the inner
  shape and transform nodes hold scale 0.2 / 0.84 and the edge from param0,
  and the links run perlin -> shape -> transform -> material output. The
  material images after Ungroup, after undo (the group node is back with
  its links and values) and after redo equal the ones before, byte for
  byte. The same for a library group (convert_to_rgb) and for a path group
  whose f input sits between rgba ends (the ungrouped link runs through a
  switch_grayscale), exported through an output node. A failed group is
  refused.
- expressions: parameter expressions (doc/editor/texture_graph.md
  "Parameter expressions"). ellipse.ptex imported with its groups kept;
  the Ellipse asset opened through its group node gets the expression
  `2 * {../scaleX}` on the inner transform's scale_y
  (texture_graph_set_expression; unresolved while the asset is edited on
  its own), and a syntax error is refused and changes nothing; Save
  reloads the instance, whose inner expression evaluates to twice the
  group's scaleX. An edit of scaleX re-evaluates it and changes the
  material images; undo and redo restore both. A .glb save and load keeps
  it. A top-level node's expression re-renders the material, survives a
  copy and paste, and a refused syntax error keeps it. Ungroup replaces
  the group reference by the group's value. A blend node at arity 2 with
  expressions on amount2 and on amount1 (reading {amount2}) keeps amount1's
  through arity 1 (unresolved there), and undo brings back both.
  expressions.ptex (Material Maker formulas) imports complete: $rnd(2, 8)
  is an rnd() expression evaluating to Material Maker's value, the $time,
  $uv and inline shader formulas make mm_expr descriptor nodes, and the
  material channels compile and export with content. The Graph Texture's
  time (set_item_property 'time'): expressions.ptex's material images change
  at time 1.5 and come back byte for byte at 0; ellipse.ptex (groups kept),
  which reads no $time, exports the same images and its material output's bake_serial
  stays; undo restores the time; a .glb save and load keeps it. A group
  holding an iteration zone whose init alone reads $time, with a run that
  spans frames (zone_time.ptex), re-bakes its material at a time change.
- inline: a graph with inline shader nodes (inline.ptex: two nodes of one
  shader model, one node of another file; inline_bad.ptex: GLSL that does
  not compile) imports with the node of its own type and the graph owning
  one shared descriptor named by its source hash; a node pastes into a
  graph imported from a file whose same-named node has another model; the
  channel images exported with
  texture_graph_export_material have content, and the descriptor survives
  a .glb save and load. With the bad GLSL the node still imports, the
  export of the channel that needs it fails with the compile error, and
  another node of the graph still renders (S6). With the bad GLSL behind two
  buffers (inline_bad_buffer.ptex) the export names the channel, the
  buffers that did not render and the compile error.
- sdf: a graph with 3D SDF nodes and raymarching (sdf.ptex) imports into a
  Graph Texture and a Graph Mesh "<name> SDF" (D17) as one undo entry: undo
  takes both out of the content library, redo brings both back. The Graph
  Mesh publishes the raymarching node's function, the sdf_render node
  renders it, its height output exports with content, and a float edit in
  the Graph Mesh (the translate's x) changes the image. With a Material
  Maker checkout, pile_of_bricks.ptex (raymarched) is imported and its
  material exported; the images stay in <--out>_sdf.
- browser_row: a copy of basic.ptex written with a manifest into
  res/editor/assets/material_maker_verify/material/ (removed afterwards;
  the downloaded library's folder is neither read nor opened) shows in the
  rescanned Asset Browser as a row found by file name, of the type
  Asset_file_material_maker, read through the Asset Browser's type filter.
- browser_tooltip: the same folder; hovering the verify_basic.ptex row shows a
  tooltip with the manifest's author line ("Fixture Author") and the worker
  scan's summary lines; hovering verify_not_a_graph.ptex shows the error
  line. The scan is awaited through get_async_status and the lines are asserted
  from the recorded text items (get_imgui_items); screenshots of both tooltips are written to <--out>_tooltip_*.png.
- browser_import: the same folder; the context menu of the verify_basic.ptex
  row holds "Import as Material" and "Import as Graph Texture". The first
  adds the Material "Verify Basic" and a Graph Texture of that name carrying
  the manifest's attribution; the second adds a Graph Texture and no Material.
  With a second scene the entries are submenus naming both scenes and the
  chosen scene receives the assets. verify_not_a_graph.ptex shows "Not
  imported" in the Material Maker Import window, and a double click on a row
  imports nothing. The window's lines are asserted from the recorded text
  items; a screenshot of the menu is written to <--out>_browser_menu.png.
- browser_drag: the same folder; the verify_basic.ptex row dragged
  (mouse_drag) onto the viewport at the pixel where a cube projects, checked
  with pick_at, adds a Material and a Graph Texture to the viewport's scene
  and assigns the Material to the cube's primitive (get_node_details), and a
  render shows it (more colors than the flat former material). A drag to a
  pixel over no mesh adds the Material with no assignment, and a drag onto
  the scene's row of the Scene Hierarchy window imports into that scene with
  no assignment. Each drop is one undo entry; one undo removes the new
  Graph Texture and Material (by id) and restores the former material.
  After the drags no Item_tree pins a drag payload item
  (get_editor_references).
- render: <material-maker>/material_maker/examples/rusted_metal.ptex (or,
  without a Material Maker checkout, the basic fixture) imported and
  exported with texture_graph_export_material: every channel image has
  content and the attribution file is written beside the images. The
  images stay in --out for reading.
- equivalence: the first EQUIVALENCE_COUNT library files (sorted) of
  res/editor/assets/material_maker/material/ whose JSON holds an inline graph
  node and whose keep import keeps a group import with material "create"
  in keep mode and in flatten mode; once the bakes are done the material
  channel images of both, exported at EQUIVALENCE_SIZE, are byte-equal. Skipped with a message when the
  downloaded library is absent.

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
import math
import os
import re
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import prepared_asset_verify  # noqa: E402
from prepared_asset_verify import decode_png, distinct_colors  # noqa: E402

REPO_ROOT    = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FIXTURE_DIR  = os.path.join(REPO_ROOT, "src", "editor", "texture_graph", "test", "fixtures")
FIXTURES     = ("basic", "conversions", "engine_nodes", "left_out", "nested", "sdf")
GROUPS       = ("import", "undo", "material", "assign", "roundtrip", "embedded_edit", "ungroup", "expressions", "inline", "sdf", "render", "browser_row", "browser_tooltip", "browser_import", "browser_drag", "equivalence")
BROWSER_DIR  = os.path.join("res", "editor", "assets", "material_maker_verify")
RENDER_SIZE  = 256
LIBRARY_DIR  = os.path.join("res", "editor", "assets", "material_maker", "material")
EQUIVALENCE_COUNT = 30
EQUIVALENCE_SIZE  = 64
MATERIAL_MAKER_POSITION_SCALE = 2.0  # material_maker_position_scale in material_maker_import.hpp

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


class Editor(prepared_asset_verify.Editor):
    """prepared_asset_verify's headless editor with the texture graph queries of these checks."""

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

    def graph_textures(self, scene):
        return {g["name"]: g for g in self.call("get_graph_textures", {"scene_name": scene})["graph_textures"]}

    def node_graph(self, scene, name):
        for graph in self.call("get_scene_node_graphs", {"scene_name": scene})["node_graphs"]:
            if (graph.get("format") == "erhe_texture_graph") and (graph.get("name") == name):
                return graph
        return None

    def graph_meshes(self, scene):
        return {g["name"]: g for g in self.call("get_graph_meshes", {"scene_name": scene})["graph_meshes"]}

    def undo_count(self):
        return len(self.call("get_undo_redo_stack").get("undo", []))

    def import_ptex(self, scene, path, name=None, attribution=None, material=None, groups=None):
        arguments = {"scene_name": scene, "path": path}
        if name is not None:
            arguments["name"] = name
        if attribution is not None:
            arguments["attribution"] = attribution
        if material is not None:
            arguments["material"] = material
        if groups is not None:
            arguments["groups"] = groups
        reply = self.call("texture_graph_import_material_maker", arguments, timeout_s=120.0)
        self.wait_idle()
        return reply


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

    # The Material Maker positions of the basic fixture reach the nodes, scaled.
    source_positions = {
        (MATERIAL_MAKER_POSITION_SCALE * float(n["node_position"]["x"]), MATERIAL_MAKER_POSITION_SCALE * float(n["node_position"]["y"]))
        for n in read_ptex(fixture("basic"))["nodes"] if n.get("type") in ("material", "perlin", "colorize")
    }
    imported_positions = {(float(n["x"]), float(n["y"])) for n in editor.node_graph(scene, "basic")["nodes"]}
    check("import basic: the material, perlin and colorize nodes sit at their scaled Material Maker positions",
          source_positions <= imported_positions, f"missing {sorted(source_positions - imported_positions)}")

    reply = editor.import_ptex(scene, fixture("left_out"), name="left_out")
    check("import left_out again: partial with left-out nodes",
          (reply["status"] == "partial") and (len(reply["report"]["left_out"]) > 0), f"{len(reply['report']['left_out'])} left out")
    check("import left_out again: a used name gets a new one", reply["name"] == "left_out 2", reply["name"])

    attribution = {"name": "Basic", "author": "Fixture Author", "license": "CC0", "url": "https://example.invalid/basic"}
    reply = editor.import_ptex(scene, fixture("basic"), name="Attributed", attribution=attribution)
    check("import with attribution: the asset carries it", editor.graph_textures(scene)["Attributed"].get("attribution") == attribution)

    reply = editor.import_ptex(scene, fixture("ellipse"), name="GroupsKeep", groups="keep")
    check("import groups keep: the report counts one group", reply["report"]["group_count"] == 1, str(reply["report"]["group_count"]))
    reply = editor.import_ptex(scene, fixture("ellipse"), name="GroupsFlatten", groups="flatten")
    check("import groups flatten: the report counts no group", reply["report"]["group_count"] == 0, str(reply["report"]["group_count"]))
    count_before = len(editor.graph_textures(scene))
    error = editor.refusal("texture_graph_import_material_maker", {"scene_name": scene, "path": fixture("ellipse"), "name": "GroupsBogus", "groups": "bogus"})
    check("import groups bogus: refused naming the values", (error is not None) and ("keep" in error) and ("flatten" in error), error or "succeeded")
    check("import groups bogus: no asset added", len(editor.graph_textures(scene)) == count_before)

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


MATERIAL_SLOTS = ("base_color", "normal", "metallic_roughness")  # the channels basic.ptex connects


def material_names(editor, scene):
    return [m["name"] for m in editor.call("get_scene_materials", {"scene_name": scene})["materials"]]


def scene_texture_list(editor, scene):
    """Every texture of the content library, the hidden bakes included, one entry each (names may repeat)."""
    return editor.call("get_scene_textures", {"scene_name": scene})["textures"]


def scene_textures(editor, scene):
    """{id: entry} of scene_texture_list."""
    return {t["id"]: t for t in scene_texture_list(editor, scene)}


def slot_textures(editor, scene, material):
    """{slot: (texture_id, texture_name)} of the Material's slots in MATERIAL_SLOTS."""
    samplers = editor.call("get_material_details", {"scene_name": scene, "material_name": material})["texture_samplers"]
    return {slot: (samplers[slot].get("texture_id"), samplers[slot].get("texture_name")) for slot in MATERIAL_SLOTS}


def bakes_of(editor, scene, graph_texture_id):
    """The bakes of a Graph Texture, the textures whose parent is it: [(id, name)] sorted by id."""
    return sorted((t["id"], t["name"]) for t in scene_texture_list(editor, scene) if t.get("parent_id") == graph_texture_id)


def run_material(editor):
    scene = editor.new_scene()
    materials_before = material_names(editor, scene)

    reply = editor.import_ptex(scene, fixture("basic"), name="Plain")
    plain_id = editor.graph_textures(scene)["Plain"]["id"]
    check("material none: the reply's material is null", ("material" in reply) and (reply["material"] is None), json.dumps(reply.get("material")))
    check("material none: no Material added", material_names(editor, scene) == materials_before, str(material_names(editor, scene)))

    undo_before = editor.undo_count()
    reply = editor.import_ptex(scene, fixture("basic"), name="Bound", material="create")
    material = reply.get("material") or {}
    check("material create: the reply names the Material as the Graph Texture", material.get("name") == "Bound", json.dumps(reply.get("material")))
    check("material create: one undo entry", editor.undo_count() == undo_before + 1, f"{undo_before} -> {editor.undo_count()}")
    check("material create: get_scene_materials holds the Material", "Bound" in material_names(editor, scene))
    wait_programs_idle(editor)
    bound = wait_condition(
        editor,
        lambda: slot_textures(editor, scene, "Bound"),
        lambda slots: all(texture_id is not None for texture_id, _ in slots.values())
    )
    bound_id = editor.graph_textures(scene)["Bound"]["id"]
    bakes = bakes_of(editor, scene, bound_id)
    plain_bakes = bakes_of(editor, scene, plain_id)
    bake_ids = {texture_id for texture_id, _ in bakes}
    slot_ids = [texture_id for texture_id, _ in bound.values()]
    print(f"  slots after the bake: {bound}", flush=True)
    print(f"  bakes (id, name) of Graph Texture {bound_id}: {bakes}", flush=True)
    check("material create: the slots sample the node's bakes (by id)", set(slot_ids) <= bake_ids, f"slots {slot_ids}, bakes {bakes}")
    names = sorted(name for _, name in bakes)
    check("material create: exactly the four channel bakes, no twin or stale bake",
          names == ["Bound Albedo", "Bound Emissive", "Bound Normal", "Bound ORM"], str(bakes))

    editor.call("undo")
    editor.wait_idle()
    listed_ids = set(scene_textures(editor, scene))
    check("undo: the Graph Texture left the content library", "Bound" not in editor.graph_textures(scene))
    check("undo: the Material left the content library", "Bound" not in material_names(editor, scene), str(material_names(editor, scene)))
    check("undo: the bakes left the content library", not (listed_ids & bake_ids), str(sorted(listed_ids & bake_ids)))
    check("undo: the other import's bakes stay", bakes_of(editor, scene, plain_id) == plain_bakes, str(bakes_of(editor, scene, plain_id)))

    editor.call("redo")
    editor.wait_idle()
    check("redo: the Graph Texture is back", "Bound" in editor.graph_textures(scene))
    check("redo: the Material is back", "Bound" in material_names(editor, scene))
    check("redo: the same bakes are back, ids and names", bakes_of(editor, scene, bound_id) == bakes, str(bakes_of(editor, scene, bound_id)))
    redone = slot_textures(editor, scene, "Bound")
    check("redo: the slots sample the same bakes", redone == bound, json.dumps(redone))

    editor.call("set_texture_graph_target", {"scene_name": scene, "graph_texture": "Bound"})  # undo cleared the target
    editor.call("texture_graph_set_parameter", {"node_id": reply["material_output_node_id"], "parameters": {"size": 512}})
    editor.wait_idle()
    wait_programs_idle(editor)
    resized = wait_condition(
        editor,
        lambda: {slot: scene_textures(editor, scene).get(texture_id, {}).get("width") for slot, (texture_id, _) in slot_textures(editor, scene, "Bound").items()},
        lambda widths: all(width == 512 for width in widths.values())
    )
    check("redo: a size edit re-bakes into the slots", all(width == 512 for width in resized.values()), json.dumps(resized))

    run_material_delete(editor, scene)

    materials_before = material_names(editor, scene)
    reply = editor.import_ptex(scene, fixture("conversions"), name="NoMaterialNode", material="create")
    notes = [note["text"] for note in reply["report"]["notes"]]
    check("material create without a material node: no Material", (reply["material"] is None) and (material_names(editor, scene) == materials_before),
          json.dumps(reply["material"]))
    check("material create without a material node: the report notes it", "no Material is created: the graph has no material node" in notes, str(notes))

    reply = editor.import_ptex(scene, fixture("left_out"), name="TwoMaterials", material="create")
    notes = [(note["node"], note["text"]) for note in reply["report"]["notes"]]
    check("material create with two material nodes: one Material", (reply["material"] or {}).get("name") == "TwoMaterials", json.dumps(reply["material"]))
    check("material create with two material nodes: the second is noted",
          any((node == "Unlit") and ("first material node drives it" in text) for node, text in notes), str(notes))
    editor.close(scene)


def bake_ids_of(editor, scene, graph_texture_id):
    """The ids of the textures whose parent prim is the Graph Texture."""
    return [texture_id for texture_id, _ in bakes_of(editor, scene, graph_texture_id)]


def run_material_delete(editor, scene):
    """Deleting the Graph Texture (delete_nodes: Selection::make_delete_operation) takes its bakes along."""
    graph_texture_id = editor.graph_textures(scene)["Bound"]["id"]
    bake_ids = bake_ids_of(editor, scene, graph_texture_id)
    slot_ids = sorted({texture_id for texture_id, _ in slot_textures(editor, scene, "Bound").values()})
    print(f"  Graph Texture {graph_texture_id}, bake ids {bake_ids}, slot texture ids {slot_ids}", flush=True)
    check("delete: the slots sample children of the Graph Texture", bool(bake_ids) and set(slot_ids) <= set(bake_ids),
          f"bakes {bake_ids}, slots {slot_ids}")

    editor.call("delete_nodes", {"scene_name": scene, "ids": [graph_texture_id]})
    editor.wait_idle()
    listed_ids = set(scene_textures(editor, scene))
    check("delete: the Graph Texture left the content library", "Bound" not in editor.graph_textures(scene))
    check("delete: its bakes left the content library", not (listed_ids & set(bake_ids)), str(sorted(listed_ids & set(bake_ids))))
    check("delete: the Material stays", "Bound" in material_names(editor, scene))

    editor.call("undo")
    editor.wait_idle()
    graph_textures = editor.graph_textures(scene)
    check("delete undo: the Graph Texture is back", graph_textures.get("Bound", {}).get("id") == graph_texture_id, json.dumps(graph_textures.get("Bound")))
    restored = bake_ids_of(editor, scene, graph_texture_id)
    check("delete undo: the bakes are back as its children", restored == bake_ids, f"restored {restored}, before {bake_ids}")

    # A compression is no operation: its copies attach after the delete was recorded, and the redo still takes them along.
    undo_before = editor.undo_count()
    editor.call("compress_graph_texture", {"graph_texture": "Bound", "scene_name": scene})
    children = wait_condition(
        editor,
        lambda: bake_ids_of(editor, scene, graph_texture_id),
        lambda ids: bool(set(ids) - set(bake_ids))
    )
    check("delete undo, compress: the compressed copies are children of the Graph Texture",
          bool(set(children) - set(bake_ids)) and (editor.undo_count() == undo_before), f"children {children}")

    editor.call("redo")
    editor.wait_idle()
    listed_ids = set(scene_textures(editor, scene))
    check("delete redo: the Graph Texture and all its children left again",
          ("Bound" not in editor.graph_textures(scene)) and not (listed_ids & set(children)), str(sorted(listed_ids & set(children))))
    editor.call("undo")
    editor.wait_idle()
    restored = bake_ids_of(editor, scene, graph_texture_id)
    check("delete undo again: all its children are back under it", restored == children, f"restored {restored}, before {children}")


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


def mesh_materials(editor, scene, node):
    """The material names of the mesh node's primitives."""
    details = editor.call("get_node_details", {"scene_name": scene, "node_name": node})
    names = []
    for mesh in details.get("meshes") or ([details["mesh"]] if details.get("mesh") else []):
        names.extend(mesh.get("materials", []))
    return names


def run_assign(editor, out_dir):
    scene = editor.new_scene()
    editor.call("create_light", {"scene_name": scene, "name": "Sun", "type": "directional", "intensity": 3.0, "position": [2.0, 3.0, 4.0]})
    editor.call("create_material", {"scene_name": scene, "name": "Former", "base_color": [0.9, 0.1, 0.1]})
    editor.call("create_shape", {"scene_name": scene, "shape": "box", "name": "Target", "material_name": "Former", "motion_mode": "none", "position": [0.0, 0.0, 0.0]})
    editor.wait_idle()
    before = mesh_materials(editor, scene, "Target")
    print(f"  primitive materials before: {before}", flush=True)
    if not check("assign: the cube starts with the Former material", before and (set(before) == {"Former"}), str(before)):
        editor.close(scene)
        return

    os.makedirs(out_dir, exist_ok=True)
    camera = {"eye": [1.8, 1.4, 2.6], "target": [0.0, 0.0, 0.0], "fov_y_degrees": 45.0, "near": 0.05, "far": 100.0}
    former_image = os.path.join(out_dir, "assign_former.png")
    editor.call("render_scene_image", {"scene": scene, "camera": camera, "width": 384, "height": 384, "path": former_image}, timeout_s=120.0)
    former_colors = distinct_colors(former_image)
    print(f"  render of the Former: {former_image}, {former_colors} colors", flush=True)

    undo_before = editor.undo_count()
    arguments = {"scene_name": scene, "path": fixture("basic"), "name": "Assigned", "material": "create",
                 "assign_to": {"node": "Target", "primitive": 0}}
    reply = editor.call("texture_graph_import_material_maker", arguments, timeout_s=120.0)
    editor.wait_idle()
    check("assign primitive 0: the reply says assigned", reply.get("assigned") is True, json.dumps(reply.get("assigned")))
    check("assign primitive 0: one undo entry", editor.undo_count() == undo_before + 1, f"{undo_before} -> {editor.undo_count()}")
    after = mesh_materials(editor, scene, "Target")
    print(f"  primitive materials after: {after}", flush=True)
    check("assign primitive 0: the primitive names the new Material", after[:1] == ["Assigned"], str(after))
    wait_programs_idle(editor)
    wait_condition(editor, lambda: slot_textures(editor, scene, "Assigned"),
                   lambda slots: all(texture_id is not None for texture_id, _ in slots.values()))
    editor.wait_idle()
    image = os.path.join(out_dir, "assign.png")
    editor.call("render_scene_image", {"scene": scene, "camera": camera, "width": 384, "height": 384, "path": image}, timeout_s=120.0)
    print(f"  render: {image}", flush=True)
    assigned_colors = distinct_colors(image)
    check("assign: the render shows the baked material, more colors than the flat Former", assigned_colors > former_colors,
          f"{assigned_colors} colors vs {former_colors} of the Former")

    editor.call("undo")
    editor.wait_idle()
    restored = mesh_materials(editor, scene, "Target")
    check("assign undo: the former material is back", restored == before, str(restored))
    check("assign undo: one step removed the Material and the Graph Texture",
          ("Assigned" not in material_names(editor, scene)) and ("Assigned" not in editor.graph_textures(scene)) and (editor.undo_count() == undo_before),
          f"materials {material_names(editor, scene)}, undo count {editor.undo_count()}")
    editor.call("redo")
    editor.wait_idle()
    check("assign redo: the Material is assigned again", mesh_materials(editor, scene, "Target")[:1] == ["Assigned"], str(mesh_materials(editor, scene, "Target")))
    editor.call("undo")
    editor.wait_idle()

    reply = editor.call("texture_graph_import_material_maker", {**arguments, "name": "AllPrims", "assign_to": {"node": "Target", "primitive": "all"}}, timeout_s=120.0)
    editor.wait_idle()
    after = mesh_materials(editor, scene, "Target")
    check("assign all: every primitive names the new Material", bool(after) and all(name == "AllPrims" for name in after), str(after))
    editor.call("undo")
    editor.wait_idle()
    check("assign all undo: the former material is back", mesh_materials(editor, scene, "Target") == before, str(mesh_materials(editor, scene, "Target")))

    undo_before = editor.undo_count()
    reply = editor.call("texture_graph_import_material_maker", {**arguments, "name": "NoMaterial", "material": "none"}, timeout_s=120.0)
    editor.wait_idle()
    notes = [note["text"] for note in reply["report"]["notes"]]
    check("assign with material none: imports and notes the target is ignored",
          reply.get("imported") and (reply.get("assigned") is False) and any("assignment target is ignored" in text for text in notes), str(notes))
    check("assign with material none: the primitive keeps its material", mesh_materials(editor, scene, "Target") == before, str(mesh_materials(editor, scene, "Target")))

    undo_before = editor.undo_count()
    for label, assign_to, expected in (
        ("a missing node", {"node": "Nope", "primitive": 0}, "assign_to.node not found in scene"),
        ("an out-of-range primitive", {"node": "Target", "primitive": 99}, "assign_to.primitive 99 out of range for mesh"),
    ):
        error = editor.refusal("texture_graph_import_material_maker", {**arguments, "name": "Refused", "assign_to": assign_to})  # the tool's error reply only
        print(f"  {label}: {str(error)[:120]}", flush=True)
        check(f"assign with {label}: refused with '{expected}'", (error is not None) and (expected in error), str(error))
    check("assign refusals: nothing was imported", ("Refused" not in editor.graph_textures(scene)) and (editor.undo_count() == undo_before))
    editor.close(scene)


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


def add_descriptor(graph, descriptor):
    """Adds descriptor to the saved graph's own ones (an imported formula has one) and returns the sorted names of all."""
    descriptors = graph.setdefault("descriptors", [])
    descriptors.append(descriptor)
    return sorted(d["name"] for d in descriptors)


def descriptor_names(graph_texture):
    return sorted(graph_texture.get("embedded_descriptors") or [])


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
    owned = add_descriptor(entry["graph"], EMBEDDED_DESCRIPTOR)
    entry["graph"]["nodes"].append({"type": EMBEDDED_TYPE, "parameters": {"gain": 0.75}, "x": 0.0, "y": -400.0})
    with open(gltf_path, "w", encoding="utf-8") as handle:
        json.dump(gltf, handle)

    loaded = editor.load(gltf_path)
    before = editor.node_graph(loaded, "Embedded")
    check("roundtrip embedded: the loaded graph owns the descriptor",
          descriptor_names(editor.graph_textures(loaded).get("Embedded", {})) == owned,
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
    for name, names in (("Embedded", owned), ("Target", [EMBEDDED_TYPE])):
        check(f"roundtrip embedded .glb: '{name}' keeps its descriptor",
              descriptor_names(graph_textures.get(name, {})) == names,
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


def run_paste_unused_descriptor(editor, work_dir):
    """A descriptor no live node uses (its nodes deleted) does not block a paste of another one of its name."""
    scene = editor.new_scene()
    editor.import_ptex(scene, fixture("basic"), name="PasteA")
    editor.import_ptex(scene, fixture("basic"), name="PasteB")
    gltf_path = os.path.join(work_dir, "paste_unused.gltf")
    editor.save(scene, gltf_path)
    editor.close(scene)
    with open(gltf_path, "r", encoding="utf-8") as handle:
        gltf = json.load(handle)
    graph_textures = find_key(gltf, "graph_textures") or []
    variant = json.loads(json.dumps(EMBEDDED_DESCRIPTOR))
    variant["shader_model"]["parameters"][0]["default"] = 1.5
    owned = {}
    for name, descriptor in (("PasteA", EMBEDDED_DESCRIPTOR), ("PasteB", variant)):
        entry = next((g for g in graph_textures if g.get("name") == name), None)
        if not check(f"paste unused: the saved .gltf carries '{name}'", entry is not None):
            return
        owned[name] = add_descriptor(entry["graph"], descriptor)
        entry["graph"]["nodes"].append({"type": EMBEDDED_TYPE, "parameters": {"gain": 0.5}, "x": 0.0, "y": -400.0})
    with open(gltf_path, "w", encoding="utf-8") as handle:
        json.dump(gltf, handle)
    loaded = editor.load(gltf_path)
    source = next((n for n in texture_graph_nodes(editor, loaded, "PasteA") if n.get("type") == EMBEDDED_TYPE), None)
    if not check("paste unused: 'PasteA' shows its embedded node", source is not None):
        editor.close(loaded)
        return
    editor.call("texture_graph_clipboard", {"action": "copy", "node_ids": [source["id"]]})
    held = next((n for n in texture_graph_nodes(editor, loaded, "PasteB") if n.get("type") == EMBEDDED_TYPE), None)
    if not check("paste unused: 'PasteB' shows its embedded node", held is not None):
        editor.close(loaded)
        return
    error = editor.refusal("texture_graph_clipboard", {"action": "paste", "position": [0.0, 0.0]})
    check("paste unused: a different descriptor under a name a live node uses is refused", error is not None, str(error))
    editor.call("texture_graph_remove_node", {"node_id": held["id"]})
    editor.wait_idle()
    pasted = editor.call("texture_graph_clipboard", {"action": "paste", "position": [0.0, 0.0]})
    editor.wait_idle()
    target = editor.graph_textures(loaded).get("PasteB", {})
    check("paste unused: with the user's node deleted the paste succeeds",
          (len(pasted.get("node_ids", [])) == 1) and (descriptor_names(target) == owned["PasteB"]), json.dumps(target)[:300])
    editor.close(loaded)


GROUP_OUTER = "verify_group_outer"
GROUP_INNER = "verify_group_inner"
GROUP_INTERFACE = {"inputs": [], "outputs": [{"name": "out", "type": "rgba"}]}


def group_asset(inner_type, inner_parameters):
    """A group asset of one node of inner_type feeding one group output."""
    return {
        "version": 1,
        "nodes": [
            {"type": inner_type, "parameters": inner_parameters},
            {"type": "group_output", "parameters": {"name": "out", "type": "rgba", "order": 0}},
        ],
        "links": [{"source_node": 0, "source_slot": 0, "sink_node": 1, "sink_slot": 0}],
    }


def group_nodes(editor, scene, name):
    return [n for n in texture_graph_nodes(editor, scene, name) if n.get("type") == GROUP_OUTER]


def run_roundtrip_groups(editor, work_dir):
    """Embedded groups (doc/editor/texture_graph.md "Embedded groups"): load, nest, share, copy, save."""
    scene = editor.new_scene()
    editor.import_ptex(scene, fixture("basic"), name="Grouped")
    gltf_path = os.path.join(work_dir, "groups.gltf")
    editor.save(scene, gltf_path)
    editor.close(scene)
    with open(gltf_path, "r", encoding="utf-8") as handle:
        gltf = json.load(handle)
    entry = next((g for g in (find_key(gltf, "graph_textures") or []) if g.get("name") == "Grouped"), None)
    if not check("roundtrip groups: the saved .gltf carries the Graph Texture", entry is not None):
        return
    owned = add_descriptor(entry["graph"], EMBEDDED_DESCRIPTOR)
    entry["graph"]["groups"] = [
        {"name": GROUP_OUTER, "asset": group_asset(GROUP_INNER, {"interface": GROUP_INTERFACE})},
        {"name": GROUP_INNER, "asset": group_asset(EMBEDDED_TYPE, {"gain": 0.5})},
    ]
    for y in (-400.0, -600.0):
        entry["graph"]["nodes"].append({"type": GROUP_OUTER, "parameters": {"interface": GROUP_INTERFACE}, "x": 0.0, "y": y})
    with open(gltf_path, "w", encoding="utf-8") as handle:
        json.dump(gltf, handle)

    loaded = editor.load(gltf_path)
    graph = editor.graph_textures(loaded).get("Grouped", {})
    check("roundtrip groups: the loaded graph owns both entries and the descriptor",
          (graph.get("embedded_groups") == [GROUP_OUTER, GROUP_INNER]) and (descriptor_names(graph) == owned),
          json.dumps({k: graph.get(k) for k in ("embedded_groups", "embedded_descriptors")}))
    nodes = group_nodes(editor, loaded, "Grouped")
    states = [(n.get("group", {}).get("state"), n.get("group", {}).get("asset"), n.get("group", {}).get("error")) for n in nodes]
    check("roundtrip groups: both instances of the shared asset load",
          (len(nodes) == 2) and all((state == "loaded") and (asset == f"embedded:{GROUP_OUTER}") for state, asset, _ in states),
          json.dumps(states)[:300])
    if len(nodes) != 2:
        editor.close(loaded)
        return
    ok, detail = export_has_content(editor, nodes[0]["id"], os.path.join(work_dir, "group_node.png"))
    check("roundtrip groups: an image of a group node exports with content", ok, detail)

    editor.call("texture_graph_clipboard", {"action": "copy", "node_ids": [nodes[0]["id"]]})
    editor.call("create_graph_texture", {"scene_name": loaded, "name": "GroupTarget"})
    editor.wait_idle()
    texture_graph_nodes(editor, loaded, "GroupTarget")
    pasted = editor.call("texture_graph_clipboard", {"action": "paste", "position": [100.0, 100.0]})
    editor.wait_idle()
    target = editor.graph_textures(loaded).get("GroupTarget", {})
    check("roundtrip groups: the paste adds the group node with the entries it nests and the descriptor",
          (len(pasted.get("node_ids", [])) == 1) and (target.get("embedded_groups") == [GROUP_OUTER, GROUP_INNER])
          and (target.get("embedded_descriptors") == [EMBEDDED_TYPE]),
          json.dumps(target)[:300])
    pasted_nodes = group_nodes(editor, loaded, "GroupTarget")
    check("roundtrip groups: the pasted group loads",
          (len(pasted_nodes) == 1) and (pasted_nodes[0].get("group", {}).get("state") == "loaded"), json.dumps(pasted_nodes)[:300])

    expected = {name: graph_lines(editor.node_graph(loaded, name)) for name in ("Grouped", "GroupTarget")}
    path = os.path.join(work_dir, "groups_roundtrip.glb")
    editor.save(loaded, path)
    reloaded = editor.load(path)
    graph_textures = editor.graph_textures(reloaded)
    for name in ("Grouped", "GroupTarget"):
        check(f"roundtrip groups .glb: '{name}' keeps its entries",
              graph_textures.get(name, {}).get("embedded_groups") == [GROUP_OUTER, GROUP_INNER],
              json.dumps(graph_textures.get(name, {}).get("embedded_groups")))
        after = graph_lines(editor.node_graph(reloaded, name))
        check(f"roundtrip groups .glb: '{name}' has the same nodes and links", after == expected[name],
              f"{len(expected[name][0]) if expected[name] else None} / {len(after[0]) if after else None} nodes")
        reloaded_nodes = group_nodes(editor, reloaded, name)
        check(f"roundtrip groups .glb: the group nodes of '{name}' load",
              bool(reloaded_nodes) and all(n.get("group", {}).get("state") == "loaded" for n in reloaded_nodes))
    editor.close(reloaded)
    editor.close(loaded)

    usd_source = os.path.join(REPO_ROOT, "src", "erhe", "usd", "test", "data", "cube.usda")
    try:
        probe = json.dumps(editor.call("describe_usd_file", {"path": usd_source}))
    except RuntimeError as error:
        probe = str(error)
    if "USD support not built" in probe:
        print("roundtrip groups: the editor is built without USD (ERHE_USD_LIBRARY=none); the .usda leg is skipped", flush=True)
        return
    usd_scene = editor.load(usd_source)
    editor.call("create_graph_texture", {"scene_name": usd_scene, "name": "UsdGroups"})
    editor.wait_idle()
    texture_graph_nodes(editor, usd_scene, "UsdGroups")
    pasted = editor.call("texture_graph_clipboard", {"action": "paste", "position": [0.0, 0.0]})
    editor.wait_idle()
    check("roundtrip groups: the group node pastes into a Graph Texture of a USD scene", len(pasted.get("node_ids", [])) == 1)
    expected_usd = graph_lines(editor.node_graph(usd_scene, "UsdGroups"))
    usda_path = os.path.join(work_dir, "groups_roundtrip.usda")
    editor.save(usd_scene, usda_path)
    editor.close(usd_scene)
    text = open(usda_path, "r", encoding="utf-8").read() if os.path.isfile(usda_path) else ""
    check("roundtrip groups .usda: the graph prim carries erhe:graph:groups", "erhe:graph:groups" in text)
    reloaded = editor.load(usda_path)
    target = editor.graph_textures(reloaded).get("UsdGroups", {})
    check("roundtrip groups .usda: 'UsdGroups' keeps its entries", target.get("embedded_groups") == [GROUP_OUTER, GROUP_INNER],
          json.dumps(target.get("embedded_groups")))
    after = graph_lines(editor.node_graph(reloaded, "UsdGroups"))
    check("roundtrip groups .usda: 'UsdGroups' has the same nodes and links", after == expected_usd, f"{expected_usd} / {after}")
    reloaded_nodes = group_nodes(editor, reloaded, "UsdGroups")
    check("roundtrip groups .usda: the group node loads",
          (len(reloaded_nodes) == 1) and (reloaded_nodes[0].get("group", {}).get("state") == "loaded"), json.dumps(reloaded_nodes)[:300])
    editor.close(reloaded)


def embedded_instances(editor, scene, name):
    """{asset key: [group nodes]} of the embedded group nodes of a Graph Texture."""
    instances = {}
    for node in texture_graph_nodes(editor, scene, name):
        asset = node.get("group", {}).get("asset", "")
        if asset.startswith("embedded:"):
            instances.setdefault(asset, []).append(node)
    return instances


def group_asset_status(editor, arguments=None):
    reply = editor.call("texture_graph_group_asset", arguments or {"action": "status"})
    editor.wait_idle()
    return reply


def inner_parameter_of(editor, status):
    """(node_id, key, value) of a number parameter of an inner node that no exposed parameter targets."""
    targeted = {(t["node_id"], t["parameter"]) for p in status.get("parameters", []) for t in p.get("targets", [])}
    candidates = []
    for node in editor.call("get_texture_graph")["nodes"]:
        if node.get("type") in ("group_input", "group_output"):
            continue
        for key, value in sorted((node.get("parameters") or {}).items()):
            if isinstance(value, (int, float)) and not isinstance(value, bool) and ((node["id"], key) not in targeted) and (key != "seed"):
                candidates.append((not isinstance(value, float), node["id"], key, value))  # a float first
    return min(candidates)[1:] if candidates else None


def doc_parameter(editor, node_type, key):
    for node in editor.call("get_texture_graph")["nodes"]:
        if node.get("type") == node_type:
            return (node.get("parameters") or {}).get(key)
    return None


def instance_values(nodes):
    return sorted(json.dumps({p["name"]: p.get("value") for p in n.get("group", {}).get("parameters", [])}, sort_keys=True) for n in nodes)


def run_embedded_edit(editor, work_dir):
    """Editing an embedded group in place (doc/editor/texture_graph.md "Embedded groups", "Editing a group asset")."""
    scene = editor.new_scene()
    editor.import_ptex(scene, fixture("groups"), name="EditA", groups="keep")
    shared = [(asset, nodes) for asset, nodes in embedded_instances(editor, scene, "EditA").items() if len(nodes) == 2]
    if not check("embedded_edit: groups.ptex has one embedded asset used by two group nodes", len(shared) == 1, str([a for a, _ in shared])):
        editor.close(scene)
        return
    old_key, old_nodes = shared[0]
    old_name = old_key[len("embedded:"):]
    values_before = instance_values(old_nodes)

    status = group_asset_status(editor, {"action": "open", "node_id": old_nodes[0]["id"]})
    check("embedded_edit: open through an instance names the owning graph and the entry",
          status.get("open") and (status.get("embedded") == {"graph": "EditA", "entry": old_name}), json.dumps(status.get("embedded")))
    picked = inner_parameter_of(editor, status)
    if not check("embedded_edit: the asset has an inner number parameter no exposed parameter targets", picked is not None):
        editor.close(scene)
        return
    node_id, key, value = picked
    node_type = next(n["type"] for n in editor.call("get_texture_graph")["nodes"] if n["id"] == node_id)
    # An integer is an enum index: the next one.
    new_value = (value + 1) if isinstance(value, int) else (0.375 if value != 0.375 else 0.625)
    editor.call("texture_graph_set_parameter", {"node_id": node_id, "parameters": {key: new_value}})
    editor.wait_idle()
    status = group_asset_status(editor, {"action": "save"})
    new_name = (status.get("embedded") or {}).get("entry", "")
    reloads = status.get("reloads", [])
    print(f"  edited {node_type}.{key} {value} -> {new_value}; entry {old_name} -> {new_name}", flush=True)
    check("embedded_edit: save into the table renames the entry by its new content", new_name.startswith("mm_group_") and (new_name != old_name), new_name)
    check("embedded_edit: save reloads both instances",
          (len(reloads) == 2) and all(r.get("reloaded") and (r.get("graph") == "EditA") for r in reloads), json.dumps(reloads))
    group_asset_status(editor, {"action": "close"})

    instances = embedded_instances(editor, scene, "EditA")
    new_nodes = instances.get(f"embedded:{new_name}", [])
    check("embedded_edit: both instances use the edited entry and load",
          (len(new_nodes) == 2) and all(n.get("group", {}).get("state") == "loaded" for n in new_nodes) and (old_key not in instances),
          json.dumps(sorted(instances.keys())))
    check("embedded_edit: the instances keep their own parameter values", instance_values(new_nodes) == values_before,
          f"{values_before} / {instance_values(new_nodes)}")
    groups_a = editor.graph_textures(scene).get("EditA", {}).get("embedded_groups", [])
    check("embedded_edit: the table holds the edited entry, not the old one", (new_name in groups_a) and (old_name not in groups_a), json.dumps(groups_a))
    if len(new_nodes) == 2:
        group_asset_status(editor, {"action": "open", "node_id": new_nodes[1]["id"]})
        check("embedded_edit: the other instance's asset shows the edit", doc_parameter(editor, node_type, key) == new_value,
              str(doc_parameter(editor, node_type, key)))
        group_asset_status(editor, {"action": "close"})

    # A nested entry, opened from its outer asset: the outer entry takes the new name and its instance reloads.
    outer = None
    for asset, nodes in embedded_instances(editor, scene, "EditA").items():
        if asset == f"embedded:{new_name}":
            continue
        group_asset_status(editor, {"action": "open", "node_id": nodes[0]["id"]})
        nested = [n for n in editor.call("get_texture_graph")["nodes"] if n.get("group", {}).get("asset", "").startswith("embedded:")]
        if nested:
            outer = (asset, nodes[0]["id"], nested[0])
            break
        group_asset_status(editor, {"action": "close"})
    if check("embedded_edit: groups.ptex has an embedded asset nesting another", outer is not None):
        outer_key, outer_id, nested_node = outer
        status = group_asset_status(editor, {"action": "open", "node_id": nested_node["id"]})
        check("embedded_edit: a nested group opens as an entry of the same graph",
              status.get("embedded") == {"graph": "EditA", "entry": nested_node["group"]["asset"][len("embedded:"):]}, json.dumps(status.get("embedded")))
        nested_pick = inner_parameter_of(editor, status)
        if nested_pick is not None:
            nested_id, nested_key, nested_value = nested_pick
            editor.call("texture_graph_set_parameter", {"node_id": nested_id, "parameters": {nested_key: (nested_value + 1) if isinstance(nested_value, int) else (nested_value + 0.125)}})
            editor.wait_idle()
            status = group_asset_status(editor, {"action": "save"})
            reloads = status.get("reloads", [])
            check("embedded_edit: saving the nested entry reloads the outer asset's instance",
                  [(r.get("node_id"), r.get("reloaded")) for r in reloads] == [(outer_id, True)], json.dumps(reloads))
            group_asset_status(editor, {"action": "close"})
            after = [n for n in texture_graph_nodes(editor, scene, "EditA") if n["id"] == outer_id]
            check("embedded_edit: the outer instance takes the renamed outer entry and loads",
                  bool(after) and (after[0]["group"]["asset"] != outer_key) and (after[0]["group"]["state"] == "loaded"),
                  json.dumps(after[0]["group"] if after else None)[:200])
        else:
            check("embedded_edit: the nested asset has an inner number parameter", False)

    editor.import_ptex(scene, fixture("groups"), name="EditB", groups="keep")
    groups_b = editor.graph_textures(scene).get("EditB", {}).get("embedded_groups", [])
    other = embedded_instances(editor, scene, "EditB").get(old_key, [])
    check("embedded_edit: a second Graph Texture importing the file keeps its own original entry",
          (old_name in groups_b) and (new_name not in groups_b) and (len(other) == 2), json.dumps(groups_b))
    if other:
        group_asset_status(editor, {"action": "open", "node_id": other[0]["id"]})
        check("embedded_edit: the second graph's asset is unedited", doc_parameter(editor, node_type, key) == value,
              str(doc_parameter(editor, node_type, key)))
        group_asset_status(editor, {"action": "close"})

    path = os.path.join(work_dir, "embedded_edit.glb")
    editor.save(scene, path)
    editor.close(scene)
    loaded = editor.load(path)
    loaded_nodes = embedded_instances(editor, loaded, "EditA").get(f"embedded:{new_name}", [])
    check(".glb embedded_edit: the instances load with the edited entry and their own values",
          (len(loaded_nodes) == 2) and all(n.get("group", {}).get("state") == "loaded" for n in loaded_nodes)
          and (instance_values(loaded_nodes) == values_before), json.dumps(instance_values(loaded_nodes)))
    if not loaded_nodes:
        editor.close(loaded)
        return
    group_asset_status(editor, {"action": "open", "node_id": loaded_nodes[0]["id"]})
    check(".glb embedded_edit: the loaded asset keeps the edit", doc_parameter(editor, node_type, key) == new_value,
          str(doc_parameter(editor, node_type, key)))

    file_path = os.path.join(work_dir, "embedded_edit_group.json")
    status = group_asset_status(editor, {"action": "save_as", "path": file_path})
    check("embedded_edit: save_as writes a group file and the document becomes the file's",
          os.path.isfile(file_path) and (status.get("embedded") is None) and (status.get("path") == file_path), json.dumps(status.get("embedded")))
    group_asset_status(editor, {"action": "close"})
    editor.call("create_graph_texture", {"scene_name": loaded, "name": "PathGroup"})
    editor.wait_idle()
    texture_graph_nodes(editor, loaded, "PathGroup")
    added = editor.call("texture_graph_add_node", {"type": "group"})
    editor.wait_idle()
    path_node_id = added.get("node_id", added.get("id"))
    editor.call("texture_graph_set_parameter", {"node_id": path_node_id, "parameters": {"path": file_path}})
    editor.wait_idle()
    path_nodes = [n for n in editor.call("get_texture_graph")["nodes"] if n["id"] == path_node_id]
    path_group = path_nodes[0].get("group", {}) if path_nodes else {}
    check("embedded_edit: a path group node loads the saved file", (path_group.get("state") == "loaded") and (path_group.get("node_count", 0) > 0),
          json.dumps(path_group)[:300])

    texture_graph_nodes(editor, loaded, "EditA")
    status = group_asset_status(editor, {"action": "open", "node_id": loaded_nodes[0]["id"]})
    check("embedded_edit: the asset opens again before the scene closes", bool(status.get("open")) and (status.get("embedded") is not None))
    editor.close(loaded)
    status = group_asset_status(editor)
    check("embedded_edit: closing the owning scene closes the document", not status.get("open"), json.dumps(status)[:200])


def call_error(editor, tool, arguments):
    """The error text of a refused tool call, None when it succeeds."""
    try:
        editor.call(tool, arguments)
    except RuntimeError as error:
        return str(error)
    return None


def material_bytes(editor, material_output_node_id, out_dir):
    """{file name: bytes} of the material channel images."""
    if os.path.isdir(out_dir):
        shutil.rmtree(out_dir)
    export = editor.call("texture_graph_export_material",
                         {"node_id": material_output_node_id, "dir": out_dir, "width": 64, "height": 64}, timeout_s=300.0)
    images = {}
    for path in export.get("files", []):
        if path.endswith(".png"):
            with open(path, "rb") as handle:
                images[os.path.basename(path)] = handle.read()
    return images


def has_link(graph, source_id, source_slot, sink_id, sink_slot):
    return any((l["source_node_id"], l["source_slot"], l["sink_node_id"], l["sink_slot"]) == (source_id, source_slot, sink_id, sink_slot)
               for l in graph["links"])


def ungroup_and_compare(editor, label, group_id, export, check_after=None):
    """Ungroups group_id, then checks the image after it, after undo and after redo against the one before."""
    before = export()
    graph_before = editor.call("get_texture_graph")
    undo_before = editor.undo_count()
    reply = editor.call("texture_graph_ungroup", {"node_id": group_id})
    editor.wait_idle()
    graph = editor.call("get_texture_graph")
    ids = {n["id"] for n in graph["nodes"]}
    check(f"ungroup {label}: one undo entry; the group node is gone and the new nodes are in the graph",
          (editor.undo_count() == undo_before + 1) and (group_id not in ids) and set(reply.get("node_ids", [])) <= ids and reply.get("node_ids"),
          json.dumps(reply))
    if check_after is not None:
        check_after(graph, reply)
    check(f"ungroup {label}: the image after Ungroup equals the one before", bool(before) and (export() == before))
    editor.call("undo")
    editor.wait_idle()
    restored = editor.call("get_texture_graph")
    check(f"ungroup {label}: undo restores the group node with its links",
          (group_id in {n["id"] for n in restored["nodes"]})
          and (sorted(json.dumps(l, sort_keys=True) for l in restored["links"]) == sorted(json.dumps(l, sort_keys=True) for l in graph_before["links"])),
          f"{len(restored['links'])} / {len(graph_before['links'])} links")
    check(f"ungroup {label}: undo keeps the group's parameter values",
          [n.get("parameters") for n in restored["nodes"] if n["id"] == group_id] == [n.get("parameters") for n in graph_before["nodes"] if n["id"] == group_id])
    check(f"ungroup {label}: the image after undo equals the one before", export() == before)
    editor.call("redo")
    editor.wait_idle()
    redone = editor.call("get_texture_graph")
    redone_ids = {n["id"] for n in redone["nodes"]}
    check(f"ungroup {label}: redo ungroups again", (group_id not in redone_ids) and set(reply.get("node_ids", [])) <= redone_ids
          and (len(redone["links"]) == len(graph["links"])))
    check(f"ungroup {label}: the image after redo equals the one before", export() == before)
    return reply


def run_ungroup(editor, work_dir):
    """Ungroup (doc/editor/texture_graph.md "Groups"): an embedded, a library and a path group; undo and redo."""
    scene = editor.new_scene()
    reply = editor.import_ptex(scene, fixture("ellipse"), name="Ungroup", groups="keep")
    nodes = texture_graph_nodes(editor, scene, "Ungroup")
    groups = [n for n in nodes if n.get("group", {}).get("asset", "").startswith("embedded:")]
    perlin = next((n["id"] for n in nodes if n.get("type") == "perlin"), None)
    if not check("ungroup: ellipse.ptex imports with one embedded group node", (len(groups) == 1) and (perlin is not None)):
        editor.close(scene)
        return
    material_output = reply["material_output_node_id"]
    out_dir = os.path.join(work_dir, "ungroup_material")

    def check_ellipse(graph, _reply):
        shapes     = [n for n in graph["nodes"] if n.get("type") == "shape"]
        transforms = [n for n in graph["nodes"] if n.get("type") == "transform"]
        if not check("ungroup Ellipse: the inner shape and transform nodes are in the graph", (len(shapes) == 1) and (len(transforms) == 1)):
            return
        shape, transform = shapes[0], transforms[0]
        values = (transform["parameters"].get("scale_x"), transform["parameters"].get("scale_y"), shape["parameters"].get("edge"))
        check("ungroup Ellipse: the inner nodes hold the group's values (scale 0.2 / 0.84, edge from param0)",
              all(isinstance(v, (int, float)) for v in values) and (abs(values[0] - 0.2) < 1e-6) and (abs(values[1] - 0.84) < 1e-6)
              and (abs(values[2] - groups[0]["parameters"]["param0"]) < 1e-6), str(values))
        check("ungroup Ellipse: the links run through (perlin -> shape, shape -> transform, transform -> material output)",
              has_link(graph, perlin, 0, shape["id"], 1) and has_link(graph, shape["id"], 0, transform["id"], 0)
              and has_link(graph, transform["id"], 0, material_output, 2), json.dumps(graph["links"]))

    ungroup_and_compare(editor, "Ellipse", groups[0]["id"], lambda: material_bytes(editor, material_output, out_dir), check_ellipse)

    # A library group between perlin and an output node.
    library = editor.call("texture_graph_add_node", {"type": "convert_to_rgb"})
    editor.wait_idle()
    library_id = library.get("node_id", library.get("id"))
    output = editor.call("texture_graph_add_node", {"type": "output"})
    editor.wait_idle()
    output_id = output.get("node_id", output.get("id"))
    editor.call("texture_graph_connect", {"source_node_id": perlin, "source_slot": 0, "sink_node_id": library_id, "sink_slot": 0})
    editor.call("texture_graph_connect", {"source_node_id": library_id, "source_slot": 0, "sink_node_id": output_id, "sink_slot": 0})
    editor.wait_idle()
    output_path = os.path.join(work_dir, "ungroup_output.png")
    ungroup_and_compare(editor, "library convert_to_rgb", library_id, lambda: export_bytes(editor, output_id, output_path))

    # A path group whose f input sits between rgba ends: the ungrouped link keeps the f conversion.
    asset_path = os.path.join(work_dir, "ungroup_narrowing.json")
    with open(asset_path, "w", encoding="utf-8") as handle:
        json.dump({"version": 1, "nodes": [
            {"type": "group_input",  "parameters": {"name": "in",  "type": "f",    "order": 0}, "x": 0.0,   "y": 0.0},
            {"type": "reroute",      "parameters": {},                                         "x": 300.0, "y": 0.0},
            {"type": "group_output", "parameters": {"name": "out", "type": "rgba", "order": 0}, "x": 600.0, "y": 0.0}
        ], "links": [
            {"source_node": 0, "source_slot": 0, "sink_node": 1, "sink_slot": 0},
            {"source_node": 1, "source_slot": 0, "sink_node": 2, "sink_slot": 0}
        ]}, handle)
    uniform = editor.call("texture_graph_add_node", {"type": "uniform"})
    uniform_id = uniform.get("node_id", uniform.get("id"))
    editor.call("texture_graph_set_parameter", {"node_id": uniform_id, "parameters": {"color": [0.9, 0.2, 0.1, 1.0]}})
    path_group = editor.call("texture_graph_add_node", {"type": "group"})
    path_group_id = path_group.get("node_id", path_group.get("id"))
    editor.call("texture_graph_set_parameter", {"node_id": path_group_id, "parameters": {"path": asset_path}})
    editor.call("texture_graph_connect", {"source_node_id": uniform_id, "source_slot": 0, "sink_node_id": path_group_id, "sink_slot": 0})
    editor.call("texture_graph_connect", {"source_node_id": path_group_id, "source_slot": 0, "sink_node_id": output_id, "sink_slot": 0})
    editor.wait_idle()

    def check_conversion(graph, reply):
        switches = [n for n in graph["nodes"] if (n.get("type") == "switch_grayscale") and (n["id"] in reply.get("node_ids", []))]
        check("ungroup narrowing: a switch_grayscale keeps the f conversion between the rgba ends",
              (len(switches) == 1) and has_link(graph, uniform_id, 0, switches[0]["id"], 0), json.dumps(reply))
        _, _, pixels = decode_png(output_path)
        check("ungroup narrowing: the output stays grey (the mean of the uniform color's channels), not the color",
              (pixels[0] == pixels[1] == pixels[2]) and (abs(pixels[0] - 102) <= 2), str(tuple(pixels[0:4])))

    ungroup_and_compare(editor, "narrowing path group", path_group_id, lambda: export_bytes(editor, output_id, output_path), check_conversion)

    failed = editor.call("texture_graph_add_node", {"type": "group"})
    failed_id = failed.get("node_id", failed.get("id"))
    editor.call("texture_graph_set_parameter", {"node_id": failed_id, "parameters": {"path": os.path.join(work_dir, "no_such_group.json")}})
    editor.wait_idle()
    state = [n.get("group", {}).get("state") for n in editor.call("get_texture_graph")["nodes"] if n["id"] == failed_id]
    undo_before = editor.undo_count()
    error = call_error(editor, "texture_graph_ungroup", {"node_id": failed_id})
    check("ungroup: a failed group is refused with a reason and no undo entry",
          (state == ["failed"]) and (error is not None) and ("no subgraph" in error) and (editor.undo_count() == undo_before), f"{state} {error}")
    editor.close(scene)


def node_by_id(editor, node_id):
    return next((n for n in editor.call("get_texture_graph")["nodes"] if n["id"] == node_id), None)


def inner_expression(group_node, node_type_name, parameter):
    """The group's inner_expressions entry of parameter on the inner node named node_type_name, or None."""
    for entry in group_node.get("group", {}).get("inner_expressions", []):
        if (entry.get("parameter") == parameter) and (node_type_name.lower() in entry.get("node_name", "").lower()):
            return entry
    return None


def group_value(group_node, name):
    return next((p.get("value") for p in group_node.get("group", {}).get("parameters", []) if p["name"] == name), None)


def close_to(a, b):
    return isinstance(a, (int, float)) and isinstance(b, (int, float)) and (abs(a - b) < 1e-5)


def run_imported_formulas(editor, work_dir):
    """Material Maker formulas (G9): expressions.ptex imports complete, and its $rnd and $time formulas compile and render."""
    scene = editor.new_scene()
    reply = editor.import_ptex(scene, fixture("expressions"), name="Formulas")
    check("expressions import: expressions.ptex imports complete", reply.get("status") == "complete", json.dumps(reply.get("report", {}).get("approximate", []))[:300])
    nodes = texture_graph_nodes(editor, scene, "Formulas")
    perlin = next((n for n in nodes if n.get("type") == "perlin"), {})
    scale_y = perlin.get("expressions", {}).get("scale_y", {})
    check("expressions import: $rnd(2, 8) is an rnd() expression evaluating to Material Maker's 7.90625",
          scale_y.get("expression", "").startswith("rnd(2, 8, {seed} + ") and close_to(scale_y.get("value"), 7.90625) and ("error" not in scale_y), json.dumps(scale_y))
    descriptor_nodes = [n for n in nodes if str(n.get("type", "")).startswith("mm_expr_")]
    check("expressions import: the $time, $uv and inline formulas make three mm_expr descriptor nodes", len(descriptor_nodes) == 3,
          json.dumps([n.get("type") for n in nodes]))
    images = export_material_images(editor, reply, os.path.join(work_dir, "formulas_images"))
    check("expressions import: the material channels compile and render with content", (len(images) >= 3) and all(c > 1 for c in images.values()), json.dumps(images))
    editor.close(scene)


def graph_time(editor, scene, name):
    return editor.graph_textures(scene).get(name, {}).get("time")


def set_graph_time(editor, scene, name, value):
    editor.call("set_item_property", {"item_id": editor.graph_textures(scene)[name]["id"], "property": "time", "value": value})
    editor.wait_idle()


def target_material_bytes(editor, scene, name, node_id, out_dir):
    """material_bytes of a node of the Graph Texture name, made the Texture Graph window's target."""
    editor.call("set_texture_graph_target", {"scene_name": scene, "graph_texture": name})
    editor.wait_frames(2)
    return material_bytes(editor, node_id, out_dir)


def bake_serial(editor, scene, name, node_id):
    return next((n.get("bake_serial") for n in texture_graph_nodes(editor, scene, name) if n["id"] == node_id), None)


def run_zone_time(editor, work_dir):
    """A zone inside a group whose init alone reads $time, in a run spanning frames (2048 squared texels per step), renders again at a time change."""
    scene = editor.new_scene()
    reply = editor.import_ptex(scene, fixture("zone_time"), name="ZoneTime")
    output = reply["material_output_node_id"]
    images_dir = os.path.join(work_dir, "zone_time")
    images_0 = target_material_bytes(editor, scene, "ZoneTime", output, images_dir)
    editor.wait_idle()
    serial = bake_serial(editor, scene, "ZoneTime", output)
    set_graph_time(editor, scene, "ZoneTime", 1.5)
    serial_after = wait_condition(editor, lambda: bake_serial(editor, scene, "ZoneTime", output), lambda value: value != serial, timeout_s=60.0)
    check("time: a group whose inner zone reads $time in its init renders again", (serial is not None) and (serial_after != serial), f"{serial} -> {serial_after}")
    images_15 = target_material_bytes(editor, scene, "ZoneTime", output, images_dir)
    check("time: the images of that group change with time", bool(images_0) and (images_15 != images_0))
    editor.close(scene)


def run_graph_time(editor, work_dir):
    """The Graph Texture's time (doc/editor/texture_graph.md "Graph time"): $time reads it; a graph not reading it does not render again."""
    scene = editor.new_scene()
    timed = editor.import_ptex(scene, fixture("expressions"), name="Timed")
    still = editor.import_ptex(scene, fixture("ellipse"), name="Still", groups="keep")
    timed_dir = os.path.join(work_dir, "time_timed")
    still_dir = os.path.join(work_dir, "time_still")
    check("time: an imported Graph Texture has time 0", graph_time(editor, scene, "Timed") == 0.0, str(graph_time(editor, scene, "Timed")))
    timed_0 = target_material_bytes(editor, scene, "Timed", timed["material_output_node_id"], timed_dir)

    set_graph_time(editor, scene, "Timed", 1.5)
    check("time: set_item_property sets it", close_to(graph_time(editor, scene, "Timed"), 1.5), str(graph_time(editor, scene, "Timed")))
    timed_15 = target_material_bytes(editor, scene, "Timed", timed["material_output_node_id"], timed_dir)
    check("time: the images of the graph reading $time change with time", bool(timed_0) and (timed_15 != timed_0))
    set_graph_time(editor, scene, "Timed", 0.0)
    check("time: time back to 0 gives the first images byte for byte", target_material_bytes(editor, scene, "Timed", timed["material_output_node_id"], timed_dir) == timed_0)

    still_0      = target_material_bytes(editor, scene, "Still", still["material_output_node_id"], still_dir)
    still_serial = bake_serial(editor, scene, "Still", still["material_output_node_id"])
    set_graph_time(editor, scene, "Still", 1.5)
    editor.wait_frames(3)
    still_15 = target_material_bytes(editor, scene, "Still", still["material_output_node_id"], still_dir)
    check("time: a graph not reading $time exports the same images", bool(still_0) and (still_15 == still_0))
    serial_after = bake_serial(editor, scene, "Still", still["material_output_node_id"])
    check("time: a graph not reading $time does not render again", (still_serial is not None) and (serial_after == still_serial), f"{still_serial} -> {serial_after}")
    timed_serial = bake_serial(editor, scene, "Timed", timed["material_output_node_id"])
    set_graph_time(editor, scene, "Timed", 1.5)
    check("time: a graph reading $time renders again", bake_serial(editor, scene, "Timed", timed["material_output_node_id"]) != timed_serial)
    editor.call("undo")
    editor.wait_idle()
    check("time: undo restores the time", graph_time(editor, scene, "Timed") == 0.0, str(graph_time(editor, scene, "Timed")))
    editor.call("redo")
    editor.wait_idle()

    path = os.path.join(work_dir, "time.glb")
    editor.save(scene, path)
    editor.close(scene)
    loaded = editor.load(path)
    check(".glb time: the time loads", close_to(graph_time(editor, loaded, "Timed"), 1.5) and close_to(graph_time(editor, loaded, "Still"), 1.5),
          f"{graph_time(editor, loaded, 'Timed')}, {graph_time(editor, loaded, 'Still')}")
    loaded_output = next((n["id"] for n in texture_graph_nodes(editor, loaded, "Timed") if n.get("type") == "material_output"), None)
    check(".glb time: the loaded graph renders the images of its time",
          (loaded_output is not None) and (target_material_bytes(editor, loaded, "Timed", loaded_output, timed_dir) == timed_15))
    editor.close(loaded)


def run_expressions(editor, work_dir):
    """Parameter expressions (doc/editor/texture_graph.md "Parameter expressions")."""
    scene = editor.new_scene()
    reply = editor.import_ptex(scene, fixture("ellipse"), name="Expressions", groups="keep")
    material_output = reply["material_output_node_id"]
    out_dir = os.path.join(work_dir, "expressions_material")
    groups = [n for n in texture_graph_nodes(editor, scene, "Expressions") if n.get("group", {}).get("asset", "").startswith("embedded:")]
    if not check("expressions: ellipse.ptex imports with one embedded group node", len(groups) == 1):
        editor.close(scene)
        return
    group_id = groups[0]["id"]
    scale_x = group_value(groups[0], "scaleX")

    # The expression is set in the group asset, where ".." has no group yet.
    group_asset_status(editor, {"action": "open", "node_id": group_id})
    transform = next((n for n in editor.call("get_texture_graph")["nodes"] if n.get("type") == "transform"), None)
    if not check("expressions: the Ellipse asset holds a transform node", transform is not None):
        editor.close(scene)
        return
    set_reply = editor.call("texture_graph_set_expression", {"node_id": transform["id"], "parameter": "scale_y", "expression": "2 * {../scaleX}"})
    editor.wait_idle()
    entry = set_reply.get("expressions", {}).get("scale_y", {})
    check("expressions: set on the inner transform, unresolved while the asset is edited on its own",
          (entry.get("expression") == "2 * {../scaleX}") and ("unresolved" in entry.get("error", "")), json.dumps(entry))
    undo_before = editor.undo_count()
    error = call_error(editor, "texture_graph_set_expression", {"node_id": transform["id"], "parameter": "scale_y", "expression": "2 *"})
    kept = node_by_id(editor, transform["id"])
    check("expressions: a syntax error is refused and changes nothing",
          (error is not None) and ("rejected" in error) and (editor.undo_count() == undo_before)
          and (kept.get("expressions", {}).get("scale_y", {}).get("expression") == "2 * {../scaleX}"), str(error))
    group_asset_status(editor, {"action": "save"})
    group_asset_status(editor, {"action": "close"})

    group = next(n for n in texture_graph_nodes(editor, scene, "Expressions") if n["id"] == group_id)
    entry = inner_expression(group, "transform", "scale_y") or {}
    check("expressions: after Save the instance's inner scale_y is twice the group's scaleX",
          close_to(entry.get("value"), 2.0 * scale_x) and ("error" not in entry), f"scaleX {scale_x}, {json.dumps(entry)}")
    images_before = material_bytes(editor, material_output, out_dir)

    undo_before = editor.undo_count()
    editor.call("texture_graph_set_parameter", {"node_id": group_id, "parameters": {"scaleX": 0.3}})
    editor.wait_idle()
    group = node_by_id(editor, group_id)
    entry = inner_expression(group, "transform", "scale_y") or {}
    check("expressions: an edit of the group's scaleX re-evaluates the inner scale_y", close_to(entry.get("value"), 0.6), json.dumps(entry))
    images_edited = material_bytes(editor, material_output, out_dir)
    check("expressions: the edit changes the material images", bool(images_edited) and (images_edited != images_before))
    check("expressions: the edit is one undo entry", editor.undo_count() == undo_before + 1)
    editor.call("undo")
    editor.wait_idle()
    entry = inner_expression(node_by_id(editor, group_id), "transform", "scale_y") or {}
    check("expressions: undo restores the inner value and the images",
          close_to(entry.get("value"), 2.0 * scale_x) and (material_bytes(editor, material_output, out_dir) == images_before), json.dumps(entry))
    editor.call("redo")
    editor.wait_idle()
    entry = inner_expression(node_by_id(editor, group_id), "transform", "scale_y") or {}
    check("expressions: redo re-applies the edit", close_to(entry.get("value"), 0.6) and (material_bytes(editor, material_output, out_dir) == images_edited),
          json.dumps(entry))

    # A top-level node: the expression re-renders, survives copy and paste; a syntax error keeps it.
    perlin = next(n for n in editor.call("get_texture_graph")["nodes"] if n.get("type") == "perlin")
    float_keys = sorted(k for k, v in perlin["parameters"].items() if isinstance(v, float) and (k != "seed"))
    key = float_keys[0] if float_keys else None
    if check("expressions: the perlin node has a float parameter", key is not None, json.dumps(perlin["parameters"])):
        target_value = 0.75 if not close_to(perlin["parameters"][key], 0.75) else 0.5
        set_reply = editor.call("texture_graph_set_expression", {"node_id": perlin["id"], "parameter": key, "expression": f"{target_value} * 2 / 2"})
        editor.wait_idle()
        entry = set_reply.get("expressions", {}).get(key, {})
        check(f"expressions: set_expression on perlin.{key} evaluates", close_to(entry.get("value"), target_value) and ("error" not in entry), json.dumps(entry))
        check("expressions: set_expression on a top-level node re-renders the material",
              material_bytes(editor, material_output, out_dir) != images_edited)
        error = call_error(editor, "texture_graph_set_expression", {"node_id": perlin["id"], "parameter": key, "expression": "1 +"})
        kept = node_by_id(editor, perlin["id"]).get("expressions", {}).get(key, {})
        check("expressions: a refused syntax error keeps the expression and its value",
              (error is not None) and (kept.get("expression") == f"{target_value} * 2 / 2") and close_to(kept.get("value"), target_value), str(error))
        editor.call("texture_graph_clipboard", {"action": "copy", "node_ids": [perlin["id"]]})
        pasted = editor.call("texture_graph_clipboard", {"action": "paste", "position": [400.0, 400.0]})
        editor.wait_idle()
        pasted_ids = pasted.get("node_ids", [])
        copy = node_by_id(editor, pasted_ids[0]) if pasted_ids else None
        check("expressions: a pasted copy keeps the expression",
              (copy is not None) and (copy.get("expressions", {}).get(key, {}).get("expression") == f"{target_value} * 2 / 2"),
              json.dumps(copy.get("expressions") if copy else None))

    path = os.path.join(work_dir, "expressions.glb")
    editor.save(scene, path)
    editor.close(scene)
    loaded = editor.load(path)
    nodes = texture_graph_nodes(editor, loaded, "Expressions")
    loaded_group = next((n for n in nodes if n.get("group", {}).get("asset", "").startswith("embedded:")), None)
    entry = inner_expression(loaded_group or {}, "transform", "scale_y") or {}
    check(".glb expressions: the inner expression and its value load",
          (entry.get("expression") == "2 * {../scaleX}") and close_to(entry.get("value"), 0.6) and ("error" not in entry), json.dumps(entry))
    loaded_perlins = [n for n in nodes if (n.get("type") == "perlin") and n.get("expressions")]
    check(".glb expressions: the top-level expressions load", (key is None) or (len(loaded_perlins) == 2), str(len(loaded_perlins)))

    if loaded_group is not None:
        ungrouped = editor.call("texture_graph_ungroup", {"node_id": loaded_group["id"]})
        editor.wait_idle()
        copies = [node_by_id(editor, i) for i in ungrouped.get("node_ids", [])]
        transforms = [n for n in copies if (n is not None) and (n.get("type") == "transform")]
        entry = transforms[0].get("expressions", {}).get("scale_y", {}) if transforms else {}
        check("expressions: Ungroup replaces the group reference by the group's value",
              (entry.get("expression") == "2 * (0.3)") and close_to(entry.get("value"), 0.6), json.dumps(entry))

    # Arity: expressions move by name; one of a parameter the new arity lacks comes back with undo.
    blend = editor.call("texture_graph_add_node", {"type": "blend"})
    editor.wait_idle()
    blend_id = blend.get("node_id", blend.get("id"))
    editor.call("texture_graph_set_arity", {"node_id": blend_id, "arity": 2})
    editor.wait_idle()
    editor.call("texture_graph_set_expression", {"node_id": blend_id, "parameter": "amount2", "expression": "0.125 * 2"})
    set_reply = editor.call("texture_graph_set_expression", {"node_id": blend_id, "parameter": "amount1", "expression": "{amount2} + 0.25"})
    editor.wait_idle()
    expressions = set_reply.get("expressions", {})
    check("expressions: blend at arity 2 evaluates amount1 from its own amount2 without a cycle error",
          close_to(expressions.get("amount1", {}).get("value"), 0.5) and ("error" not in expressions.get("amount1", {})), json.dumps(expressions))
    editor.call("texture_graph_set_arity", {"node_id": blend_id, "arity": 1})
    editor.wait_idle()
    expressions = node_by_id(editor, blend_id).get("expressions", {})
    check("expressions: at arity 1 amount1 keeps its expression (unresolved) and amount2's is gone",
          (expressions.get("amount1", {}).get("expression") == "{amount2} + 0.25") and ("unresolved" in expressions.get("amount1", {}).get("error", ""))
          and ("amount2" not in expressions) and close_to(expressions.get("amount1", {}).get("value"), 0.5), json.dumps(expressions))
    editor.call("undo")
    editor.wait_idle()
    expressions = node_by_id(editor, blend_id).get("expressions", {})
    check("expressions: undo of the arity change brings back both expressions",
          (expressions.get("amount2", {}).get("expression") == "0.125 * 2") and close_to(expressions.get("amount1", {}).get("value"), 0.5)
          and ("error" not in expressions.get("amount1", {})), json.dumps(expressions))
    editor.close(loaded)


def run_inline(editor, work_dir):
    scene = editor.new_scene()
    reply = editor.import_ptex(scene, fixture("inline"), name="Inline")
    check("inline: imported whole, nothing left out", (reply["status"] == "complete") and (len(reply["report"]["left_out"]) == 0),
          json.dumps(reply["report"]["left_out"])[:200])
    graph = editor.node_graph(scene, "Inline")
    types = [n.get("type") for n in (graph or {"nodes": []})["nodes"]]
    descriptors = editor.graph_textures(scene).get("Inline", {}).get("embedded_descriptors") or []
    inline_type = descriptors[0] if len(descriptors) == 1 else None
    check("inline: the graph owns one descriptor, shared by both nodes, named by its source hash",
          (inline_type is not None) and re.fullmatch(r"mm_inline_[0-9a-f]{16}", inline_type) is not None, json.dumps(descriptors))
    check("inline: both inline nodes are in the graph with their own type", types.count(inline_type) == 2, str(types))

    images = export_material_images(editor, reply, os.path.join(work_dir, "inline_images"))
    check("inline: the exported channel images have content", len(images) > 0 and all(c > 1 for c in images.values()), json.dumps(images))
    check("inline: the albedo of the inline node is exported", any("albedo" in name.lower() for name in images), json.dumps(images))

    # Another file whose node of the same name has another model: a node copied across pastes, the shared model merging.
    other = read_ptex(fixture("inline"))
    for node in other["nodes"]:
        if node.get("name") == "inline_a":
            node["shader_model"]["code"] = "float $(name_uv)_changed = 0.0;"
    other_path = os.path.join(work_dir, "inline_other.ptex")
    with open(other_path, "w", encoding="utf-8") as handle:
        json.dump(other, handle)
    editor.import_ptex(scene, other_path, name="InlineOther")
    other_descriptors = editor.graph_textures(scene).get("InlineOther", {}).get("embedded_descriptors") or []
    check("inline: a node of the same name with another model gets another descriptor name",
          (len(other_descriptors) == 2) and (inline_type in other_descriptors), json.dumps(other_descriptors))
    source = next((n for n in texture_graph_nodes(editor, scene, "Inline") if n.get("type") == inline_type), None)
    if check("inline: the window shows an inline node", source is not None):
        editor.call("texture_graph_clipboard", {"action": "copy", "node_ids": [source["id"]]})
        texture_graph_nodes(editor, scene, "InlineOther")
        pasted = editor.call("texture_graph_clipboard", {"action": "paste", "position": [0.0, -600.0]})
        editor.wait_idle()
        after = editor.graph_textures(scene).get("InlineOther", {}).get("embedded_descriptors") or []
        check("inline: an inline node pastes into a graph imported from another file",
              (len(pasted.get("node_ids", [])) == 1) and (sorted(after) == sorted(other_descriptors)), json.dumps(after))

    # The imported graph survives a .glb save and load: the descriptor travels with the graph.
    glb_path = os.path.join(work_dir, "inline.glb")
    editor.save(scene, glb_path)
    editor.close(scene)
    loaded = editor.load(glb_path)
    check("inline: a saved and loaded scene still owns the descriptor",
          editor.graph_textures(loaded).get("Inline", {}).get("embedded_descriptors") == [inline_type])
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

    scene = editor.new_scene()
    reply = editor.import_ptex(scene, fixture("inline_bad_buffer"), name="InlineBadBuffer")
    error = editor.refusal("texture_graph_export_material", {
        "node_id": reply["material_output_node_id"], "dir": os.path.join(work_dir, "inline_bad_buffer_images"), "width": 64, "height": 64})
    check("inline bad buffer: the export names the channel and the buffers that did not render, with the compile error",
          (error is not None) and ("Sampled texture failed for channel 'albedo'" in error) and
          ("sampled 'Buffer' did not render: sampled 'Buffer' did not render: shader compile failed" in error) and ("no_such_function" in error),
          (error or "succeeded")[:300])
    editor.close(scene)

def sdf_render_node(editor, scene, graph_texture):
    """The sdf_render node of a Graph Texture, as get_texture_graph reports it (with its sdf_render state)."""
    nodes = texture_graph_nodes(editor, scene, graph_texture)
    return next((n for n in nodes if n.get("type") == "sdf_render"), None)


def wait_condition(editor, read, condition, timeout_s=120.0):
    """read() each frame until condition(value) holds or the timeout passes; returns the last value."""
    deadline = time.monotonic() + timeout_s
    value = read()
    while (not condition(value)) and (time.monotonic() < deadline):
        editor.wait_frames(1)
        value = read()
    return value


def wait_programs_idle(editor, timeout_s=600.0):
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        status = editor.call("get_async_status")
        if (status.get("texture_programs", 0) == 0) and (status.get("texture_iteration_runs", 0) == 0):
            return
        editor.wait_frames(1)


def wait_rendering(editor, scene, graph_mesh, graph_texture, output):
    """Frames until the Graph Mesh publishes output and the Graph Texture's sdf_render node renders it."""
    editor.call("set_geometry_graph_target", {"scene_name": scene, "graph_mesh": graph_mesh})
    editor.call("get_geometry_graph", timeout_s=600.0)  # the evaluation barrier
    published = wait_condition(
        editor,
        lambda: [o["name"] for o in editor.graph_meshes(scene).get(graph_mesh, {}).get("sdf_function_outputs", [])],
        lambda names: output in names
    )
    node = wait_condition(
        editor,
        lambda: sdf_render_node(editor, scene, graph_texture),
        lambda n: (n is not None) and (n.get("sdf_render", {}).get("state") == "rendering")
    )
    wait_programs_idle(editor)
    return published, node


def export_bytes(editor, node_id, path, size=64, output_slot=0):
    editor.call("texture_graph_export_png", {"node_id": node_id, "path": path, "width": size, "height": size, "output_slot": output_slot}, timeout_s=120.0)
    with open(path, "rb") as handle:
        return handle.read()


def run_sdf(editor, material_maker_dir, out_dir, work_dir):
    scene = editor.new_scene()
    undo_before = editor.undo_count()
    reply = editor.import_ptex(scene, fixture("sdf"), name="Sdf")
    report = reply["report"]
    graph_mesh = (reply.get("graph_mesh") or {}).get("name")
    check("sdf: the import is complete", reply["status"] == "complete", json.dumps(report["left_out"] + report["left_out_links"])[:200])
    check("sdf: the reply names the Graph Mesh 'Sdf SDF'", graph_mesh == "Sdf SDF", json.dumps(reply.get("graph_mesh")))
    check("sdf: both assets are in the content library",
          ("Sdf" in editor.graph_textures(scene)) and ("Sdf SDF" in editor.graph_meshes(scene)))
    mesh_nodes = editor.graph_meshes(scene).get("Sdf SDF", {}).get("node_count")
    check("sdf: the Graph Mesh has the geometry nodes of the report", mesh_nodes == report["geometry_node_count"],
          f"{mesh_nodes} / {report['geometry_node_count']}")
    check("sdf: the import of both assets is one undo entry", editor.undo_count() == undo_before + 1, f"{undo_before} -> {editor.undo_count()}")
    editor.call("undo")
    editor.wait_idle()
    check("sdf undo: both assets left the content library",
          ("Sdf" not in editor.graph_textures(scene)) and ("Sdf SDF" not in editor.graph_meshes(scene)))
    editor.call("redo")
    editor.wait_idle()
    textures, meshes = editor.graph_textures(scene), editor.graph_meshes(scene)
    check("sdf redo: both assets are back with their nodes",
          (textures.get("Sdf", {}).get("node_count") == reply["node_count"]) and (meshes.get("Sdf SDF", {}).get("node_count") == mesh_nodes),
          f"texture {textures.get('Sdf', {}).get('node_count')}, mesh {meshes.get('Sdf SDF', {}).get('node_count')}")

    # A second import of the same file: unique names, and its sdf_render node names the second Graph Mesh.
    second = editor.import_ptex(scene, fixture("sdf"), name="Sdf")
    second_texture = second["name"]
    second_mesh = (second.get("graph_mesh") or {}).get("name")
    check("sdf second import: the texture and the Graph Mesh get unique names",
          (second_texture == "Sdf 2") and (second_mesh == "Sdf 2 SDF") and ("Sdf SDF" in editor.graph_meshes(scene)),
          f"{second_texture!r} / {second_mesh!r}")
    second_nodes = [n for n in texture_graph_nodes(editor, scene, second_texture) if n.get("type") == "sdf_render"]
    named = {n.get("parameters", {}).get("graph_mesh") for n in second_nodes}
    check("sdf second import: its sdf_render nodes name the second Graph Mesh", bool(second_nodes) and (named == {second_mesh}), str(named))
    first_nodes = [n for n in texture_graph_nodes(editor, scene, "Sdf") if n.get("type") == "sdf_render"]
    check("sdf second import: the first texture's sdf_render nodes still name the first Graph Mesh",
          bool(first_nodes) and ({n.get("parameters", {}).get("graph_mesh") for n in first_nodes} == {"Sdf SDF"}))

    published, node = wait_rendering(editor, scene, "Sdf SDF", "Sdf", "raymarching")
    check("sdf: the Graph Mesh publishes 'raymarching'", "raymarching" in published, str(published))
    state = (node or {}).get("sdf_render", {})
    check("sdf: the sdf_render node renders the published function", state.get("state") == "rendering", json.dumps(state))
    if node is None:
        editor.close(scene)
        return
    os.makedirs(out_dir, exist_ok=True)
    height_path = os.path.join(out_dir, "sdf_height.png")
    before = export_bytes(editor, node["id"], height_path)
    colors = distinct_colors(height_path)
    check("sdf: the height output has content", colors > 1, f"{colors} colors")
    normal_path = os.path.join(out_dir, "sdf_normal.png")
    export_bytes(editor, node["id"], normal_path, size=256, output_slot=1)
    check("sdf: the normal output has content", distinct_colors(normal_path) > 1, f"{distinct_colors(normal_path)} colors")

    geometry = editor.call("get_geometry_graph", timeout_s=600.0)
    move = next((n for n in geometry.get("nodes", []) if n.get("type") == "sdf3d_translate"), None)
    if check("sdf: the Graph Mesh holds the translate node", move is not None):
        editor.call("geometry_graph_set_parameter", {"node_id": move["id"], "parameters": {"x": -0.2}})
        editor.call("get_geometry_graph", timeout_s=600.0)
        edited_path = os.path.join(out_dir, "sdf_height_edited.png")

        def edited_image():
            wait_programs_idle(editor)
            return export_bytes(editor, node["id"], edited_path)
        after = wait_condition(editor, edited_image, lambda image: image != before)
        check("sdf: a float edit in the Graph Mesh changes the image", after != before)
    editor.close(scene)

    source = os.path.join(material_maker_dir, "material_maker", "examples", "pile_of_bricks.ptex")
    if not os.path.isfile(source):
        print(f"sdf: no {source}; the raymarched example is skipped", flush=True)
        return
    scene = editor.new_scene()
    reply = editor.import_ptex(scene, source)
    name = reply["name"]
    graph_mesh = (reply.get("graph_mesh") or {}).get("name")
    print(f"sdf: pile_of_bricks: {reply['status']}, {reply['report']['node_count']} texture and {reply['report']['geometry_node_count']} geometry nodes, "
          f"{len(reply['report']['left_out'])} left out, {len(reply['report']['approximate'])} approximate", flush=True)
    if not check("sdf pile_of_bricks: a Graph Mesh is imported", graph_mesh is not None):
        editor.close(scene)
        return
    _, node = wait_rendering(editor, scene, graph_mesh, name, "raymarching")
    check("sdf pile_of_bricks: the sdf_render node renders", (node is not None) and (node.get("sdf_render", {}).get("state") == "rendering"),
          json.dumps((node or {}).get("sdf_render")))
    images_dir = os.path.join(out_dir, "pile_of_bricks")
    if os.path.isdir(images_dir):
        shutil.rmtree(images_dir)
    export = editor.call("texture_graph_export_material",
                         {"node_id": reply["material_output_node_id"], "dir": images_dir, "width": RENDER_SIZE, "height": RENDER_SIZE}, timeout_s=300.0)
    images = {os.path.basename(path): distinct_colors(path) for path in export.get("files", [])}
    # The albedo is a uniform color; the normal, occlusion and roughness come from the raymarched pile.
    raymarched = {name: colors for name, colors in images.items() if "albedo" not in name}
    check("sdf pile_of_bricks: the channels from the raymarched pile have content",
          (len(raymarched) >= 3) and all(c > 1 for c in raymarched.values()), json.dumps(images))
    print(f"sdf: images in {images_dir}", flush=True)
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


# --- Asset Browser rows (F9) ----------------------------------------------------------

BROWSER_WINDOW = "Asset Browser"
VERIFY_ROW     = "verify_basic.ptex"
# Folders opened on the way to the verify folder; the downloaded library's folder is never opened.
OPEN_FOLDERS   = ("res", "editor", "assets", "material_maker_verify", "material")


def item_status(item, field):
    return item.get("status", {}).get(field, False)


def item_label(item):
    return item.get("display_label", item.get("label"))


def browser_items(editor, label_contains=None):
    arguments = {"window": BROWSER_WINDOW, "visible_only": False, "limit": 5000}
    if label_contains:
        arguments["label_contains"] = label_contains
    return editor.call("get_imgui_items", arguments).get("items", [])


def browser_idle(editor):
    background = editor.call("get_async_status").get("background", {})
    return not any(background.get("asset_browser", {}).get(field, 0) != 0 for field in ("queued", "running", "ready"))


def wait_browser_scan(editor, timeout_s=120.0):
    """Waits for the walk's last publication: no asset_browser task and no 'Scanning...' line."""
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        if browser_idle(editor) and (not browser_items(editor, "Scanning...")):
            return
        editor.wait_frames(1)
    raise RuntimeError("the Asset Browser scan did not finish")


def wait_scanning_line(editor, timeout_s=60.0):
    """After a Scan click: waits for the recorded 'Scanning...' line to appear and then go. Returns
    (appeared, gone). The line can be missed when the scan ends between two polls; the completion
    signal (idle task counters) then ends the wait with appeared False, and a caller does not treat
    that as proof the line is drawn."""
    deadline = time.monotonic() + timeout_s
    appeared = False
    while time.monotonic() < deadline:
        present = bool(browser_items(editor, "Scanning..."))
        if present:
            appeared = True
        elif appeared:
            return True, True
        elif browser_idle(editor):
            return False, True
        editor.wait_frames(1)
    return appeared, False


def rescan_browser(editor):
    """Clicks Scan, then waits for the walk to land; returns the seconds the rescan took."""
    wait_browser_scan(editor)
    start = time.monotonic()
    editor.call("imgui_click", {"window": BROWSER_WINDOW, "label": "Scan"})
    appeared, gone = wait_scanning_line(editor)
    print(f"browser_row: 'Scanning...' line appeared={appeared} gone={gone}", flush=True)
    check("browser_row: the 'Scanning...' line is not stuck after the rescan", gone)
    wait_browser_scan(editor)
    return time.monotonic() - start


def find_asset_row(editor, file_name):
    """The Asset Browser's item record of the row named file_name, or None. A row inside a closed
    folder is not submitted, so the folders of OPEN_FOLDERS on the way are opened first."""
    for _ in range(2 * len(OPEN_FOLDERS)):
        rows = [i for i in browser_items(editor, file_name) if item_label(i) == file_name]
        if rows:
            return rows[0]
        closed = [i for i in browser_items(editor)
                  if item_status(i, "openable") and (not item_status(i, "opened")) and (item_label(i) in OPEN_FOLDERS)]
        if not closed:
            return None
        # Only a press on the tree arrow opens a row; a click on its label or a double click does not.
        editor.call("mouse_click", {"x": closed[0]["x"] + 8, "y": closed[0]["center_y"]})
        editor.wait_frames(3)
    return None


def row_type_labels(editor, file_name):
    """The type filter's labels ('Asset file other') under which the row is listed. The filter combo
    holds one checkbox per type present; with only the folder type and one other shown, the row
    appears exactly when it is of that type."""
    # The combo records no label: it is the unnamed item left of the text filter.
    filter_box = [i for i in browser_items(editor) if i.get("label") == "##Filter"][0]
    combo = [i for i in browser_items(editor)
             if (not i.get("label")) and (i["y"] == filter_box["y"]) and (i["x"] < filter_box["x"])][0]
    editor.call("mouse_click", {"x": combo["center_x"], "y": combo["center_y"]})
    editor.wait_frames(3)

    def checkboxes():
        items = editor.call("get_imgui_items", {"visible_only": True, "limit": 5000}).get("items", [])
        return {item_label(i): i for i in items if item_status(i, "checkable") and i.get("window", "").startswith("##Combo")}

    boxes = checkboxes()
    if "All" not in boxes:
        raise RuntimeError(f"type filter has no All checkbox: {sorted(boxes)}")
    labels = [label for label in boxes if label not in ("All", "Asset folder")]
    editor.call("imgui_click", {"id": boxes["All"]["id"]})
    editor.wait_frames(2)
    editor.call("imgui_click", {"id": boxes["Asset folder"]["id"]})
    editor.wait_frames(2)
    found = []
    for label in labels:
        editor.call("imgui_click", {"id": boxes[label]["id"]})
        editor.wait_frames(3)
        if any(item_label(i) == file_name for i in browser_items(editor, file_name)):
            found.append(label)
        editor.call("imgui_click", {"id": boxes[label]["id"]})
        editor.wait_frames(2)
    editor.call("imgui_click", {"id": boxes["All"]["id"]})
    editor.wait_frames(2)
    editor.call("key_press", {"key": "escape"})
    editor.wait_frames(2)
    return found, sorted(labels)


def write_browser_fixtures(workdir):
    """res/editor/assets/material_maker_verify/ in the downloader's layout (F11): material/<files> and a
    manifest.json. Returns the folder."""
    folder = os.path.join(workdir, BROWSER_DIR)
    if os.path.isdir(folder):
        shutil.rmtree(folder)  # left by a crashed run
    material = os.path.join(folder, "material")
    os.makedirs(material)
    shutil.copyfile(fixture("basic"), os.path.join(material, VERIFY_ROW))
    with open(os.path.join(material, "verify_not_a_graph.ptex"), "w", encoding="utf-8") as handle:
        handle.write("this is not JSON")
    manifest = [{
        "id": 1, "name": "Verify Basic", "type": "material", "author": "Fixture Author", "license": "CC0",
        "description": "the basic fixture", "tags": "verify",
        "file": f"material/{VERIFY_ROW}", "url": "https://example.invalid/verify_basic",
    }]
    with open(os.path.join(folder, "manifest.json"), "w", encoding="utf-8") as handle:
        json.dump(manifest, handle, indent=2)
    return folder


def run_browser_row(editor, workdir):
    folder = write_browser_fixtures(workdir)
    try:
        seconds = rescan_browser(editor)
        print(f"browser_row: rescan took {seconds:.2f} s", flush=True)
        row = find_asset_row(editor, VERIFY_ROW)
        check("browser_row: the row is found by file name", row is not None,
              json.dumps(row) if row else "no row named " + VERIFY_ROW)
        if row is None:
            return
        labels, present = row_type_labels(editor, VERIFY_ROW)
        check("browser_row: the row's type is Asset_file_material_maker", labels == ["Asset file material maker"],
              f"row listed under {labels}; types present {present}")
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def hover_row(editor, file_name):
    editor.wait_frames(3)  # a tree just rebuilt by a rescan is recorded a few frames later
    row = find_asset_row(editor, file_name)
    if row is None:
        return False
    editor.call("imgui_hover", {"window": BROWSER_WINDOW, "label": file_name})
    return True


def wait_hover_scan(editor, timeout_s=60.0):
    """Frames with the pointer held on the row, until the asset_browser task counters are idle: the
    worker scan the hover started is done, and the frame after it picks the result up ."""
    deadline = time.monotonic() + timeout_s
    editor.wait_frames(3)  # the hover frame starts the scan
    while time.monotonic() < deadline:
        background = editor.call("get_async_status").get("background", {}).get("asset_browser", {})
        if not any(background.get(field, 0) != 0 for field in ("queued", "running", "ready")):
            editor.wait_frames(3)
            return True
        editor.wait_frames(1)
    return False


def wait_tooltip_line(editor, file_name, prefix, timeout_s=30.0):
    """Hovers the row until a recorded tooltip line starts with prefix."""
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        editor.call("imgui_hover", {"window": BROWSER_WINDOW, "label": file_name})
        editor.wait_frames(2)
        # A tooltip is a window of its own named ##Tooltip_<nn>; window filters match exact names, so the items are filtered here.
        items = editor.call("get_imgui_items", {"visible_only": True, "limit": 5000, "label_contains": prefix}).get("items", [])
        for item in items:
            if item.get("window", "").startswith("##Tooltip_") and str(item_label(item)).startswith(prefix):
                return True
    return False


def run_browser_tooltip(editor, workdir, screenshot_dir):
    folder = write_browser_fixtures(workdir)
    try:
        rescan_browser(editor)
        expected = {"basic": ["Author: Fixture Author", "Nodes: 11"], "not_a_graph": ["Error:"]}
        for file_name, stem in ((VERIFY_ROW, "basic"), ("verify_not_a_graph.ptex", "not_a_graph")):
            check(f"browser_tooltip: the {stem} row is hovered", hover_row(editor, file_name))
            check(f"browser_tooltip: the {stem} row's worker scan finished", wait_hover_scan(editor))
            for line in expected[stem]:
                check(f"browser_tooltip: the {stem} tooltip lists '{line}'", wait_tooltip_line(editor, file_name, line))
            path = f"{screenshot_dir}_tooltip_{stem}.png"
            editor.call("capture_screenshot", {"path": path})
            print(f"browser_tooltip: screenshot {path}", flush=True)
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def popup_items(editor, label_contains):
    items = editor.call("get_imgui_items", {"visible_only": True, "limit": 5000, "label_contains": label_contains}).get("items", [])
    return [i for i in items if i.get("window", "").startswith("##Popup") or ("###Menu_" in i.get("window", ""))]


def open_row_menu(editor, file_name):
    """Right clicks the row and waits for the .ptex scan the open menu starts; returns when the menu
    shows the verbs (they are offered with the scan, so the wait is on the item)."""
    row = find_asset_row(editor, file_name)
    if row is None:
        return False
    editor.call("imgui_click", {"window": BROWSER_WINDOW, "label": file_name, "button": "right"})
    deadline = time.monotonic() + 30.0
    while time.monotonic() < deadline:
        if popup_items(editor, "Import as Material"):
            return True
        editor.wait_frames(1)
    return False


def click_popup_item(editor, label):
    items = [i for i in popup_items(editor, label) if item_label(i) == label]
    if not items:
        return False
    editor.call("imgui_click", {"id": items[0]["id"]})
    editor.wait_frames(2)
    return True


def open_submenu(editor, label):
    """Presses the submenu entry (a menu opens on a press or on hover) and waits a few frames."""
    entry = [i for i in popup_items(editor, label) if item_label(i) == label][0]
    editor.call("imgui_hover", {"id": entry["id"]})
    editor.wait_frames(10)


def import_window_lines(editor):
    items = editor.call("get_imgui_items", {"window": "Material Maker Import", "visible_only": False, "limit": 500}).get("items", [])
    return [str(item_label(i)) for i in items]


def wait_import_line(editor, prefix, timeout_s=60.0):
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        lines = [line for line in import_window_lines(editor) if line.startswith(prefix)]
        if lines:
            return lines[0]
        editor.wait_frames(1)
    return None


def wait_graph_texture(editor, scene, name, timeout_s=60.0):
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        found = editor.graph_textures(scene).get(name)
        if found is not None:
            return found
        editor.wait_frames(1)
    return None


def run_browser_import(editor, workdir, screenshot_dir):
    folder = write_browser_fixtures(workdir)
    try:
        rescan_browser(editor)
        scene = editor.scene_names()[0]
        second = None
        materials_before = material_names(editor, scene)

        # One scene: plain items, "Import as Material" first.
        check("browser_import: the menu opens on the row", open_row_menu(editor, VERIFY_ROW))
        verbs = [item_label(i) for i in popup_items(editor, "Import as")]
        check("browser_import: the verbs are 'Import as Material' then 'Import as Graph Texture'",
              verbs == ["Import as Material", "Import as Graph Texture"], str(verbs))
        path = f"{screenshot_dir}_browser_menu.png"
        editor.call("imgui_hover", {"id": popup_items(editor, "Import as Material")[0]["id"]})  # off the row, so its tooltip is gone
        editor.wait_frames(3)
        editor.call("capture_screenshot", {"path": path})
        print(f"browser_import: screenshot {path}", flush=True)
        check("browser_import: clicking Import as Material", click_popup_item(editor, "Import as Material"))
        graph = wait_graph_texture(editor, scene, "Verify Basic")
        check("browser_import: the Graph Texture 'Verify Basic' exists", graph is not None, str(sorted(editor.graph_textures(scene))))
        if graph is not None:
            print(f"browser_import: graph texture {json.dumps(graph)}", flush=True)
            check("browser_import: the attribution names the manifest's author", "Fixture Author" in json.dumps(graph), json.dumps(graph))
        check("browser_import: the Material 'Verify Basic' was added",
              "Verify Basic" in material_names(editor, scene) and "Verify Basic" not in materials_before, str(material_names(editor, scene)))
        line = wait_import_line(editor, "Material: ")
        check("browser_import: the window names the Material", line == "Material: Verify Basic", str(line))
        check("browser_import: the window names the Graph Texture", wait_import_line(editor, "Graph Texture: ") == "Graph Texture: Verify Basic")

        # Graph Texture only.
        materials = material_names(editor, scene)
        check("browser_import: the menu opens again", open_row_menu(editor, VERIFY_ROW))
        check("browser_import: clicking Import as Graph Texture", click_popup_item(editor, "Import as Graph Texture"))
        graph2 = wait_graph_texture(editor, scene, "Verify Basic 2")
        check("browser_import: a second Graph Texture 'Verify Basic 2' exists", graph2 is not None, str(sorted(editor.graph_textures(scene))))
        check("browser_import: no Material was added", material_names(editor, scene) == materials, str(material_names(editor, scene)))
        check("browser_import: the window shows no Material line", not [l for l in import_window_lines(editor) if l.startswith("Material: ")])

        # Two scenes: a submenu naming both, the chosen one receives the assets.
        second = editor.new_scene()
        check("browser_import: a second scene exists", second != scene, f"{scene} {second}")
        editor.call("imgui_click", {"window": BROWSER_WINDOW, "label": VERIFY_ROW, "button": "right"})
        editor.wait_frames(3)
        check("browser_import: 'Import as Graph Texture' is a submenu", bool(popup_items(editor, "Import as Graph Texture")))
        open_submenu(editor, "Import as Graph Texture")
        names = [item_label(i) for i in popup_items(editor, second)] + [item_label(i) for i in popup_items(editor, scene)]
        check("browser_import: the submenu names both scenes", second in names and scene in names, str(names))
        before_first = sorted(editor.graph_textures(scene))
        check("browser_import: clicking the second scene's entry", click_popup_item(editor, second))
        check("browser_import: the second scene received the Graph Texture", wait_graph_texture(editor, second, "Verify Basic") is not None,
              str(sorted(editor.graph_textures(second))))
        check("browser_import: the first scene did not", sorted(editor.graph_textures(scene)) == before_first, str(sorted(editor.graph_textures(scene))))
        editor.call("key_press", {"key": "escape"})
        editor.wait_frames(2)

        # A file that is not a graph.
        check("browser_import: the menu opens on the not-a-graph row", open_row_menu(editor, "verify_not_a_graph.ptex"))
        count_before = len(editor.graph_textures(second))
        open_submenu(editor, "Import as Graph Texture")
        check("browser_import: choosing the second scene for the bad file", click_popup_item(editor, second))
        line = wait_import_line(editor, "Not imported")
        print(f"browser_import: window line {line}", flush=True)
        check("browser_import: the window says 'Not imported' with the reason", (line is not None) and line.endswith("refused: the file is not valid JSON"), str(line))
        check("browser_import: nothing was added", len(editor.graph_textures(second)) == count_before)

        # R3: a double click does nothing.
        before = (sorted(editor.graph_textures(scene)), sorted(editor.graph_textures(second)), material_names(editor, scene))
        editor.call("imgui_click", {"window": BROWSER_WINDOW, "label": VERIFY_ROW, "double": True})
        editor.wait_frames(10)
        after = (sorted(editor.graph_textures(scene)), sorted(editor.graph_textures(second)), material_names(editor, scene))
        check("browser_import: a double click on the row imports nothing", before == after, f"{before} -> {after}")
    finally:
        if second in editor.scene_names():  # its viewport tab would cover the first scene's viewport for the next group
            editor.close(second)
        shutil.rmtree(folder, ignore_errors=True)


def material_ids(editor, scene):
    return {m["id"]: m["name"] for m in editor.call("get_scene_materials", {"scene_name": scene})["materials"]}


def graph_texture_ids(editor, scene):
    return {g["id"]: name for name, g in editor.graph_textures(scene).items()}


def project_to_window(viewport, point):
    """The editor window pixel a world point projects to, from the camera frame get_viewports reports."""
    m = viewport["camera_world_from_camera"]
    right, up, back, origin = m[0:3], m[4:7], m[8:11], m[12:15]
    d = [point[i] - origin[i] for i in range(3)]
    depth = -sum(d[i] * back[i] for i in range(3))
    tan_y = math.tan(0.5 * viewport["camera_fov_y"])
    tan_x = tan_y * viewport["width"] / viewport["height"]
    ndc_x = sum(d[i] * right[i] for i in range(3)) / (depth * tan_x)
    ndc_y = sum(d[i] * up[i] for i in range(3)) / (depth * tan_y)
    return (viewport["x"] + (0.5 + 0.5 * ndc_x) * viewport["width"],
            viewport["y"] + (0.5 - 0.5 * ndc_y) * viewport["height"])


def pick_mesh(editor, viewport, window_xy):
    """The mesh name pick_at reports nearest at a window pixel (viewport pixels from its top-left, as on Vulkan)."""
    x = window_xy[0] - viewport["x"]
    y = window_xy[1] - viewport["y"]
    reply = {}
    for _ in range(3):  # the id-render readback lands a few frames after the first call
        reply = editor.call("pick_at", {"viewport": viewport["title"], "x": x, "y": y})
        editor.wait_frames(3)
    nearest = reply.get("nearest") or {}
    return nearest.get("mesh") or nearest.get("node"), reply


def drag_row_to(editor, file_name, to):
    row = find_asset_row(editor, file_name)
    if row is None:
        return False
    # The drag starts only while the pointer is still on the row (erhe::imgui::begin_drag_drop_source() asks for the
    # hover), so the first step of the gesture stays inside the row's half height.
    frames = min(120, max(12, math.ceil(abs(to[1] - row["center_y"]) / (0.4 * row["height"]))))
    editor.call("mouse_drag", {"from": [row["center_x"], row["center_y"]], "to": [round(to[0]), round(to[1])], "frames": frames})
    editor.wait_idle()
    return True


def wait_new_ids(read, before, timeout_s=60.0, editor=None):
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        added = {k: v for k, v in read().items() if k not in before}
        if added:
            return added
        editor.wait_frames(1)
    return {}


def check_drop(editor, label, scene, graphs_before, materials_before, undo_before):
    """The one Graph Texture and one Material the drop added (by id), and the one undo entry."""
    graphs = wait_new_ids(lambda: graph_texture_ids(editor, scene), graphs_before, editor=editor)
    editor.wait_idle()
    materials = {k: v for k, v in material_ids(editor, scene).items() if k not in materials_before}
    check(f"browser_drag {label}: one Graph Texture was added", len(graphs) == 1, str(graphs))
    check(f"browser_drag {label}: one Material was added", len(materials) == 1, str(materials))
    check(f"browser_drag {label}: one undo entry", editor.undo_count() == undo_before + 1, f"{undo_before} -> {editor.undo_count()}")
    return graphs, materials


def check_undo(editor, label, scene, graphs, materials, before, undo_before):
    if editor.undo_count() != undo_before + 1:
        check(f"browser_drag {label} undo: skipped, the drop added no undo entry", False)
        return
    editor.call("undo")
    editor.wait_idle()
    left = [k for k in graphs if k in graph_texture_ids(editor, scene)] + [k for k in materials if k in material_ids(editor, scene)]
    check(f"browser_drag {label} undo: one step removed the Graph Texture and the Material", (not left) and (editor.undo_count() == undo_before),
          f"left {left}, undo count {editor.undo_count()}")
    restored = mesh_materials(editor, scene, "Target")
    check(f"browser_drag {label} undo: the cube has its former material", restored == before, str(restored))


def run_browser_drag(editor, workdir, out_dir):
    folder = write_browser_fixtures(workdir)
    try:
        rescan_browser(editor)
        viewport = [v for v in editor.call("get_viewports")["viewports"] if v.get("kind") == "window" and v.get("scene")][0]
        scene = viewport["scene"]
        print(f"browser_drag: viewport {viewport['title']} shows {scene}", flush=True)
        # Viewports of several scenes share one dock node; only the front tab receives the drop.
        editor.call("set_window_visibility", {"title": viewport["title"], "visible": True, "focus": True})
        editor.wait_frames(3)
        m = viewport["camera_world_from_camera"]
        back, origin = m[8:11], m[12:15]
        center = [origin[i] - 3.0 * back[i] for i in range(3)]  # 3 m in front of the viewport camera
        editor.call("create_material", {"scene_name": scene, "name": "Former", "base_color": [0.9, 0.1, 0.1]})
        editor.call("create_shape", {"scene_name": scene, "shape": "box", "name": "Target", "material_name": "Former", "motion_mode": "none", "position": center})
        editor.call("create_light", {"scene_name": scene, "name": "Drag Sun", "type": "directional", "intensity": 3.0, "position": [center[0] + 2.0, center[1] + 3.0, center[2] + 4.0]})
        editor.wait_idle()
        before = mesh_materials(editor, scene, "Target")
        check("browser_drag: the cube starts with the Former material", before and (set(before) == {"Former"}), str(before))

        over_mesh = project_to_window(viewport, center)
        hit, reply = pick_mesh(editor, viewport, over_mesh)
        print(f"browser_drag: over-mesh pixel {over_mesh}: pick {json.dumps(reply.get('nearest'))}", flush=True)
        check("browser_drag: pick_at finds the cube at the drop pixel", hit == "Target", str(hit))
        off_mesh, hit_off = None, None
        for fraction in (0.02, 0.05, 0.1, 0.15):  # the sky above the horizon, below the toolbar
            off_mesh = (viewport["x"] + 0.3 * viewport["width"], viewport["y"] + fraction * viewport["height"])
            hit_off, reply_off = pick_mesh(editor, viewport, off_mesh)
            print(f"browser_drag: off-mesh pixel {off_mesh}: pick {json.dumps(reply_off.get('nearest'))}", flush=True)
            if not hit_off:
                break
        check("browser_drag: pick_at finds no mesh at the off-mesh pixel", not hit_off, str(hit_off))

        os.makedirs(out_dir, exist_ok=True)
        camera = {"eye": [center[i] + [1.8, 1.4, 2.6][i] for i in range(3)], "target": center, "fov_y_degrees": 45.0, "near": 0.05, "far": 100.0}
        former_image = os.path.join(out_dir, "drag_former.png")
        editor.call("render_scene_image", {"scene": scene, "camera": camera, "width": 384, "height": 384, "path": former_image}, timeout_s=120.0)
        former_colors = distinct_colors(former_image)

        # Over the mesh: Material assigned to the hovered primitive.
        graphs_before, materials_before, undo_before = graph_texture_ids(editor, scene), material_ids(editor, scene), editor.undo_count()
        check("browser_drag over mesh: the row is dragged onto the cube", drag_row_to(editor, VERIFY_ROW, over_mesh))
        graphs, materials = check_drop(editor, "over mesh", scene, graphs_before, materials_before, undo_before)
        after = mesh_materials(editor, scene, "Target")
        check("browser_drag over mesh: the primitive names the new Material", bool(materials) and (after[:1] == list(materials.values())[:1]), f"{after} vs {materials}")
        if materials:
            name = list(materials.values())[0]
            wait_programs_idle(editor)
            wait_condition(editor, lambda: slot_textures(editor, scene, name),
                           lambda slots: all(texture_id is not None for texture_id, _ in slots.values()))
            editor.wait_idle()
            image = os.path.join(out_dir, "drag.png")
            editor.call("render_scene_image", {"scene": scene, "camera": camera, "width": 384, "height": 384, "path": image}, timeout_s=120.0)
            colors = distinct_colors(image)
            print(f"browser_drag: render {image}", flush=True)
            check("browser_drag over mesh: the render shows the baked material, more colors than the flat Former", colors > former_colors,
                  f"{colors} colors vs {former_colors} of the Former")
        check_undo(editor, "over mesh", scene, graphs, materials, before, undo_before)

        # Over no mesh (R4): the Material, no assignment.
        graphs_before, materials_before, undo_before = graph_texture_ids(editor, scene), material_ids(editor, scene), editor.undo_count()
        check("browser_drag over no mesh: the row is dragged off the cube", drag_row_to(editor, VERIFY_ROW, off_mesh))
        graphs, materials = check_drop(editor, "over no mesh", scene, graphs_before, materials_before, undo_before)
        check("browser_drag over no mesh: the cube keeps its material", mesh_materials(editor, scene, "Target") == before, str(mesh_materials(editor, scene, "Target")))
        check_undo(editor, "over no mesh", scene, graphs, materials, before, undo_before)

        # The scene's row of the Scene Hierarchy window: the Material, no assignment.
        windows = [w["name"] for w in editor.call("get_imgui_windows")["windows"] if w["name"].startswith("Scene Hierarchy")]
        scene_rows = []
        for window in windows:
            # The hierarchy windows share a dock node; a tab behind another records no items.
            editor.call("set_window_visibility", {"title": window, "visible": True, "focus": True})
            editor.wait_frames(3)
            scene_rows = [i for i in editor.call("get_imgui_items", {"window": window, "visible_only": True, "limit": 5000}).get("items", [])
                          if item_label(i) == scene]
            if scene_rows:
                break
        check("browser_drag hierarchy: the scene's row is found", bool(scene_rows), str(windows))
        if scene_rows:
            graphs_before, materials_before, undo_before = graph_texture_ids(editor, scene), material_ids(editor, scene), editor.undo_count()
            check("browser_drag hierarchy: the row is dragged onto the scene row",
                  drag_row_to(editor, VERIFY_ROW, (scene_rows[0]["center_x"], scene_rows[0]["center_y"])))
            graphs, materials = check_drop(editor, "hierarchy", scene, graphs_before, materials_before, undo_before)
            check("browser_drag hierarchy: the cube keeps its material", mesh_materials(editor, scene, "Target") == before, str(mesh_materials(editor, scene, "Target")))
            check_undo(editor, "hierarchy", scene, graphs, materials, before, undo_before)

        # The source tree pins the dragged row's node only while the drag is active.
        editor.wait_frames(3)
        pins = [t for t in editor.call("get_editor_references").get("item_trees", []) if t.get("drag_payload_item")]
        check("browser_drag: no Item_tree pins a drag payload item after the drags", not pins, json.dumps(pins))
    finally:
        shutil.rmtree(folder, ignore_errors=True)


# --- Keep / flatten equivalence (doc/plans/material_maker_import_groups.md "Verification") ---

def has_inline_graph(value):
    if isinstance(value, dict):
        if (value.get("type") == "graph") and isinstance(value.get("nodes"), list):
            return True
        return any(has_inline_graph(v) for v in value.values())
    if isinstance(value, list):
        return any(has_inline_graph(v) for v in value)
    return False


def equivalence_files(workdir):
    library = os.path.join(workdir, LIBRARY_DIR)
    if not os.path.isdir(library):
        return None
    selected = []
    for name in sorted(os.listdir(library)):
        if not name.endswith(".ptex"):
            continue
        try:
            graph = read_ptex(os.path.join(library, name))
        except (OSError, ValueError):
            continue
        if any(has_inline_graph(node) for node in graph.get("nodes", [])):
            selected.append(os.path.join(library, name))
    return selected


def equivalence_import(editor, scene, path, name, groups, out_dir):
    """(report group_count, {channel suffix: bytes} or None, error or None) of one import with a Material, after its bakes."""
    reply = editor.import_ptex(scene, path, name=name, material="create", groups=groups)
    group_count = reply["report"].get("group_count")
    node_id = reply.get("material_output_node_id")
    if node_id is None:
        return group_count, None, "no material output node"
    wait_programs_idle(editor)
    wait_condition(editor, lambda: bake_serial(editor, scene, name, node_id), lambda serial: bool(serial), timeout_s=600.0)
    wait_programs_idle(editor)
    editor.call("set_texture_graph_target", {"scene_name": scene, "graph_texture": name})
    editor.wait_frames(2)
    if os.path.isdir(out_dir):
        shutil.rmtree(out_dir)
    try:
        export = editor.call("texture_graph_export_material",
                             {"node_id": node_id, "dir": out_dir, "width": EQUIVALENCE_SIZE, "height": EQUIVALENCE_SIZE}, timeout_s=600.0)
    except RuntimeError as error:
        return group_count, None, str(error)
    images = {}
    for file_path in export.get("files", []):
        if file_path.endswith(".png"):
            file_name = os.path.basename(file_path)
            channel = file_name[len(name) + 1:] if file_name.startswith(name + "_") else file_name
            with open(file_path, "rb") as handle:
                images[channel] = handle.read()
    return group_count, images, None


def run_equivalence(editor, workdir, work_dir):
    files = equivalence_files(workdir)
    if files is None:
        print(f"equivalence: SKIPPED, no {os.path.join(workdir, LIBRARY_DIR)} (the downloaded library)", flush=True)
        return
    equal, differing, failed, no_groups = [], [], [], []
    for index, path in enumerate(files):
        if len(equal) + len(differing) + len(failed) == EQUIVALENCE_COUNT:
            break
        stem = os.path.splitext(os.path.basename(path))[0]
        # One scene per import: a large library graph's render targets take several GB of device memory.
        scene = editor.new_scene()
        keep_groups, keep, keep_error = equivalence_import(editor, scene, path, f"Keep{index}", "keep", os.path.join(work_dir, f"eq_keep_{index}"))
        editor.close(scene)
        if not keep_groups:
            # Only files whose keep import keeps a group are the sample.
            no_groups.append(stem)
            continue
        scene = editor.new_scene()
        flat_groups, flat, flat_error = equivalence_import(editor, scene, path, f"Flat{index}", "flatten", os.path.join(work_dir, f"eq_flat_{index}"))
        editor.close(scene)
        if (keep_error is not None) or (flat_error is not None):
            failed.append((stem, "keep" if flat_error is None else ("flatten" if keep_error is None else "both")))
            check(f"equivalence {stem} (keep groups {keep_groups}): both imports export", False,
                  f"keep: {(keep_error or 'ok')[:300]} | flatten: {(flat_error or 'ok')[:300]}")
            continue
        channels = sorted(set(keep) | set(flat))
        diff = [c for c in channels if keep.get(c) != flat.get(c)]
        if diff:
            differing.append((stem, diff))
        else:
            equal.append(stem)
        check(f"equivalence {stem} (keep groups {keep_groups}, flatten groups {flat_groups}): channel images equal",
              not diff, f"differing {diff}" if diff else f"{len(channels)} channels")
    print(f"equivalence: {len(equal)} equal, {len(differing)} differing, {len(failed)} failed; "
          f"{len(no_groups)} files with an inline graph kept no group ({', '.join(no_groups)})", flush=True)
    for stem, diff in differing:
        print(f"  differing: {stem}: {', '.join(diff)}", flush=True)
    for stem, mode in failed:
        print(f"  failed: {stem}: in {mode}", flush=True)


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
        if "material" in selected:
            run_material(editor)
        if "assign" in selected:
            run_assign(editor, os.path.abspath(args.out) + "_assign")
        if "roundtrip" in selected:
            run_roundtrip(editor, work_dir)
            run_roundtrip_embedded(editor, work_dir)
            run_paste_unused_descriptor(editor, work_dir)
            run_roundtrip_groups(editor, work_dir)
        if "embedded_edit" in selected:
            run_embedded_edit(editor, work_dir)
        if "ungroup" in selected:
            run_ungroup(editor, work_dir)
        if "expressions" in selected:
            run_expressions(editor, work_dir)
            run_imported_formulas(editor, work_dir)
            run_graph_time(editor, work_dir)
            run_zone_time(editor, work_dir)
        if "inline" in selected:
            run_inline(editor, work_dir)
        if "sdf" in selected:
            run_sdf(editor, args.material_maker, os.path.abspath(args.out) + "_sdf", work_dir)
        if "render" in selected:
            run_render(editor, args.material_maker, os.path.abspath(args.out))
        if "browser_row" in selected:
            run_browser_row(editor, os.path.abspath(args.workdir))
        if "browser_tooltip" in selected:
            run_browser_tooltip(editor, os.path.abspath(args.workdir), os.path.abspath(args.out))
        if "browser_import" in selected:
            run_browser_import(editor, os.path.abspath(args.workdir), os.path.abspath(args.out))
        if "browser_drag" in selected:
            run_browser_drag(editor, os.path.abspath(args.workdir), os.path.abspath(args.out) + "_drag")
        if "equivalence" in selected:
            run_equivalence(editor, os.path.abspath(args.workdir), work_dir)
    finally:
        editor.stop()
        shutil.rmtree(work_dir, ignore_errors=True)
    failed = [label for label, ok in RESULTS if not ok]
    print(f"checks={len(RESULTS)} pass={len(RESULTS) - len(failed)} fail={len(failed)}", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
