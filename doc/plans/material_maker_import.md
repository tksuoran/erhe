# Material Maker material import

Status: proposed

Written 2026-12-06, revised the same day after the user's rulings. Nothing
is built. U7 and U8 of "Open decisions" wait for the user; they block units
B3 and B4 only.

This plan extends `doc/editor/texture_graph.md` ("Library groups",
"Following Material Maker upstream", "Known gaps"),
`doc/editor/geometry_nodes.md` ("SDF") and `doc/erhe/sdf.md` ("GLSL
emitter"). It imports a Material Maker graph file (`.ptex`) from disk into
a Graph Texture, with the file's 3D SDF nodes in a Graph Mesh that the
Graph Texture renders through a bridge between the two graphs.
`<material-maker>` is the Material Maker checkout of
`doc/editor/texture_graph.md` "Following Material Maker upstream", at the
pinned commit.

## Rulings

User, 2026-12-06: "Adapt the plan, first implement common missing nodes.
U2: map to new. U4: defer site for now. U5: we render thumbnails ourselves.
U6: erhe geometry graph supports 3d sdf - adapt plan to add necessary
bridging to connect texture and geometry graphs. You decide other
decisions."

- R1 Order: the missing nodes and the maps of the older node versions come
  first (units N1, N2, M1, M2), before the importer.
- R2 (U2) An older node version maps onto the newer erhe node through the
  type map (D2, D8). No old `.mmg` version is ported.
- R3 (U4) The site work (import by id or URL, the browser window) is
  deferred ("Later").
- R4 (U5) erhe renders the thumbnails of site materials from their graphs;
  no WebP decoder is added ("Later").
- R5 (U6) The 3D SDF nodes of a `.ptex` are imported into the geometry
  graph, and a bridge connects the two graphs (D13 - D19).
- R6 (U1, orchestrator) Inline subgraphs are flattened into the imported
  graph (D5).
- R7 (U3, orchestrator) Inline shader nodes are imported as descriptors
  owned by the graph, with the limits of D9.

## Open decisions

Raised by the bridge; each needs the user's ruling before the unit it
names starts.

- U7 Orientation of `sdf_render` (B3). Material Maker's `raymarching` maps
  texture uv to the function's xy with v growing along +y (S12), so a
  shape that is Y up in the geometry graph appears upside down in the
  texture compared with the viewport. An imported graph needs Material
  Maker's mapping to look the same. Recommended: `sdf_render` keeps
  Material Maker's mapping and has a `flip_v` parameter, off for an import
  and on for a node the user adds from the palette. Alternative: one fixed
  mapping.
- U8 Color indices (B4). `sdf3d_color` in Material Maker takes a float in
  [0, 1] and any number of distinct values; erhe's `sdf3d_color` has the
  ids 0 - 7 (`doc/erhe/sdf.md`). Recommended: the importer numbers the
  distinct values 0 - 7 and `sdf_render` returns the Material Maker value
  of the id from an 8-entry table (D17); a ninth distinct value shares
  the nearest one's id and is reported. Alternative: raise the id count of
  `erhe::sdf` first.

## Source facts

Read from `<material-maker>` at 842d7e17, the erhe tree at ac0b094ac and the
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
  shared on the site. `fix_data()` turns an inline graph labelled `HBAO`
  into `hbao`.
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
  (median 36 such nodes, largest 1956):

  | A material imports with no node left out | Materials | Share |
  |---|---|---|
  | today's node types (D2 - D6) | 28 | 14.0 % |
  | and the missing nodes (N1, N2) | 30 | 15.0 % |
  | and the version maps (M1, M2) | 119 | 59.5 % |
  | and inline shader nodes (C1, C2) | 162 | 81.0 % |
  | and the SDF bridge (B1 - B4) | 171 | 85.5 % |
  | and `website:` nodes ("Later") | 177 | 88.5 % |

  With only the version maps whose GLSL equals the newer node's (S8) the
  third row is 32 materials. What the last row leaves out (materials):
  `text` 8, `image` 6, inline shaders with 3D types 5, a revolution or
  extrusion profile outside D18 5, `tex3d_*` 3, the raymarching material
  3, Easy SDF 2, a switch of over 4 choices 1. Of the sample's nodes
  83.5 % have an erhe type today. The measure counts types; enum values,
  parameter ranges and compile results are what the survey of I5 adds. Of
  the 43 graphs of `<material-maker>/material_maker/examples/` 25 import
  whole with today's types.
- S8 Older versions in the sample and the erhe node each maps onto
  (materials of 200 that hold one):

  | Fidelity | Old type -> erhe type (materials) |
  |---|---|
  | Same GLSL; the fill travels as `rgba` in the old node and as `fill` in the new | `fill_to_uv` -> `fill_to_uv2` (7), `fill_to_random_grey` (5), `fill_to_gradient` (5), `fill_to_size` (2), `fill_to_color` (1), `bricks2` -> `bricks` (3) |
  | Same inner graph; the new one adds a "32 Bits" parameter | `multi_warp` -> `multi_warp2` (43), `slope_blur` -> `slope_blur2` (23), `directional_blur` -> `directional_blur2` (6), `emboss` -> `emboss2` (5), `warp_dilation2` -> `warp_dilation3` (4), `morphology2` -> `morphology3` (3) |
  | Same parameters, other noise functions | `fbm2` (67), `fbm3` (55), `fbm` (30) -> `fbm` (`fbm4.mmg`: `lacunarity` 2, the `noise` enum by label; `fbm2` uses one seed for every octave, `fbm` has no offset input); `clouds_noise` -> `clouds_noise2` (14, its inner `fbm2`); `noise` (2), `wavelet_noise` (4) |
  | Other GLSL, same ports and parameters | `scratches` (14), `fill_to_random_color2` (9), `kaleidoscope` (4), `japanese_glyphs` (2) |
  | Other ports or parameters | `custom_uv` -> `custom_uv2` (28, new `mode`), `fill` -> `fill2` (12), `occlusion` -> `occlusion2` (7, another algorithm), old `voronoi` outputs (7), `sdsmoothboolean` (6) and `sdboolean` (3) -> the `_v` nodes, `fill_to_random_color` (4), `normal_blend` -> `normal_blend2` (3), old `bricks` outputs (3), `warp_dilation` (2), `roman_numerals2`, `weave`, `sdline`, `bricks_uneven`, `bricks_uneven3`, `beehive` (1 each) |

  Types with no newer erhe node: `sphere` (23), `curve` (6), `optional`
  (4), the workflow family `mwf_output` (5), `mwf_create_map` (3),
  `mwf_mix` (3), `mwf_map` (2), `mwf_mix_maps` (1), and `box`,
  `sdversica`, `pixels`, `pixels_smooth` (1 each). All have 2D pin types;
  `mwf_output` is a compound of `blend`, `brightness_contrast`,
  `colorize`, `decompose`, `normal_map` and `occlusion`.
- S9 Material nodes of the sample: `material` 133, `material_tesselated`
  42, `material_unlit` 14, `material_dynamic` 9, `material_raymarching` 2.
  `material`, `material_tesselated` and `material_dynamic` have the inputs
  albedo, metallic, roughness, emission, normal, ao, depth, opacity (and
  sss except `material_dynamic`); `material_unlit` has one `rgba` input;
  `material_raymarching` takes 3D types.
- S10 Material Maker's own nodes and examples are MIT
  (`res/editor/texture_graph/library/LICENSE.md`).
- S11 3D nodes in the sample. 20 materials (10 %) hold one; 16 of them
  feed `sdf3d` nodes into `raymarching`. The types, by materials:
  `raymarching` 16, `sdf3d_translate` 11, `sdf3d_rotate` 8,
  `sdf3d_boolean` 7, `sdf3d_sphere` 6, `sdf3d_box` 6,
  `sdf3d_smoothboolean` 5, `sdf3d_scale` 5, `sdf3d_rounded` 4,
  `sdf3d_capsule2` 4, `sdf3d_cylinder` 4, `sdf3d_repeat` 3, `sdf3d_color`
  3. Every `sdf3d_*` type of the sample is in erhe's descriptor table
  (`doc/plans/geometry_graph/sdf3d.md` D7) except `sdf3d_capsule2` and
  `sdf3d_color_v`. With the bridge and rows for those two, the 3D nodes of
  10 of the 20 materials import, and 9 of them import whole. The other
  10: inline shaders with 3D types 5, a profile outside D18 5 (`sdpolygon`,
  `sdrhombus`, `sdannularshape`, `sd_mask_to_sdf`, a group input),
  `tex3d_*` 3, the raymarching material 3.
- S12 `raymarching.mmg` ("Render") has one `sdf3dc` input (distance and
  color index) and the outputs height (`f`), normal (`rgb`) and color
  index (`f`). It marches from `vec3(uv - 0.5, 1.0)` along -z for at most
  100 steps and stops at depth 1; the normal is a three-sample difference.
  Its result is an expression of uv, which downstream nodes sample at
  their own coordinates.
- S13 The geometry graph's SDF function is an immutable tree
  (`std::shared_ptr<const erhe::sdf::Sdf_function>`) built by the function
  nodes, which exist in every build configuration.
  `Sdf_glsl_emitter::emit(root)` gives the GLSL: the library functions
  under Material Maker's names, `sdf_node_<n>`, `sdf_map`, and the values
  in the uniform block `sdf_parameters` (`vec4 slots[256]`); a float, vec3
  or int edit changes only the slots, never the source. A grid function
  adds the `sdf_buffer` block. The `sdf_raymarch` sink publishes its
  source to the Graph Mesh when an evaluation run finishes
  (`Graph_mesh::set_sdf_raymarch_source()`, `get_sdf_raymarch_revision()`).
  erhe's functions keep Material Maker's parameter values and fit the unit
  cube; the deviations are the table of `doc/plans/geometry_graph/sdf3d.md`
  D4 (operand order of the booleans, the profile plane without the 0.5
  offset, the integer hash, no `variations`, ids 0 - 7).
- S14 The texture graph's `image` node holds a content library item by
  name under `doc/editor/coding_rules.md` "Scene-hosted references in
  editor parts", and looks its texture up once per frame while it is drawn
  and unresolved, because the library announces no additions
  (`doc/editor/texture_graph.md` "Image node").

## Decisions

### Importer

- D1 The importer is a function from JSON to JSON with no editor state:
  `import_material_maker_graph(ptex, options)` returns the texture graph
  JSON (S4), the geometry graph JSON when the file has 3D SDF nodes (D17),
  and a `Material_maker_import_report`
  (`src/editor/texture_graph/material_maker_import.{hpp,cpp}`). It is a
  C++ port of `Group_converter` (S5) for a top-level graph. The editor
  command reads the file, calls it, loads the results into a new Graph
  Texture (and Graph Mesh) and sets the node positions from
  `node_position`. The function depends on nlohmann/json, `erhe_texgen`,
  the `erhe::sdf` descriptor table and the texture descriptor tables, so
  `editor_texture_graph_tests` compiles it with those sources (S6) and
  tests it without an editor.
- D2 The type map is generated. `mmg_convert.py --type-map --out
  src/editor/texture_graph/material_maker_type_map.cpp` writes, from its
  own tables and `<material-maker>`, one row per Material Maker type the
  importer accepts: the erhe type, the graph it belongs to (texture or
  geometry), the input and output port maps, the parameter renames, value
  maps and added values, an inserted node (`Inserted_output`), per enum
  parameter the index remap where erhe's value list differs from the
  `.mmg`'s, and the fidelity of D8. `--type-map --check` reports a
  committed file that differs from what the tables give; it joins the
  steps of "Following Material Maker upstream". The Python tables stay the
  one place a mapping is written.
- D3 Parameters convert by the erhe parameter's kind as `convert_value()`
  does; a value outside the erhe range is clamped with a report note; an
  enum index without a remap target keeps the erhe default with a note. A
  node whose descriptor uses its seed gets `seed_int / 2^32`, `seed`, or
  the position rule, plus the seeds of its enclosing graphs unless
  `seed_locked` (S3).
- D4 Engine nodes: `buffer` and `iterate_buffer` as in S5; `switch` as one
  erhe switch per output; `reroute` is erhe's `reroute`; a `portal` pair is
  replaced by links; `comment`, `comment_line`, `debug`, `export`,
  `autoexport` and `remote` are dropped without a note (S3).
- D5 An inline graph is flattened (R6): its inner nodes join the imported
  graph, links through `gen_inputs` and `gen_outputs` become direct links,
  and an unlinked group input leaves the inner input unlinked. Names are
  made unique by prefixing the path of group names.
- D6 The material node maps to `material_output`: `material`,
  `material_tesselated` and `material_dynamic` channel by channel, with
  `sss` reported as left out; `material_unlit` links its color to the base
  color and reports it; `material_raymarching` is left out. A graph
  without a material node imports its nodes with no material output and
  reports it. I2's scout lists the pins and parameters of
  `Texture_material_output_node`, and the brief maps the Material Maker
  parameters (`albedo_color`, the factors, `size`) onto them.
- D7 The import is partial by design. A node the importer cannot map is
  left out; each input it fed stays unlinked and uses its default
  expression. The report lists, per left-out node: its name, its Material
  Maker type, the reason (`unported`, `3d`, `engine`, `website`,
  `inline_shader`, `switch_arity`, `profile`), and the nodes that lost an
  input. It also lists the approximate nodes of D8, the notes of D3 and
  D6, and the counts of nodes and links imported. The report is returned
  by the MCP tool, logged with editor logging, and shown in a window after
  a UI import.
- D8 Version maps (R2). An older version is a type map row onto the newer
  erhe node (S8), written in `mmg_convert.py` as an `Inner_map` with two
  added fields: the values of the newer node's added parameters that
  reproduce the old node (`lacunarity` 2, "32 Bits" off, `mode` of
  `custom_uv2`), and `fidelity`. `exact`: the GLSL of the two `.mmg`
  files is the same text after the map. `approximate`: it differs; the row
  states the difference in one line (S8's third to fifth rows), and the
  report lists each such node with that line, so the user knows which
  nodes to compare against Material Maker. An old output the newer node
  lacks is reached through an inserted node where one computes it (the
  old `bricks` random color); otherwise that link is left out with the
  reason `old_output`. An old `rgba` fill links to the newer `fill` pin.
  The unit that writes a row decides its fidelity by diffing the two
  `.mmg` files, never by the version number.
- D9 Inline shader nodes (R7) become embedded descriptors: a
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
  (`name`, `author`, `license`, `url`), filled from the import options
  when they are given. The texture graph window shows it for the open
  graph, and `texture_graph_export_material` writes it into a text file
  beside the exported images when it is not empty.
- D11 Entry points: `texture_graph_import_material_maker {path, scene,
  name}` over MCP, and "Import Material Maker Graph..." in the texture
  graph window's menu, which opens the native file dialog and queues the
  import out of the ImGui iteration (`doc/editor/coding_rules.md`
  "ImGui-time work"). The import is one undo entry that adds the Graph
  Texture, and the Graph Mesh of D17 when there is one, to the scene's
  content library.
- D12 `scripts/material_maker_survey.py --dir <directory>` imports every
  `.ptex` of a directory into a headless editor, waits for
  `get_async_status` idle, and prints per file: complete, partial or
  refused, the left-out types, the approximate types, the failed programs;
  then the totals in the form of S7. `--fetch-sample <n> --seed <s>` first
  downloads a seeded sample from the site into
  `logs/material_maker_survey/` (`GET /api/getMaterials`, then
  `/api/getMaterial?id=<id>` per material, one connection). Sampled site
  files stay in `logs/`; the repository holds only fixtures written for
  the tests and, by path, `<material-maker>`'s examples.

### Missing nodes

- D20 The nodes of S8's last paragraph are ported as ordinary palette
  nodes with `mmg_convert.py` ("Porting a Material Maker node"): `sphere`,
  `box`, `optional`, `sdversica`, `pixels`, `pixels_smooth`, and
  `curve.mmg` under the erhe name `bezier_curve`; the workflow nodes
  `mwf_create_map`, `mwf_map`, `mwf_mix`, `mwf_mix_smooth` and
  `mwf_mix_maps` as descriptors (generic ports at arity 1) and
  `mwf_output` as a library group, in a palette category "Workflow".
  `mwf_triplanar` needs a mesh and stays out. The workflow family is in
  because its pins are `f` and `rgb` and its compound uses nodes erhe has;
  it needs no 3D type.

### SDF bridge

- D13 What crosses the graph boundary is the function, not an image: the
  immutable `Sdf_function` tree a geometry graph publishes (S13). The
  texture graph emits its GLSL into the texture program of every node that
  renders it. Reasons: the render's outputs are expressions of uv that
  downstream nodes sample at their own coordinates (S12), the result has
  no resolution of its own, and a float edit in the geometry graph changes
  uniform values only. A function whose emitted program is `unsupported`,
  over the slot capacity or reads `sdf_buffer` (a grid function) puts the
  rendering node in the failed state with the reason.
- D14 Geometry graph side: the sink node `sdf_function_output`
  (`nodes/sdf_function_output_node.{hpp,cpp}`, palette category "SDF
  Function", built in every configuration) has one 3D `sdf_function` input
  and a `name` parameter. When an evaluation run finishes, at the point
  where `sdf_raymarch` publishes, it publishes `{name, function}` to its
  Graph Mesh (`Graph_mesh::set_sdf_function_output()`), and the Graph Mesh
  sends `Graph_mesh_sdf_function_message {graph mesh, name}` on
  `App_message_bus` when the published tree is another object than
  before. A Graph Mesh that has such a node evaluates when it is loaded
  and when it is edited, with or without a scene node that uses it; B2's
  scout reports what triggers an evaluation today and the unit closes the
  gap if there is one.
- D15 Texture graph side: `sdf_render` (`Texture_sdf_render_node`, a
  built-in node like `image`, palette category "SDF") has no input, the
  parameters `graph_mesh` (the name of a Graph Mesh of the hosting scene's
  content library) and `output` (the name of D14), the outputs of
  `raymarching.mmg` (height, normal, color index) and the parameters of
  U7 and U8. Its GLSL is the emitted function plus the march and normal
  functions of `raymarching.mmg` with `sdf_map` in the place of `$sdf`. It
  holds the Graph Mesh under the scene-hosted reference rules, as `image`
  holds its texture, and it subscribes to the message of D14 and to
  `items_removed`: a message for its Graph Mesh and name makes it take the
  new tree and mark itself dirty, and a Graph Mesh that arrives after the
  node resolves through the same message, so nothing is looked up per
  frame (S14 is the trap this replaces). A Graph Texture that renders a
  Graph Mesh is refused as an input of that Graph Mesh's graph; B3's scout
  lists the ways a geometry graph reads a texture today.
- D16 Emission into a texture program. `Sdf_glsl_emitter::emit()` takes
  options: a suffix for `sdf_node_<n>` and `sdf_map`, and the name of the
  `vec4` array that holds the slots, so two functions live in one program
  and the slots are uniforms of the texture program's own parameter data
  (`erhe::texgen` gets a `vec4` array uniform for a built-in node). The
  library functions go into the composition as globals, one per function,
  de-duplicated by text as the texgen globals are. A function name that
  `erhe::sdf` and the texture graph (the common library, the include
  chunks, every descriptor's `global`) define with different text is
  renamed on the `erhe::sdf` side with the prefix `sdf3d_`;
  `Sdf_texgen_names.no_collisions` composes every `erhe::sdf` descriptor's
  source against them and fails on a new one. A slot edit reaches the
  program as a uniform update without a compile (D13).
- D17 The importer puts every node with an `sdf3d` or `sdf3dc` pin into
  one geometry graph (flattened as D5), mapped by the type map's geometry
  rows onto the `erhe::sdf` descriptors with the deviations of S13:
  operand order, the profile offset, `sdf3d_capsule2` onto
  `sdf3d_capsule` and the hash of `sdf3d_fbm` as `approximate` rows (D8),
  `sdf3d_color_v` as a chain of `sdf3d_color`. Each `raymarching` node
  becomes an `sdf_function_output` named after it in the geometry graph
  and an `sdf_render` in the texture graph. The distinct color index
  values get the ids of U8. The Graph Mesh is named `<name> SDF` and is
  not placed in the scene.
- D18 A revolution or extrusion profile is imported when it is `sdcircle`,
  `sdbox` or `sdngon`, as erhe's `sdf2d_circle`, `sdf2d_box` and
  `sdf2d_ngon` in the geometry graph (a node that also feeds 2D texture
  nodes exists in both graphs); another profile leaves the revolution or
  extrusion out with the reason `profile`.
- D19 Left out, with the reason `3d`: inline shaders with a 3D pin type,
  the `tex3d_*` family with `tex3d_apply`, `material_raymarching`,
  `raymarching_preview`, `variations_sdf3dc`. `text`, `image` and Easy
  SDF stay left out with the reason `engine`: none of them reaches the
  bridge (`text` needs a font rasterizer, `image` names a file on the
  author's disk, Easy SDF is an embedded 2D shape editor), and together
  they block 8 % of the sample.

## Phases

1. **Missing nodes and version maps.** D20, then D2 with D8 (I0, N1, N2,
   I1, M1, M2). The nodes are useful in the palette before any importer
   exists.
2. **File import.** D1, D3 - D7, D10 - D12 (I2 - I5).
3. **Inline shader nodes.** D9 (C1, C2).
4. **SDF bridge.** D14 - D16 (B1 - B3), which also serves graphs authored
   in erhe, then D17 - D19 in the importer (B4).

The documents change at integration: `doc/editor/texture_graph.md` (the
coverage tables and "Known gaps" for D20; a "Material Maker import" section
from D1 - D12; the type map step in "Following Material Maker upstream"; an
"SDF render node" section from D13, D15, D16; "Future work"),
`doc/editor/geometry_nodes.md` "SDF" (D14), `doc/erhe/sdf.md` "GLSL
emitter" and `doc/erhe/texgen.md` (D16), `doc/plans/geometry_graph/sdf3d.md`
"Later" (its texture graph item points to D13),
`doc/agents/mcp_server_usage.md` (the tool), `doc/testing.md` (the test
executable and the scripts), `CHANGELOG.md` (D16).

## Execution

The orchestrator follows `doc/agents/orchestration_harness.md`; this
section states only what is specific to this plan.

### Units

One unit is one commit. Size: S under 200 changed lines, M under 600, L
above (generated descriptor and table text is not counted).

| Unit | Content | Size | Coder | Needs |
|---|---|---|---|---|
| I0 | File lists: the empty sources of I1 - I4, C1, B2, B3 and the stem files `texture_nodes_shapes_3d.cpp` and `texture_nodes_workflow.cpp` in `src/editor/CMakeLists.txt`; `src/editor/texture_graph/test/` with `editor_texture_graph_tests` (the descriptor sources, texgen, `erhe::sdf`, one placeholder case); `add_subdirectory` | S | `sonnet` | - |
| N1 | D20: `sphere`, `box`, `optional`, `bezier_curve`, `sdversica`, `pixels`, `pixels_smooth`; reference statistics | M | `sonnet` | I0 |
| N2 | D20: the five `mwf_*` descriptors and the `mwf_output` library group; reference statistics | M | `sonnet` | I0 |
| I1 | D2: `--type-map` and `--type-map --check` in `mmg_convert.py` with the rows `REPLACEMENTS` and `INNER_TYPES` give today, the `fidelity` and added-value fields of D8, the generated file, the lookup function, `Material_maker_type_map.*` (every row's erhe type is a registered descriptor, a built-in type or named as a library group; every port index is in range) | M | `sonnet` | I0 |
| M1 | D8 rows for the types that block the most materials: `fbm2`, `fbm3`, `fbm`, `multi_warp`, `custom_uv`, `slope_blur`, `scratches`, `clouds_noise`, `fill` and the six old `fill_to_*` nodes, `fill_to_random_color2`; each row's fidelity from the `.mmg` diff | M | `opus` | I1 |
| M2 | D8 rows for the rest of S8, following M1's rows: `occlusion`, the old `voronoi` and `bricks` outputs, `sdsmoothboolean`, `sdboolean`, `directional_blur`, `emboss`, `warp_dilation`, `warp_dilation2`, `kaleidoscope`, `wavelet_noise`, `morphology2`, `normal_blend`, `bricks2`, `noise`, `japanese_glyphs`, `roman_numerals2`, `weave`, `sdline`, `bricks_uneven`, `bricks_uneven3`, `beehive` | M | `sonnet` | M1 |
| I2 | D1, D3, D4 (`buffer`, `reroute`, the dropped nodes), D6, D7, the row fields of D8 applied, for a graph without inline graphs; fixtures written by the coder under `src/editor/texture_graph/test/fixtures/`; `Material_maker_import.*` | L | `opus` | I1 |
| I3 | D5, and of D4 `switch`, `iterate_buffer` and `portal`; the seed sum of D3; `Material_maker_import_structure.*` | M | `opus` | I2 |
| I4 | D10, D11: the MCP tool, the undo entry, node positions, the menu item, the report window; `scripts/material_maker_import_verify.py` (groups `import`, `undo`, `roundtrip`, `render`) | M | `opus` | I3 |
| I5 | D12 | S | `sonnet` | I4 |
| C1 | D9 in the graph: descriptors owned by a Graph Texture, the factory path, `descriptors` in the graph JSON (read, write, the glTF and USD graph records carry it), the model-to-descriptor function; `Embedded_descriptor.*` | L | `opus` | I2 |
| C2 | D9 in the importer, the limits, the `inline` group of the verify script | S | `sonnet` | C1, I4 |
| B1 | D16: the emitter options, the texgen `vec4` array uniform, the renames, `Sdf_texgen_names.no_collisions`, `Sdf_glsl_emit.options_*` | M | `opus` | I0 |
| B2 | D14: the sink node, the publication, the message, the evaluation trigger; the `output` group of `scripts/sdf_function_verify.py` | M | `opus` | - |
| B3 | D15 and its use of D16: the node, the reference, the subscription, the uniforms, U7; the `sdf_render` section of `scripts/texture_graph_smoke_test.py` (the height of a sphere against its analytic value, a float edit in the geometry graph changing the image with no new program, a topology edit, removal and undo of the Graph Mesh, scene close) | L | `opus` | B1, B2 |
| B4 | D17 - D19 with U8: the geometry rows of the type map, the second graph in the importer and in the undo entry, `Material_maker_import_sdf.*`, the `sdf` group of the verify script | L | `opus` | B3, I4 |

`sonnet` units are the ones this plan specifies down to the interface;
when one stops on something the plan did not foresee, the orchestrator
hands the same brief with the coder's finding to an `opus` coder. In N1 and
N2 a node whose GLSL needs more than the edits "Porting a Material Maker
node" names (`pixels` and `pixels_smooth` are the likely ones) is reported
and left out of the commit.

Lanes (main clone and one worker worktree; at most two coders at once):

| Step | Lane A | Lane B |
|---|---|---|
| 1 | I0 | - |
| 2 | I1 | N1 |
| 3 | M1 | N2 |
| 4 | I2 | M2 |
| 5 | I3 | B1 |
| 6 | I4 | B2 |
| 7 | C1 | I5 |
| 8 | C2 | B3 |
| 9 | B4 | - |

The files of two units in one step do not overlap: N1 and N2 have their
stem files, library assets and reference statistics; I1, M1 and M2 have
`mmg_convert.py` and the generated table; I and C units have
`material_maker_import.*`, `graph_texture*`, the factory and the MCP file;
B1 has `src/erhe/sdf/` and `src/erhe/texgen/`; B2 has
`src/editor/geometry_graph/`; B3 has `texture_sdf_render_node.*` and
`texture_renderer.*` (C2 leaves both alone). `CHANGELOG.md` and the
documents are written by the orchestrator at integration.

### Scouts

| Unit | Model | Question |
|---|---|---|
| M1 | `haiku` | Whether a link from an `rgba` output to a `fill` input is accepted, and which node converts one to the other (`doc/editor/texture_graph.md` "Pin types and conversions", the pin compatibility function) |
| I2 | `sonnet` | The pins and parameters of `Texture_material_output_node` and of the `buffer` node, and the JSON form `Texture_descriptor_node::write_parameters()` writes per parameter kind |
| I3 | `sonnet` | How `Group_converter` builds an iteration zone and its switches (the functions and their order), and the JSON of `iterate_begin` / `iterate_end` in a saved graph |
| I4 | `haiku` | Where `create_graph_texture` (MCP) and the scene command create a Graph Texture and which operation makes it undoable; where the texture graph window's menu is drawn; the native file dialog call of `erhe::file`; how canvas positions of a graph that is not open are kept until it is opened |
| C1 | `sonnet` | Every place that resolves a node type to a descriptor (`get_texture_node_descriptor` callers), and who owns a `Compose_node`'s descriptor pointer over a graph's life, a copy / paste and an undo |
| B1 | `sonnet` | How a texture program's parameter data is laid out and updated (the `params` block: who declares it, how a float uniform gets its offset, what an edit writes), and where `Sdf_glsl_emitter` writes `sdf_node_`, `sdf_map` and the slot expressions |
| B2 | `sonnet` | What starts an evaluation run of a Graph Mesh's graph (load, edit, a scene node using it, the window being open), and the code path from `Sdf_raymarch_node::take_evaluated()` to `Graph_mesh::set_sdf_raymarch_source()` |
| B3 | `haiku` | Every way a geometry graph node reads a texture or a Graph Texture today; how `Texture_image_node` subscribes to `items_removed` and resolves its name |
| B4 | `sonnet` | The JSON a geometry graph asset is read from (node types, parameters, links) and the function that creates a Graph Mesh from it; the parameter names of the `erhe::sdf` descriptors against the `sdf3d_*.mmg` parameter names, listing every difference |

### Build trees

- Coders build and run the platform's headless tree, Debug
  (`doc/agents/<platform>.md`; on macOS `build_xcode_metal_headless`); the
  worker worktree is configured with `CPM_SOURCE_CACHE` at the main
  clone's `.cpm_cache`. I0 adds every file, so each tree is configured
  once after I0.
- Editor-driving scripts run where `config/editor/` is the committed one
  (the worker worktree, or a detached worktree at head), with
  `ERHE_DETERMINISTIC_CLOCK=1` and `ERHE_DEFAULT_LAYOUT=1`.
- The second backend tree of the machine (on macOS `build_xcode_vulkan`,
  on Linux the OpenGL tree) is built at K1 for the new descriptors' GLSL,
  at K2 for the bridge, and in the final pass. `B1` and `B3` are also
  built in the `none` tree at K2, since the bridge runs without OpenVDB.

### Verification

| When | What runs |
|---|---|
| I0 | configure; build `editor` and `editor_texture_graph_tests`; the placeholder case |
| N1, N2 | `texture_graph_node_verify.py --only-stem <stem> --sheet`, `--record`, then a run without it; the orchestrator reads the sheet |
| I1, M1, M2 | `editor_texture_graph_tests --gtest_filter='Material_maker_type_map.*'`; `mmg_convert.py --type-map --check`; M1 and M2 report each row's fidelity with the diff line it rests on |
| I2 | `--gtest_filter='Material_maker_import.*'` |
| I3 | `--gtest_filter='Material_maker_import_structure.*'` |
| I4 | `scripts/material_maker_import_verify.py`; one `texture_graph_export_material` image of `<material-maker>`'s `rusted_metal.ptex` read by the coder and by the orchestrator |
| I5 | the survey over `<material-maker>/material_maker/examples/`; the orchestrator runs `--fetch-sample 200` once and records the table in S7's place |
| C1 | `--gtest_filter='Embedded_descriptor.*'`; `material_maker_import_verify.py --only-roundtrip` |
| C2 | `material_maker_import_verify.py --only-inline` |
| B1 | `erhe_sdf_tests --gtest_filter='Sdf_glsl_emit.*'`; `editor_texture_graph_tests --gtest_filter='Sdf_texgen_names.*'`; `erhe_texgen_tests` cases the unit adds; `erhe_graphics_gpu_tests --gtest_filter='*Sdf_glsl.*/sdf3d_sphere'` (the default options leave the source unchanged) |
| B2 | `scripts/sdf_function_verify.py --only-output` |
| B3 | `scripts/texture_graph_smoke_test.py --only sdf_render`; one export image of the sphere's normal output read by the coder and by the orchestrator |
| B4 | `--gtest_filter='Material_maker_import_sdf.*'`; `material_maker_import_verify.py --only-sdf`; the survey over the stored sample, compared with S11 |
| Final pass (after B4) | `editor_texture_graph_tests`, `erhe_texgen_tests`, `erhe_sdf_tests`, `texture_graph_node_verify.py` over all nodes and `texture_graph_smoke_test.py` on both backend trees, `sdf_function_verify.py`, `material_maker_import_verify.py`, the survey over the examples and the stored sample, `mcp_server_tests`, `ctest`, `mmg_convert.py --type-map --check`, the `none` build, `scripts/check_doc_links.py` |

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
| K1 nodes, maps, importer | N1, N2, I1 - I5, M1, M2 integrated | `git diff <I0 parent>..<head> -- src/editor scripts` without the generated table and descriptor text; S1 - S8, D1 - D8, D10 - D12, D20; the survey output | Does the importer equal `Group_converter` where both apply (port maps, value conversion, seeds, switch, zones)? Five version map rows checked by hand against the two `.mmg` files, their fidelity included; every path that drops or approximates a node is in the report; flattening against nested groups, unlinked group inputs and name collisions; malformed input (missing keys, wrong types, cycles, dangling connections) cannot crash or hang; the undo entry |
| K2 embedded descriptors and the bridge | C1, C2, B1 - B3 integrated | `git diff <K1 head>..<head> -- src scripts`; S12 - S14, D9, D13 - D16; U7's ruling | The embedded descriptor's ownership over copy, paste, undo, save and scene close; a hostile `shader_model` against D9's limits. The bridge: which thread publishes and which reads the tree; the subscription against node removal, undo, Graph Mesh removal and scene close; nothing looked up or re-emitted per frame; a slot edit without a compile; two functions in one program; name collisions; the cycle refusal; the failed states of D13; the `none` build |
| K3 SDF import, before the final pass | B4 integrated | `git diff <K2 head>..<head>`, and `git diff <I0 parent>..<head> --stat` with the files it picks; D17 - D19, S11, S13; U8's ruling; the survey before and after | Each deviation of S13 applied in the geometry rows (operand order, profile offset); the id table; a node in both graphs; one undo entry for both assets; whether the survey's remaining left-out types match S7; anything this plan states that the code does not do; `AGENTS.md` rules across the series |

A Fable review returns at most 40 lines: findings with `file:line`, each
marked blocking, should fix or note, and one verdict line. The orchestrator
turns blocking findings into fix units for the coder that owns the code and
does not forward the review text.

### Briefs

A brief follows "Brief contents" of the harness document. It copies the
unit's row, the D sections the row names and the S facts they cite. For a
`sonnet` unit it also names the exemplar: `src/editor/level/test/` (I0),
`doc/editor/texture_graph.md` "Porting a Material Maker node" with
`texture_nodes_generators.cpp` and `texture_nodes_groups_height.cpp` (N1,
N2), `run_group()` and `--diff` in `mmg_convert.py` (I1), M1's rows (M2),
`texture_graph_node_verify.py`'s editor launch (I5).

### State

After each commit the orchestrator removes the done unit's row from
"Units" and "Lanes" and keeps this plan's status line current.

## Later

- Import from `https://www.materialmaker.org` (R3). The site answers
  without an account: `GET /api/getMaterials` (one JSON array of all 1880
  assets: `id`, `name`, `type` with 0 a material and 3 a node, `author`,
  `license`, `description`, `tags`), `GET /api/getMaterial?id=<id>` (the
  graph as a string in `json`), the page `/material?id=<id>`. Licenses are
  per asset: CC-BY 926, CC0 846, CC-BY-SA 24 materials, so author, license
  and page URL go into D10 and are shown before an import. The API is the
  one Material Maker calls and is not documented; `/terms` holds a privacy
  policy only and there is no `robots.txt`, so the user tells the site's
  maintainer before a browser is built. erhe has the HTTPS client on every
  platform (`doc/editor/asset_fetch.md`); requests start from a user
  action, run on a thread of their own with completion through the scene
  commit queue, and cache outside `res/`. First import by id or page URL,
  then a browser window; `website:<id>` nodes (7 of the 200 sampled
  materials) come with it through D9.
- Thumbnails of site materials are rendered by erhe from the fetched graph
  (R4), so a row shows one after its material was fetched and composed;
  the site's WebP thumbnails are not used.
- Profiles of a revolution or extrusion from the texture graph's other 2D
  SDF nodes (5 of the sample's 20 3D materials): a 2D function leaf in
  `erhe::sdf` per shape, or a texture graph `sdf2d` expression crossing
  into the geometry graph for the raymarched forms only.
- The `tex3d_*` family (3 of 200): a texgen value type sampled at a 3D
  point, and `tex3d_apply` on the outputs of `sdf_render`.
- Inline shader nodes with 3D pin types (5 of 200), which need D9 on the
  geometry graph side.
- A grid function (`sdf_function_from_grid`) through the bridge: the
  `sdf_buffer` block in a texture program.
- Group structure kept on import (the alternative to R6), and a library
  group's own seed.
- `text`, `image`, Easy SDF, a switch of more than 4 choices, ports that
  grow beyond arity 1 (`doc/editor/texture_graph.md` "Future work").
- Export of a Graph Texture as `.ptex`.
