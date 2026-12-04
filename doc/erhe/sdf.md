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
  rules; 0 for a tree without a color node). `get_lipschitz(centers, radius,
  bounds, scratch)` bounds the gradient length over each sphere (infinity
  where the function is discontinuous there). `get_bounds()` is a
  conservative box of the negative region; an invalid (default) `Aabb` means
  unbounded, and an empty intersection is a zero-size box. `is_exact()` is
  true for a true distance on both sides, `get_dimension()` is 3, or 2 for a
  profile that reads `positions.xy`. `emit_glsl(Sdf_glsl_emitter&)` writes
  the GLSL form. `evaluate_point()` is the single-point form for cold code.
- Bounds helpers -- `is_unbounded()`, `bounds_union()`,
  `bounds_intersection()`, `bounds_grown()`, `bounds_transformed()`; each
  keeps an unbounded operand unbounded (intersection returns the other
  operand).
- `Sdf_scratch` -- per-thread stack of reusable `std::vector<glm::vec3>` and
  `std::vector<float>` buffers. `Sdf_scratch::Vec3_buffer` and
  `Sdf_scratch::Float_buffer` acquire a buffer of a given size in their
  constructor and release it in their destructor (scoped, last in first
  out); capacity is kept, so steady-state batches allocate nothing. Each
  evaluating thread owns one scratch and passes it down the tree.
- `Sdf_function_descriptor` -- one record per node type: `name` (the
  Material Maker name, also the factory type name), `label`, `group`,
  `inputs` (`Sdf_input_descriptor`: name, label, `Sdf_link_mode` single or
  multi link, `Sdf_accepted_dimension`), `parameters`
  (`Sdf_parameter_descriptor`: name, label, `Sdf_parameter_type` float /
  vec3 / int / enum / bool, default `Sdf_parameter_value`, range, step, enum
  labels; built with `make_float_parameter()`, `make_vec3_parameter()`,
  `make_int_parameter()`, `make_enum_parameter()`), `make` and
  `sample_sets`.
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
- `Sdf_glsl_emitter` -- receives the GLSL form of a tree.

## Descriptors
| Source file | Descriptors |
|---|---|
| `sdf_exemplars.cpp` | `sdf3d_sphere`, `sdf3d_box`, `sdf3d_torus`, `sdf3d_boolean`, `sdf3d_smoothboolean`, `sdf3d_translate`, `sdf3d_rotate`, `sdf3d_scale`, `twist` |

Parameter names, ranges and enum labels are Material Maker's; defaults are
the values Material Maker places a node with. Boolean input `in1` (a) is
single-link and `in2` (b) multi-link; subtraction is a minus b. The ids
follow the `.mmg` code: union and intersection take the id of the operand
that gives the distance, plain subtraction the id of b, smooth subtraction
the id of a. A smooth boolean with `k` 0 is the plain boolean's distance.

## Test inputs
`make_sdf_test_input(index, dimension)` builds the exact children the
table suites connect to a descriptor's inputs: input 0 a box with half
extents (0.4, 0.3, 0.2) at the origin, id 1; input 1 a sphere of radius 0.3
at (0.5, 0, 0), id 2; each further input the sphere moved by 0.5 in y, id
index + 1. With dimension two they are the rectangle and the circle in the
xy plane. Sample points of descriptors with inputs are worked out with these
children.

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

`Sdf_scratch.reuses_capacity` checks the buffer reuse.

## Dependencies
- erhe::math (PUBLIC)
- glm (PUBLIC)
- erhe::verify (PRIVATE)

## Third-party material
`material_maker_license.txt` holds the MIT license of Material Maker, whose
SDF functions are ported; each source file with ported code names it in its
header comment.
