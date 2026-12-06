# Material Maker material import

Status: proposed

Written 2026-12-06. Nothing is built; the units of "Execution" wait for the
user's rulings on "Open decisions".

This plan extends `doc/editor/texture_graph.md` ("Library groups",
"Following Material Maker upstream", "Known gaps") and, for phase 2,
`doc/editor/asset_fetch.md`. Phase 1 imports a Material Maker graph file
(`.ptex`) from disk into a Graph Texture. Phase 2 imports from
`https://www.materialmaker.org` (by material id, then through a browser
window). `<material-maker>` is the Material Maker checkout of
`doc/editor/texture_graph.md` "Following Material Maker upstream", at the
pinned commit.

## Open decisions

Each needs the user's ruling before the units it names start; the answer is
recorded here under a "Rulings" heading.

- U1 Inline subgraphs (I3). A `.ptex` holds its groups inline; an erhe
  `group` node references an asset file or a library entry (S4).
  Recommended: the importer flattens every inline subgraph into the one
  imported graph (D5), since it needs no new asset files and gives the
  inner seeds Material Maker's values. Alternative: one group asset file
  per inline subgraph, written beside a path the user picks.
- U2 Older node versions (L1 - L4). 58 % of the sampled site materials need
  node types erhe has only as a newer version, or not at all (S7).
  Recommended: port each old `.mmg` as it is, as a hidden descriptor or
  hidden library group (D8); the result equals Material Maker's.
  Alternative: map old parameters onto the newer erhe node, which is less
  code per node and approximate where the versions differ in their GLSL.
- U3 Inline shader nodes (C1, C2). 30 % of the sampled site materials hold
  a node whose GLSL is stored in the file (S7). Recommended: import them as
  descriptors owned by the graph (D9); a node whose GLSL fails to compile
  shows as failed and the rest of the graph renders (S6). Alternative:
  leave them out and report them. With phase 2 this GLSL comes from the
  internet; D9 states the limits applied to it.
- U4 Phase 2 scope and order. Recommended: W1 - W3 (import by material id
  or page URL) directly after phase 1; W4 - W6 (the browser window) only
  when the survey of I5 shows at least 70 % of the sample importing with
  no node left out. The site's API is the one Material Maker itself calls
  and is not documented, and the site states no terms for automated access
  (S9): the recommendation is that the user tells the site's maintainer
  about the browser before W4 starts.
- U5 WebP decoder for the thumbnails (W4). Recommended: libwebp's decoder
  library (`libwebpdecoder`, BSD-3-Clause) through CPM. Alternative: move
  erhe to the wuffs snapshot, which has a VP8 decoder, after checking that
  it reads the extended container with an alpha chunk (S11).
- U6 Families left out. Recommended: the 3D SDF, `tex3d`, raymarching and
  workflow (`mwf_*`) families, `text`, `image` and Easy SDF stay left out
  and are reported per node (D7); 12.5 % of the sample has a 3D node and
  6 % one of the others (S7).

## Source facts

Read from `<material-maker>` at 842d7e17, the erhe tree at 01f93a55f and the
site on 2026-12-06.

- S1 A `.ptex` is one JSON object, a graph: `nodes`, `connections`
  (`{from, from_port, to, to_port}`, nodes by `name`, ports by index),
  `parameters`, `label`, `node_position`. Godot's JSON accepts a comma
  before a closing bracket. A node has `name`, `type`, `parameters`,
  `node_position` and optionally `seed_int` (the seed in [0, 1) times
  2^32), `seed`, `seed_locked`.
- S2 What a node is follows its keys before its `type`
  (`addons/material_maker/engine/loader.gd` `create_gen()`): a
  `shader_model` with a `preview_shader` is a material node; `nodes` or
  `connections` is an inline graph; a `shader_model` is an inline shader
  node; `widgets` is a `remote`. Then `type` names an engine node
  (`material_export`, `buffer`, `iterate_buffer`, `switch`, `ios`,
  `image`, `text`, `export`, `autoexport`, `comment`, `comment_line`,
  `reroute`, `portal`, `debug`, `meshmap`, `sdf`, `webcam`) or a `.mmg`
  under `addons/material_maker/nodes/`; a type `website:<id>` is a node
  shared on the site, fetched with `/api/getMaterial?id=<id>`.
  `fix_data()` turns an inline graph labelled `HBAO` into `hbao`.
- S3 A `remote` writes its value to its targets when edited
  (`gen_remote.gd` `set_parameter()`), so the targets' saved parameters
  hold the current values. A node's effective seed is its own plus its
  parent graph's unless `seed_locked` (`gen_base.gd` `get_seed()`).
- S4 erhe's graph JSON (version 1: `nodes` with factory type and
  parameters, `links` by node index and pin slot) is read by
  `read_graph_texture_graph()` (`graph_texture_serialization.hpp`). A
  `group` node takes its subgraph from a `path` or from the library, never
  from the graph's own JSON. Canvas positions are held by the window
  (`Texture_graph_window::set_node_position()`).
- S5 `scripts/mmg_convert.py --group` (`Group_converter`) already converts
  a Material Maker graph to that JSON: `REPLACEMENTS` (15 newer `.mmg`
  names registered under the unversioned erhe name), `INNER_TYPES` (5 old
  versions mapped onto the newer node with port, parameter and value
  maps), `convert_value()` per parameter kind, the enum match by code then
  label, the seed rule, `switch` as one erhe switch per output, `buffer`,
  `iterate_buffer` as an iteration zone, `remote` as exposed parameters.
  A Material Maker type name equals the erhe type name only through these
  tables: erhe's `fbm` is `fbm4.mmg`, and erhe's `curve` is the tone curve,
  not `curve.mmg`. In a `.ptex` an enum parameter is an index into the
  `.mmg`'s value list, which the editor does not have at run time.
- S6 The descriptor sources (`src/editor/texture_graph/nodes/descriptors/`,
  `texture_node_descriptors.cpp`, `texture_node_includes.cpp`) include
  `erhe_texgen` and fmt only, and a descriptor
  (`erhe::texgen::Node_descriptor`) is plain data. A texture program that
  fails to compile is cached as failed and logged; the target keeps its
  previous image (`texture_renderer.cpp`).
- S7 Coverage, measured by node type over the nodes that reach the material
  node, on a seeded random sample of 200 of the site's 1796 materials
  (median 36 such nodes, largest 1956) and on the 43 graphs of
  `<material-maker>/material_maker/examples/`:

  | A material imports with no node left out | Site sample | Examples |
  |---|---|---|
  | today's node types (through D2 - D6) | 14.0 % | 58.1 % |
  | and the older and missing 2D nodes (D8) | 58.0 % | 76.7 % |
  | and inline shader nodes (D9) | 78.5 % | 83.7 % |
  | and `website:` nodes (W6) | 81.5 % | 83.7 % |
  | and `text`, `image`, Easy SDF, a switch of over 4 choices | 87.5 % | 83.7 % |
  | and the 3D families | 100 % | 100 % |

  Of the sample's nodes 83.5 % have an erhe type today; 163 of the 200
  materials have at least 75 % of their nodes. The types that block the
  most materials (materials of 200): `fbm2` 67, inline shader 61, `fbm3`
  55, `multi_warp` 43, `fbm` 30, `custom_uv` 28, `sphere` 23, `slope_blur`
  23, `raymarching` 16, `scratches` 14, `clouds_noise` 14, `fill` 12,
  `sdf3d_translate` 11, `fill_to_random_color2` 9, `text` 8, `occlusion`
  7, `website:` 7, the old `voronoi` outputs 7, `fill_to_uv` 7. `fbm3` is
  the only blocker of 23 materials and `fbm2` of 9. The measure counts
  types; enum values, parameter ranges and compile results are what the
  survey of I5 adds.
- S8 Material nodes of the sample: `material` 133, `material_tesselated`
  42, `material_unlit` 14, `material_dynamic` 9, `material_raymarching` 2.
  `material`, `material_tesselated` and `material_dynamic` have the inputs
  albedo, metallic, roughness, emission, normal, ao, depth, opacity (and
  sss except `material_dynamic`); `material_unlit` has one `rgba` input;
  `material_raymarching` takes 3D types.
- S9 The site. `GET /api/getMaterials` answers one JSON array of every
  asset (1880 entries, 339 KB): `id`, `name`, `type` (the low four bits: 0
  material, 1 brush, 2 environment, 3 node), `author`, `license`,
  `description`, `tags`. `GET /api/getMaterial?id=<id>` answers `{id,
  name, type, author_id, description, json}` with the graph as a string in
  `json` (median 18 KB, largest of the sample 819 KB). A thumbnail is
  `GET /data/materials/material_<id>.webp`, 256 x 256, about 13 KB. The
  page of a material is `/material?id=<id>`. Material Maker calls the same
  three requests with at most 8 connections and caches thumbnails per
  user (`material_maker/windows/load_from_website/load_from_website.gd`).
  `/terms` holds a privacy policy only; there is no `robots.txt` and no
  statement about automated access. Reading needs no account.
- S10 Licenses are per asset, chosen by the author from CC-BY, CC0 and
  CC-BY-SA (`/api/getLicenses`); of the materials 926 are CC-BY, 846 CC0
  and 24 CC-BY-SA, by 199 authors. Material Maker's own nodes and examples
  are MIT (`res/editor/texture_graph/library/LICENSE.md`).
- S11 erhe has an HTTPS client on every platform including Android:
  cpp-httplib with Mbed TLS and the OS root certificates, used by
  `Asset_fetch` on a thread of its own, with completion handed to the main
  thread through the scene commit queue (`doc/editor/asset_fetch.md`
  "Flow", "Dependencies"). Its download functions are private members of
  `Asset_fetch`. erhe decodes images with wuffs v0.4 (PNG and JPEG
  enabled), which has lossless WebP only; the thumbnails are lossy VP8 with
  an `ALPH` chunk in a `VP8X` container. The editor keeps its caches
  (`spirv_cache/`, `pipeline_cache/`) in the working directory.

## Decisions

### Phase 1: file import

- D1 The importer is a function from JSON to JSON with no editor state:
  `import_material_maker_graph(ptex, options)` returns erhe graph JSON
  (S4) and a `Material_maker_import_report`
  (`src/editor/texture_graph/material_maker_import.{hpp,cpp}`). It is a
  C++ port of `Group_converter` (S5) for a top-level graph. The editor
  command reads the file, calls it, loads the result with
  `read_graph_texture_graph()` into a new Graph Texture and sets the node
  positions from `node_position`. The function depends on nlohmann/json,
  `erhe_texgen` and the descriptor tables, so `editor_texture_graph_tests`
  compiles it with the descriptor sources (S6) and tests it without an
  editor.
- D2 The type map is generated. `mmg_convert.py --type-map --out
  src/editor/texture_graph/material_maker_type_map.cpp` writes, from its
  own tables and `<material-maker>`, one row per Material Maker type the
  importer accepts: the erhe type, the input and output port maps, the
  parameter renames and value maps, an inserted node (`Inserted_output`),
  and per enum parameter the index remap where erhe's value list differs
  from the `.mmg`'s. `--type-map --check` reports a committed file that
  differs from what the tables give; it joins the steps of "Following
  Material Maker upstream". The Python tables stay the one place a mapping
  is written.
- D3 Parameters convert by the erhe parameter's kind as `convert_value()`
  does; a value outside the erhe range is clamped with a report note; an
  enum index without a remap target is a left-out value (the erhe default
  stays) with a note. A node whose descriptor uses its seed gets
  `seed_int / 2^32`, `seed`, or the position rule, plus the seeds of its
  enclosing graphs unless `seed_locked` (S3).
- D4 Engine nodes: `buffer` and `iterate_buffer` as in S5; `switch` as one
  erhe switch per output; `reroute` is erhe's `reroute`; a `portal` pair is
  replaced by links; `comment`, `comment_line`, `debug`, `export`,
  `autoexport` and `remote` are dropped without a note (S3).
- D5 An inline graph is flattened (U1): its inner nodes join the imported
  graph, links through `gen_inputs` and `gen_outputs` become direct links,
  and an unlinked group input leaves the inner input unlinked. Names are
  made unique by prefixing the path of group names.
- D6 The material node maps to `material_output`: `material`,
  `material_tesselated` and `material_dynamic` channel by channel, with
  `sss` reported as left out; `material_unlit` links its color to the base
  color and reports it. A graph without one of these imports its nodes
  with no material output and reports it. I2's scout lists the pins and
  parameters of `Texture_material_output_node`, and the brief maps the
  Material Maker parameters (`albedo_color`, the factors, `size`) onto
  them.
- D7 The import is partial by design. A node the importer cannot map is
  left out; each input it fed stays unlinked and uses its default
  expression. The report lists, per left-out node: its name, its Material
  Maker type, the reason (`unported`, `3d`, `engine`, `website`,
  `inline_shader`, `switch_arity`), and the nodes that lost an input. It
  also holds the notes of D3 and D6 and the counts of nodes and links
  imported. The report is returned by the MCP tool, logged with editor
  logging, and shown in a window after a UI import.
- D8 Older and missing 2D nodes (U2) are ported from their `.mmg` with
  `mmg_convert.py --descriptor` or `--group` as hidden types
  (`Palette_visibility::hidden`, `"hidden": true`), in stems
  `legacy_noise`, `legacy_filters`, `legacy_fill` and `legacy_misc`. A
  type keeps Material Maker's name; where erhe uses that name for another
  node (`fbm`, `noise`, `curve`, ...) it is `<name>_legacy`. Each gets its
  type map row (D2) and its reference statistics
  (`texture_graph_node_verify.py --record`).
- D9 Inline shader nodes (U3) become embedded descriptors: a
  `Node_descriptor` built at import from the node's `shader_model` (the
  C++ port of `Node_model`, `parameter_records()`, `input_records()` and
  `output_records()`, generic ports at arity 1), owned by the Graph
  Texture and written into its graph JSON under `descriptors`, so a saved
  scene loads it without the `.ptex`. An include is taken by name from
  `texture_node_includes`; a model with an unknown include, an io type
  outside `f`, `rgb`, `rgba`, `sdf2d`, `fill`, or a field of
  `UNSUPPORTED_MODEL_FIELDS` is left out (D7). Limits on a file: 16 MiB,
  20000 nodes, 64 KiB of GLSL per node; a file over a limit is refused.
  Imported GLSL reaches the driver only through the texture program
  compile path, which validates it first (S6).
- D10 Attribution travels with the graph: its JSON holds `attribution`
  (`name`, `author`, `license`, `url`), empty for a file import unless the
  importer is given values, filled by phase 2 from the listing (S9). The
  texture graph window shows it for the open graph, and
  `texture_graph_export_material` writes it into a text file beside the
  exported images when it is not empty.
- D11 Entry points: `texture_graph_import_material_maker {path, scene,
  name}` over MCP, and "Import Material Maker Graph..." in the texture
  graph window's menu, which opens the native file dialog and queues the
  import out of the ImGui iteration (`doc/editor/coding_rules.md`
  "ImGui-time work"). The import is one undo entry that adds the Graph
  Texture to the scene's content library.
- D12 `scripts/material_maker_survey.py --dir <directory>` imports every
  `.ptex` of a directory into a headless editor, waits for
  `get_async_status` idle, and prints per file: complete, partial or
  refused, the left-out types, the failed programs; then the totals and
  the histogram of S7. `--fetch-sample <n> --seed <s>` first downloads a
  seeded sample from the site into `logs/material_maker_survey/` (S9
  requests, one connection). Sampled site files stay in `logs/`; the
  repository holds only fixtures written for the tests and, by path,
  `<material-maker>`'s examples.

### Phase 2: the site

- D13 Requests are started by the user only: opening the browser (the
  listing, once per session unless Refresh is pressed), a thumbnail when
  its row first becomes visible, a material when Import is pressed. One
  worker thread and one keep-alive connection serve them in order, with
  the User-Agent `erhe-editor/<version>`.
- D14 `Material_maker_site` (`src/editor/assets/material_maker_site.*`)
  owns the worker thread, a request queue under a mutex with a condition
  variable, and the cache. A finished request is handed to the main
  thread through the scene commit queue, as `Asset_fetch` does, and the
  handler updates the window's rows; nothing is polled per frame.
  Shutdown cancels and joins before the commit queue is cleared.
- D15 The cache is `material_maker_cache/` in the working directory
  (git-ignored): `listing.json`, `thumbnail_<id>.webp`,
  `material_<id>.json`. A cached thumbnail or material is not requested
  again. Nothing fetched is written under `res/` or committed.
- D16 The browser window lists materials (type 0) with a name and tag
  filter and a license filter, draws only the visible rows
  (`ImGuiListClipper`), and for the selected one shows name, author,
  license, description and the page URL. Import runs D1 with the
  attribution of D10. A thumbnail texture is created on the main thread
  from the decoded pixels when its request finishes and is released when
  the window closes.
- D17 The site's address comes from `ERHE_MATERIAL_MAKER_SITE` when set,
  so `scripts/material_maker_site_verify.py` serves a listing, two
  thumbnails and two materials from a local HTTP server it starts, and
  every check runs without the real site.
- D18 A `website:<id>` node is fetched like a material, and its
  `shader_model` goes through D9; a compound is flattened through D5.

## Phases

1. **File import.** D1 - D7, D10 - D12 (units I0 - I5), then D8 (L1 - L4)
   and D9 (C1, C2). It is useful alone: local `.ptex` files and Material
   Maker's examples import.
2. **Import from the site by id.** D13 - D15, D17 without thumbnails (W1 -
   W3). Feasible with what erhe has: the HTTPS client and its threading
   precedent exist on every platform (S11).
3. **Browser window.** D16, D18, the WebP decoder (W4 - W6). Feasible; it
   adds one dependency (U5). It is worth building only after D8 and D9:
   with today's node types one site material in seven imports whole (S7),
   and a browser that mostly opens partial materials is a poor one. U4
   gates it on the survey.

The documents change at integration: `doc/editor/texture_graph.md` (a
"Material Maker import" section from D1 - D11, the type map step in
"Following Material Maker upstream", the coverage tables, "Known gaps",
"Future work"), `doc/editor/asset_fetch.md` (the shared client),
a new document `material_maker_site` under `doc/editor/` (D13 - D18, S9,
S10),
`doc/agents/mcp_server_usage.md` (the tools), `doc/testing.md` (the test
executable and the scripts), `doc/erhe/graphics.md` and `CHANGELOG.md`
(the WebP decode function), `doc/cmake_conventions.md` (libwebp).

## Execution

The orchestrator follows `doc/agents/orchestration_harness.md`; this
section states only what is specific to this plan.

### Units

One unit is one commit. Size: S under 200 changed lines, M under 600, L
above (generated descriptor and table text is not counted).

| Unit | Content | Size | Coder | Needs |
|---|---|---|---|---|
| I0 | File lists: the empty sources of I1 - I4, C1, W2 - W5 and the four `legacy_*` stem files in `src/editor/CMakeLists.txt`; `src/editor/texture_graph/test/` with `editor_texture_graph_tests` (the descriptor sources, texgen, one placeholder case); `add_subdirectory` | S | `sonnet` | - |
| I1 | D2: `--type-map` and `--type-map --check` in `mmg_convert.py`, the generated file, the lookup function, `Material_maker_type_map.*` (every row's erhe type is a registered descriptor, a built-in type or named as a library group; every port index is in range) | M | `sonnet` | I0 |
| I2 | D1, D3, D4 (`buffer`, `reroute`, the dropped nodes), D6, D7 for a graph without inline graphs; fixtures written by the coder under `src/editor/texture_graph/test/fixtures/`; `Material_maker_import.*` | L | `opus` | I1 |
| I3 | D5, and of D4 `switch`, `iterate_buffer` and `portal`; the seed sum of D3; `Material_maker_import_structure.*` | M | `opus` | I2 |
| I4 | D10, D11: the MCP tool, the undo entry, node positions, the menu item, the report window; `scripts/material_maker_import_verify.py` (groups `import`, `undo`, `roundtrip`, `render`) | M | `opus` | I3 |
| I5 | D12 | S | `sonnet` | I4 |
| L1 | D8 stem `legacy_noise`: `fbm`, `fbm2`, `fbm3`, `noise`, `wavelet_noise`, `clouds_noise` | M | `sonnet` | I1 |
| L2 | D8 stem `legacy_filters`: `multi_warp`, `slope_blur`, `directional_blur`, `emboss`, `warp_dilation`, `warp_dilation2`, `morphology2`, `occlusion`, `custom_uv`, `kaleidoscope`, `normal_blend` | M | `sonnet` | I1 |
| L3 | D8 stem `legacy_fill`: `fill`, `fill_to_uv`, `fill_to_random_color`, `fill_to_random_color2`, `fill_to_random_grey`, `fill_to_gradient`, `fill_to_size`, `fill_to_color` | M | `sonnet` | I1 |
| L4 | D8 stem `legacy_misc`: `scratches`, `sphere`, `box`, `curve`, `optional`, `sdsmoothboolean`, `sdboolean`, `sdline`, `sdversica`, `bricks2`, `bricks_uneven`, `bricks_uneven3`, `japanese_glyphs`, `roman_numerals2`, `weave`, `beehive`, `pixels`, `pixels_smooth`; the old `voronoi` and `bricks` outputs `INNER_TYPES` leaves out | L | `sonnet` | I1 |
| C1 | D9 in the graph: descriptors owned by a Graph Texture, the factory path, `descriptors` in the graph JSON (read, write, the glTF and USD graph records carry it), the model-to-descriptor function; `Embedded_descriptor.*` | L | `opus` | I2 |
| C2 | D9 in the importer, the limits, the `inline` group of the verify script | S | `sonnet` | C1, I4 |
| W1 | The HTTPS client construction (scheme and host, root certificates per platform, redirects) moves from `Asset_fetch` into `src/editor/assets/https_client.{hpp,cpp}`; `Asset_fetch` calls it | S | `sonnet` | - |
| W2 | D13 - D15, D17: `Material_maker_site` with the listing and material requests, the cache, `material_maker_site_list`, `material_maker_site_import {id or url}` and the `get_async_status` term; the stub server script, groups `listing`, `import`, `cache`, `offline`, `shutdown` | L | `opus` | W1, I4 |
| W3 | "Import from materialmaker.org..." in the texture graph window: an id or page URL field, progress, the report | S | `sonnet` | W2 |
| W4 | U5: the decoder dependency on every platform's configure, `decode_webp_rgba8()` beside the wuffs loader, a decode test over one fixture thumbnail written by the coder | M | `sonnet` | - |
| W5 | D16: the browser window, thumbnail requests and textures; the `browser` group (rows, filter, one thumbnail texture, import from the selection) | M | `opus` | W2, W4 |
| W6 | D18 | S | `sonnet` | W2, C2 |

`sonnet` units are the ones this plan specifies down to the interface;
when one stops on something the plan did not foresee, the orchestrator
hands the same brief with the coder's finding to an `opus` coder. In L1 -
L4 a node whose GLSL needs more than the edits "Porting a Material Maker
node" names is reported and left for an `opus` follow-up, not forced.

Lanes (main clone and one worker worktree; at most two coders at once):

| Step | Lane A | Lane B |
|---|---|---|
| 1 | I0, I1 | - |
| 2 | I2 | L1 |
| 3 | I3 | L2 |
| 4 | I4 | L3 |
| 5 | C1 | L4 |
| 6 | I5, C2 | W1 |
| 7 | W2 | W4 |
| 8 | W3, W5 | W6 |

The files of two units in one step do not overlap: an L unit has its stem
file, its library assets and its reference statistics; I and C units have
`material_maker_import.*`, `graph_texture*`, the factory and the MCP file;
W1 and W4 have `assets/` and `erhe_graphics`. The type map file is
regenerated by the orchestrator when an L unit is integrated, from the
`REPLACEMENTS` and `INNER_TYPES` lines the coder reports, and
`CHANGELOG.md` and the documents are written at integration.

### Scouts

| Unit | Model | Question |
|---|---|---|
| I2 | `sonnet` | The pins and parameters of `Texture_material_output_node` and of the `buffer` node, and the JSON form `Texture_descriptor_node::write_parameters()` writes per parameter kind |
| I3 | `sonnet` | How `Group_converter` builds an iteration zone and its switches (the functions and their order), and the JSON of `iterate_begin` / `iterate_end` in a saved graph |
| I4 | `haiku` | Where `create_graph_texture` (MCP) and the scene command create a Graph Texture and which operation makes it undoable; where the texture graph window's menu is drawn; the native file dialog call of `erhe::file` |
| I4 | `haiku` | How canvas positions of a graph that is not open in the window are kept until it is opened |
| C1 | `sonnet` | Every place that resolves a node type to a descriptor (`get_texture_node_descriptor` callers), and who owns a `Compose_node`'s descriptor pointer over a graph's life, a copy / paste and an undo |
| W2 | `sonnet` | How `Asset_fetch` hands completion to the scene commit queue and how shutdown joins it; where `get_async_status` collects its terms |
| W5 | `haiku` | Which editor window shows textures made from CPU pixels in ImGui (kit thumbnails, asset browser) and the calls it makes to create and release them |

### Build trees

- Coders build and run the platform's headless tree, Debug
  (`doc/agents/<platform>.md`; on macOS `build_xcode_metal_headless`); the
  worker worktree is configured with `CPM_SOURCE_CACHE` at the main
  clone's `.cpm_cache`. I0 adds every file, so each tree is configured
  once after I0 and again after W4.
- Editor-driving scripts run where `config/editor/` is the committed one
  (the worker worktree, or a detached worktree at head), with
  `ERHE_DETERMINISTIC_CLOCK=1` and `ERHE_DEFAULT_LAYOUT=1`.
- The second backend tree of the machine (on macOS `build_xcode_vulkan`,
  on Linux the OpenGL tree) is built at K2 and in the final pass, for the
  legacy descriptors' GLSL.

### Verification

| When | What runs |
|---|---|
| I0 | configure; build `editor` and `editor_texture_graph_tests`; the placeholder case |
| I1 | `editor_texture_graph_tests --gtest_filter='Material_maker_type_map.*'`; `mmg_convert.py --type-map --check` |
| I2 | `--gtest_filter='Material_maker_import.*'` |
| I3 | `--gtest_filter='Material_maker_import_structure.*'` |
| I4 | `scripts/material_maker_import_verify.py`; one `texture_graph_export_material` image of `<material-maker>`'s `rusted_metal.ptex` read by the coder and by the orchestrator |
| I5 | the survey over `<material-maker>/material_maker/examples/`; the orchestrator runs `--fetch-sample 200` once and records the table in S7's place |
| L1 - L4 | `texture_graph_node_verify.py --only-stem <stem> --sheet`, `--record`, then a run without it; the orchestrator reads the sheet; `mmg_convert.py --type-map --check` |
| C1 | `--gtest_filter='Embedded_descriptor.*'`; `material_maker_import_verify.py --only-roundtrip` |
| C2 | `material_maker_import_verify.py --only-inline` |
| W1 | build; `asset_fetch {source: khronos_sponza}` in a scratch working directory until its status is completed (52.7 MB, the smallest source) |
| W2, W3, W6 | `scripts/material_maker_site_verify.py --only-<group>` against the stub server |
| W4 | the decode test |
| W5 | `material_maker_site_verify.py --only-browser`; one `capture_screenshot` of the window read by the orchestrator; one manual import from the real site by the orchestrator |
| Final pass of phase 1 (after C2) | `editor_texture_graph_tests`, `erhe_texgen_tests`, `texture_graph_node_verify.py` over all nodes and `texture_graph_smoke_test.py` on both backend trees, `material_maker_import_verify.py`, the survey over the examples and the stored sample, `mcp_server_tests`, `ctest`, `mmg_convert.py --type-map --check`, `scripts/check_doc_links.py` |
| Final pass of phases 2 and 3 (after W6) | `material_maker_site_verify.py`, `material_maker_import_verify.py`, the Android build (`assembleQuestRelease`, build only), `ctest`, `scripts/check_doc_links.py` |

Every brief states that the coder runs the checks of its row and nothing
else (`AGENTS.md` "When to run the slow test suites"). No test or script
of `ctest` reaches the network.

### Review

The orchestrator (Opus) reviews every unit's diff by the gates of the
harness document and re-runs the unit's riskiest check. A Fable reviewer
(a fresh `general-purpose` agent, `model: fable`, medium effort) runs at
three checkpoints only:

| Checkpoint | After | Given | Asked |
|---|---|---|---|
| K1 importer | I1 - I5 integrated | `git diff <I0 parent>..<head> -- src/editor scripts` without the generated table; S1 - S5, D1 - D7, D10 - D12; the survey output | Does the importer equal `Group_converter` where both apply (port maps, value conversion, seeds, switch, zones)? Flattening against nested groups, unlinked group inputs and name collisions; every path that drops a node is in the report; malformed input (missing keys, wrong types, cycles, dangling connections) cannot crash or hang; the undo entry; the type map generator against a hand check of five rows |
| K2 nodes, before the final pass of phase 1 | L1 - L4, C1, C2 integrated | `git diff <K1 head>..<head> --stat` and the files it picks; D8, D9; the sheets' text reports; the survey before and after | Name collisions and `_legacy` naming against saved graphs; hidden types stay out of the palette; the embedded descriptor's ownership over copy, paste, undo, save and scene close; a hostile `shader_model` (sizes, names used as identifiers, includes) against D9's limits; whether the survey's remaining left-out types match S7 |
| K3 site, before the final pass of phases 2 and 3 | W1 - W6 integrated | `git diff <W1 parent>..<head> -- src cmake CMakeLists.txt scripts`; S9 - S11, D13 - D18 | Every member the worker thread reads or writes and its guard; shutdown and window close with a request in flight; nothing requested without a user action, nothing per frame; cache paths built from an id only; redirects and response sizes bounded; the license and author shown before import and kept with the graph; texture lifetime against frames in flight; the Android path as far as the source shows |

A Fable review returns at most 40 lines: findings with `file:line`, each
marked blocking, should fix or note, and one verdict line. The orchestrator
turns blocking findings into fix units for the coder that owns the code and
does not forward the review text.

### Briefs

A brief follows "Brief contents" of the harness document. It copies the
unit's row, the D sections the row names and the S facts they cite. For a
`sonnet` unit it also names the exemplar: `src/editor/level/test/` (I0),
`run_group()` and `--diff` in `mmg_convert.py` (I1),
`texture_graph_node_verify.py`'s editor launch (I5),
`doc/editor/texture_graph.md` "Porting a Material Maker node" and
`texture_nodes_groups_noise.cpp` (L1 - L4), the miniz dependency block of
the root `CMakeLists.txt` (W4).

### State

After each commit the orchestrator removes the done unit's row from
"Units" and "Lanes" and keeps this plan's status line current.

## Later

- Group structure kept on import (the alternative of U1).
- A library group's own seed, which flattening does not need.
- `text`, `image` (the file a `.ptex` names is on the author's disk),
  Easy SDF, a switch of more than 4 choices, ports that grow beyond
  arity 1 (`doc/editor/texture_graph.md` "Future work").
- The 3D families, through the geometry graph's SDF nodes
  (`doc/plans/geometry_graph/sdf3d.md`).
- The site's node, brush and environment assets in the browser.
- The browser on Android and on the headset.
- Export of a Graph Texture as `.ptex`.
