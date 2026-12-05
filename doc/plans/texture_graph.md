# Texture graph: the remaining Material Maker features

Status: proposed

Written 2026-12-05. Nothing of this plan is built. The open decisions O1 -
O10 wait for the user's rulings; a unit starts when the decisions its row
in "Units" names are ruled.

This plan extends `doc/editor/texture_graph.md` (the texture graph as it
is; its node-coverage tables stay the single record of what is ported and
what is left out), `doc/erhe/texgen.md` (the codegen core) and
`doc/editor/graph_texture.md` (the baked asset). It ports what the editor's
texture graph still lacks against Material Maker: the value types `sdf2d`
and `fill`, the `instance`, `includes` and variation parts of the node
model, point-list parameters, buffer formats, the image node, iteration,
node groups, and the 170 nodes of "Inventory".

## Rulings

None yet. Each ruling is recorded here as `R<n>` with its date and the
decision it answers, before the units that decision gates start.

## Open decisions

Each states what the source cannot settle, the alternatives and the
planner's recommendation. The decisions of "Decisions" are written for the
recommended answers; a different ruling rewrites the D sections it names.

- O1 Scope. Recommended: port everything in "Inventory" and leave these out
  for good: the 3D SDF, raymarching, `tex3d_*`, workflow (`mwf_*`), mesh map
  (`meshmap`, `mesh_triplanar`) and painting families, `variations_sdf3dc`,
  `variations_tex3d`, `remote` (D12 replaces it), `comment`,
  `comment_line`, `export`, `autoexport`, `debug`, `portal`, `webcam` and
  Easy SDF (`sdf`, an embedded shape editor). Deferred to "Later", ported
  only on a later request: `text`, `custom` (a node whose GLSL the user
  types), `pixels`, `pixels_smooth`, `controlled_variations`.
- O2 Newer versions of nodes erhe already has (S3). Recommended: upgrade
  the erhe node in place under its existing factory name when both versions
  are descriptors, by rule D15, so saved graphs keep loading. A version
  that is a compound in Material Maker is added under Material Maker's name
  beside the erhe node (`gaussian_blur` beside `blur`, `normal_map2` beside
  `normal_map`). Alternative: add every newer version as a second node.
- O3 Variable-arity ports (S6). Recommended: fixed arity, expanded by the
  generator (D14) at arity 1: one layer over the base, one image, one extra
  shape; more are chained with a second node. Alternative: pins that grow
  with a count parameter, which needs pin sets that change on a live node
  in the node class, the undo operations and the serialization.
- O4 The shape of iteration (S8). Recommended: a zone of two nodes,
  `iterate_begin` and `iterate_end` (D10), so the graph stays acyclic and
  `erhe::graph` stays unchanged. Alternative: one `iterate_buffer` node as
  in Material Maker with a feedback link that `Graph::connect()` accepts as
  the one permitted cycle.
- O5 Compound nodes (S7). Recommended: node groups (D11, D12), with
  Material Maker's 39 compound nodes shipped as group assets under
  `res/editor/texture_graph/library/`, converted from the `.mmg` files by a
  script and shown in the palette as ordinary nodes (D13). The same
  mechanism is the user's own node groups. Alternative: flatten each
  compound by hand into one descriptor, as `normal_map` and `blur` are
  today, which works only where no inner buffer is needed.
- O6 How nodes are ported. Recommended: a generator script (D14) writes the
  C++ descriptor from the `.mmg`; the coder fixes what glslang rejects, and
  the committed C++ table stays the definition (decision 4 of
  `doc/editor/texture_graph.md`). Alternative: load `.mmg` files at run
  time, which vendors about 400 files of a foreign format and leaves no
  place for per-node fixes.
- O7 Variations (S5). Recommended: Material Maker's uniform model for the
  seed variation (D7): every input helper function and every `instance`
  function carries one more parameter. Every composed source changes once,
  so the byte-exact goldens of `erhe_texgen_tests` are regenerated and the
  SPIR-V cache refills. The controlled variation (`$?1` - `$?4`, used by
  `controlled_variations` alone) is left out. Alternative: thread the
  parameter only through subtrees a `.variation` reference reaches, which
  needs a reachability analysis in the composer.
- O8 Buffer precision (S9). Recommended: the buffer node gets a format
  parameter (D9); a buffer created from now on defaults to 16-bit float as
  in Material Maker, a saved buffer without the key stays 8-bit, and the
  output nodes keep their bake formats. Alternative: keep 8-bit as the
  default and set float only inside the library groups that need it.
- O9 Reference images. Recommended: the reference of each node is recorded
  from erhe's own render after the coder has compared it with the node's
  image in Material Maker's documentation (D20, S10). Alternative: render
  references with Material Maker itself, which needs its binary and a
  scripted export on every machine that records.
- O10 Shader compilation off the main thread. Recommended: in this plan as
  unit E8, last, because the library grows threefold and a group node
  compiles several shaders at once. Alternative: a plan of its own.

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
| Small filters and utilities (14) | `math_v3`, `smooth_minmax`, `alter_hsv`, `set_alpha`, `color_conversion`, `normal_map_convert`, `pixelize`, `color_pick`, `normal_blend2`, `randomize`, `pack_1x32_to_2x16`, `pack_2x16_to_1x32`, `pack_2x32_to_4x16`, `pack_4x16_to_2x32` | `includes`; arity 1 for the two generic ones | N1 |
| Sampling filters (11) | `edge_detect`, `edge_detect_1`, `edge_detect_2`, `edge_detect_3`, `sharpen`, `make_tileable`, `supersample`, `normal2height_simple`, `height_to_angle`, `height_to_offset`, `crop` | `instance` | N2 |
| Patterns and transforms (9) | `sixteen_segment`, `mesh`, `weave_random`, `diagonal_weave`, `translate`, `circle_map`, `inverse_circle_map`, `tile2x2`, `trimsheet` | `instance` (`mesh`); arity 1 | N3 |
| Newer versions, patterns (5) | `japanese_glyphs2`, `seven_segment2`, `roman_numerals3`, `scratches2`, `weave2` | rule D15 | N4 |
| Newer versions, noise and filters (5) | `noise2`, `wavelet_noise2`, `fbm4` (its bases appended to `fbm`), `blend2` (the mask input), `transform2` (the map inputs) | rule D15 | N5 |
| 2D SDF shapes (30) | `sdcircle`, `sdbox`, `sdline2`, `sdrhombus`, `sdarc`, `sdngon`, `sdarrow`, `sdellipse`, `sdtunnel`, `sdstairs`, `sdkite`, `sdcross`, `sdcutdisk`, `sdegg`, `sdequilateraltriangle` (N6); `sdheart`, `sdhexagram`, `sdisoscelestriangle`, `sdmoon`, `sdparallelogram`, `sdpie`, `sdroundedbox`, `sdroundedcross`, `sdroundedx`, `sdstar`, `sdstar5`, `sdtrapezoid`, `sdtriangle`, `sdunevencapsule`, `sdvesica` (N7) | `sdf2d` | N6, N7 |
| 2D SDF operators (11) | `sdboolean_v`, `sdsmoothboolean_v`, `sdroundedshape`, `sdannularshape`, `sdmorph`, `sdtranslate`, `sdrotate`, `sdscale`, `sdscalexy`, `sdshow`, `sdshow2` | `sdf2d`; arity 1 | N8 |
| Fill consumers (11) | `fill_to_position2`, `fill_to_size2`, `fill_to_color2`, `fill_to_random_grey2`, `fill_to_random_color3`, `fill_to_uv2`, `fill_to_orientation2`, `fill_to_gradient2`, `fill_select`, `fill_to_rgba`, `rgba_to_fill` | `fill` | N9 |
| Brick variants (6) | `bricks_uneven2_2`, `bricks_uneven3_2`, `bricks_uneven4`, `skewed_bricks`, `skewed_uneven_bricks`, `custom_tiles` | `fill`; `sdf2d` and `instance` (`custom_tiles`) | N10 |
| Newer versions with fill outputs (3, and `cairo`) | `bricks3`, `beehive2`, `voronoi2`; the `fill` output of the ported `cairo` | `fill`; rule D15 | N11 |
| Tilers and splatters (9) | `tiler`, `tiler_color`, `tiler_advanced`, `tiler_advanced_color`, `splatter`, `splatter_color`, `circle_splatter`, `circle_splatter_color`, `tile2x2_variations` | variations, `instance`, `includes` | N12 |
| Variations (11) | `variations_greyscale`, `variations_color`, `variations_rgba`, `variations_sdf2d`, `iterate_variations`, `layer_variations`, `layer_variations_color`, `sdrepeat`, `sdcirclerepeat`, `custom_uv2`, `kaleidoscope2` (the "Variations" switch of the ported `kaleidoscope`) | variations; `sdf2d`; rule D15 (`kaleidoscope2`) | N13 |
| Point-list nodes (4) | `sdpolygon`, `polycurve`, `splines`, `distort` | point-list parameters and their widgets | N14 |
| Compounds without a buffer (8) | `make_tileable_square`, `convert_from_rgb`, `convert_to_rgb`, `colorspace_roundtrip`, `crystal`, and the library's inline graphs Fibers, Warp 1, Warp 2 | groups | N15 |
| Blur compounds (8) | `gaussian_blur`, `gaussian_blur_hq`, `fast_blur`, `directional_blur2`, `slope_blur2`, `emboss2`, `binary_smooth`, `denoiser` | groups, buffer options | N16 |
| Height, normal and occlusion compounds (9) | `normal_map2`, `occlusion2`, `hbao`, `normal2height`, `slope`, `smooth_curvature`, `smooth_curvature2`, `dilate`, `bevel` | groups, buffer options; N16's blurs | N17 |
| Warp, morphology and Kuwahara compounds (6) | `warp_dilation3`, `multi_warp2`, `morphology3`, `classic_kuwahara`, `anisotropic_kuwahara`, `generalized_kuwahara` | groups, buffer options; N1's `pack_*`, N16's blurs | N18 |
| Noise composites (3) | `dirt`, `directional_noise`, `clouds_noise2` (26, 53 and 63 inner nodes) | groups, buffer options, variations; N5's `fbm` bases | N19 |
| Iterating compounds (5) | `fill2`, `fill_from_colors`, `sd_mask_to_sdf`, `auto_tones`, `symmetric_nearest_neighbor` | iteration, groups, `fill`, `sdf2d`, float buffers | N20 |
| Engine nodes (2) | `image`; `iterate_buffer` | asset reference; iteration | E2, E3 |
| Deferred or left out by O1 (17) | `text`, `custom`, `pixels`, `pixels_smooth`, `controlled_variations`; `remote`, `comment`, `comment_line`, `export`, `autoexport`, `debug`, `portal`, `meshmap`, `mesh_triplanar`, `sdf`, `variations_sdf3dc`, `variations_tex3d` | - | - |

That is 170 entries to port: 168 in the 20 node units and 2 engine nodes.

## Decisions

Written for the recommended answers of "Open decisions".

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
  16-bit float, 32-bit float; default by O8), `filter` (nearest, linear)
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
  undo). The write to the targets happens at the edit.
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
  arity 1, O3), the register line, and the coverage row for
  `doc/editor/texture_graph.md`. The GLSL is copied verbatim; the script
  prints a finding for each construct of S14 it recognizes and changes
  none. `--includes` writes the chunks of D2. `--group <name>` writes the group asset of a compound (inner types
  mapped to erhe factory names by a table in the script, `ios` to interface
  nodes, `remote` to D12, `buffer` to D9, `iterate_buffer` to D10) and the
  companion descriptors; `--dry-run` lists the inner node types erhe lacks.
  `--check <name>` compares the pins and parameters it would write with the
  reply of `texture_graph_list_node_types` for a node erhe has. The output
  is a starting point the coder edits and commits; the script is not a
  build step.
- D15 Upgrade in place (O2). The node keeps its factory name, its parameter
  names and its enum order; new enum values are appended; a new parameter's
  default reproduces the image the node gave before; a new input's default
  expression does the same. A unit that cannot keep the rule for a node
  stops on that node and reports the difference.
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
  inputs (name, type, function flag), outputs (type) and parameters (name,
  kind, default, range, enum labels). `texture_graph_export_png` answers a
  failed compile with an error.
- D20 `scripts/texture_graph_node_verify.py --editor <path>` launches its
  own headless editor through `prepared_asset_verify.Editor`
  (`doc/testing.md` "Verify scripts") and checks every node type the list
  tool reports, or those of `--only-stem <stem>[,...]` or `--only-nodes`:
  1. default: the node alone, each output exported at 64 x 64: the export
     succeeds, every value is finite, and the image is not one constant
     unless the node is in the script's `CONSTANT_OK` list;
  2. connected: every input linked to the standard source of its type
     (`perlin`, `perlin_color`, `gradient`, `sdcircle`, the fill output of
     `bricks`): the export succeeds and at least one output differs from
     check 1;
  3. sweep: from the connected state, each enum value and each state of
     each bool, one at a time: the export succeeds;
  4. seed: a seeded node gives a different image after a reseed;
  5. reference: the mean and standard deviation per channel of check 1
     against `scripts/texture_graph_reference/<stem>.json` (tolerance
     0.05), and for an unseeded node a 4 x 4 block average (tolerance
     0.08). `--record` writes the file of the stems it ran.
  `--sheet` writes `logs/texture_graph_nodes/<stem>.png`, the check 1
  renders at 128 x 128 in a grid in table order, and `<stem>.txt`, which
  names the node and output of each cell. The script prints one line per
  failed check and the summary `nodes=<n> checks=<n> pass=<n> fail=<n>`.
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
| H1 | D1 - D3: split the descriptor file, the registry, every stem's empty file, the include file, the name-collision check | `nodes/descriptors/`, `texture_node_builder.hpp`, `texture_node_includes.cpp`, `texture_node_descriptors.*`, `src/editor/CMakeLists.txt` | L | `sonnet` | - |
| H2 | D19, D20 | `src/editor/mcp/`, `scripts/texture_graph_node_verify.py`, `scripts/texture_graph_reference/` (recorded for the 79 nodes) | L | `opus` | H1 |
| H3 | D21 | `scripts/texture_graph_smoke_test.py` | M | `sonnet` | H2 |
| H4 | D14 `--descriptor`, `--includes`, `--check`; D2's chunks and the ported nodes moved onto them | `scripts/mmg_convert.py`, `texture_node_includes.cpp`, the existing stems | L | `opus` | H2, T1; O3, O6 |
| T1 | D4 | `node_descriptor.hpp`, `composer.cpp`, `test_includes.cpp` | S | `sonnet` | - |
| T2 | D5 | `node_descriptor.*`, `composer.cpp`, `test_instance.cpp` | M | `opus` | T1 |
| T3 | D6 | `value_type.*`, `composer.cpp`, `test_value_type.cpp`, `test_texgen_render.cpp`; editor `texture_payload.*`, `texture_graph.cpp`, the pin colors | M | `opus` | T2 |
| T4 | D7 | `composer.cpp`, the texgen tests and goldens | L | `opus` | T3; O7 |
| T5 | D8 | `node_descriptor.hpp`, `compose_node.*`, `composer.cpp`, `test_point_parameters.cpp` | M | `sonnet` | T4 |
| E1 | D9 | `texture_buffer_node.*`, `texture_renderer.*` | M | `opus` | O8 |
| E2 | D16 | `nodes/texture_image_node.*`, the factory, `texture_renderer.*` | M | `opus` | E1 |
| E3 | D10 | `nodes/texture_iterate_node.*`, the factory, `texture_graph_compose.*`, `texture_renderer.*`, the window's remove path | L | `opus` | E2; O4 |
| E4 | D11, D12 without the window UI: the nodes, the asset format, flattening, MCP, serialization, undo | `nodes/texture_group_node.*`, `texture_graph_compose.*`, `graph_texture_serialization.*`, the factory, `src/editor/mcp/` | L | `opus` | E3; O5 |
| E5 | The group UI: the file toolbar for group assets, "Expose parameter" on a node parameter, the interface and parameter list panel | `texture_graph_window.*`, `texture_graph_properties.*` | M | `opus` | E4 |
| E6 | D13, D14 `--group`, `--dry-run` | the factory, the registry, `scripts/mmg_convert.py`, `res/editor/texture_graph/library/` (the license file, one converted group as the test: `make_tileable_square`) | L | `opus` | E5, H4 |
| E7 | D17 | `texture_graph_widgets.*`, `texture_graph_properties.*`, `texture_descriptor_node.*`, `src/editor/mcp/` | M | `opus` | T5 |
| E8 | D18 | `texture_renderer.*`, `texture_graph_window.*`, the `get_async_status` action | L | `opus` | E3, E6; O10 |
| N1 - N3 | "Inventory" rows of the same names | stems `filters_small`, `filters_sampling`, `patterns_more` | M each | `sonnet` | H4, T2 |
| N4, N5 | Upgrades by D15 | stems `patterns`, `generators` and `filters` (existing files) | M each | `opus` | H4, T2; O2 |
| N6 - N8 | 2D SDF | stems `sdf_shapes_a`, `sdf_shapes_b`, `sdf_operators` | M each | `sonnet` | T3 |
| N9, N10 | Fill consumers, brick variants | stems `fill`, `bricks_more` | M each | `sonnet` | T3 |
| N11 | Fill outputs by D15 | stems `generators`, `patterns` (existing files) | M | `opus` | T3, N4, N5; O2 |
| N12, N13 | Tilers, variations | stems `tilers`, `variations` (`kaleidoscope2` in `transforms`) | M each | `sonnet` | T4 |
| N14 | Point-list nodes | stem `point_lists` | S | `sonnet` | E7 |
| N15 - N18 | Compounds as library groups | one asset per node; companion stems `groups_plain`, `groups_blur`, `groups_height`, `groups_warp` | M each | `sonnet` | E6, E1; N16 before N17 and N18 |
| N19 | Noise composites | assets; companion stem `groups_noise` | M | `opus` | N16, N5, T4 |
| N20 | Iterating compounds | assets; companion stem `groups_iterate` | M | `opus` | E6, E3, N9 |

O1 gates every N unit. `sonnet` units are the ones this plan specifies down to the interface or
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
| 1 | H1 | - | |
| 2 | H2 | T1 | |
| 3 | H4 | T2 | |
| 4 | H3 | N1 | |
| 5 | N2 | N3 | K1 |
| 6 | T3 | N4 | |
| 7 | T4 | N5 | |
| 8 | E1 | N6 | |
| 9 | E2 | N7 | |
| 10 | E3 | N8 | |
| 11 | E4 | N9 | |
| 12 | E5 | N10 | |
| 13 | E6 | N11 | |
| 14 | T5 | N12 | |
| 15 | E7 | N13 | K2 |
| 16 | N15 | N16 | K3 |
| 17 | N17 | N18 | |
| 18 | N14 | N19 | |
| 19 | E8 | N20 | K4, final pass |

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
| H1 | `haiku` | The line range and category of each `build_*` function, of the helpers and of the registry in `texture_node_descriptors.cpp` |
| H2 | `sonnet` | What `texture_graph_export_png` does when the composed shader fails to compile, and the calls `scripts/sdf_function_verify.py` makes on `prepared_asset_verify.Editor` to launch, wait and stop |
| T2 | `sonnet` | How `composer.cpp` emits a function-form input helper and the once-per-composition declarations: the functions, their order, the line ranges |
| T3 | `haiku` | Every use of `Value_type::`, `value_type_count` and `Texture_pin_key` outside `src/erhe/texgen/erhe_texgen/` |
| N4, N5, N11 | `sonnet` | Per pair (erhe node, newer `.mmg`): the parameters, inputs, outputs and enum values added, removed or renamed, as a table |
| E2 | `sonnet` | Which editor node or part holds a content library texture by the scene-hosted reference rule, and how the buffer node hands its texture to `Texture_renderer` as a sampler |
| E4 | `sonnet` | The geometry graph's group: classes and files, the asset load and private subgraph, the depth guard, how the file toolbar edits a group asset |
| E8 | `sonnet` | The pending-program model of `Sdf_raymarch_renderer`: the functions, the lists and their guards, the hand-off to the main thread, how `get_async_status` counts it |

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
| H1 | The editor log line "all 79 node descriptors compose cleanly"; `texture_graph_smoke_test.py --only every_node_type,add_all` |
| H2 | D20 over the 79 nodes, then `--record`, then again without it; a scratch descriptor with a GLSL error in a non-default enum value fails check 3 and one with a constant output fails check 1 (both removed again) |
| H3 | Every section of `texture_graph_smoke_test.py`, once; `scripts/check_doc_links.py` |
| H4 | `mmg_convert.py --check` for `perlin`, `warp`, `tones`, `beehive`; the generated `math_v3` and `pixelize` pass D20 in a scratch stem (removed again); D20 over the 79 nodes without `--record` (the moved nodes render as recorded); the self-check reports no collision |
| T1, T2, T5 | `erhe_texgen_tests --gtest_filter=` the unit's suite (`Includes.*`, `Instance.*`, `Point_parameters.*`) |
| T3 | `erhe_texgen_tests --gtest_filter='Value_type.*'`; the `Texgen_render_test.*` cases it adds; `texture_graph_smoke_test.py --only connect_rules,implicit_conversions` |
| T4 | `erhe_texgen_tests` in full (every golden changes); `Texgen_render_test.*`; D20 `--only-stem transforms,filters` |
| N1 - N14 | D20 `--only-stem <the unit's stems> --sheet`, `--record` after the coder's comparison, then once more without it; for N4, N5, N11, N13 also the smoke test sections that cover the upgraded nodes |
| E1 | `texture_graph_smoke_test.py --only buffer,blur`; a buffer of each format exported over MCP |
| E2 | A scene texture read through `image` and exported: the center pixels equal the source's; save and load of the scene keeps the reference |
| E3 | Over MCP: a zone whose loop adds 0.1 gives `0.1 * iterations` after 1, 5 and 50 iterations; `shrink` ends at 1 x 1; undo of a zone removal restores both nodes |
| E4 | Over MCP: a group asset of two inner nodes and a buffer gives the image the same nodes give ungrouped; a linked parameter and a configuration reach their targets; a group in a group; save and load; undo |
| E5 | One `capture_screenshot` of the window with a group asset open and the parameter panel shown, read by the coder and by the orchestrator |
| E6 | `mmg_convert.py --group make_tileable_square`; D20 `--only-nodes make_tileable_square`; the node appears in `texture_graph_list_node_types` |
| E7 | Over MCP: a point list set, read back and exported for each kind; one `capture_screenshot` per widget, read by the coder |
| N15 - N20 | `mmg_convert.py --group --dry-run` reports nothing missing; D20 as for N1 - N14 with `--only-nodes <the unit's nodes>` |
| E8 | D20 over all nodes with the SPIR-V cache directory absent; while a 2048 x 2048 `clouds_noise2` compiles, `wait_frames` keeps returning (the main loop runs); `texture_graph_smoke_test.py` in full |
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
| K1 harness | H1 - H4, T1, T2, N1 - N3 integrated | `git diff <H1 parent>..<head> -- scripts src/erhe/texgen src/editor/mcp src/editor/texture_graph/nodes/texture_node_descriptors.cpp`, the three node stems, D1 - D5, D14, D19 - D21, S4, S14 | Can a broken node pass D20 (an error in a non-default enum value, an ignored input, a wrong default, a vertically flipped image)? Does the generator lose or alter anything of a `shader_model` (labels, steps, defaults, enum code)? `instance` against `gen_shader.gd` for an input sampled in both `code` and `instance`, and for two instances of one node; the collision check's blind spots; waits without sleeps in both scripts |
| K2 types and variations | T3, T4, N4 - N13 integrated | `git show` of T3 and T4, `git diff <K1 head>..<head> -- src/editor/texture_graph/nodes/descriptors` for the upgraded stems and three new stems it picks, D6, D7, D15, S2, S5 | Slot rules at every link path (drag, MCP connect, scene load); the sink wrap of the new types on export and bake; the seed variation through inline inputs, nested function inputs, buffers and `$rnd`; whether a saved graph of each upgraded node loads to the same image (D15); the regenerated goldens |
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
texture graph descriptors. Read the plan's D1, D2, D14, D15 (upgrade units)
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
3. Build the editor. Run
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
GLSL differs from the generator's output, one line each; the summary line
of the last verify run; the coverage rows the generator printed, corrected;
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

## Later

- `autostop` of an iteration zone (S8): it needs the largest difference of
  two iterations read back from the GPU.
- The nodes O1 defers: `text` (a string rasterized into a texture),
  `custom`, `pixels`, `pixels_smooth`, `controlled_variations` with the
  controlled variation of S5.
- Pins that grow with a count parameter (O3), which lifts the arity of the
  generic nodes.
- "Group selected nodes" as one undoable step in the window.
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
- A home for the bake driver. `Texture_graph_window::update()` evaluates
  and bakes every `Graph_texture` of every scene and the window owns the
  shared `Texture_renderer` (`doc/editor/graph_texture.md`); both run
  whether or not the window is open and belong in a dedicated non-window
  part.
