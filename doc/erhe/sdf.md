# erhe_sdf

Stability: experimental

## Purpose
Signed distance function (SDF) library: a function object per primitive or
operation, a descriptor table that drives the geometry graph node and the
GLSL emitter, and the GLSL source emitter for the raymarched preview.
Always built (not gated by `ERHE_VOXEL_LIBRARY`). The design is in
doc/plans/geometry_graph/sdf3d.md.

## Key Types
- `Sdf_function` -- immutable tree node shared through
  `std::shared_ptr<const Sdf_function>`. `evaluate(positions, distances, ids,
  scratch)` fills a batch of distances and, when `ids` is not empty, the
  material ids (the id of the nearest primitive by the Material Maker boolean
  rules; 0 for a tree without a color node). `get_lipschitz(centers, radii,
  bounds, scratch)` bounds the gradient length over each sphere
  (`centers[i]`, `radii[i]`), infinity where the function is discontinuous
  there; a domain operation with local bound `L_t` queries its child on
  (`T(centers[i])`, `L_t * radii[i]`). `get_bounds()` is a
  conservative box of the negative region; an invalid (default) `Aabb` means
  unbounded, and an empty intersection is a zero-size box. `is_exact()` is
  true for a true distance on both sides, `get_dimension()` is 3, or 2 for a
  profile that reads `positions.xy`. A profile's `get_bounds()` is its box
  in the xy plane with the z extent [0, 0]; the bounds test of a profile
  compares the xy coordinates only. `emit_glsl(Sdf_glsl_emitter&)` writes
  the GLSL form. `evaluate_point()` is the single-point form for cold code.
  `get_clamp_distance()` is the trusted band ("Trusted band").
- Bounds helpers -- `is_unbounded()`, `bounds_union()`,
  `bounds_intersection()`, `bounds_grown()`, `bounds_transformed()`; each
  keeps an unbounded operand unbounded (intersection returns the other
  operand).
- `Sdf_scratch` -- per-thread stack of reusable `std::vector<glm::vec3>` and
  `std::vector<float>` buffers. `Sdf_scratch::Vec3_buffer` and
  `Sdf_scratch::Float_buffer` acquire a buffer of a given size in their
  constructor and release it in their destructor (scoped, last in first
  out); a buffer grows only and is handed out as a span of the requested
  size, so steady-state batches neither allocate nor refill. Each
  evaluating thread owns one scratch and passes it down the tree.
- `Sdf_function_descriptor` -- one record per node type: `name` (the
  Material Maker name, also the factory type name), `label`, `group`,
  `inputs` (`Sdf_input_descriptor`: name, label, `Sdf_link_mode` single or
  multi link, `Sdf_accepted_dimension`), `parameters`
  (`Sdf_parameter_descriptor`: name, label, `Sdf_parameter_type` float /
  vec3 / int / enum / bool / polyline, default `Sdf_parameter_value`, range,
  step, enum labels; built with `make_float_parameter()`,
  `make_vec3_parameter()`, `make_int_parameter()`, `make_enum_parameter()`,
  `make_bool_parameter()`, `make_polyline_parameter()`), `make` and
  `sample_sets`.
- Polyline parameters -- `polyline_value` holds a closed polyline
  (`std::vector<glm::vec2>`, the last point joining the first). The editor
  node fills it from the captured curve; it has no widget and is not
  serialized. The descriptor's default is a closed polyline, so the table
  suites and the cross-check cover the function without a curve.
  `Sdf_parameter_values::get_polyline()` reads it.
- `Sdf_make_function` -- `make(inputs, parameters)` builds the tree node
  from the input trees (in descriptor order; a null entry is unconnected) and
  an `Sdf_parameter_values`. `get_sdf_input(inputs, index)` returns the
  input or, for an unconnected one, `make_sdf_unconnected_input()` (Material
  Maker's distance 100, id 0, unbounded).
- `Sdf_parameter_values` -- the values of one node in descriptor order,
  constructed with the defaults; getters and `set_value()` by parameter
  name (an unknown name is a fatal error).
- `Sdf_sample_set` -- parameter overrides (`Sdf_parameter_override`) and
  `Sdf_sample_point`s (position, expected distance, expected id), worked out
  from the closed form with the test inputs connected.
- `get_sdf_function_descriptors()`, `find_sdf_function_descriptor(name)` --
  the table, assembled once from one registration function per source file
  (`sdf_registration.hpp`): `register_sdf_exemplars`,
  `register_sdf_primitives`, `register_sdf_operations`,
  `register_sdf_repeat`, `register_sdf_profiles`, `register_sdf_from_curve`.
- `Sdf_glsl_emitter`, `Sdf_glsl_program` -- the GLSL form of a tree ("GLSL
  emitter").

## Descriptors
| Source file | Descriptors |
|---|---|
| `sdf_exemplars.cpp` | `sdf3d_sphere`, `sdf3d_box`, `sdf3d_torus`, `sdf3d_boolean`, `sdf3d_smoothboolean`, `sdf3d_translate`, `sdf3d_rotate`, `sdf3d_scale`, `sdf3d_twist` |
| `sdf_primitives.cpp` | `sdf3d_capsule`, `sdf3d_cylinder`, `sdf3d_ellipsoid`, `sdf3d_plane`, `sdf3d_cone`, `sdf3d_cone2`, `sdf3d_octahedron`, `sdf3d_box_frame`, `sdf3d_cut_sphere`, `sdf3d_hex_prism`, `sdf3d_link`, `sdf3d_pyramid`, `sdf3d_solid_angle`, `sdf3d_angle` |
| `sdf_operations.cpp` | `sdf3d_morph`, `sdf3d_scale_xyz`, `sdf3d_elongation`, `sdf3d_rounded`, `sdf3d_color`, `sdf3d_bend` |
| `sdf_repeat.cpp` | `sdf3d_repeat`, `sdf3d_circle_repeat`, `sdf3d_fbm` |
| `sdf_profiles.cpp` | `sdf2d_circle`, `sdf2d_box`, `sdf2d_ngon`, `sdf3d_revolution`, `sdf3d_extrusion` |
| `sdf_from_curve.cpp` | `sdf2d_from_curve` |

Parameter names, ranges and enum labels are Material Maker's; defaults are
the values Material Maker places a node with. Boolean input `in1` (a) is
single-link and `in2` (b) multi-link; subtraction is a minus b. The ids
follow the `.mmg` code: union and intersection take the id of the operand
that gives the distance, plain subtraction the id of b, smooth subtraction
the id of a. A smooth boolean with `k` 0 is the plain boolean's distance.

What each descriptor beyond the exemplars computes, where it is not plain
from its Material Maker name; "inexact" means `is_exact()` is false: the
value bounds the distance and is not the distance itself:

- `sdf3d_capsule`: axis, length l, end radii r0 and r1 (r0 at the negative axis end); a true distance when r0 equals r1.
- `sdf3d_cylinder`: capped cylinder along axis (default Y), length l is the half length, radius r.
- `sdf3d_ellipsoid`: sizes sx, sy, sz; a bound, not a distance.
- `sdf3d_plane`: signed distance to the plane through the origin, normal along axis (default X); unbounded.
- `sdf3d_cone`: infinite cone, axis from +X to -Z (default -Z), angle in degrees; unbounded.
- `sdf3d_cone2`: finite cone with apex at y = -h/2 and base radius r at y = +h/2.
- `sdf3d_octahedron`: octahedron of size r.
- `sdf3d_box_frame`: box frame with half sizes sx, sy, sz, bar thickness t and rounding r.
- `sdf3d_cut_sphere`: sphere of radius r cut by a plane; amount h 0..1 sets the cut height from -r to r, the part above stays.
- `sdf3d_hex_prism`: hexagonal prism, hexagon in xy with radius r, half height h along z.
- `sdf3d_link`: chain link, length le, major radius R, minor radius r.
- `sdf3d_pyramid`: square pyramid along axis, half width b, height r (base at +r, apex at -r on the axis); inexact, the value jumps at the base plane as in Material Maker.
- `sdf3d_solid_angle`: ball of radius r cut by a cone of angle a around +y (a bound, not a distance).
- `sdf3d_angle`: wedge between the plane y = 0 and the plane rotated by (angle - 180) degrees about axis; unbounded.
- `sdf3d_morph`: mix of two functions by amount (0..1); bounds are the union; inexact; id 0.
- `sdf3d_scale_xyz`: non-uniform scale s * (sx, sy, sz), each factor at least 0.001; distance times the smallest factor; inexact.
- `sdf3d_elongation`: p - clamp(p, -abs(v), abs(v)); bounds grown per axis by abs(v); inexact.
- `sdf3d_rounded`: distance minus r; takes a 2D or a 3D function; bounds grown by r; keeps the child's exactness.
- `sdf3d_color`: sets the material id (int parameter id, 0..7, group "Material id") and passes the child's distance, bounds, exactness and Lipschitz bound through; the id is a parameter slot, so an edit keeps the GLSL source hash; takes a 2D or a 3D function.
- `sdf3d_bend`: rotates xy about z by r * x; inexact.
- `sdf3d_repeat`: tiles the child in xy cells of 1/rx by 1/ry, z passes through, each cell rotated by hashed random angles scaled by r; seed; unbounded, inexact.
- `sdf3d_circle_repeat`: c copies around the z axis; bounds are the child box revolved around z; inexact.
- `sdf3d_fbm`: adds or subtracts octaves of hashed-radius sphere lattices (iterations, smoothness, scaling, seed); bounds grown by 2|scaling| + smoothness/2; inexact, id 0.
- `sdf2d_ngon`: regular polygon of n sides (radius, rotation, center); exact with Lipschitz 1 for an integer n; a fractional n leaves a partial sector whose seam is a jump (infinite bound across it), inexact.
- `sdf3d_revolution`: the profile at (distance from the axis - d, position along the axis); the map is 1-Lipschitz, so the bound is the child's; inexact (a profile that crosses the axis).
- `sdf3d_extrusion`: the profile extruded to half length d along the axis, combined as a box's two axes; exact when the child is, bound max(child, 1).

## Test inputs
`make_sdf_test_input(index, dimension)` builds the exact children the
table suites connect to a descriptor's inputs: input 0 a box with half
extents (0.4, 0.3, 0.2) at the origin, id 1; input 1 a sphere of radius 0.3
at (0.5, 0, 0), id 2; each further input the sphere moved by 0.5 in y, id
index + 1. With dimension two they are the rectangle and the circle in the
xy plane. Sample points of descriptors with inputs are worked out with these
children. An input that accepts any dimension (`sdf3d_boolean`,
`sdf3d_smoothboolean`, `sdf3d_rounded`, `sdf3d_translate`) gets 3D children
unless the sample set states `input_dimension = Sdf_accepted_dimension::two`;
`make_sdf_test_inputs(descriptor, sample_set)` builds the children of every
input for a sample set (null: the defaults).

## 2D profiles
A profile reads `positions.xy` and is centered on the origin. The nodes that
accept either dimension take the dimension of their inputs
(`Sdf_boolean::get_dimension()` follows input a, or b when a is unconnected);
for a 2D child their bounds keep the z extent [0, 0] and `sdf3d_translate`
drops its z translation. `sdf3d_revolution` and `sdf3d_extrusion` map a
position to the profile coordinates with the `axis` swizzle of their `.mmg`
(`yzx`, `xzy`, `xyz`) and output dimension 3.

`sdf2d_from_curve` has one polyline parameter, `points`: a closed polyline of
3 to `sdf_polyline_max_points` (64) points, the last joining the first. Its
distance is exact (Lipschitz 1, negative inside, either winding): the nearest
edge gives the magnitude, and the parity of the edges the scan line +x from
the point crosses gives the sign; an edge counts when its lower end is at or
below the point and its upper end above it, so a vertex on the scan line
counts once. A zero-length edge measures to its start. The bounds are the
points' box with the z extent [0, 0], the id 0. The GLSL form reads the count
from an int slot and the points two per `vec4` from a 32-slot array, and its
loop stops at the count. The sample sets are a convex square (the default),
a clockwise L, a notched square whose probes lie on the scan lines of its
vertices, and a regular polygon of 64 points that fills the GLSL array.

## Trusted band
`get_clamp_distance()` is the trusted band `T` of a node: where
`abs(value) < T` the value is the one the tree would give without the clamp
of its grid leaves (`Grid_function`, `doc/erhe/voxel.md`); where
`abs(value) >= T` the clamp-free value has the same sign and a magnitude of
at least `T`. A tree with no clamped leaf reports infinity. A node computes
its band from its children's:

| Node | Trusted band |
|---|---|
| Domain operations (translate, rotate, twist, bend, elongation, repeat, circle repeat, revolution) | the child's: the value is the child's at a mapped point |
| `sdf3d_scale`, `sdf3d_scale_xyz` | the child's times the factor (the smallest factor) |
| `sdf3d_extrusion` | the child's: `max(w.x, w.y)` keeps a plateau of `w.x` a plateau or takes the exact `w.y` |
| `sdf3d_boolean` | the smaller of the children's (`clamp_distance_min()`) |
| `sdf3d_smoothboolean` | the smaller of the children's minus `5 k / 4`: the blend lies up to `k / 4` from the minimum and reads the other operand up to `k` above it |
| `sdf3d_rounded` | the child's minus `abs(r)` (`clamp_distance_shrunk()`) |
| `sdf3d_color` | the child's |
| `sdf3d_fbm` | add: the child's minus `2 abs(scaling) + smoothness / 2`, the most an octave sum lowers the value; subtract: 0, the carved interior reads the plateau |
| `sdf3d_morph` | the child's at amount 0 or 1; otherwise 0 when a child is clamped: a mix of a plateau and any other value can be anywhere |

A band of 0 or less means the node's parameters use the band up: its values
near the surface come from the clamp plateau, and its bounds can miss the
negative region (a rounding wider than the band makes the plateau
negative). The editor node then gives no output and warns
(`doc/editor/geometry_nodes.md` "SDF functions"); `Grid::from_function()`
requires a band above 0.

## GLSL emitter
`Sdf_glsl_emitter::emit(root)` returns an `Sdf_glsl_program`: `source`,
`source_hash` (`sdf_glsl_hash()`, FNV-1a of the source), `parameter_slots`,
`over_capacity` and `unsupported`. The source holds the library functions, one function
`vec2 sdf_node_<n>(vec3 p)` (distance, id) per tree node, and
`vec2 sdf_map(vec3 p)` that calls the root. Every node function returns the
id; a node without ids returns 0, as `evaluate()` does.

`emit(root, options)`: `Sdf_glsl_emit_options::name_suffix` is appended to
every `sdf_node_<n>` and to `sdf_map` (it may hold a `$` variable the caller
substitutes later), and `slot_array` (default
`sdf_parameters.slots`) is the GLSL `vec4` array the slot expressions read;
the defaults give the raymarch preview's source. `library_functions` lists
each `global` text under its name, and `source` is those texts followed by
`function_source`. Library names that the texture graph also defines with
other text carry the prefix `sdf3d_`; `Sdf_texgen_names.no_collisions`
guards this.

A node's `emit_glsl()` writes its function through the emitter:
`emit_child(child)` returns the name of a child's function and emits it on
first use, so a shared subtree (the same `Sdf_function` object) is emitted
once; functions are numbered in post order. `add_library_function(name,
text)` adds Material Maker `global` text once per name;
`find_library_function(prefix)` returns the first name added with the
prefix (empty when none), for a node whose library texts exclude each
other.
`add_float_parameter()`, `add_vec3_parameter()` and `add_int_parameter()`
place a value in the parameter block and return the GLSL expression that
reads it; `set_body()` gives the statements of the function, with `p` its
argument. `add_vec4_array_parameter(values, capacity)` places a run of
`capacity` contiguous `vec4` slots (the values, padded with zeros) and
returns an `Sdf_glsl_array_parameter` (`first_slot`, `capacity`) whose
`get_element(index)` is the GLSL expression of the slot at a GLSL int
index, for a loop in the body. The fixed capacity keeps the source
independent of the value count; the count goes in with
`add_int_parameter()`. A polyline of up to 64 points packs two points per
slot (`xy`, `zw`) in 32 slots.

The parameter block is the uniform block `sdf_parameters` with the member
`vec4 slots[256]` (`c_sdf_glsl_parameter_block`,
`c_sdf_glsl_parameter_member`, `sdf_glsl_parameter_capacity`); the consumer
declares it. Slots are allocated in emission order: a `vec3` takes a slot of
its own, `float` and `int` (as its bits, read with `floatBitsToInt`) share
slots four to a slot. Enum and bool parameters and the topology select the
source text, so a `float` / `vec3` / `int` edit changes only
`parameter_slots`, never `source` or `source_hash`. A tree that needs more
than 256 slots sets `over_capacity`; `parameter_slots` still holds every
slot.

A node without a GLSL form calls `set_unsupported(reason)` and still sets a
valid body; the program's `unsupported` then holds the first reason, and a
host shows it instead of compiling the source.

Reserved names: the emitted source declares globals only as library
functions (the Material Maker names, kept as they are), `sdf_node_<n>` and
`sdf_map`; every node-local variable stays inside its node function. A host
shader that appends the source names each of its own globals (functions,
constants, inputs, outputs, blocks other than `sdf_parameters`) with the
prefix `sdf_host_`, and no library function name starts with `sdf_host_` or
`sdf_node_`. A host function body calls only `sdf_map` and `sdf_host_*`
functions, so its local names cannot hide one it calls.
The lit SDF variant of `standard.frag` (`doc/erhe/shader_variants.md` "SDF
raymarch") is a host whose globals carry no `sdf_host_` prefix; the
`Sdf_lit.compiles` GPU test builds it for every descriptor's function, and a
name of the emitted source that collides with a `standard.frag` global is
resolved by an `erhe_` prefix on the `standard.frag` global.
Globals that start with `pnanovdb_`, `PNANOVDB_`, `NANOVDB_`,
`erhe_pnanovdb_` or `ERHE_PNANOVDB_` belong to the included grid files, and the block name
`sdf_buffer` belongs to the emitter; no library function, host global or
node-local name uses them. The emitter does not check names;
`Sdf_glsl_emit.buffer_reserved_prefixes_not_used_by_descriptors` checks every
descriptor's source.

Buffer data: `add_buffer_data(data)` attaches an immutable word buffer
(`make_sdf_glsl_buffer_data`, which gives it a unique id) and returns the
GLSL int expression of its first byte offset, held in an int parameter
slot, so neither the source nor its hash depends on the offset or the
contents. The same data object gets one entry; entries start at multiples
of 8 words. The program lists `buffer_entries`, `buffer_word_count`,
`buffer_key` (FNV-1a over the entry ids in emission order, 0 with no entry)
and `over_buffer_capacity` (more than `sdf_glsl_buffer_capacity_bytes`,
2^27). The consumer declares the read-only block `sdf_buffer` with
`uint words[]`. The producer is `erhe::voxel::Grid_function`
(`doc/erhe/voxel.md` "Grid function"); its library text includes
`erhe_pnanovdb.glsl`, so a host compiling a program with buffer entries
puts `res/shaders` on its include paths.

The exemplar GLSL is the `.mmg` code: `box3d`, `sdTorus` with the `axis`
swizzle, `sdf3dc_union` / `sdf3dc_sub` / `sdf3dc_inter`, the
`sdf3d_smooth_*` functions and `rotate` of `rotate.mmg` for `sdf3d_twist`. The
deviations follow the C++ form: the smooth booleans compute their weight with
`sdf_smooth_weight()`, which takes the limit at `k` 0 as the C++ does;
`sdf3d_rotate` multiplies by the evaluation matrix, passed as three `vec3`
slots; `sdf3d_scale` reads the clamped factor.

## Tests
`erhe_sdf_tests` iterates the table in two value-parameterized suites named
by descriptor (`--gtest_filter='*Sdf_descriptor.*/<name>'`), for the
defaults and the parameters of every sample set:

- `Sdf_descriptor.values` -- the sample points (distance within 1e-5, id
  equal); a batch equals point-by-point evaluation, with and without ids.
- `Sdf_descriptor.bounds_and_lipschitz` -- negative samples of a seeded
  random point set lie in `get_bounds()`; finite differences of point pairs
  in spheres of radius 0.02, 0.1 and 0.4 stay under `get_lipschitz()`; an
  `is_exact()` function has unit gradient at 95 % of the points.

`Sdf_scratch.reuses_capacity` checks the buffer reuse;
`Sdf_parameter.bool_and_polyline_helpers` the bool and polyline parameters.

`Sdf_glsl_emit.*` (deviceless) checks that a shared subtree and a library
function are emitted once, that a parameter edit keeps source and hash and an
enum or topology edit changes the hash, that a tree over the capacity is
reported, that an array parameter takes contiguous zero-padded slots and a
change of its value count keeps the source, and that every descriptor emits
`sdf_map`.

`Sdf_glsl.cross_check` in `erhe_graphics_gpu_tests`
(`--gtest_filter='*Sdf_glsl.*/<name>'`) composes each descriptor, for the
defaults, every sample set and each other value of every enum and bool
parameter (one at a time over the defaults), with the test inputs into a
compute shader, evaluates 262144 seeded points in [-1, 1]^3 and compares
with `evaluate()`: distances within 1e-4 of the extent (2e-4) except at
discontinuities (a point where `get_lipschitz()` over the sphere of radius
2e-4 is infinite; at most 1 % of the points), ids equal except at ties (a
point whose CPU id changes within 2e-4 along an axis; at most 1 % of the
points). It logs samples per second of the CPU form (one thread, batches of
4096) and of the GPU form (the dispatch timed with its submit and wait).

## Dependencies
- erhe::math (PUBLIC)
- glm (PUBLIC)
- erhe::verify (PRIVATE)

## Third-party material
`material_maker_license.txt` holds the MIT license of Material Maker, whose
SDF functions are ported; each source file with ported code names it in its
header comment.
