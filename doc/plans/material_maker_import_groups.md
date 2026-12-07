# Material Maker groups kept on import

Status: in progress

This plan extends `doc/editor/texture_graph.md` "Material Maker import" and
"Groups". It replaces the flattening of `doc/plans/material_maker_import.md`
R6 / D5 for the inline graphs that G4 keeps: such a graph imports as one
group node with Material Maker's interface (its label, its input and output
pins, its exposed parameters), as Material Maker shows it; parameter
expressions import as native expressions (G9).

## Survey

Over the 1796 `.ptex` files of the downloaded library
(`scripts/download_material_maker_materials.py`), measured 2026-12-07:

- 6700 inline graphs in 849 files; nesting depth 0: 3636, 1: 2102, 2: 736,
  3: 192, 4: 34. Every one has a `remote` (its parameters).
- 4228 distinct graphs (position and name ignored); 2472 instances repeat
  another of their file or of another file.
- 1679 hold a buffer, 582 an expression parameter (`"1.0/$tx"`), 78 a 3D
  node (`sdf3d_*`, `tex3d_*`).
- The most common labels: FBM Vec 690, HBAO 321, Graph 307, Gaussian Blur
  HQ 250, Custom Input Switch 248, Is Valid 225.

The user's example: `01986_tiger_stripes.ptex` node `graph_2`, label
"Ellipse": inputs Scale X Map, Scale Y Map, Edge Map; inner `shape` and
`transform2`; the named parameters `scaleX` 0.2 and `scaleY` 0.84 read by
`transform2` as `"$scaleX"` / `"$scaleY"`, the linked control `param0` on
`shape.edge`. Flattened, it imports exactly (Shape, Circle -> Transform,
scale 0.2 x 0.84), but shows as two unrelated nodes.

## Design

- G1 Embedded group assets. A Graph Texture owns group assets as it owns
  embedded descriptors ("Embedded descriptors"): the graph JSON lists them
  under `groups` (`{name, asset}`, the asset in the group asset format of
  "Groups"), USD carries the same text as `erhe:graph:groups`. The factory
  resolves a type name in the graph's group table after its descriptor
  table and before the registered types; the node loads the asset through
  `Texture_group_node::load_asset()` under the key `embedded:<name>`. The
  name is `mm_group_<hash>` of the asset text, so identical inline graphs
  share one entry. Nested groups of an embedded asset resolve in the same
  table: all levels of one import go into the root graph's table. The
  clipboard carries the entries of the copied group nodes, with the refusal
  rule of embedded descriptors for a different asset under a taken name.
- G2 Conversion of one inline graph into an asset. Inner nodes convert with
  the importer's per-node conversion (type map row, parameters, inserted
  conversion nodes, inline shaders into the root's descriptor table). The
  `gen_inputs` ports become `group_input` nodes and the `gen_outputs` ports
  `group_output` nodes, one per port, with the port's name, its type and
  `order` the port index. Material Maker converts nothing at a port
  (`gen_ios.gd`), so an interface pin takes the type of the value that
  crosses it at import: a `group_output` the type of its inner producer, a
  `group_input` the type of the instance's outer producer (an unlinked
  input keeps the declared port type). The `remote` widgets become the asset's
  `parameters`:
  - `named_parameter` `<n>`: a linked parameter whose targets are the inner
    parameters whose value is `"$<n>"`, with `kind: float` and the widget's
    `min`, `max` and `default` stated (a named parameter with no target is
    kept, so the node shows it);
  - `linked_control`: a linked parameter with the `linked_widgets` as
    targets;
  - `config_control`: a configuration.
  The group node's values are the graph node's own `parameters`. A `$<n>`
  value of an inner node of a nested graph that names a parameter of an
  outer graph is a target of the inner group node's parameter, which the
  outer asset links in turn.
- G3 Seeds. The group's seed is added to the inner unlocked seeds at
  conversion, as the flattener does, so the kept import renders as the
  flattened one. The group node has no seed of its own
  (`doc/editor/texture_graph.md` "Future work", the library group seed).
- G4 Which graphs are kept. An inline graph is kept when every inner node
  converts into the texture graph and the asset is within the limits of
  "Groups" (16 inputs, 16 outputs, nesting depth 8). It is flattened as now,
  with a report note naming the graph and the reason, when it holds a node
  of the geometry graph (D13 - D19), a material node, a portal whose other
  end is outside it, or when it exceeds a limit. It is also flattened when
  any of its outputs, directly or through further groups and portals,
  reaches a node of the geometry graph (a revolution's or extrusion's 2D
  profile, the SDF bridge of D13 - D19), so its nodes land on the geometry
  side as in flatten mode.
- G5 Expressions: G9.
- G6 Label. The asset carries the inline graph's `label` (Material Maker's
  `Graph` when absent); the group node shows it as its title.
- G7 Report. `node_count` and `link_count` count the root graph; the report
  adds `group_count` (kept graphs), `group_asset_count` (distinct assets)
  and one note per flattened graph (G4).
- G8 Editing an embedded group: Q3, Q4.

- G9 Parameter expressions (user, 2026-12-07: "We want to fix the
  parameter expressions as well"; "support expressions natively" with
  tinyexpr). A Material Maker float parameter that holds a string is a
  formula (`gen_base.gd` `calculate_float_parameter()`, `gen_shader.gd`
  `process_parameters()`). erhe holds it as a native property expression:
  texture graph node parameters are dependency properties
  (`texture_graph_properties.hpp`), and `erhe::property::Expression`
  (`doc/erhe/property.md`) is a tinyexpr formula with `{[object/]property}`
  references that re-evaluates when a referenced property changes.
  - Texture graph parameters take expressions (E6): `set_expression` on a
    node's parameter property drives its value; the graph JSON and USD keep
    the expression text per parameter, so save, load, undo, the clipboard,
    `Ungroup` (Q3) and an arity change ("Ports that grow") keep it; a group
    node's exposed parameters are properties an inner node's expression
    references; Node Properties shows and edits the expression as for
    other properties.
  - Import (E7). Every expression without `$uv` or `$time` imports as an
    expression of the parameter, constants included (`"1.0/16.0"` stays a
    formula). `$<n>` naming a named parameter of the enclosing kept group
    is a reference to that group node's parameter `<n>` (`{../<n>}`, "Parameter
    expressions" in `doc/editor/texture_graph.md`); one of a flattened
    graph or of the root is replaced by its value. Godot function names map
    to the expression functions of `erhe::property` (`fract` -> `frac`,
    ...); a function without a counterpart leaves the parameter
    approximate, as now. `$rnd(a, b)` and `$rndi(a, b)` become
    `rnd(a, b, s)` and `rndi(a, b, s)`, functions added to
    `erhe::property`'s set that compute Material Maker's `param_rnd` /
    `param_rndi` (`shader_functions.tres`) bit-exactly in 32-bit float,
    with `s` a reference to the node's seed plus Material Maker's offset
    (`replace_rnd()`, `replace_rndi()`, `rnd_offset` advancing by 17 per
    float parameter).
  - An expression with `$uv` or `$time` varies per pixel or per frame, so
    it stays GLSL: the node becomes an embedded descriptor
    (`make_embedded_descriptor()`, named `mm_expr_<hash>` of its model)
    with the parameter's uses replaced by `(<text>)`; `$uv`, `$time` and
    `$seed` are the composer's variables, and a `$<n>` in it becomes a
    float parameter `<n>` of the descriptor, a target of the kept group's
    linked parameter `<n>` or holding the value. An expression on a
    parameter of an embedded descriptor node (an inline shader) goes into
    that descriptor's GLSL the same way, since embedded descriptor
    parameters are no properties.
  - A parameter whose erhe counterpart takes the value through a value
    map, or a parameter of a library group node, stays approximate.
  - The import report lists the expressions it could not translate, by
    node and parameter.

## Rulings

The user ruled on 2026-12-07:

- Q1 ("Keep, flatten optional") Groups are kept by default; the import
  window and the MCP import tools take `groups: keep | flatten`, and
  `flatten` imports as R6 / D5.
- Q2 ("Every keepable one") Every inline graph that G4 keeps becomes a group
  node, a default `Graph` label included.
- Q3 ("Can we have both separately?") Two commands. `Open Group Asset` on
  an embedded group edits it in the Texture Graph window; `Save` writes it
  back into the owning Graph Texture's table and every instance of that
  asset reloads, as after a file save, and `Save As...` writes a group
  file. `Ungroup` on a group node (embedded, file or library) replaces it
  by its inner nodes, links and parameter values as one undo step.
- Q4 ("Stay shared") Instances of one embedded asset stay one asset: an
  edit saved from one reaches every instance; parameter values stay per
  node.
- Q5 ("Now, time is a graph parameter, animating it future work") `$time`
  in a texture graph reads a `time` value of the Graph Texture (default 0,
  saved with the graph); a graph renders again when it changes, as at any
  edit. Driving `time` every frame (an animated texture) is future work.


## Units

One coder at a time in the main clone, in this order; the coder builds
`build/Ninja_Vulkan_Headless_Debug_clang` (`cmake --build --preset
local-Ninja_Vulkan_Headless_Debug_clang --target <target>`) and runs only
its row's checks (`AGENTS.md` "When to run the slow test suites").

| Unit | Model | Builds | Checks |
|---|---|---|---|

Fable (medium) reviews after E2 (the format and the conversion against
Material Maker's `gen_graph.gd` / `gen_remote.gd`) and after E8 (editing,
undo, ownership across scene close, the expression translation against
`gen_base.gd` / `gen_shader.gd`). The final pass runs
`editor_texture_graph_tests`, `material_maker_import_verify.py`,
`texture_graph_smoke_test.py`, the Verification equivalence check,
`mcp_server_tests`, `ctest` and `check_doc_links.py`.

## State

E1 - E9 are built ("Embedded groups", "Parameter expressions", "Graph
time" and "Material Maker import" in `doc/editor/texture_graph.md`). Over
the library, keep mode keeps 6597 graphs in 5375 assets and flattens 103
with a note; formulas leave 666 approximate entries in keep mode and 263
in flatten mode.

The final pass ran on 2026-12-07 on the Linux headless Debug clang tree
(NVIDIA): the unit test executables, `ctest` (deviceless 3751 pass; the
gpu / editor partition fails only
`Mcp_test.scene_close_and_reset_with_mesh_operations_and_import_in_flight`,
an open item of `doc/plans/open_items.md`), `material_maker_import_verify.py`
with `--only-equivalence` (30 library files, kept and flattened bakes
byte-equal), `texture_graph_smoke_test.py` (one failure:
`sqrt(-1)` is not NaN on NVIDIA, where GLSL leaves it undefined),
`sdf_function_verify.py`, `mmg_convert.py --type-map --check` and
`check_doc_links.py`. `texture_graph_node_verify.py`'s reference
statistics come from macOS GPUs; the noise family's hashes
(`fract(cos(...)*43758.5)`) differ per GPU, so its check 5 fails on
NVIDIA and on Intel with different numbers and is read on the GPU that
recorded it.

Open:
- The `.usda` round trips of `erhe:graph:groups` and `erhe:graph:time`
  and E8's `erhe::usd` test cases have not run or compiled: no build tree
  with USD exists on the Linux machine. They run on a tree with
  `ERHE_USD_LIBRARY` set; the user chooses between a new Linux tree with
  `ERHE_USD_LIBRARY=lightusd` (a full build) and a USD tree on another
  machine.
- The user's windowed test of kept groups, editing in place, Ungroup,
  expressions and graph time.

## Verification

- Unit (`editor_texture_graph_tests`): the tiger stripes import has one
  group node of label Ellipse with the three inputs and one output in
  order, the parameters `scaleX` 0.2 and `scaleY` 0.84 targeting
  `transform.scale_x` / `scale_y`, `param0` targeting `shape.edge`; nested
  graphs, a shared asset, every G4 fallback with its note, a hostile asset
  (a cycle of group names, a name collision with a descriptor).
- Equivalence: for a sample of library files with groups, the kept import
  and the flattened import bake the same `material_output` images
  (byte compare at one size), through `material_maker_import_verify.py`.
- Round trip: save to `.glb` and `.usda`, load, same nodes, groups and
  links; undo and redo of the import; copy and paste of a group node into
  another Graph Texture.
