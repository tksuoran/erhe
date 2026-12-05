# Texture graph: the remaining Material Maker features

Status: in progress

Written 2026-12-05. The user ruled on its decisions the same day (R1 -
R11). Every unit is built; K4's fixes (K4a, K4b) and the final pass
remain.

This plan extends `doc/editor/texture_graph.md` (the texture graph as it
is; its node-coverage tables stay the single record of what is ported and
what is left out), `doc/erhe/texgen.md` (the codegen core) and
`doc/editor/graph_texture.md` (the baked asset). It ports what the editor's
texture graph still lacks against Material Maker: the value types `sdf2d`
and `fill`, the `instance`, `includes` and variation parts of the node
model, point-list parameters, buffer formats, the image node, iteration,
node groups, and the 170 nodes of "Inventory".

## Rulings

The user ruled on 2026-12-05: the planner's recommendations, except R2 and
with the note of R3.

- R1 Scope. Everything in "Inventory" is ported. Left out for good: the 3D
  SDF, raymarching, `tex3d_*`, workflow (`mwf_*`), mesh map (`meshmap`,
  `mesh_triplanar`) and painting families, `variations_sdf3dc`,
  `variations_tex3d`, `remote` (D12 replaces it), `comment`,
  `comment_line`, `export`, `autoexport`, `debug`, `portal`, `webcam` and
  Easy SDF (`sdf`, an embedded shape editor). Deferred to "Later", ported
  on a later request: `text`, `custom` (a node whose GLSL the user types),
  `pixels`, `pixels_smooth`.
- R2 Newer versions of nodes erhe already has (S3): "no need for any
  backwards compatibility". The newer version replaces the erhe node (D15);
  graphs saved with the replaced node are not migrated.
- R3 Variable-arity ports (S6) have a fixed arity for now, expanded by the
  generator (D14) at arity 1: one layer over the base, one image, one extra
  shape; more are chained with a second node. Ports that grow as in
  Material Maker are future work ("Later").
- R4 Iteration (S8) is a zone of two nodes, `iterate_begin` and
  `iterate_end` (D10); the graph stays acyclic and `erhe::graph` unchanged.
- R5 Compound nodes (S7) are node groups (D11, D12). Material Maker's 39
  compounds ship as group assets under `res/editor/texture_graph/library/`,
  converted from the `.mmg` files by a script and shown in the palette as
  ordinary nodes (D13). The user's own node groups are the same mechanism.
- R6 Nodes are ported through a generator script (D14) that writes the C++
  descriptor from the `.mmg`; the coder fixes what glslang rejects, and the
  committed C++ table stays the definition (decision 4 of
  `doc/editor/texture_graph.md`).
- R7 Variations (S5) follow Material Maker's uniform model for the seed
  variation (D7). Every composed source changes once, so the byte-exact
  goldens of `erhe_texgen_tests` are regenerated and the SPIR-V cache
  refills. The controlled variation (`$?1` - `$?4`, D7a) is ported too:
  the user ruled "Include controlled variation" on 2026-12-05, after N13
  found that `iterate_variations`, `layer_variations` and
  `layer_variations_color` need it besides `controlled_variations`.
- R8 Buffer precision (S9): the buffer node gets a format parameter (D9); a
  new buffer defaults to 16-bit float as in Material Maker, a saved buffer
  without the key reads as 8-bit, and the output nodes keep their bake
  formats.
- R9 The reference of each node is recorded from erhe's own render after
  the coder has compared it with the node's image in Material Maker's
  documentation (D20, S10).
- R10 Shader compilation off the main thread is in this plan, as unit E8,
  last.
- R11 A linked parameter whose targets encode its value differently (a
  size exponent to a buffer sized in pixels, a "32 bits" bool to a buffer's
  format) names a conversion per target (D12). The user chose the
  per-target map on 2026-12-05, after E6's dry runs found 23 of the 36
  compounds need it.

## Source facts

Read from Material Maker master at commit
`842d7e17cdf1060793b4ae57d70d98f1b7b972a6` (2026-11-28), called
`<material-maker>` below, and from the erhe tree at `29b071e18`. Paths of
Material Maker are relative to `<material-maker>`; `nodes/` is
`addons/material_maker/nodes/` and `engine/` is
`addons/material_maker/engine/`.

- S1 The pin. `nodes/` holds 399 `.mmg` files. The node library the user
  sees is `material_maker/library/base.json`: 328 entries in the sections
  Simple, 3D, Pattern, Noise, Filter, Transform, Workflow, Miscellaneous.
  The entries outside 3D and Workflow name 239 distinct nodes: 52 that erhe
  has and 187 that it lacks; the 187 are "Inventory". A `.mmg` file the library does not name is an
  older version or a companion of a compound.
- S2 Value types (`nodes/io_types.mmt`): `sdf2d` is a `float` of slot 1,
  `fill` is a `vec4` of slot 5; `f`, `rgb`, `rgba` are slot 0. A link needs
  equal slots; conversions exist inside slot 0 only. The previews of the
  two types are `nodes/preview_sdf2d.gdshader` and
  `nodes/preview_fill.gdshader`. With `fill` as a type, the fill outputs of
  the generators (`bricks3`, `voronoi2`, `beehive2`, `cairo`, the uneven
  and skewed bricks) are plain expressions; only `fill2` and
  `fill_from_colors`, which derive a fill from an image, iterate.
- S3 Sixteen library entries are newer versions of a node erhe has:
  `japanese_glyphs2`, `seven_segment2`, `roman_numerals3`, `scratches2`,
  `noise2`, `wavelet_noise2`, `weave2`, `fbm4`, `blend2`, `transform2`,
  `kaleidoscope2`, `bricks3`, `beehive2`, `voronoi2` (descriptors) and
  `normal_map2`, `gaussian_blur` (compounds).
- S4 `shader_model` fields erhe's `Node_descriptor` lacks: `includes` (the
  `global` text of other named nodes, 64 files use it) and `instance`
  (GLSL emitted once per node instance after variable substitution, where
  `$name` is the node's unique prefix and an input reference is a call of
  the input's helper function; about 60 of the 187 use it;
  `engine/nodes/gen_shader.gd`, "Add includes, globals and instance code").
- S5 Variations (`gen_shader.gd` `find_instance_functions`,
  `fix_instance_functions`, `replace_input`): every input helper and every
  function of an `instance` stanza takes `float _seed_variation_, vec4
  _controlled_variation_`; `$seed` is `(seed_oN + fract(_seed_variation_))`;
  `$in.variation(coordinate, seed)` calls the input's helper with that
  seed. 32 files use `.variation`, among them every tiler and splatter.
- S6 Generic ports: an input, output or parameter whose name ends in `#`
  repeats per index, and `#for` ... `#end` in `code` repeats its lines
  (`blend2`, `sdboolean_v`, `transform2`; 50 files). erhe pins are fixed at
  node construction.
- S7 A compound is a `.mmg` of type `graph`: inner nodes (inline
  `shader_model`s, references to other `.mmg` nodes, `buffer`,
  `iterate_buffer`, `switch`), an `ios` node each for inputs and outputs,
  and a `remote` node whose widgets are the compound's parameters. A
  `linked_control` widget writes one value to several inner parameters; a
  `config_control` widget is a list of named configurations, each a list of
  (inner node, parameter, value). 39 of the 187 are compounds: 26 hold a
  `buffer`, 5 an `iterate_buffer`, 8 neither.
- S8 `engine/nodes/gen_iterate_buffer.gd`: inputs `in` and `loop_in`, two
  outputs (the result and the feedback into the loop chain), parameters
  `size`, `iterations` (1 - 50), `autostop` (stop when the largest
  difference between two iterations is zero, read back from the compute
  pass), `shrink` (each iteration halves the size; `auto_tones` reduces to
  a minimum and maximum this way), `filter`, `mipmap`, `f32`. The loop
  chain is a cycle through the node. `Graph::connect()` of `erhe::graph`
  refuses a link that closes a cycle.
- S9 A Material Maker buffer is RGBA 16-bit float, or 32-bit with `f32`
  (`engine/pipeline/pipeline.gd`), with `filter` and `mipmap` parameters.
  Every erhe texture graph target is `format_8_vec4_unorm`
  (`texture_renderer.cpp`), and the buffer node's one parameter is its
  size. The `pack_*` nodes and `morphology3` exist to carry more bits per
  value through a buffer.
- S10 `material_maker/doc/images/` holds 545 `node_*.png` images: the node
  and, for many, a `*_samples.png` of its output.
- S11 Parameter types beyond erhe's seven kinds (`gen_shader.gd`
  `process_parameters`, `addons/material_maker/types/`): `polygon` and
  `polyline` (`sdpolygon`, `polycurve`), `splines` (`splines`), `lattice`
  (`distort`), `pixels` (`pixels`, `pixels_smooth`). Each substitutes the
  name of a uniform array; `lattice` and `pixels` add `$name_size`.
- S12 The engine `image` node (`engine/nodes/gen_image.gd`) has one
  parameter, an image path, and composes as a sampler. erhe's
  `Compose_node(id, sampler_binding, type)` is that form already; the
  buffer node uses it.
- S13 erhe today: all 79 descriptors are in one file of 4269 lines,
  `src/editor/texture_graph/nodes/texture_node_descriptors.cpp`;
  `scripts/texture_graph_smoke_test.py` drives an editor someone else
  started, waits with sleeps, and keeps a hand-written `NODE_SPECS` row per
  node; a failed compile logs "Texture graph: fragment shader failed to
  compile/link; keeping previous texture" and keeps the old image
  (`Texture_renderer::get_compiled`), on the main thread; the MCP surface
  has no query for the node types the factory knows.
- S14 Traps the earlier ports met, which the generator and the briefs carry:
  a `shader_model` default can lie outside its own minimum (the values of
  the `.mmg`'s instance `parameters` block are the ones to take); Godot
  accepts GLSL that glslang rejects (`pow(2, x)` with an integer literal,
  integer arguments to `clamp`, brace-initialized arrays); globals are
  de-duplicated by exact text, so two different texts that define one
  function name collide when both nodes reach one shader.

## Inventory

The 187 library entries erhe lacks (S1), by what each needs. "Unit" is the
unit of "Units" that ports the entry.

| Family | Entries | Needs | Unit |
|---|---|---|---|
| Point-list nodes (4) | `sdpolygon`, `polycurve`, `splines`, `distort` | point-list parameters and their widgets | E7 |
| Deferred or left out by R1 (16) | `text`, `custom`, `pixels`, `pixels_smooth`; `remote`, `comment`, `comment_line`, `export`, `autoexport`, `debug`, `portal`, `meshmap`, `mesh_triplanar`, `sdf`, `variations_sdf3dc`, `variations_tex3d` | - | - |

That is 171 entries to port: 169 in the 21 node units and 2 engine nodes.

## Decisions

### Layout of the node sources

- D1 Descriptor sources. `src/editor/texture_graph/nodes/texture_node_builder.hpp`
  holds the builder helpers every descriptor file uses (`add_input`,
  `add_output`, `add_float`, `add_color`, `add_enum`, `add_bool`,
  `add_size`, `add_gradient`, `add_curve`). Each family is one source file
  `src/editor/texture_graph/nodes/descriptors/texture_nodes_<stem>.cpp`
  that defines `void register_texture_nodes_<stem>(Texture_node_registry&
  registry)`. `Texture_node_registry::add(Node_descriptor&&,
  Palette_visibility, std::string_view stem)` keeps registration order as
  palette order; `Palette_visibility::hidden` registers a companion node
  with the factory and keeps it out of the palette.
  `texture_node_descriptors.cpp` keeps the registry, the lookup, the
  self-check and the ordered list of register calls. The existing nodes go
  to the stems `generators`, `gradients`, `patterns`, `filters`,
  `transforms`, `color`, `channels`, `utility` by their category. Each node
  unit has a stem of its own ("Units", column "Stem"); H1 creates every
  stem's file with an empty register function and lists it in
  `src/editor/CMakeLists.txt`.
- D2 Shared GLSL. `texture_node_includes.cpp` holds one function per
  Material Maker include, `mm_include_<name>() -> const
  erhe::texgen::Global_chunk&`, whose text is the named node's `global`
  verbatim. H1 creates the file empty. H4 fills it with every include the
  nodes of "Inventory" name (about 25 chunks) and moves each ported node
  whose own `global` defines a name of a chunk onto that chunk, so D3 stays
  clean; the references H2 recorded prove the moved nodes render as before.
  Node units read the file. A chunk glslang rejects is reported by the
  unit that meets it and fixed by the orchestrator on the main clone.
- D3 The self-check `check_texture_node_descriptors()` also reports a
  function name that two different global texts define (S14), reading the
  function definitions at brace depth 0 of every chunk and `global`, and
  the names of the common library.

### Codegen (`erhe::texgen`)

- D4 `includes`. `class Global_chunk { std::string name; std::string code;
  }`; `Node_descriptor::includes` is a `std::vector<const Global_chunk*>`
  (not owning). The composer adds each chunk's `code` to the globals, in
  order, before the node's own `global`; the exact-text de-duplication
  applies.
- D5 `instance`. `Node_descriptor::instance` is substituted with the node's
  variables once per composition and appended to the definitions after the
  node's input helper functions. Inside it `$name` is `o{id}`, a parameter
  substitutes as in `code`, and an input reference emits and calls the
  input's helper function whatever its `function` flag says. `uses_seed()`
  reads `instance` too.
- D6 Value types. `Value_type` gains `sdf2d = 3` (GLSL `float`, key
  `sdf2d`) and `fill = 4` (GLSL `vec4`, key `fill`).
  `value_type_slot(Value_type) -> int` returns Material Maker's slot (S2);
  `is_link_compatible(from, to)` is slot equality; `conversion_template`
  is defined inside slot 0 as today. `assemble_fragment` wraps an `sdf2d`
  or `fill` sink with the expression of the type's Material Maker preview
  shader, so a node preview and an export show the value. In the editor,
  `Texture_pin_key` gains the two keys, `Texture_graph::are_keys_compatible`
  asks `is_link_compatible`, and the pins take the colors of
  `io_types.mmt`. The inputs of the `output`, `material_output` and
  `buffer` nodes stay slot 0; `sdshow` and the `fill_to_*` nodes are the
  way from the new types to an image.
- D7 Variations. Every emitted input helper is `<type> o{id}_input_{name}(
  vec2 uv, float _seed_variation_)`. Every function an `instance` stanza
  defines gets `float _seed_variation_` as its last parameter and every
  call of it the matching argument (the port of `find_instance_functions`
  and `fix_instance_functions`). `$seed` substitutes
  `(p_o{id}_seed + fract(_seed_variation_))`. The entry point declares
  `float _seed_variation_ = 0.0;` before the code. `$in.variation(coord,
  seed)` puts input `in` into function form and substitutes
  `o{id}_input_in(coord, seed)`; a plain function-form reference passes
  `_seed_variation_` on. The goldens of `erhe_texgen_tests` are regenerated
  in this unit.
- D7a Controlled variation (R7). Every emitted input helper and every
  function of an `instance` stanza also takes `vec4 _controlled_variation_`
  after `_seed_variation_`, and every call passes it on, as
  `gen_shader.gd` does (lines 108, 112, 414, 496, 618 - 623); the entry
  point declares `vec4 _controlled_variation_ = vec4(0.0);`. `$?1` - `$?4`
  substitute `_controlled_variation_.x` - `.w`. `$in.variation(coord, seed,
  controlled)` calls the input's helper with both; the two-argument form
  passes `_controlled_variation_` on. The goldens of `erhe_texgen_tests`
  are regenerated again.
- D8 Point-list parameters. `Parameter_kind` gains `polygon_parameter`
  (`Parameter_descriptor::polygon_closed` tells polygon from polyline),
  `splines_parameter` and `lattice_parameter`, with the default points on
  `Parameter_descriptor`, the live points on `Parameter_value` and
  `Compose_node::set_polygon`, `set_splines`, `set_lattice`. The points are
  emitted as a `const` GLSL array in the globals (the DECISION of
  `doc/erhe/texgen.md` "Gradient / curve parameter codegen" applies), named
  and shaped so the GLSL of S11's nodes compiles as ported; `$name`
  substitutes the array's name and `$name_size` the lattice's `ivec2`.
  Ported from `types/polygon.gd`, `types/splines.gd`, `types/lattice.gd`.

### Editor

- D9 Buffer options. `Texture_buffer_node` gains `format` (8-bit unorm,
  16-bit float, 32-bit float; default by R8), `filter` (nearest, linear)
  and `mipmap` (mip levels generated after the buffer renders).
  `Texture_renderer` creates a buffer's target and sampler from them.
- D10 Iteration. The palette entry "Iterate" creates two nodes.
  `iterate_begin` has one `rgba` output, the image of the previous
  iteration, and composes as a sampler source. `iterate_end` has inputs
  `init` and `loop`, one `rgba` output, the id of its `iterate_begin`, and
  the parameters `size`, `format`, `iterations` (1 - 50), `shrink`,
  `filter`, `mipmap`. When it is dirty it renders `init` into target A,
  then per iteration the `loop` subtree with `iterate_begin` bound to A
  into target B and swaps them; `shrink` halves the size each iteration.
  All iterations are recorded in the frame of the dirty pass (decision 8 of
  `doc/editor/texture_graph.md`). It always runs the full count
  (`autostop` is in "Later"). Removing either node of a zone removes both
  in one undo step.
- D11 Groups. `group_input` and `group_output` nodes carry one pin each,
  with a name and a value type. `Texture_group_node` references a group
  asset, a texture graph JSON file that contains interface nodes, loads it
  into a private subgraph and shows the interface as its pins, after the
  geometry graph's groups (`doc/editor/geometry_nodes.md` "Groups": nesting,
  the depth guard, editing through the window's file toolbar).
  `build_texture_input_dag()` flattens a group: an inner node becomes a
  `Compose_node` whose id is allocated once, when the private subgraph is
  made, so uniform names and SPIR-V cache keys stay the same across
  compositions. Buffers and iteration zones inside a group render in the
  group node's dirty pass, inner ones first. A change inside the private
  subgraph marks the group node dirty at the change.
- D12 Exposed parameters, replacing Material Maker's `remote` (S7). A group
  asset lists its parameters: a linked parameter `{name, label, targets:
  [{node, parameter}]}` takes its kind, range and default from its first
  target and writes an edit to every target; a configuration parameter is
  an enum whose value sets a list of `{node, parameter, value}`. The group
  node shows them as its own parameters (properties, MCP, serialization,
  undo). The write to the targets happens at the edit. A target may carry
  `map`, the name of a conversion applied to the value written to it (R11):
  `pow2` (a size exponent to pixels) and `f32_format` (a bool to the
  `float32` or `float16` format), from a table in the group node that the
  converter shares. A linked parameter may state its own `kind` (`bool`,
  `float`, `size`), `default` and, for `float` and `size`, `min` and `max`;
  it must when every target carries a map, and then no target gives the
  kind. Otherwise the kind and range come from the first target, which has
  no map; load refuses a parameter whose first target has a map and that
  states no kind.
- D13 Library groups. `res/editor/texture_graph/library/<name>.json` is a
  group asset with a `category` and a `label`. The directory is listed at
  startup and each file registers as factory type `<name>`, a
  `Texture_group_node` whose asset is read at first use and cannot be
  edited in place; a saved graph stores the type name, so it follows the
  library. The inline shaders of a compound become hidden companion
  descriptors named `<group>_<inner name>` (D1). The directory carries
  Material Maker's license text beside the files.
- D14 The generator, `scripts/mmg_convert.py --material-maker <path>`.
  `--descriptor <name>[,<name>...]` writes, to a scratch file, for each
  node: the attribution comment, `build_<name>()` in the builder helpers of
  D1 (pins, parameters with the defaults of the `.mmg`'s instance block
  (S14), labels, enum values, `includes` as `mm_include_*` references,
  `instance`, `code`, outputs; generic ports expanded at
  arity 1, R3), the register line, and the coverage row for
  `doc/editor/texture_graph.md`. The GLSL is copied verbatim; the script
  prints a finding for each construct of S14 it recognizes and changes
  none. `--includes` writes the chunks of D2. `--group <name>` writes the group asset of a compound (inner types
  mapped to erhe factory names by a table in the script, `ios` to interface
  nodes, `remote` to D12, `buffer` to D9, `iterate_buffer` to D10) and the
  companion descriptors; `--dry-run` lists the inner node types erhe lacks.
  `--check <name>` compares the pins and parameters it would write with the
  reply of `texture_graph_list_node_types` for a node erhe has.
  `--diff <name>[,...]` and `--diff-stem <stem>` print, per node, a unified
  diff of the committed `build_<name>()` against the generated text (or
  `identical`) and a summary line `diff: <n> identical, <m> differ:
  <names>`; each difference is a deviation the coder reports. The output
  is a starting point the coder edits and commits; the script is not a
  build step.
- D15 Replacement (R2). A newer version replaces the erhe node: the
  descriptor is the generator's output for the newer `.mmg`, registered
  under the erhe factory name, which carries no version suffix (`bricks`,
  `blend`, `fbm`, `kaleidoscope`). The unit removes the old descriptor,
  rewrites the node's `NODE_SPECS` row and the smoke test sections that set
  its parameters for the new parameter set, records its reference again,
  and updates any committed file under `res/` that uses the node. A
  compound version replaces the erhe descriptor the same way: the library
  group `normal_map` (converted from `normal_map2`) replaces the descriptor
  `normal_map`, and the group `gaussian_blur` replaces `blur`.
- D16 The image node. `image` has no input, one `rgba` output and one
  parameter: a texture of the scene's content library, held by the rules of
  `doc/editor/coding_rules.md` "Scene-hosted references in editor parts"
  and saved as the asset's path. It composes as a sampler source.
- D17 Point-list widgets. Each kind of D8 gets a canvas widget in the node
  properties (add, move, delete a point; lattice: move a grid point, set
  the grid size), JSON in the node's parameters and in
  `texture_graph_set_parameter`. An edit reaches the node from the widget.
- D18 Compilation off the main thread. `Texture_renderer` hands a source it
  has no program for to a task and keeps drawing the node's previous image;
  the task builds the stages and the pipeline under a worker context and
  the program is taken into use when the task has finished, after the
  pending-program model of `Sdf_raymarch_renderer`
  (`doc/editor/geometry_nodes.md` "Node previews"); on a device without
  worker contexts the compile stays in place. `get_async_status` counts a
  pending texture program, so a script's wait covers it.

### Verification

- D19 `texture_graph_list_node_types` (MCP): every factory type with its
  label, category, stem, palette visibility, whether it is seeded, its
  inputs (name, type, function flag, default expression), outputs (type)
  and parameters (name, kind, default, range, enum labels); beside the
  types, `self_check_failures` lists what `check_texture_node_descriptors()`
  reports (D3). `texture_graph_export_png` answers a failed compile with an
  error.
- D20 `scripts/texture_graph_node_verify.py --editor <path>` launches its
  own headless editor through `prepared_asset_verify.Editor`
  (`doc/testing.md` "Verify scripts"), fails when the list tool reports a
  self-check failure, and checks every node type the list tool reports, or
  those of `--only-stem <stem>[,...]` or `--only-nodes`:
  0. source: each standard source variant in use spans the value range and
     has steep steps, so a filter has detail and edges to act on;
  1. default: the node alone, each output exported at 64 x 64: the export
     succeeds, every value is finite, and the image is not one constant
     unless every input's default expression is constant (from D19) or the
     node is `uniform` / `uniform_greyscale`;
  2. connected: with the node's `CONNECTED_PARAMETERS` set (parameters
     without which the inputs do not reach the image), each input linked
     alone to its standard source (`perlin`, `perlin_color` at one octave,
     `sdcircle`, the fill output of `bricks`) changes an output, and every
     output is changed by some input; then input i linked to variant i of
     its source (seed and scale differ per variant, so swapped inputs
     change the result): every value is finite and every output has a
     standard deviation of at least 2 / 255. "Changes" means a channel
     moves by more than 2 LSB;
  3. sweep: from the connected state, each enum value, each bool state,
     each float at its minimum, maximum and an inner value (30 % of the
     range, which a periodic parameter does not repeat) and each color and
     size parameter at its extremes, one at a time, at 18 x 18: every value
     is finite, an enum gives at least two distinct images, and those
     values of a parameter and the connected state are not all one image
     (a parameter that only an input default reads is exempt);
  4. seed: a seeded node gives a different image after a reseed in the
     connected state;
  5. reference: the mean and standard deviation per channel of the check 1,
     2 and 3 images and the 4 x 4 block averages of the check 1 and 2
     images against `scripts/texture_graph_reference/<stem>.json` (format 3:
     a `default`, a `connected` and a `sweep` entry per node; tolerance 0.05,
     blocks 0.08); an entry of a node the list does not report under that
     stem fails. `--record` writes the file of the stems it ran.
  Each exception (an input, output, enum or parameter that does not change
  the image, a flat connected render, a sweep state with non-finite values
  Material Maker has too, a seed that does not reach the image) is listed
  per node in the script with a reason, and a listed case that passes
  without its exception fails. `--sheet` writes
  `logs/texture_graph_nodes/<stem>.png`, per node output one row of
  128 x 128 cells (default, connected, each sweep state), and `<stem>.txt`,
  which names each cell. The script prints one line per failed check and
  the summary `nodes=<n> checks=<n> pass=<n> fail=<n>`.
- D21 `scripts/texture_graph_smoke_test.py` launches its editor the same
  way and waits on conditions. Its "all node types present" check compares
  with the list tool; `NODE_SPECS` stays for the default-parameter checks
  of the nodes it lists today and gains no row.

## Phases

1. **Harness.** D1 - D3 (the layout), D19 - D21, D14 `--descriptor`.
2. **Codegen parts and the first nodes.** D4, D5; N1 - N3, which prove the
   generator and the node check on nodes that need no new type.
3. **Types and variations.** D6, D7; N4 - N13.
4. **Editor mechanisms.** D9, D16, D10, D11, D12, D13 with D14 `--group`;
   D8 and D17.
5. **Group and point-list nodes.** N14 - N20.
6. **Compilation off the main thread.** D18.

The documents change at integration, written by the orchestrator from the
lines the coders report: `doc/editor/texture_graph.md` (a row per node in
the coverage table, the family table's status column, decision 6, "Pin
types and conversions", "Verification Strategy", groups and iteration as
new sections), `doc/erhe/texgen.md` (D4 - D8), `doc/editor/graph_texture.md`
(group assets a `Graph_texture` references), `doc/testing.md` "Verify
scripts" (D20, D21), `doc/plans/open_items.md` "Verify scripts" (H3 takes
`texture_graph_smoke_test.py` off its list), `CHANGELOG.md` (T1 - T5), and
`memory-bank/local/` (the path of `<material-maker>`).

## Execution

The orchestrator follows `doc/agents/orchestration_harness.md`; this section
states only what is specific to this plan.

### Units

One unit is one commit. Size: S under 200 changed lines, M under 600, L
above; generated descriptor text and group assets are not counted.

| Unit | Content | Stem or files | Size | Coder | Needs |
|---|---|---|---|---|---|
| K4a | K4 findings 3, 9, 12, 14, 15, 18: a superseded program key (a point drag) stops spawning jobs per frame; the zone skips re-rendering its interior; consumers of `iterate_begin` across a group boundary re-render; an export defers while a sampled buffer's render is pending; a lattice larger than 8 x 8 is refused; `get_async_status` and "Program compilation" name `texture_programs` and E8a's waits | `texture_renderer.*`, `texture_iterate_node.*`, `texture_group_node.*`, `texture_descriptor_node.cpp`, `mcp_server_graphs.cpp`, `config/editor/mcp_tools.json`, `doc/editor/texture_graph.md` | M | `opus` | - |
| K4b | K4 finding 2: two workers building the first pipelines of one format each create a `VkRenderPass` (`vulkan_device.cpp` 656 - 822); re-check under the lock and destroy the loser | `src/erhe/graphics/erhe_graphics/vulkan/vulkan_device.cpp` | S | `opus` | - |

`sonnet` units are the ones this plan specifies down to the interface or
that the generator carries. When one stops on something the plan did not
foresee, the orchestrator hands the same brief with the coder's finding to
an `opus` coder. A node the generator's output cannot be made to compile or
to match its Material Maker image within the unit is taken out of the unit,
reported, and listed in "Later" with the finding; the unit commits the
rest.

Lanes (main clone for integration, `../erhe-worker-a`, `../erhe-worker-b`;
at most two coders at once):

| Step | Lane A | Lane B | Then |
|---|---|---|---|
| 18 | K4a | K4b | final pass |

The files of the two units of a step do not overlap: lane A holds the
scripts, `src/erhe/texgen/` and the editor mechanisms, one unit after the
other; lane B holds one stem or one set of assets per unit. N4, N5 and N11
edit existing stems and never share a step with each other. The shared
lists are prepared by H1 (the source list, the register calls) or derived
(the node table of both scripts, from D19; the library directory, listed
at startup); the reference files are one per stem; the include chunks all
exist after H4 (D2). T1 comes before H4 for that reason, so step 2 is
integrated T1 first.

### Scouts

Before the brief of a unit the orchestrator asks one scout and puts the
answer into the brief. The node units of column `sonnet` need none: the
generator reads the source.

| Unit | Model | Question |
|---|---|---|
| E4 | `sonnet` | The geometry graph's group: classes and files, the asset load and private subgraph, the depth guard, how the file toolbar edits a group asset |

### Build trees

- Every coder builds the headless editor tree of its own checkout, Debug,
  tests on (the platform's topic document names it; `AGENTS.md` "Topic
  documents"). A worker worktree is configured with `CPM_SOURCE_CACHE` set
  to the main clone's `.cpm_cache` and built in full once; the orchestrator
  starts both worker builds while it reviews H1.
- H1 adds every source file of the plan's stems. A unit that adds another
  file (T1, T2, T5, E2, E3, E4) runs the configure wrapper again in its
  tree, and so does each tree after that unit is integrated.
- `<material-maker>` is cloned once at the commit of "Source facts",
  outside the erhe checkouts, and its path recorded in
  `memory-bank/local/`; every brief that runs the generator names the path.
- Verify scripts run in a worker worktree or in a detached worktree at
  head, where `config/editor/` is the committed one.
- At each checkpoint the orchestrator builds the editor in every other
  backend tree the machine has and runs D20 over all nodes there: composed
  GLSL meets a different compiler on each backend. The build without a
  graphics API and the Quest build (the library files stage with `res/`)
  are built at K3 and in the final pass.

### Verification

| When | What runs |
|---|---|
| T1, T2, T5 | `erhe_texgen_tests --gtest_filter=` the unit's suite (`Includes.*`, `Instance.*`, `Point_parameters.*`) |
| N1 - N14 | D20 `--only-stem <the unit's stems> --sheet`, `--record` after the coder's comparison, then once more without it; for N4, N5, N11, N13 also the smoke test sections D15 names; the only edits a node unit makes to `texture_graph_node_verify.py` are its exception rows, each with a reason; `mmg_convert.py --check` and `--diff` over the unit's nodes, and the orchestrator reviews the `--diff` list, not the coder's |
| E2 | A scene texture read through `image` and exported: the center pixels equal the source's; save and load of the scene keeps the reference |
| E3 | Over MCP: a zone whose loop adds 0.1 gives `0.1 * iterations` after 1, 5 and 50 iterations; `shrink` ends at 1 x 1; undo of a zone removal restores both nodes |
| E4 | Over MCP: a group asset of two inner nodes and a buffer gives the image the same nodes give ungrouped; a linked parameter and a configuration reach their targets; a group in a group; save and load; undo |
| E5 | One `capture_screenshot` of the window with a group asset open and the parameter panel shown, read by the coder and by the orchestrator |
| E6 | `mmg_convert.py --group make_tileable_square`; D20 `--only-nodes make_tileable_square`; the node appears in `texture_graph_list_node_types` |
| E7 | Over MCP: a point list set, read back and exported for each kind; one `capture_screenshot` per widget, read by the coder |
| N15 - N20 | `mmg_convert.py --group --dry-run` reports nothing missing; D20 as for N1 - N14 with `--only-nodes <the unit's nodes>` |
| Final pass (once, after K4) | `erhe_texgen_tests`, `erhe_graph_tests`, the graphics GPU test executable, D20 over all nodes on every backend tree of the machine, `texture_graph_smoke_test.py`, `scripts/geometry_nodes_smoke_test.py` (the shared graph window), `mcp_server_tests`, `ctest`, the builds of `AGENTS.md` "Building" (editor, `src/example`, `src/hello_swap`, `src/hextiles`), the build without a graphics API, the Quest build (build only), `scripts/check_doc_links.py` |

Every brief states that the coder runs the checks of its row and nothing
else (`AGENTS.md` "When to run the slow test suites"). A check of a row
that needs the SPIR-V cache absent tests that the directory is absent
before it starts.

How the images are looked at:

- The coder of a node unit reads its sheet and, for each node, the node's
  image under `<material-maker>/material_maker/doc/images/` when one
  exists, and reports one line per node: `matches`, `differs: <what>` or
  `no image`. It records the reference only for nodes it reports as
  `matches` or `no image`.
- The orchestrator reads one sheet per node unit, and no other image of
  the unit. At integration it runs D20 for the unit's stems on the main
  clone without `--record`; that run is the unit's gate.
- A reviewer reads no image unless a finding of its own needs one.

### Review

The orchestrator (Opus) reviews every unit's diff by the gates of the
harness document. In a node unit it reads the builder calls (pins,
parameters, defaults, the attribution comment, the stem) and every place
the committed GLSL differs from the generator's output, which the coder
lists in its report; the ported GLSL itself is checked by D20. A Fable
reviewer (a fresh `general-purpose` agent, `model: fable`, medium effort)
runs at four checkpoints only:

| Checkpoint | After | Given | Asked |
|---|---|---|---|
| K1 harness | H1 - H4, T1, T2, N1 - N3 integrated | `git diff <H1 parent>..<head> -- scripts src/erhe/texgen src/editor/mcp src/editor/texture_graph/nodes/texture_node_descriptors.cpp`, the three node stems, D1 - D5, D14, D19 - D21, S4, S14 | Can a broken node pass D20 (an error in a non-default enum value, an ignored input, a wrong default, a vertically flipped image)? Does the generator lose or alter anything of a `shader_model` (labels, steps, defaults, enum code)? `instance` against `gen_shader.gd` for an input sampled in both `code` and `instance`, and for two instances of one node; the collision check's blind spots; waits without sleeps in both scripts; Material Maker's doc images are node screenshots and sample graphs, not default renders (found in N1), so what in D20 stands in for the coder's image comparison |
| K2 types and variations | T3, T4, N4 - N13 integrated | `git show` of T3 and T4, `git diff <K1 head>..<head> -- src/editor/texture_graph/nodes/descriptors` for the stems with replaced nodes and three new stems it picks, D6, D7, D15, S2, S5 | Slot rules at every link path (drag, MCP connect, scene load); the sink wrap of the new types on export and bake; the seed variation through inline inputs, nested function inputs, buffers and `$rnd`; whether each replaced node equals its newer `.mmg` and nothing still names the old parameter set (D15); the regenerated goldens |
| K3 mechanisms | E1 - E6, N15, N16 integrated | `git show` of E1 - E6 (E6's assets left out), two group assets it picks, D9 - D14, D16, S7 - S9 | Compose ids and uniform names of group instances (two instances, nested groups, reload); dirty propagation into and out of a group and an iteration zone, with nothing recomputed per frame; target lifetime against frames in flight; the scene-hosted reference of `image`; undo and serialization of zones, groups and exposed parameters; a library asset that fails to load; `AGENTS.md` rules across the series |
| K4 final | N14, N17 - N20, T5, E7, E8 integrated, before the final pass | `git show` of T5, E7 and E8, `git diff <H1 parent>..<head> --stat` with the files it picks, D8, D10, D17, D18 | Everything a worker compile reads or writes and its guard; a program finishing after its node is removed or the window closes; whether the main thread still compiles anywhere; iteration cost at 50 iterations and 2048 x 2048; allocations on the per-frame path; anything this plan states that the code does not do; whether the documents describe the code |

A Fable review returns at most 40 lines: findings with `file:line`, each
marked blocking, should fix or note, and one verdict line. The orchestrator
turns blocking findings into fix units for the coder that owns the code and
does not forward the review text.

### Briefs

A brief follows "Brief contents" of the harness document. For H, T and E
units it copies the unit's row, the D sections the row names, the S facts
those cite and the scout's answer, and names the exemplar: the gradient and
curve codegen and their tests (T5), `texture_buffer_node.*` (E2, E3), the
geometry graph group (E4), `scripts/sdf_function_verify.py` (H2, H3).

A node unit's brief is one of two templates with the bracketed parts
filled from "Inventory" and "Units"; the orchestrator writes nothing else.

Template for descriptor units (N1 - N14):

```
Unit <id> of doc/plans/texture_graph.md: port <n> Material Maker nodes as
texture graph descriptors. Read the plan's D1, D2, D14, D15 (replacement units)
and S14, and doc/editor/texture_graph.md "Verification Strategy".
Nodes: <list from the Inventory row>.
Material Maker checkout: <path>. Worktree: <path>. Editor: <headless path>.
Steps:
1. scripts/mmg_convert.py --material-maker <path> --descriptor <list>
   --out <scratch file>; read its findings.
2. Put the generated functions into
   src/editor/texture_graph/nodes/descriptors/texture_nodes_<stem>.cpp.
   Change the GLSL only where glslang rejects it or a name collides (the
   self-check names it); keep the attribution comments.
3. Build the editor. Run scripts/mmg_convert.py --material-maker <path>
   --check <list> --editor <headless path> and --diff <list>; every
   difference they print is fixed or reported. Run
   scripts/texture_graph_node_verify.py --editor <path> --only-stem <stem>
   --sheet; fix until every check passes.
4. Read logs/texture_graph_nodes/<stem>.png and each node's image under
   <path>/material_maker/doc/images/. Then --record, then run once more
   without it.
Run these checks and no other suite. Commit nothing.
Scope: the stem file and the reference file of the stem. A fault in
texture_node_includes.cpp, the generator or the verify script: report it,
do not edit it. A node you cannot finish: leave it out and report why.
Report (at most 40 lines): files changed; per node one line "<name>:
matches | differs: <what> | no image | left out: <why>"; every place your
GLSL differs from the generator's output, one line each; the "diff:"
summary line of --diff; the summary line of the last verify run; the coverage rows the generator printed, corrected;
the proposed commit message; anything uncertain.
```

Template for group units (N15 - N20):

```
Unit <id> of doc/plans/texture_graph.md: convert <n> Material Maker
compound nodes to library groups. Read the plan's D11 - D14 and S7.
Nodes: <list>. Material Maker checkout: <path>. Worktree: <path>.
Editor: <headless path>.
Steps:
1. scripts/mmg_convert.py --material-maker <path> --group <name> --dry-run
   for each node; an inner type erhe lacks: stop and report it.
2. --group <name> for each: the asset goes to
   res/editor/texture_graph/library/<name>.json, the companion descriptors
   to texture_nodes_<stem>.cpp.
3. Build; scripts/texture_graph_node_verify.py --editor <path>
   --only-nodes <list> --sheet; fix until every check passes. A fix
   belongs in the companion GLSL or the asset; a fault of the converter or
   of the group mechanism: stop and report it.
4. Compare the sheet with Material Maker's images; --record; run once more.
Run these checks and no other suite. Commit nothing.
Report: as for a descriptor unit, with the inner node count of each group.
```

### State

After each commit the orchestrator removes the done unit's row from
"Units" and "Lanes" and its entries from "Inventory", and keeps this plan's
status line current. A ruling changes "Rulings" and the D sections it names
in one commit, before the units it gates.

Built: H1 - H5, T1 - T6, K1 with its fixes K1a - K1c, K2 with K2a, E1 -
E6a, E7 with N14, E8 with E8a, K3 with K3a and K3b, M1, N1 - N13, N15 - N20 with N15a and N17a, N21, G1 (202 node types; the stems of N5 - N13 and N21
pass their checks on the Metal headless tree). E6 reads each library file
once when the library is listed, since the palette needs its label, where
D13 says at first use. E6a's dry runs over the 36 compounds: 28 convert
as they are, and `crystal` and `clouds_noise2` since M1; `binary_smooth`,
`smooth_curvature`, `clouds_noise2` need `fast_blur` converted first,
`bevel` needs `dilate`, `anisotropic_kuwahara` needs `gaussian_blur`;
`occlusion2` holds an inline graph and `warp_dilation3` switches with four
and two outputs, which the converter does not convert (N17, N18 take them
out and report, or the converter grows them). K3 found one blocking and five should-fix
findings (K3a, K3b); its notes, kept for K4: interior buffers of a zone
render once before it and once after it, and a nested zone runs once more
on the next frame; a consumer of `iterate_begin` that leaves a group
without passing the end keeps a stale preview; `begin_frame()` runs per
graph per frame and relies on buffer destruction being deferred like
texture destruction; the image node saves the texture's name where D16
says its path; the library parses every file at startup. Material Maker
creates every buffer texture with one mip level whatever `mipmap` says
(N15a). `scripts/geometry_nodes_smoke_test.py` drives
whatever editor listens on port 3743 and launches none; run beside a
lane it drove another lane's editor once (K3a), so run it through an
editor of its own on another port (`ERHE_MCP_PORT`). N18 converts a switch of several outputs
(`warp_dilation3`); it saw once, not again, a 45-LSB difference in
`anisotropic_kuwahara` after a sharpness bounce at uniformity 0, perhaps a
stale render of a nested group's buffers (for K4). N17 found that
the converter linked every buffer through its greyscale pin, that a
material export of a channel with a buffer behind it does not compose its
samplers, and that Material Maker's normals (flat (0.5, 0.5, 0)) reach
the material through its material node's conversion
(`*vec3(-1, 1, -1) + vec3(1, 0, 1)`), which erhe's material output lacked
(the orchestrator's ruling: erhe's material output applies it). N17a
fixed those, added a hidden flag for library assets and regenerated the
assets; the N18 and N19 assets followed at integration, and
`anisotropic_kuwahara`'s uniformity exception, which hid the greyscale
buffers, is gone. Creations 3 and 18 put `normal_map_convert` before an
`output` bound to a normal slot; they were not run. Cold first
compile, Debug Metal: `clouds_noise2` 0.86 s for 5 programs. N20: only `fill2` and
`fill_from_colors` use autostop; they run all 50 iterations, which the
fill's fixed point makes cost time only (about 30 ms at 256, Debug
Metal); at 2048 and 50 iterations `sd_mask_to_sdf` takes about 22 ms and
`symmetric_nearest_neighbor` 145 - 258 ms, in one frame (for K4); the
exposed `Iterations` parameters target a zone's `iterations` and list as
kind `other`, so the node check does not sweep them. The family table
of `doc/editor/texture_graph.md` ("Material Maker families") still names
the compounds of N15 - N20 as missing: the final pass rewrites its
status column. E8 compiles on worker tasks; a cold Metal compile is about 0.2 s, so
the main-loop check while `clouds_noise2` compiles shows little on this
Mac (38 frame replies, longest gap 27 ms, while `anisotropic_kuwahara`
compiled). The smoke test's USD section needs a USD build (the scratch
tree `build_xcode_metal_headless_usd` in worker B is stale). K4
found nothing blocking; its notes: a failed pipeline of one format marks
the whole program invalid; `take_finished_programs()` runs only while the
command buffer records; one `begin_frame()` per graph is safe (deferred
buffer destruction) but redundant; a drag upstream of a 50 x 2048 zone
re-runs all iterations each frame (decision 8); the lattice resize
resamples at every drag step; D16 (path) and D13 (first use) differ from
the code, which `doc/editor/texture_graph.md` describes. In progress: K4a
(lane A) and K4b (lane B). Open points for the user, not blocking: leaving a group asset open in
the window (Close, Scene Graph, a new target) drops its unsaved edits
without asking (E5); an iteration zone in 16-bit
float drifts on Metal, whose float16 writes round toward zero (50
iterations of +0.1 give 4.96; 32-bit float is exact); the image node samples an sRGB
texture decoded to linear, as a material slot reads it, where Material
Maker reads an image's stored values (E2); an image node whose texture
comes back to the library (a redo, an import) while the node is not drawn
stays unresolved until it is drawn or edited, since the content library
announces no additions; a new buffer
defaults to mipmap off where Material Maker defaults it on (E1 kept off
so existing graphs sample as before); the buffer node's own preview is
drawn with linear filtering, which a device without 32-bit float
filtering does not allow.

## Later

- `autostop` of an iteration zone (S8): it needs the largest difference of
  two iterations read back from the GPU.
- The nodes R1 defers: `text` (a string rasterized into a texture),
  `custom`, `pixels`, `pixels_smooth`.
- Ports that grow as in Material Maker (R3): an input, output or parameter
  set that follows a count on the node, which lifts the fixed arity of the
  generic nodes (S6). It needs pin sets that change on a live node in the
  node class, the undo operations and the serialization.
- "Group selected nodes" as one undoable step in the window.
- A library group's own seed: Material Maker adds the compound's seed to
  every unlocked inner seed, so reseeding an instance varies it; erhe's
  converter writes the inner seeds (E6a) and a group node has no seed.
- Uniform-array gradient and curve control points. `erhe::texgen` bakes the
  control points into the emitted helper as GLSL constants, so a value edit
  recomposes and recompiles (the DECISION of `doc/erhe/texgen.md`).
  Emitting them as std140 uniform-array members, as float and color
  parameters are, lets a value edit skip the recompile; a structural edit
  still recompiles. It costs an array-uniform layout and an upload path,
  and it would carry the point lists of D8 too.
- Composition performance, measured first: the O(d^2) `Shader_code` merge
  (one accumulator threaded through the recursion, hashed de-duplication)
  and the O(n*k) right-to-left `replace_variables` shuffle, whose re-scan
  order is load-bearing (`doc/erhe/texgen.md` "Performance notes / Known
  limitations").
- Import of Material Maker graphs (`.ptex`) in the editor, asked for by
  the user on 2026-12-05. `scripts/mmg_convert.py` is a porting tool and
  not a build step; an importer carries its node type, parameter and enum
  mapping (`--group`) into the editor in C++, maps each node to its erhe
  port or library group, and reports the nodes R1 leaves out.
- A home for the bake driver. `Texture_graph_window::update()` evaluates
  and bakes every `Graph_texture` of every scene and the window owns the
  shared `Texture_renderer` (`doc/editor/graph_texture.md`); both run
  whether or not the window is open and belong in a dedicated non-window
  part.
