# erhe_texgen

Stability: experimental

## Purpose
Procedural texture shader-code composition core: the codegen layer under the
editor's texture graph (`doc/editor/texture_graph.md`). Ports the semantics of
Material Maker's GLSL composition engine
(https://github.com/RodZill4/material-maker, MIT license): nodes contribute
GLSL snippets described by immutable data tables, and composing a node DAG
produces one monolithic fragment-shader body plus an ordered list of
live-editable uniforms. Pure string logic - no GPU, no graphics dependency;
GPU validation of the composed shaders lives in `src/erhe/graphics/test/`, and
the editor's node graph bridges to this library.

## Key Types
- `Value_type` -- value types flowing between nodes, each with Material
  Maker's slot (io_types.mmt): `grayscale` (GLSL float, Material Maker "f"),
  `rgb` (vec3) and `rgba` (vec4) in slot 0, `sdf2d` (float) in slot 1,
  `fill` (vec4) in slot 5. `value_type_slot(type)` returns the slot and
  `is_link_compatible(from, to)` is slot equality; `Compose_node::set_input`
  verifies it. Conversion expression templates exist between the slot 0
  pairs only (from io_types.mmt, except that -> `grayscale` takes the red
  channel); `convert(expression, from, to)` wraps an expression.
- `Shader_code` -- accumulated composition result: globals (de-duplicated by
  exact content), uniforms (de-duplicated by name, registration order),
  defs (emitted input helper functions), inline code, and the output
  expression + type. Port of Material Maker's ShaderCode.
- `Node_descriptor` -- immutable data table mirroring Material Maker's
  shader_model: inputs (name, type, default expression, `function` flag),
  outputs (type + expression template), parameters (float/color/enum/bool/
  size), `includes` (non-owning `Global_chunk*` list, `name` + `code`, emitted
  into the globals in order before the node's own `global`; the exact-text
  de-duplication applies), `global` GLSL library, inline `code` statements,
  `instance` GLSL definitions, and `node_global`, definitions emitted once per
  node before `instance` with only `$name` substituted.
- `Compose_node` -- lightweight non-owning DAG node: descriptor pointer,
  stable integer id (feeds `o{id}` name generation), per-instance parameter
  values, per-input bindings (upstream node + output index, null =
  unconnected), per-node seed.
- `Composer` / `Compose_options` -- `compose(sink, output_index)` walks
  upstream into one `Shader_code`; `assemble_fragment(shader_code)` produces
  the final fragment-shader body string.
- `common_library_glsl()` -- rand/hash/param_rnd/hsv GLSL library ported from
  Material Maker's shader_functions.tres (MIT attribution in the source).
  The hashes `rand`, `rand2`, `rand3` and `rand3_4d` are Material Maker's
  text unchanged, so a driver compiles them as it compiles Material Maker's
  and the noise matches Material Maker on the same driver
  (`doc/editor/texture_graph.md` "Parity export"). A driver that contracts
  a different product of a `dot()` into an fma (KosmicKrisp, unlike Metal
  and MoltenVK) changes the hash by 1 ULP, which the hash turns into an
  unrelated value: seeded nodes differ between such drivers, as they do in
  Material Maker.
- `convert()` -- the value type conversions of Material Maker's
  `io_types.mmt`: rgb and rgba to grayscale is the channel average
  `dot(rgb, vec3(1.0)) / 3.0`. A sampler source whose texture stores one
  channel (`Compose_node` stored type grayscale) is read from `.r`.

## Public API
- `Composer::compose(const Compose_node& sink, std::size_t output_index) -> Shader_code`
- `Composer::assemble_fragment(const Shader_code&) -> std::string`
- `Shader_code::get_uniforms() -> const std::vector<Uniform>&` -- ordered
  (sink first, then upstream in substitution order); name/kind/current value
  are sufficient to build a UBO and re-upload values without recompiling.
- `Compose_node::set_float/set_color/set_enum_index/set_bool/set_size_exponent/set_seed`,
  `set_input/clear_input`
- `convert(expression, from, to) -> std::string`
- `value_type_slot(type) -> int`, `is_link_compatible(from, to) -> bool`
- `to_preview(expression, type) -> std::string`, `preview_function_glsl(type)`
  -- the vec4 a sink writes for a value of `type`
- `Compose_node::set_vec4_array_uniform(name, values)` registers
  `vec4 name[values.size()]` (`Uniform_kind::vec4_array_uniform`,
  `Uniform::array_value`) when the node is composed. `$name` in
  the name is the node's generated name, which `node_global` and `instance`
  write the same way; the caller keeps any other name unique, and nodes that
  use the same name share one uniform. A value edit changes no source.

## Substitution grammar (in descriptor template strings)
- `$param` / `$(param)` -- float/color parameters become uniform references
  `p_o{id}_{param}` (prefixed with `Compose_options::uniform_accessor_prefix`,
  default empty); enum parameters substitute their code fragment; bool ->
  `true`/`false`; size -> the `pow(2, exponent)` float literal (`"{:.1f}"`);
  gradient/curve parameters substitute the NAME of a per-node helper function
  (`o{id}_{param}_gradient` returning `vec4`, `o{id}_{param}_curve` returning
  `float`) emitted once into globals, so `$gradient($input($uv))` becomes
  `o5_gradient_gradient(<input>)`.

### Gradient / curve parameter codegen
`Parameter_kind::gradient_parameter` / `curve_parameter` carry control-point
data on `Parameter_descriptor` (defaults) and `Parameter_value` (live values:
`gradient_stops` + `gradient_interpolation`, `curve_points`).
`Compose_node::set_gradient` / `set_curve` sort and strictly-increasing-nudge
the control points (mirrors Material Maker's `MMGradient.sort`) so the emitted
ladders never divide by a zero span; an empty gradient degrades to one black
stop. The composer emits `vec4 <fn>(float x)` (gradient: CONSTANT / LINEAR /
SMOOTHSTEP / CUBIC if/else ladder) and `float <fn>(float x)` (curve: piecewise
Hermite) into globals, ported faithfully from Material Maker's
`MMGradient.get_shader` / `MMCurve.get_shader` (types/gradient.gd,
types/curve.gd, MIT).

**DECISION - control points are baked as GLSL constants, not uniforms.** Where
Material Maker uploads the stops/points into `p_<name>_pos[]` / `p_<name>_col[]`
/ `p_<name>_<i>_x` uniform arrays (so a value edit updates uniforms without a
recompile), erhe bakes the literals into the function body. Any value edit
therefore recomposes the source and recompiles - but the on-disk SPIR-V cache
de-duplicates unchanged sources, and this keeps the codegen pure string logic
with no std140 array-uniform layout or per-frame array upload.

- Built-ins: `$uv` (current coordinate expression), `$seed` (the per-node
  float uniform plus the seed variation, `(p_o{id}_seed +
  fract(_seed_variation_))`, see "Variations"), `$name` -> `o{id}`, `$name_uv` -> variant-unique
  `o{id}_{variant}` (only defined inside nodes with a `code` stanza),
  `$time` -> the float uniform `elapsed_time` (`c_time_uniform_name`,
  prefixed like the parameters), registered with the value
  `Compose_options::time` in a composition that reads it
  (`Shader_code::reads_time()`), `$node_id` -> the raw id.
- `$input_name(expr)` -- samples the input at `expr`: inline form composes
  the upstream subtree with `$uv` rebound to `(expr)` (one redundant
  parenthesis level is collapsed); function form (input has `function` flag)
  emits `o{id}_input_{name}(vec2 uv, float _seed_variation_, vec4 _controlled_variation_)` into defs once
  and substitutes a call.
  Unconnected inputs use the default expression with `$uv` rebound, wrapped in
  parentheses (unless already a single parenthesized group) so its precedence
  matches the connected path's atomic local; defaults are authored in the
  input's own type (no conversion). A function-form call is
  `o{id}_input_{name}((expr), _seed_variation_, _controlled_variation_)`. Type mismatches on connected inputs insert
  the `Value_type` conversion expression.
  Cycles in the graph (self-binding or longer loops, inline or function-form)
  and pathologically deep chains are broken by an active-path guard / depth cap
  (256): the offending re-entry yields a `/* (error: cycle) */` (or
  `max depth`) zero-literal of the expected type so composition always
  terminates and still assembles textually. A default expression that samples
  its own input, directly or through another one, is `(error: cycle)` too.
  A composition of 256 levels needs up to 3 MB of stack (Debug, MSVC), so it runs on
  the main thread, which has 8 MB in every desktop program.
- Values that name parameters are searched again after they are replaced. One
  composition makes at most 2^20 replacements over 512 MB of searched text;
  beyond that each text is `(error: too many replacements)`, which
  the editor refuses to compile. The largest of 243 Material Maker graphs makes
  9654 replacements over 1 MB, the most searched text is 3 MB.
- `instance` -- substituted once per composition with the node's variables
  (`$name` -> `o{id}`, parameters as in `code`) and appended to the defs after
  the node's input helper functions. A connected input referenced in it
  always calls its helper function, which is emitted for that call when the
  input lacks the `function` flag; `code` and the outputs still sample such
  an input inline. `uses_seed()` reads `instance` too.
- `$rnd(a, b)` -> `param_rnd(a, b, $seed + <offset>)` and
  `$rndi(a, b)` -> `param_rndi(a, b, $seed + <offset>)` (`$rndi(` is matched
  before `$rnd(`); the offset is `sin(position + base) * 0.5 + 0.5` of the
  occurrence's character position, distinct per occurrence (deviation from
  Material Maker, which collapses textually identical calls to one offset).
  `base` is a per-template-string offset (17 apart, like Material Maker's
  `rnd_offset`) so two template strings whose `$rnd` sits at the same
  character position still decorrelate. Rewriting is applied to output/code
  templates, to selected enum code fragments, to unconnected-input default
  expressions and to `instance`; nested `$rnd` inside an argument is rewritten too. Any template
  referencing `$rnd(`/`$rndi(` (including inside an enum value's code) makes
  the node seeded.
- Parsing scans right-to-left like Material Maker's `replace_variables`, so
  the arguments of `$input(...)` are already substituted when the input is
  resolved. Identifier extraction takes the longest run of word characters
  (`[A-Za-z0-9_]`), so `$uv_scale` never partially matches `$uv`; the
  `$(name)` form glues against adjacent identifier text (`blend_$(mode)`).
  Unknown variables substitute an `(error: name not found)` marker instead
  of throwing.

### Point-list parameter codegen
`Parameter_kind::polygon_parameter` (polygon and polyline; `Parameter_descriptor::polygon_closed` is
for the editor widget, the emission is the same), `splines_parameter` and `lattice_parameter` carry
their defaults on `Parameter_descriptor` and their live points on `Parameter_value`
(`polygon_points`, `splines_points`, `lattice_size_x/y` + `lattice_points`);
`Compose_node::set_polygon` / `set_splines` / `set_lattice` set them. As for gradient and curve, the
points are baked as GLSL constants (the DECISION above). Each kind emits one `const` array into the
globals and `$name` resolves to the array name, so the GLSL of Material Maker's nodes compiles as ported
(types/polygon.gd, splines.gd, lattice.gd, MIT):
- polygon / polyline: `const vec2 o{id}_{name}_pos[N]`. `sdpolygon` copies it with
  `vec2 v[] = $polygon;` and reads `v.length()`; `polycurve` the same with `$curve` and reads
  `v[i..i+3]` per cubic segment (and `v[0..2]`, `v[l-3..l-1]` when `$ends`: needs 3 points or more).
- splines: `const vec4 o{id}_{name}_points[4*B]` (x, y, width, offset; four points per bezier). `splines`
  loops `for (int i = 0; i < $splines.length(); i += 4)` and reads `$splines[i]` .. `$splines[i+3]`.
  A trailing partial bezier is dropped; an empty list emits one all-zero bezier so the reads stay in
  range.
- lattice: `const vec2 o{id}_{name}_pos[(sx+1)*(sy+1)]`, row major, and `$name_size` resolves to the
  literal `ivec2(sx, sy)`. `distort` copies `vec2 p[] = $lattice;`, reads `ivec2 lsize = $lattice_size;`
  and indexes `p[y*(lsize.x+1)+x]`. `set_lattice` clamps the cell counts to 1 and fills missing points
  with the regular grid.
- An empty polygon emits the single point (0, 0) (GLSL has no zero-length arrays). An empty default
  polygon becomes Material Maker's triangle in the `Compose_node` constructor; an empty default lattice
  becomes the regular grid.
`test_point_nodes_glsl.hpp` holds the four nodes' GLSL verbatim; `ERHE_TEXGEN_DUMP_DIR` makes
`Point_parameters.material_maker_nodes_compose` write the assembled fragments for `glslangValidator`.

## Variations

Port of Material Maker's seed variation (`gen_shader.gd`
`find_instance_functions`, `fix_instance_functions`, `replace_input`) and of the controlled variation, a `vec4` that travels the same way.
- `_seed_variation_` is a float in scope wherever composed code runs: the
  entry point declares `float _seed_variation_ = 0.0;` first, and every input
  helper and every `instance` function takes it as its last parameter.
- `_controlled_variation_` is a `vec4` that follows `_seed_variation_` everywhere: the entry point
  declares `vec4 _controlled_variation_ = vec4(0.0);` after it, every input helper and `instance`
  function takes it after `_seed_variation_`, and every call passes it on. `$?1` - `$?4` substitute
  `_controlled_variation_.x` - `.w`; the text may also name `_controlled_variation_` directly.
- `$seed` adds `fract(_seed_variation_)` to the seed uniform, so `$rnd` and
  everything else seeded follows the variation of the call it runs in.
- Every function an `instance` stanza defines whose name contains `$name` or
  `$(name)` gets `float _seed_variation_, vec4 _controlled_variation_` appended to its parameters; every
  call of it in `instance`, `code`, the outputs and the enum values gets both
  arguments (a call followed by `{` is the definition).
- `$in.variation(coord, seed, controlled)` calls input `in`'s helper with both
  (`o{id}_input_in(coord, seed, controlled)`); `$in.variation(coord, seed)` and `$in.variation(coord)` pass
  the current `_controlled_variation_` (and `_seed_variation_`) on. An input referenced this way anywhere in the
  descriptor is function-form. Unconnected, it is the default expression at
  `coord`.
- `$in.texture` / `$in.size` (a sampler-source input only): the sampler
  name `tex_<binding>` / `float(textureSize(tex_<binding>, 0).x)`; any other
  source composes `(error: <in>.<suffix> needs an input linked to a buffer)`.
  `Node_descriptor::input_needs_sampler_source(i)` is true when a template
  (`code`, `instance`, an output, a default expression, an enum value) reads
  input `i` that way; `references_input_member()` finds `$in.member`.
  Any other suffix substitutes an error marker.
- A buffer (sampler source) is rendered with its own entry point, so its
  texture does not vary with the variations of the node that samples it. A sampler source
  `Compose_node` must be of a slot-0 type (`f`, `rgb`, `rgba`): `sdf2d` and `fill` have no sampler form,
  and the constructor refuses them.
- Deviations from Material Maker: empty parameter and argument lists get the
  seed without a leading comma; calls nested in the arguments of an instance
  function call are rewritten too; a definition's parameter list is matched
  without parentheses, across lines.

## Ports that grow

Port of Material Maker's generic nodes (`gen_shader.gd` `is_generic`,
`get_generic_range`, `expand_generic`, `expand_generic_code`). A descriptor
is a template when an input or parameter name holds `#`
(`Node_descriptor::is_generic()`); a node uses its expansion at an arity
from 1 to `max_generic_arity` (16).
- `get_generic_layout()` finds, per list, the run of items that repeats:
  inputs and parameters by `#` in the name, outputs by `#` in the
  expression. A list with two such runs has none (Material Maker's
  "incorrect generic inputs").
- `expand_generic(template, arity)` repeats each run `arity` times with `#`
  replaced by the index 1, 2, ... in the name (and the label) of an input or
  parameter and in the expression of an output; the items after a run follow
  it. In `code` and `instance`, `#count` becomes the arity and each
  `#for` ... `#end` block repeats with `#` as the index (a block without
  `#end` runs to the end); text outside the blocks is kept. `global`, input
  default expressions and enum code are not expanded. A repeated parameter
  takes the template's default at every index.
- `expand_generic_code(code, arity)` is the code rule alone;
  `Generic_range::map_slot(slot, from_arity, to_arity)` is the slot an
  item of one expansion has in another, or none when the item is a repeat
  the smaller arity drops.
- Deviations from Material Maker: a parameter at index 2 and above takes
  the template's default, which a port writes from the instance value of
  index 1 (Material Maker gives it the `shader_model` default); a repeated
  parameter's label takes the index (Material Maker numbers the
  `shortdesc`, which a port's label falls back to, and not the `label`).

## Composition model
- Every node output is evaluated into a local
  `o{id}_{output_index}_{variant}_{typekey}` declared in the inline code;
  downstream references the local. A variant context (port of Material
  Maker's MMGenContext) keys stanzas by (node, uv expression): repeated
  samplings at the same coordinates share one stanza and its locals, a
  different coordinate expression creates a new variant with distinct local
  names. Function-form input bodies use a child context (parent declaration
  state visible, independent local numbering).
- Per-node declarations (uniforms, globals, helper functions) are generated
  exactly once per composition.
- `assemble_fragment` output layout: common library (only when the assembled
  text references one of its functions - `Common_library_mode` can force
  always/never), de-duplicated globals, uniform declarations (plain
  `uniform float name = value;` by default; `Uniform_declaration_mode::none`
  when the caller declares a UBO block and sets the accessor prefix), defs,
  then `void main() { float _seed_variation_ = 0.0; vec4 _controlled_variation_ = vec4(0.0); vec2 uv =
  <uv_source_expression>; <code>;
  <output_variable> = <vec4 expr>; }`. Grayscale sinks wrap as
  `vec4(vec3(v), 1.0)`, rgb as `vec4(v, 1.0)`. An `sdf2d` or `fill` sink
  calls `texgen_preview_sdf2d(v)` / `texgen_preview_fill(v)`, emitted after
  the defs: ports of Material Maker's `preview_sdf2d.gdshader` (distance
  bands, red inside, blue outside, the `preview_size` term fixed at 256) and
  `preview_fill.gdshader` (a hash color per fill cell, black where the fill
  is zero). Function name, output
  variable and uv source are options (defaults: `main`, `out_color`,
  `v_texcoord`).

## Performance notes / Known limitations
- **O(d^2) Shader_code merges.** `compose_node` returns a `Shader_code` by
  value at each recursion level, and each level re-merges its children's
  globals/uniforms/defs/code into a fresh accumulator (deduplicating globals
  and uniforms by linear scan). For a chain of depth `d` this copies and
  re-dedups O(d^2) in the worst case. Fine for current small graphs; if real
  graphs grow large, thread a single accumulator through the recursion and
  keep hashed dedup indexes (name->bool for uniforms, content-hash set for
  globals). Measure first - the string volume is small in practice.
- **Comment-blind parenthesis / $rnd scanning.** `find_matching_parenthesis`
  and `replace_rnd` treat the template text as bare GLSL: a `)` (or a `$rnd(`)
  living inside a `//` or `/* */` comment in a coordinate/argument expression
  is not skipped, so it can break parenthesis matching or argument extraction.
  Material Maker has the same limitation. Node authors must keep comments out
  of expression templates that flow through input coordinates or $rnd
  arguments.
- **Substitution inside comments.** `replace_variables` substitutes `$name`
  inside `//` and `/* */` comments, as Material Maker does (`gen_shader.gd`
  `replace_variables`). An occurrence there that does not resolve (an
  unknown name, an input without coordinates or without a sampler source)
  is written as its plain name, without the `(error: ...)` marker that the
  editor takes for a composition failure; Material Maker writes the marker
  into the comment.
- **Right-to-left `replace_variables` shuffle.** Each resolved `$` prepends the
  processed suffix to a growing `tail` string (`tail = head.substr(...) +
  tail`), an O(n) copy per occurrence, so a template with `k` variables is
  O(n*k). The right-to-left order is load-bearing (an appended substitution -
  e.g. the `$seed` injected into an expanded enum `$rnd` fragment - is
  re-scanned in place), so a segment-and-join rewrite must preserve that exact
  re-scan semantics. Left as-is: templates are short and this is not a
  measured hot path.

## Dependencies
- **erhe libraries:** `erhe::verify` (private)
- **External:** `fmt` (private)
- Deliberately does NOT depend on `erhe::graph` or `erhe::graphics`: texgen
  has its own tiny compose-time DAG model; the editor bridges from its node
  graph, and GPU work stays in graphics tests / editor code.

## Notes
- Composition runs on edits, not per frame, so normal allocation is fine
  here (the no-runtime-alloc discipline does not apply).
- Tests: `src/erhe/texgen/test/` (`erhe_texgen_tests`, gated behind
  `ERHE_BUILD_TESTS`), pure string assertions, includes byte-exact golden
  assemblies. Test-local descriptors live in `test/test_descriptors.hpp`.
- GLSL ported from Material Maker carries an MIT attribution comment
  (`common_library.cpp`, conversion table in `value_type.cpp`).

## Future work

- Uniform-array gradient and curve control points. The control points are
  baked into the emitted helper as GLSL constants, so a value edit
  recomposes and recompiles. Emitting them as std140 uniform-array members,
  as float and color parameters are, lets a value edit skip the recompile;
  a structural edit still recompiles. It costs an array-uniform layout and
  an upload path, and it would carry the point-list parameters too.
- Composition performance, measured first: the O(d^2) `Shader_code` merge
  (one accumulator threaded through the recursion, hashed de-duplication)
  and the O(n*k) right-to-left `replace_variables` shuffle, whose re-scan
  order is load-bearing ("Performance notes / Known limitations").
