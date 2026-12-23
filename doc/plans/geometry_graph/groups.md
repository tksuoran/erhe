# Geometry graph: reusable and nested groups

Status: in progress

This plan extends `doc/editor/geometry_nodes.md`. The user approved it on 2026-12-22. State: S1 - S6 and S8 are built and all Fable reviews are closed, S7 is deferred. The final pass is done (geometry smoke 909/909, texture smoke 589/589, Material Maker import 342/342, `ctest` 255/257: `Kit_texcoords.limits`, known, and one test that reads the user's own snap settings). The user's hands-on test is what is left.

## What exists and the gap

- Geometry today (`geometry_graph/nodes/group_nodes.{hpp,cpp}`): a `group` node names a JSON file by `path`, builds a private subgraph from it and evaluates it inline; files nest, and a depth guard of 8 stands in for a cycle check.
- Its interface is fixed at one geometry input and one geometry output; there are no typed pins, no multiple outputs and no per-instance parameters.
- The editor cannot write such a file: the window's file save was removed (commit a9ee0de61), no MCP tool saves one, and `scripts/geometry_nodes_smoke_test.py` writes its group files by hand.
- The file is read inside `evaluate()` on the worker, the whole subgraph runs again whenever the group is dirty, and an edited file reaches no instance until its path is typed again.
- Texture graph (`texture_graph/nodes/texture_group_node.*`, `embedded_group.*`, `texture_group_document.*`): typed multi-pin interface, exposed parameters, three sources (file, library directory, entries embedded in the owning graph and shared by its instances), cycles refused at load, Open Group Asset, Save reloading every instance, Ungroup, MCP tools.
- Texture graph lacks "Group selected nodes" and a breadcrumb; both are new work, built here for the geometry graph only.
- Parity driver: the Material Maker import flattens every inline graph that holds a geometry (3D SDF) node, because the geometry graph cannot hold it as a group (`doc/plans/material_maker_import_groups.md` G4).

## Decisions

- Model: a definition is an entry in a group table owned by the `Graph_mesh`, saved with it, and shared by all instances in that graph; this is the texture graph's embedded group, and the default form.
- Reuse across graphs and scenes is a group file named by `path`, the form that exists today, loaded through the same node code as an entry.
- One becomes the other per node, each as one undo step: `Embed` copies a file's asset into the table; `Save As...` in the open definition writes a file; `Make Unique` gives one instance its own copy under a new label.
- Each instance builds its own subgraph from the shared definition, so inputs, cached payloads and dirty state are per instance; only the definition text is shared.
- Interface: `group_input` / `group_output` nodes get `name`, `type` (`is_geometry_group_pin_type()`) and `order`; the group node has one pin per interface node, at most `erhe::graph::max_pin_count` each way, as the texture graph.
- Per-instance parameters are value-typed inputs (float, int, bool, vec3, vec4, material) with a default in the definition; an unlinked pin of the group node holds the instance's value, edited in Node Properties.
- The texture graph's linked-target and configuration parameters are not copied: geometry nodes take numbers through value pins (box, transform, SDF functions); a parameter that has no pin is not exposable in this plan.
- Saving an edited definition reloads every instance in the owning graph (or every user of the file); links rebind by pin name and type, and instance values survive where the input still exists with its type.
- An instance with a link on a removed or retyped pin keeps the old definition and shows a warning; `Update Interface` on it drops those links as one undo step.
- Recursion is refused, not depth-limited: at table read and file load (the texture graph's guard), and at the edit when a save, paste or insert would make a definition contain itself; the evaluation depth guard is deleted.
- A definition may not hold a publishing node (`output`, `sdf_raymarch`, `sdf_function_output`): refused at load, insert and save; `adopt_subgraph_outputs()` and the raymarch warning go away.
- Evaluation: definitions load on the main thread when the node's definition is set; the worker's shadow receives the immutable entry and never reads a file.
- The snapshot and copy-back of `Geometry_graph_window::launch_evaluation()` / `finish_evaluation()` become functions that recurse into group subgraphs, so inner nodes keep payloads between runs and only dirty inner chains run again.
- Dirty propagation is at the change: an inner edit marks its group, a changed input marks that `group_input`, a saved definition marks its instances; nothing polls.
- The mesh bake key hashes the definition text of each instance in nesting order plus the instance values; residency release and restore recurse into subgraphs.
- Editing: double-click or `Enter Group` opens the definition in the same window with a breadcrumb row (graph > group > nested group); the entered graph evaluates with the inputs of the instance it was entered through.
- `Group Selected` (Ctrl+G) replaces the selection by one instance of a new entry, links crossing the boundary becoming interface nodes; `Ungroup` is the inverse; each is one undo step.
- Palette category "Groups" lists the edited graph's entries by label; copy and paste carry the entries of the copied group nodes, with the texture graph's refusal for a different asset under a taken name.
- Deleting cannot orphan an instance: an entry lives while a node or an undo record holds it and is saved only while a live node uses it; a missing file leaves the node failed with its saved pins, links and values.
- Save and load: the graph JSON gains `groups` and the group node an `interface`; glTF carries it inside the Graph Mesh JSON, USD as `erhe:graph:groups` like the texture graph; the hand-written smoke group files are regenerated, no old read path is kept.
- Shared code: `Embedded_group`, `Embedded_group_table` and the nesting guard move to `graph_editor/embedded_group.*`, the texture descriptor table passed as a name-lookup interface; node classes, documents and windows stay separate per graph.

## Steps

- S1: done. `graph_editor/embedded_group.*` holds the table; a graph kind implements `Embedded_group_lookup` (graph kind name, entry name prefix, optional descriptors). The path-file guard `t_loading_assets` stays in `texture_group_node.cpp`.
- S2: done. The format and node behaviour are in `doc/editor/geometry_nodes.md` "Groups"; smoke sections `group_entries` and `group_usd` (the latter runs in a USD build). The worker takes `Group_node::make_shadow()`, which carries the entry, pins, values and materials.
- S3: done. Ownership, snapshot and dirty state are in `doc/editor/geometry_nodes.md`; smoke sections `group_incremental`, `group_scene_inputs`, `group_asset_errors`. An edited file reaches an instance only when its path is set again, until S4.
- S4: done. Saving, reloading and `Embed` are in `doc/editor/geometry_nodes.md` "Group files"; smoke section `group_file_reload`. For S5: the editor save calls `Geometry_graph_window::save_group_file()`; `Update Interface` calls `reload_definition(Lost_link_policy::drop_links)` after its operation recorded the links; `replace_definition()` also takes entries (entry save, `Make Unique`). An outdated instance whose blocking link is removed by hand stays outdated until the next save or path set; S5 retries it at the disconnect. The `Embed` button is not tested by hand.
- S4b: done, nothing to build. The main-thread snapshot takes about 1.7 us per inner node in a Release build (2026-12-22: 0.3 ms for 10 groups of 20 nodes, 3.4 ms for 40 of 50, 8.6 ms for 100 of 50), so every group is copied in every run; commit b49eeb96a states in its S4b line what skipping clean groups needs, should larger graphs call for it.
- S5a: done. Levels, entering, write-back and the undo steps are in `doc/editor/geometry_nodes.md`; smoke section `group_edit`. For S5b and S6: edits go through the operation stack on `window->get_level()`, where the record hook turns them into steps of the definition; an operation that touches several nodes implements `Operation::drop_edits()`; new nodes go through `Geometry_graph_level::insert_node()`; `Make Unique` gives the node a new `Group_definition`. By hand at the user's test: File menu export with a group entered, the Discard button.
- S5b: done. Instance values, `Make Unique`, `Update Interface`, `Save As...` and the palette category are in `doc/editor/geometry_nodes.md`; smoke section `group_convert`. For S6: a definition is changed through `Group_node::switch_definition()`; `retry_definition()` replaces pins, so hold nodes and not pins across a disconnect; in a group, a node brought back by undo or redo has a new id. By hand at the user's test: the native `Save As...` dialog, a drag from the palette, the value widgets on the canvas node, Node Properties with several groups selected.
- S5 rules from the review: the palette lists `make_live_geometry_groups(keep)`, since the table alone also holds undone entries; no bake key while an entered group differs from its entry; an entered `group_input` shows the payload of its instance; a save renames a hash-named entry, so undo records keep the old one as a second entry.
- S6: done. `Group Selected` and `Ungroup` are in `doc/editor/geometry_nodes.md`; the boundary analysis is `graph_editor/group_boundary.*`; smoke section `group_ungroup`, texture graph smoke section `link_routing`.
- S7: deferred by the orchestrator on the scout's count, open to the user's word: 16 of the 6700 inline graphs of the Material Maker library (12 of 1796 files) hold geometry nodes alone, and they import correctly flattened. What it takes, in `texture_graph/material_maker_import.cpp`:
  - `own_flatten_reason()` and `find_geometry_feeders()` let a graph of geometry nodes alone through; a mixed one (59 graphs) and `raymarching`, a publishing node, stay flattened.
  - Port types `sdf2d`, `sdf3d` and `sdf3dc` map to the geometry pin type `sdf_function`; an exposed parameter becomes a value input wired to the inner pins.
  - `write_geometry_graph()` writes the `groups` table. `--only-equivalence` compares texture bakes alone, so it needs a comparison of the geometry graph, kept against flattened. Library cases: `00002_candy`, `00993_compressed` (inputs), `01916_staircase` (2D input, exposed parameter).
- S8: done. The user's test in the windowed editor, for what no check covers:
  - make a group with Ctrl+G, enter it, edit, leave, undo; how a drag in a group feels;
  - the native `Save As...` dialog, and Export from the File menu with a group entered;
  - a drag from the palette, the value widgets on the canvas node, Node Properties with several groups selected;
  - the `Embed`, `Discard` and `Make Unique` buttons.

## Harness

- One coder at a time in the main clone, on the model the step names; the orchestrator reads each diff, re-runs the step's riskiest check, and commits with explicit paths.
- A brief states: commit and stage nothing, spawn nothing, only the step's own checks, editors headless from a scratch working directory, stop only own pids, report under 40 lines.
- Fable (medium) reviews after S3 (format, threading, ownership of subgraphs across the worker) after S5a (editing, undo, links across an interface change), and a short one after S6.
- Final pass only: whole `geometry_nodes_smoke_test.py`, `editor_texture_graph_tests`, `texture_graph_smoke_test.py`, `material_maker_import_verify.py`, `mcp_server_tests`, `ctest`; then the user tests the windowed editor (enter, group, ungroup, live feel).

## Rulings (the user, 2026-12-22)

- Reuse across graphs is by group files, not by a content library item per definition.
- Leaving an entered group writes its unsaved edits back.
- `Group Selected` and the breadcrumb for the texture graph are a follow-up, not part of this plan.
- A missing build tree or configuration blocks no work: a USD-enabled tree is configured for S1 and S2, and the USD round trip of `groups` is checked in S2.
- Parameters without a value pin (subdivide `mode`, `iterations`) are not exposable per instance in this plan.
- Edits inside a group are undone and redone one by one, also after the group is left: "Each edit individual undo/redo".
