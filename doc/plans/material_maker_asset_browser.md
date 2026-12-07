# Material Maker materials in the Asset Browser

Status: in progress

Written 2026-12-07. Built; the user's windowed test is deferred. Units A0 - C2, A3 and the K1 / K2 fixes are on
`main` (92a86a66c..a34f0ff8b); what remains is in "State".

This plan extends `doc/editor/texture_graph.md` "Material Maker import",
`doc/editor/asset_browser_scan.md` and `doc/editor/content_library.md`. It
makes a Material Maker graph file (`.ptex`) a file type of the Asset
Browser: the row is recognized, its tooltip tells what the file holds, and
its context menu and a drag import it into a scene as a Graph Texture with
a Material bound to it and, on a drop over a mesh, assigned. The importer
itself (type map, flattening, the report, the SDF bridge) is
`doc/plans/material_maker_import.md`; its labels are cited here as
`import D11`, `import S7`.

## For the user to rule on

Each has a recommendation; the units named start after the ruling, which
is recorded here as `R<n>` under a "Rulings" heading.

- U1 Files for the verify groups (unit A0). The browser shows
  `res/editor/assets` and `res/editor/scenes` only (F1); the repository
  tracks no `.ptex` under them, and the downloaded library (F11) is
  ignored by git. Recommended: the verify script copies test fixtures and
  a `manifest.json` it writes into `res/editor/assets/material_maker_verify/`
  of its work directory, presses Scan, and removes the folder after the
  run. Alternative: also commit three of `<material-maker>`'s examples
  (MIT, import S10) with a `LICENSE.md` in a tracked folder
  `res/editor/assets/material_maker_examples/` (a `.gitignore` exception),
  so a fresh checkout shows `.ptex` rows without a download.
- U2 What the row offers (C1). Recommended: two verbs, "Import as
  Material" (D5) first and "Import as Graph Texture" (the import of import
  D11) second. Alternative: the material verb only.
- U3 Double-click on a `.ptex` row (C1). Recommended: no action, as for
  every other asset file row (F3). Alternative: "Import as Material" into
  the target scene.
- U4 A drop on a viewport that is over no mesh (C2). Recommended: import
  with the material, no assignment. Alternative: the drop is refused and
  the Material Maker Import window says why.
- U5 The tooltip's content (A2). Recommended: what the file holds (D3),
  read by a parse on a worker. Alternative: a dry run of the importer on
  the worker, so the tooltip also says whole or partial with the count of
  left-out nodes; it needs the library groups readable from a worker and
  is "Later" otherwise.
- U6 The Material Maker Import window after an import started in the
  browser (C1). Recommended: shown after every import, as after an import
  from the Texture Graph window; it is the one place a refusal and a
  partial import are visible. Alternative: shown for a refused or partial
  import only, a complete one logs.

### Rulings

User rulings of 2026-12-07:

- R1 (U1): no `.ptex` file is committed. The user keeps the downloaded
  library (`scripts/download_material_maker_materials.py`) in
  `res/editor/assets/material_maker/`, ignored by git, for hands-on use.
  The verify script works only on its own fixtures in
  `res/editor/assets/material_maker_verify/`, which it creates and removes,
  and never reads or writes `res/editor/assets/material_maker/`.
- R2 (U2): two verbs, "Import as Material" first, "Import as Graph
  Texture" second.
- R3 (U3): double-click on a `.ptex` row does nothing.
- R4 (U4): a viewport drop over no mesh imports with the Material and no
  assignment.
- R5 (U5): the tooltip holds the worker parse summary of D3; the dry run
  stays in "Later".
- R6 (U6): the Material Maker Import window shows itself after every
  import.

## Source facts

Read from the erhe tree at a444d0608.

- F1 The walk (`Asset_walk::run()`, `asset_browser.cpp`) lists
  `res/editor/assets` and `res/editor/scenes` under the synthetic root
  `res/editor`, and classifies each file by extension in `classify_file()`
  into an `Asset_node_kind` (folder, gltf, geogram, usd, texture, other);
  `make_node()` builds the node class of the kind. A `.ptex` is
  `Asset_file_other` today. `is_texture_file_extension()` compares the
  lower-cased extension.
- F2 A node class is an `erhe::Item` with an `Editor_item_types` bit
  (`editor_item_bits.hpp`; indices 0 - 22 are taken), a name row in
  `editor_item_bits.cpp`, and an icon row in `icon_set.cpp`. A row's drag
  payload is named by `static_type_name`, and the item tree's type filter
  lists the classes present (`doc/editor/windows.md`).
- F3 Verbs live in the row's context menu
  (`add_item_context_menu_callback` in the `Asset_browser` constructor): a
  glTF row has Load, Import, Instantiate, Open and "Reference Material into
  Scene"; a USD row Load and Import; an image row "Import to content
  library texture", which is a plain item for one open scene, a submenu of
  scenes for several, and shown disabled for none
  (`add_import_texture_menu_items()`), and which queues its work through
  the callback's `deferred_operations`. Every row has the copy-path items.
  A double-click opens an editor only for an item `Editor_windows::
  item_has_editor()` accepts (Graph Mesh, Graph Texture, Scene); asset file
  rows have none.
- F4 Drags out of the browser: a glTF row onto a viewport (bounds preview,
  prefab on drop, `Viewport_window`) and onto a hierarchy row
  (`item_tree_window.cpp`); a USD row onto a viewport (import on delivery,
  no preview); an image row onto a row of a scene's hierarchy window
  (`Scene_root::make_browser_window`, `import_texture_into_scene()`). A
  `Material` dragged from a hierarchy window onto a viewport is assigned
  to the hovered primitive (`Material_paint_tool::from_drag_and_drop()`,
  `queue_mesh_material_assign()`).
- F5 The content peek: a hovered glTF row starts `scan_gltf` on the
  executor through `Asset_browser::ensure_scanned()` and a
  `Gltf_scan_request`, the node caches the result, and the tooltip shows
  "Scanning..." until it lands (`doc/editor/asset_browser_scan.md` R6). An
  image row's tooltip decodes through `Texture_file_loader::get_preview()`.
- F6 `import_material_maker_file(context, scene_root, request)`
  (`material_maker_import_window.{hpp,cpp}`) reads the file (16 MiB limit),
  runs the importer, loads the results and adds a Graph Texture, and a
  Graph Mesh when the file has 3D SDF nodes, to the scene's content
  library as one undo entry (a `Compound_operation` of
  `make_resource_insert_operation()`, run with `execute_now`). Names are
  made unique within their kind. The outcome carries the error, both
  assets and the report. It runs on the main thread outside the ImGui
  iteration, and it makes the new graph the Texture Graph window's target.
- F7 Its callers: the MCP tool `texture_graph_import_material_maker`
  (`mcp_server_graphs.cpp`; schema in `config/editor/mcp_tools.json`) and
  `Material_maker_import_window::on_file_chosen()`, which the native file
  dialog reaches by queueing `Material_maker_file_chosen_message {path}` on
  `App_message_bus`; the handler runs in the bus pump, picks the active
  scene, imports and shows the window with the report or "Not imported:
  <reason>". The window and the handler exist in every build; only the
  dialog needs SDL.
- F8 The imported graph's `material_output` node
  (`Texture_material_output_node`) bakes its channels into content library
  textures hidden from the UI and, when its `assign` parameter is on and
  its `material` parameter names a Material of its scene's library
  (resolved lazily by name, `Asset_scope::scene_local`), drives that
  Material's slots and scalar fallbacks. An import leaves `material`
  empty, so no Material shows the result. The node's "New Material" button
  creates one with `Asset_manager::create<Material>()` and
  `Content_library::add()`, outside the undo stack. MCP has
  `create_material`, `get_scene_materials`, `get_material_details`,
  `get_node_details`, `undo`, `redo` and `get_undo_redo_stack`.
- F9 The UI is driven over MCP (`doc/agents/mcp_ui_driving.md`):
  `get_imgui_items`, `imgui_click` (with `button` and `double`),
  `imgui_hover`, `mouse_drag`, `type_text`, `capture_screenshot`.
- F10 Tests: `editor_texture_graph_tests`
  (`src/editor/texture_graph/test/`, fixtures in `fixtures/*.ptex`)
  compiles the importer sources without an editor;
  `scripts/material_maker_import_verify.py` drives a headless editor in
  groups selected by `--only-<group>`, with an `import_ptex()` helper and
  an undo group.

- F11 `scripts/download_material_maker_materials.py` writes the site's
  library to `res/editor/assets/material_maker/` by default, a folder git
  ignores: `<type>/<id, five digits>_<name slug>.ptex` with `<type>` one of
  `material`, `brush`, `environment`, and one `manifest.json` in the
  folder, an array of records `{id, name, type, author, license,
  description, tags, file, url}` with `file` relative to the manifest's
  folder. Licenses are per asset (CC0, CC-BY, CC-BY-SA), so author,
  license and page URL travel with an imported graph as its attribution
  (import D10, `Graph_attribution {name, author, license, url}`).

## Decisions

### Recognition

- D1 `is_material_maker_file_extension(path)` (lower-cased `.ptex`) is
  declared in `texture_graph/material_maker_file.hpp`. `classify_file()`
  returns the new `Asset_node_kind::material_maker` for it, and
  `make_node()` builds an `Asset_file_material_maker`
  (`Editor_item_types::index_asset_file_material_maker`, application index
  23; type name "Asset_file_material_maker"; the material icon in
  `glm::vec4{1.0f, 0.8f, 0.3f, 1.0f}`).
  The single-file refresh classifies through the same function.
- D2 The row is a drag source through its type name, as every asset file
  row is (F2). The copy-path items apply unchanged.

### Tooltip

- D3 `scan_material_maker_graph_text(text) -> Material_maker_scan_summary`
  (`material_maker_file.{hpp,cpp}`, no editor state, parsed with the
  importer's lenient JSON parse) gives: an error text (not JSON, not a
  graph), the graph's `label`, the count of nodes with inline graphs
  counted in, the material node's Material Maker type or none (import S2,
  S9), the count of nodes with an `sdf3d` or `sdf3dc` type name prefix,
  and the count of `website:` nodes. `scan_material_maker_file(path)`
  adds the file size and the 16 MiB refusal of F6, checked before the
  read.
- D4 `Asset_file_material_maker` caches the summary. A hovered row and an
  open context menu start the scan on the executor through
  `Asset_browser::ensure_scanned(Asset_file_material_maker&)` and a
  `Material_maker_scan_request`, shaped as `Gltf_scan_request` is (F5) and
  counted by the same `Background_task_counter`. The tooltip shows the
  file name, then "Scanning..." or the summary lines, or the error. A
  single-file refresh replaces the node, which drops the cache.

- D14 `find_material_maker_manifest_record(path)`
  (`material_maker_file.{hpp,cpp}`) reads the `manifest.json` of the
  file's folder or of the nearest folder above it, up to four levels, and
  returns the record whose `file` names the path: its `Graph_attribution`
  plus `type` and `description`. The scan of D4 calls it on the worker,
  and the tooltip shows name, author, license and type above the summary
  lines, so the license is seen before an import. A file without a record
  has no attribution.

- D15 Dear ImGui calls the item hooks only for an item with an ID, so a
  `TextUnformatted` line is not in `get_imgui_items`. A helper of
  `erhe::imgui` draws a text line and records it as an item labelled by its
  text (an ID from the text, the line's rectangle), with no input
  behavior. Text a verify group asserts on goes through it: the `.ptex`
  tooltip lines, the Asset Browser's "Scanning...", and the Material Maker
  Import window's outcome lines (C1).

### Import

- D5 `Material_maker_import_request` gains `material`
  (`enum class Material_maker_import_material { none, create }`). With
  `create`, and when the imported graph has a `material_output` node,
  `import_material_maker_file()` creates an `erhe::primitive::Material`
  named as the Graph Texture (unique among the library's Materials), sets
  the node's `material` parameter to that name with `assign` on, and adds
  the Material to the compound of F6, so one undo entry removes the Graph
  Mesh, the Material and the Graph Texture and one redo restores them
  bound. The Material is inserted before the Graph Texture, so the node's
  first bake resolves it. A graph without a material node (import D6)
  creates no Material and the report gets a note. The outcome gains
  `material`.
- D6 The request gains an assignment target: a mesh and either one
  primitive index or all primitives. When it is set and a Material is
  created, the operation that `queue_mesh_material_assign()` queues is
  appended to the same compound, so the undo entry also restores the
  primitive's former material. A target without a created Material is a
  note of the report, and the import proceeds.
- D7 Where the results are: the Graph Texture at `Textures/Graph
  Textures/<name>`, the Graph Mesh `<name> SDF` in its kind scope, the
  Material `<name>` in the Materials scope, all in the target scene's
  content library; `<name>` is the manifest record's name (D14), else the
  file's stem, numbered when taken (F6). An import started in the browser
  fills the request's name and attribution from the record, read by the
  import handler of D9 in the bus pump.
  The baked channel textures stay hidden items of the same library (F8).
  The source `.ptex` is not referenced after the import: a saved scene
  holds the graph.
- D8 The MCP tool takes `material` (`"none"`, the default, or `"create"`)
  and `assign_to` (`{node, primitive}` with `primitive` an index or
  `"all"`), and its reply gains `material {name, id}` or null. The schema
  in `config/editor/mcp_tools.json` and the table of
  `doc/agents/mcp_server_usage.md` change with it.

### Browser verbs

- D9 `Material_maker_file_chosen_message` becomes
  `Material_maker_import_message {path, scene_root, material, assign
  mesh, assign primitive}`; an empty scene means the active scene, which
  is what the file dialog queues. `Material_maker_import_window` stays the
  one subscriber: it imports in the bus pump (outside the ImGui
  iteration), keeps the outcome and shows itself (U6), and its report
  gains the Material's name and the assignment.
- D10 The `.ptex` row's context menu holds "Import as Material" and
  "Import as Graph Texture" (U2), each laid out by scene as the image
  verb is (F3): a plain item for one open scene, a submenu of scenes for
  several, disabled for none. The two share one helper with
  `add_import_texture_menu_items()` for that layout. Choosing an entry
  queues the message of D9 and closes the menu.
- D11 Errors reach the user in three places. The tooltip shows a scan
  error (D3). The Material Maker Import window shows a refused file with
  the reason (unreadable, over a limit, not a graph, a graph that did not
  load, an insert the library refused) and, for an import that ran, the
  report with its left-out nodes, links, approximate entries and notes.
  The editor log holds the same summary under `log_graph_editor`. A
  program that fails to compile after the import is the failed state of
  its node in the Texture Graph window, as for any graph.

### Drag and drop

- D12 A `.ptex` row dropped on a viewport imports into that viewport's
  scene with `material = create`. Over a mesh, the hovered primitive is
  the assignment target of D6, resolved at delivery the way
  `Material_paint_tool::from_drag_and_drop()` resolves it; over no mesh
  the import has no target (U4). The viewport accepts the payload without
  a preview, as it does a USD row, and queues the message of D9 on
  delivery.
- D13 A `.ptex` row dropped on a row of a scene's hierarchy window imports
  into that scene with `material = create` and no assignment, beside the
  image file drop of `Scene_root::make_browser_window` (F4).

## Execution

The orchestrator follows `doc/agents/orchestration_harness.md`; this
section states only what is specific to this plan.

### Units

One unit is one commit. Size: S under 200 changed lines, M under 600.
Units run one at a time in the main clone, in table order: seven small
units share `asset_browser.*` and `material_maker_import_window.*`, and
one build runs at a time.

| Unit | Content | Size | Coder | Needs |
|---|---|---|---|---|

A `sonnet` unit that stops on something the plan did not foresee goes,
with the coder's finding, to an `opus` coder under the same brief. B1 is
`opus` because it decides the order of the compound against the node's
lazy material resolve and what an undo leaves of the bakes; C2 because it
decides where the drop is resolved against the frame's hover state and
how the work leaves the ImGui iteration.

### Scouts

| Unit | Model | Question |
|---|---|---|
| B1 | `sonnet` | What undo and redo of the compound of F6 do today to the textures a `material_output` node registered and to a Material the node assigned (`on_removed_from_graph()`, `resolve_reference()`, the node's weak scene); whether `make_resource_insert_operation()` takes a Material and what `create_material` over MCP uses; how the importer writes the `material_output` parameters, so D5's two parameters have one place |
| B2 | `haiku` | The operation class behind `queue_mesh_material_assign()` and `queue_mesh_material_assign_to_all_primitives()`: its constructor parameters, and whether it can be a member of a `Compound_operation` |

### Build trees

- Coders build and run the platform's headless tree, Debug
  (`doc/agents/<platform>.md`), through its build preset, `editor` and
  `editor_texture_graph_tests` only.
- Editor-driving groups run with `ERHE_DETERMINISTIC_CLOCK=1` and
  `ERHE_DEFAULT_LAYOUT=1` where `config/editor/` is the committed one, by
  the `erhe-headless-verify` skill's loop; B1 changes
  `config/editor/mcp_tools.json`, which is part of its commit.
- The windowed Debug tree is built at K2 for the user's test.

### Verification

| When | What runs |
|---|---|
| A0 | `material_maker_import_verify.py --only-browser_row` fails on the row's type, and reports the row found by name |
| A1 | `--only-browser_row`: after the walk the fixture row exists with type `Asset_file_material_maker` in `get_imgui_items` and the type filter lists the class; one `capture_screenshot` of the Asset Browser read by the coder |
| A2 | `editor_texture_graph_tests --gtest_filter='Material_maker_file.*'` (extension cases; a summary per fixture `basic`, `nested`, `sdf`, `left_out`; text that is not JSON; JSON that is not a graph; a manifest record found from the file's folder and from two levels above, a file without a record, a manifest that is not an array); `--only-browser_tooltip`: `imgui_hover` on the row, wait for the summary line and the author line in `get_imgui_items`, one screenshot read by the coder |
| A3 | `--only-browser_row --only-browser_tooltip`: the rescan waits for "Scanning..." to appear and go; the tooltip group waits for "Author: Fixture Author" and "Nodes: 11" of the basic row and the error line of the other row in `get_imgui_items`; a unit test of the helper if `erhe_imgui` has a test target |
| B1 | `--only-material`: import `basic.ptex` with `material: "create"`; `get_scene_materials` holds the Material; after `get_async_status` idle `get_material_details` shows the bound slots; `undo` removes the three assets and the bakes, `redo` restores them bound; `left_out.ptex` or a graph without a material node creates none and notes it; `material: "none"` equals today's reply |
| B2 | `--only-assign`: a scene with one mesh, import with `assign_to`; `get_node_details` names the Material on the primitive; one `render_scene_image` read by the coder and by the orchestrator; `undo` restores the former material in one step (`get_undo_redo_stack`) |
| C1 | `--only-browser_import`: right `imgui_click` on the row, click "Import as Material", wait for the Material in `get_scene_materials` under the manifest's name and for the attribution in `get_graph_textures`; the same for "Import as Graph Texture" (no Material); with two scenes the submenu names both and the chosen one receives the assets; a file that is not a graph, in the folder of U1, shows "Not imported" in the Material Maker Import window (`get_imgui_items`) |
| C2 | `--only-browser_drag`: `mouse_drag` from the row to a viewport point over the mesh, then `get_node_details` and a `render_scene_image`; a drag to a point over no mesh gives the Material and no assignment; a drag onto the hierarchy window's scene row imports into that scene; each is one undo entry |
| Final pass (after K2) | `editor_texture_graph_tests`, `material_maker_import_verify.py` whole, `mcp_server_tests`, `ctest`, `scripts/check_doc_links.py`; then the user's windowed test of the tooltip, both verbs and both drags |

Every brief states that the coder runs the checks of its row and nothing
else (`AGENTS.md` "When to run the slow test suites"), and that a wait in
the script is a loop on a reported state with a timeout.

### Review

The orchestrator (Opus) reviews every unit's diff by the gates of the
harness document and re-runs the unit's riskiest check. A Fable reviewer
(a fresh `general-purpose` agent, `model: fable`, medium effort) runs at
two checkpoints:

| Checkpoint | After | Given | Asked |
|---|---|---|---|
| K1 recognition, tooltip, import | A0 - B2 integrated | `git diff <A0 parent>..<head> -- src scripts config`; F1 - F8, F11, D1 - D8, D14 | The scan request against node replacement by a refresh and against a walk that lands while a scan runs (which thread writes the node, what keeps the request alive); nothing scanned or resolved per frame beyond the hovered row; malformed and oversized files and manifests in the scan, and a `file` entry that points outside the manifest's folder. The compound: order, the Material's lifetime across undo, redo and scene close, the bakes after undo, a name taken between naming and insert, the graph without a material node; the assignment restored by undo; the MCP reply against the schema |
| K2 verbs and drops, before the final pass | C1, C2 integrated | `git diff <K1 head>..<head> -- src scripts`; D9 - D13; the rulings | Every path from a click or a drop to the import leaves the ImGui iteration; the payload pointer's lifetime when a walk replaces the tree during a drag; the scene a drop targets; the hover resolved at delivery, not a stale one; every refusal of D11 reaches the window; the menu layout shared, not copied; anything this plan states that the code does not do; `AGENTS.md` rules across the series |

A Fable review returns at most 40 lines: findings with `file:line`, each
marked blocking, should fix or note, and one verdict line. The
orchestrator turns blocking findings into fix units for a coder of the
model that wrote the code and does not forward the review text.

### Briefs

A brief follows "Brief contents" of the harness document. It copies the
unit's row, the D sections the row names and the F facts they cite, and
the unit's verification row. For a `sonnet` unit it also names the
exemplar: the `undo` group and `import_ptex()` of
`material_maker_import_verify.py` with `doc/agents/mcp_ui_driving.md`
(A0), `Asset_file_texture` in every file that names it (A1),
`Gltf_scan_request` with `ensure_scanned()` and
`test_material_maker_import_structure.cpp` (A2), B1's Material member of
the compound (B2), `add_import_texture_menu_items()` and
`on_file_chosen()` (C1).

### Documents

Written by the orchestrator at integration, from the lines each coder
puts in its report: `doc/editor/texture_graph.md` "Material Maker import"
(D5 - D13, replacing its entry point bullet),
`doc/editor/asset_browser_scan.md` (the kind in D1 of that document, the
`.ptex` peek in R6), `doc/editor/content_library.md` (the row and its
verbs beside the image files), `doc/agents/mcp_server_usage.md` (D8),
`doc/testing.md` (the new groups and test suite).

### State

After each commit the orchestrator removes the done unit's row from
"Units" and keeps this plan's status line current.

The final pass ran on 2026-12-07 at a34f0ff8b in the headless Debug clang
tree (`build/Ninja_Vulkan_Headless_Debug_clang`): the full build,
`editor_texture_graph_tests` (96), `material_maker_import_verify.py` whole
(209 checks) and `check_doc_links.py` pass; `ctest` passes 3815 of 3816.
The one failure, in `ctest` and `mcp_server_tests`, is
`Mcp_test.scene_close_and_reset_with_mesh_operations_and_import_in_flight`:
`import_gltf` expires in the MCP queue behind four chained Catmull-Clark
subdivisions, which take ~7 s per step in Debug; no code of this plan is
on that path. Not yet shown to predate the series: build the parent
92a86a66c in a worktree and run that one test to settle it.

Remaining:

- The user's windowed test (deferred by the user on 2026-12-07), in the
  windowed Debug tree with the downloaded library in
  `res/editor/assets/material_maker/`: the tooltip, both context menu
  verbs, the viewport drop over a mesh and over no mesh, the hierarchy
  drop, one undo each, and the double click doing nothing. A drag starts
  only while the pointer is on the row (`erhe::imgui::begin_drag_drop_source()`
  needs `IsItemHovered`).
- When the test passes: remove item 37 of `doc/plans/open_items.md` "Work
  order" and move the durable statements to the subsystem documents.

## Later

- The whole or partial verdict in the tooltip by a dry run of the
  importer (U5's alternative).
- A user-chosen folder as a further root of the Asset Browser, for
  `.ptex` files outside `res/editor`.
- A `.ptex` row dropped on the Texture Graph window's canvas, importing a
  Graph Texture and opening it.
- A thumbnail of the material in the tooltip, rendered by erhe from the
  graph (`doc/plans/material_maker_import.md` R4).
- Materials of materialmaker.org as rows of a browser
  (`doc/plans/material_maker_import.md` "Later").
