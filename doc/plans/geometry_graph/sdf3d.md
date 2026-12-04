# Analytic 3D SDF nodes in the geometry graph

Status: proposed

Revised 2026-12-04. "Execution" is the run-book for the session that builds
it.

## Rulings

User, 2026-12-04:

- The integer hash of D4 (no Material Maker look match for `sdf3d_fbm` and
  repeat randomness), leaving out `variations`, and the head-light and
  id-palette preview shading are accepted; each is easy to amend later.
- Phase 9 (material ids, D9) is future work: a new facet attribute is the
  likely route; unit 9a is not part of this run.
- The cross-build asset debt of D1 (a graph with `sdf_rasterize` dropped
  on a `none` build) is future work, outside this plan.
- The license file location of D12 is accepted.

This plan extends the SDF node section of `doc/editor/geometry_nodes.md` and
`doc/erhe/voxel.md`. It brings the Material Maker `sdf3d` node family
(`doc/editor/texture_graph.md` "3D SDF + raymarching" row; sources in
`<material-maker>/addons/material_maker/nodes/`: `sdf3d_*.mmg`, `twist.mmg`,
the 2D shapes `sdcircle.mmg`, `sdbox.mmg`, `sdngon.mmg`, and
`preview_sdf3d.gdshader`) into the geometry graph, where its result is a
mesh and a raymarched preview. It is the "implicit-function node" of
`doc/plans/geometry_graph/openvdb_sdf.md` "Later ideas", worked out.

## Fit

A Material Maker `sdf3d` value is a function `float f(vec3 p)` composed as
GLSL and consumed by a raymarcher. The geometry graph has the consumer side
of a mesh pipeline: `erhe::voxel::Grid` (narrow-band level set) with
`sdf_mesh`, `sdf_boolean`, `sdf_offset`, `sdf_smooth` and `voxelize`. This
plan adds the function as a pin value, one node that samples a function into
a grid, and a raymarcher that shows a function without a grid.

## Design

### D1 Library placement and the function payload

| Library | Built | Holds | Depends on |
|---|---|---|---|
| `erhe::sdf` (new, `src/erhe/sdf/erhe_sdf/`) | always | `Sdf_function`, `Sdf_scratch`, the tree node classes, the descriptor table (D5), GLSL emission (D10) | `erhe::math`, glm |
| `erhe::voxel` | `ERHE_VOXEL_LIBRARY=openvdb` | `Grid::from_function` (D3), the batch `Grid::sample`, the grid-backed function (D8) | `erhe::sdf` (PUBLIC), OpenVDB, TBB |

The function math, its GLSL and the preview need no OpenVDB, and three
users run without it: Android / Quest builds (`ERHE_VOXEL_LIBRARY` is forced
to `none` there), the raymarched preview (D11) and the later texture-graph
and field users ("Later"). `erhe::voxel` stays a library that exists only
with OpenVDB, so its one gate (the `add_subdirectory`) is unchanged and no
source file in it is conditionally compiled. `erhe::sdf` has its own
deviceless test executable `erhe_sdf_tests` and its own document in
`doc/erhe/`.

`erhe::sdf::Sdf_function` is an immutable expression tree shared through
`std::shared_ptr<const Sdf_function>`. It flows on pin key
`Geometry_pin_key::sdf_function` (12) as a `Geometry_payload::Variant`
alternative with accessor `get_sdf_function()`; both are unconditional. A
function node's `evaluate()` builds one tree node that references the trees
on its inputs; that is the node's whole cost. Trees are graph topology plus
parameter values, so they are never serialized and need no hook in the
shadow-clone snapshot, as grids (`doc/editor/geometry_nodes.md` "SDF").

Multi-link accumulation on an `sdf_function` pin is a union (minimum) into a
new tree node, matching the `sdf` pin.

In a build without OpenVDB the function nodes and the preview work and the
conversion nodes (`sdf_rasterize`, `sdf_function_from_grid`) are absent; a
graph asset that contains one meets the "Known debt: cross-build asset
compatibility" of `doc/plans/geometry_graph/openvdb_sdf.md`.

### D2 The function interface

```
class Sdf_function
{
public:
    virtual void evaluate(
        std::span<const glm::vec3> positions,
        std::span<float>           distances,
        std::span<float>           ids,      // empty when the caller needs distances only
        Sdf_scratch&               scratch
    ) const = 0;
    // Bound on the gradient length over the sphere (centers[i], radii[i]);
    // infinity where the function is discontinuous inside the sphere.
    virtual void get_lipschitz(
        std::span<const glm::vec3> centers,
        std::span<const float>     radii,
        std::span<float>           bounds,
        Sdf_scratch&               scratch
    ) const = 0;
    virtual auto get_bounds   () const -> erhe::math::Aabb; // empty Aabb = unbounded
    virtual auto is_exact     () const -> bool;             // a true distance on both sides
    virtual auto get_dimension() const -> int;              // 3, or 2 for a profile (D6)
    virtual void emit_glsl    (Sdf_glsl_emitter& emitter) const = 0; // D10
};
```

- A primitive fills `distances` from `positions`. A domain operation writes
  transformed positions into a buffer taken from `scratch` and evaluates its
  child on that buffer. A combiner evaluates each child into scratch buffers
  and combines them.
- `Sdf_scratch` is a per-thread stack of `std::vector` buffers that keeps its
  capacity between batches; each rasterizer thread (D3) owns one.
- `ids` carries the Material Maker `sdf3dc` color index: the id of the
  nearest primitive, chosen by the same rule as the `.mmg` boolean code. erhe
  has one function type; a function that has passed through no `sdf3d_color`
  node reports id 0.
- The C++ code runs on the CPU evaluation worker and is the reference; the
  GLSL of D10 is checked against it.

`get_lipschitz` takes the region because the bound of a deformation depends
on where it is evaluated. A domain operation with local bound `L_t` over the
sphere queries its child on the sphere (`T(centers[i])`, `L_t * radii[i]`),
one radius per center, and returns `L_t * child`.

| Node kind | Local Lipschitz bound | `is_exact` |
|---|---|---|
| Primitives marked exact in the table (sphere, box, torus, capsule, ...) | 1 | true |
| Primitives that are bounds (ellipsoid, and any whose finite-difference test shows it) | the constant the table states | false |
| `sdf3d_translate`, `sdf3d_rotate`, `sdf3d_scale`, `sdf3d_rounded` | child | child |
| `sdf3d_boolean`, `sdf3d_smoothboolean`, `sdf3d_morph` | largest child (the smooth minimum's gradient is a convex mix of the children's) | false |
| `sdf3d_scale_xyz` | child (Material Maker multiplies the distance by the smallest scale factor) | false |
| `sdf3d_elongation` | child | false |
| `twist` | `(1 + abs(a) * rho) * child`; `a` the twist in radians per unit, `rho` the largest distance of the sphere from the axis | false |
| `sdf3d_bend` | `(1 + abs(r) * rho) * child`; `rho` the largest `length(p.xy)` over the sphere | false |
| `sdf3d_repeat`, `sdf3d_circle_repeat` | infinity when the sphere crosses a cell or sector boundary or the repeat axis; else child on the mapped sphere | false |
| `sdf3d_fbm` | infinity (the noise lattice is discontinuous away from the surface) | false |
| `sdf_function_from_grid` (D8) | 1 | false (clamped to the band) |

`get_bounds()` is a conservative box of the negative region:

| Node | Bounds |
|---|---|
| Primitive | analytic; unbounded for `sdf3d_plane`, `sdf3d_cone`, `sdf3d_angle` |
| `sdf3d_boolean` union, `sdf3d_morph` | union of the children |
| `sdf3d_boolean` intersection | intersection of the children |
| `sdf3d_boolean` subtraction | the operand that is kept (input a) |
| `sdf3d_smoothboolean` union | union of the children, each grown by `k / 4` (the polynomial smooth minimum lies up to `k / 4` below the minimum) |
| `sdf3d_smoothboolean` intersection, subtraction | as the plain boolean (the smooth maximum lies above the maximum) |
| Rigid transform, scale | the transformed box |
| `sdf3d_rounded`, `sdf3d_elongation` | child grown by the parameter |
| `twist`, `sdf3d_bend` | the box of the child's bounding cylinder around the axis (twist); the box of the bent child box's corners and edge extremes (bend) |
| `sdf3d_fbm` | child grown by `2 * abs(scaling) + smoothness / 2` |
| `sdf3d_repeat`, an unconnected input | unbounded |
| `sdf3d_circle_repeat` | the child box revolved around the axis |

A growth amount is exact under an exact child. Under a child that is only a
bound it can fall short; the clip report of D3 shows it.

### D3 Rasterizing a function into a grid

`Grid::from_function(create_info, function, box)` in `erhe::voxel`, and the
node `sdf_rasterize` (function in; `sdf` out and a `clipped` bool out) over
it. The node has the shared `Sdf_create_parameters` voxel size and a bounds
box (center, size) with an "auto" toggle: auto uses `get_bounds()` grown by
the narrow band plus one voxel, and the explicit box when the function is
unbounded. The node's warnings derive from its payloads: "unbounded
function, using the box" from the input function, "shape clipped by the box"
from the `clipped` output.

The rasterized function is `g = max(f, box_distance)`, where `box_distance`
is the exact distance to the box shrunk inward by the narrow band. The zero
set of `g` is closed inside the sampled region for every `f`, so the sign
flood fill and `volumeToMesh` see a closed surface: an unbounded function or
a too-small box gives a shape cut flat at the box, never an open band.
`clipped` is true when a voxel within one voxel of the surface takes its
value from `box_distance` where `f` is negative.

Steps of `from_function`:

1. Cover the box with blocks of 32^3 voxels aligned to the OpenVDB leaf
   lattice. In one batch, evaluate `g` at the block centers and
   `get_lipschitz` over the blocks' bounding spheres (radius `R`, the half
   diagonal). A block is kept when `abs(g) <= L * (R + background)`.
2. Split each kept block into its 64 leaves (8^3 voxels) and repeat the test
   at the leaf centers with the leaf radius.
3. For each kept leaf, evaluate its 512 voxel centers in one batch. The band
   is `abs(g) < L * background` with the leaf's `L` (every voxel when `L`
   is infinite); a leaf with a voxel in the band is written as `g / L`
   clamped to +/- background.
4. Steps 1 - 3 run under `tbb::parallel_for` over the 32^3 blocks, each
   thread filling its own tree; the trees are merged afterwards.
5. Sign-flood-fill and prune the grid. When `is_exact()` is false or the
   result is clipped, rebuild the level set
   (`openvdb::tools::levelSetRebuild`) so the grid holds a true distance
   for `sdf_offset` and `sdf_smooth`.

The sample count is proportional to the surface area in voxels where the
bound is finite, and to the volume of the box where it is infinite
(`sdf3d_fbm`, the cell boundaries of the repeats).

### D4 Coordinates, units and deviations from Material Maker

A function is in the graph's local space in world units, Y up, like the
existing grid creators. Material Maker's parameter values, defaults, ranges
and `axis` enums are kept as they are (its shapes fit the unit cube around
the origin). Deviations, each stated in the descriptor's source comment:

| Subject | erhe |
|---|---|
| Profile plane | `sdf3d_revolution` and `sdf3d_extrusion` and the 2D shapes drop Material Maker's `+0.5` uv offset: a profile is centered on the origin |
| Boolean operands | input a is single-link, input b multi-link (a union); subtraction is a minus b (`sdf3dc_sub(b, a)` in Material Maker's argument order) |
| Hash | `rand`, `rand3` and `rand31` are replaced by one integer hash (`sdf_hash`, PCG on `ivec3` lattice coordinates and the seed) with the same code in C++ and GLSL, so `sdf3d_fbm` and the `sdf3d_repeat` randomness give the same bits on the CPU and every GPU |
| Seed | a node with randomness has an `int` seed parameter; the `variations` toggle of the repeats (a per-cell seed for the child) is left out |
| `sdf3d_repeat` z | the z coordinate passes through (Material Maker computes `mod(z, 0)`, which GLSL leaves undefined) |
| Zero scale | `sdf3d_scale` and `sdf3d_scale_xyz` clamp each factor to at least 0.001 |
| `sdf3d_capsule` | the two end radii of erhe's `sdf_capsule` replace the `profile` curve parameter |

### D5 Descriptors and the one node class

`erhe::sdf` holds a table of `Sdf_function_descriptor` records, in the manner
of the texture graph's `erhe::texgen::Node_descriptor`:

- `name` (factory type name, the Material Maker name), `label`, `group`;
- `inputs`: function pins, each single-link or multi-link, each with the
  dimension it accepts (D6);
- `parameters`: `float`, `vec3`, `int`, `enum` (with value labels), `bool`,
  each with default, range and step, and `polyline` (a closed
  `std::vector<glm::vec2>` the node fills from a captured curve; no widget,
  not serialized; the descriptor's default polyline serves the tests);
- `make`: a function pointer that builds the tree node from the input trees
  and the parameter values;
- `sample_sets`: parameter overrides with fixed positions and their expected
  distances and ids under the `make_sdf_test_input()` children, for the
  table-driven tests.

The tree node class a descriptor builds implements the C++ evaluation, the
bounds, the Lipschitz bound and `emit_glsl`. Three test suites iterate the
table, so a new descriptor is covered without a new test function:

| Suite | Executable | Checks per descriptor |
|---|---|---|
| `Sdf_descriptor.values` | `erhe_sdf_tests` | `sample_sets`; a batch equals point-by-point evaluation |
| `Sdf_descriptor.bounds_and_lipschitz` | `erhe_sdf_tests` | negative samples of a seeded random point set lie in `get_bounds()`; finite differences stay under `get_lipschitz` of the enclosing sphere; an `is_exact` function has unit gradient |
| `Sdf_glsl.cross_check` | `erhe_graphics_gpu_tests` | D10 |

The editor's `Sdf_function_node` is one `Geometry_graph_node` subclass
instantiated per descriptor. It implements `imgui()` (drag widgets;
`imgui_index_stepper` of `graph_editor/graph_editor_widgets.hpp` with the
value label for an enum), `write_parameters` / `read_parameters`, the
property bridge, and the UsdShade form (`doc/erhe/usd_node_graphs.md`) once
for all descriptors. A `float` or `vec3` parameter also has an input pin of
the matching value key, as the existing SDF nodes have. The nodes sit in a
palette category "SDF Function" with their own pin color and are built in
every configuration; the conversion nodes compile under
`ERHE_VOXEL_LIBRARY_OPENVDB` in `sdf_nodes`.

### D6 2D profiles

`sdf3d_revolution` and `sdf3d_extrusion` take a Material Maker `sdf2d`
input. In erhe a profile is an `Sdf_function` with `get_dimension() == 2`
that reads `positions.xy`; it uses the same pin key, and a node given an
input of the wrong dimension shows a warning and outputs nothing. Profile
sources:

- `sdf2d_circle` (`sdcircle.mmg`), `sdf2d_box` (`sdbox.mmg`), `sdf2d_ngon`
  (`sdngon.mmg`), with `sdf3d_boolean`, `sdf3d_smoothboolean`,
  `sdf3d_rounded` and `sdf3d_translate` accepting either dimension;
- `sdf2d_from_curve`: the closed curve path of a scene curve node
  (`doc/editor/curves.md`), read from its baked table as a polyline in the
  curve's local xy plane, captured on the main thread as the external-item
  source nodes do. The polyline is a `polyline` parameter (D5); its GLSL
  reads the points from a run of `vec4` slots of the parameter block
  (`Sdf_glsl_emitter::add_vec4_array_parameter`, D10), up to 64 points
  packed two per slot, with the count as an `int` slot.

### D7 Node list

Every node below is a descriptor (D5). Names are Material Maker's.

| Group | Nodes |
|---|---|
| Primitives | `sdf3d_sphere`, `sdf3d_box`, `sdf3d_box_frame`, `sdf3d_capsule`, `sdf3d_cone`, `sdf3d_cone2`, `sdf3d_cut_sphere`, `sdf3d_cylinder`, `sdf3d_ellipsoid`, `sdf3d_hex_prism`, `sdf3d_link`, `sdf3d_octahedron`, `sdf3d_plane`, `sdf3d_pyramid`, `sdf3d_solid_angle`, `sdf3d_torus`, `sdf3d_angle` |
| Booleans | `sdf3d_boolean`, `sdf3d_smoothboolean` (these cover Material Maker's `_v` variadic forms), `sdf3d_morph` |
| Transforms | `sdf3d_translate`, `sdf3d_rotate`, `sdf3d_scale`, `sdf3d_scale_xyz` |
| Domain operations | `sdf3d_elongation`, `sdf3d_rounded`, `sdf3d_repeat`, `sdf3d_circle_repeat`, `twist`, `sdf3d_bend`, `sdf3d_fbm` (the `mode` enum covers `sdf3d_fbm2`) |
| From profiles | `sdf3d_revolution`, `sdf3d_extrusion` (each with the `axis` enum of the `2` variant), and the profile sources of D6 |
| Material id | `sdf3d_color` |
| Conversion (editor nodes, not descriptors) | `sdf_rasterize` (D3), `sdf_function_from_grid` (D8), `sdf_raymarch` (D11) |

`sdf3d_capsule2` and the `profile` curve of `sdf3d_capsule` arrive with the
2D Bezier editor widget of `doc/plans/curves.md`. The rest of the Material
Maker row stays in the texture graph's scope decision: `raymarching`,
`material_raymarching`, `raymarching_preview`, `variations_sdf3dc` and the
`tex3d_*` family produce images.

### D8 Grids as functions

`sdf_function_from_grid` wraps a grid as a function that returns
`Grid::sample()`; the function class lives in `erhe::voxel`. It lets a
voxelized mesh take part in `sdf3d_smoothboolean` and the domain operations.
Its distance is clamped to the narrow band, so the node reports the band
width, and a smooth boolean whose `k` exceeds it shows a warning.
`Grid::sample()` gets a batch form with one OpenVDB accessor per call for
this. Its GLSL reads the grid through PNanoVDB (D11, phase 8).

### D9 Material ids on the mesh

`sdf_material_ids` takes a geometry and a function and writes the function's
id, evaluated at each facet centroid, to a facet attribute; the graph output
node maps the attribute to material slots. Which facet attribute and how the
output node assigns materials per facet is decided when phase 9 starts, from
the state of "set material" in `doc/plans/geometry_graph/geometry_nodes.md`
"Further node types".

### D10 Where the function is evaluated: CPU for grids, GPU for the preview

Decision: `sdf_rasterize` samples on the CPU; the GPU evaluates the function
only in the raymarched preview (D11); one test checks the two forms of every
descriptor against each other. A GPU rasterize path is not built.

| Question | Finding | Weighs toward |
|---|---|---|
| Reaching the device from the evaluation worker | A command buffer belongs to the frame of the calling thread role (`doc/erhe/graphics.md` threading), and the evaluation worker is outside the frame bracket. The GPU jobs that read results back (`Pvs_bake_node`, `Lightmap_baker`) are stepped by the frame loop over several frames. A GPU rasterize is a job the worker posts and blocks on, one round trip of two or more frames per culling level | CPU |
| Latency of an edit | A parameter edit rebuilds the CPU tree at once. A composed shader recompiles (glslang, pipeline creation) on every topology or enum edit; the SPIR-V cache helps only for a source seen before | CPU for grids; acceptable for the preview, where parameters are uniforms |
| What bounds the run time | After sampling, the flood fill, `levelSetRebuild` and `volumeToMesh` run on the CPU in OpenVDB; NanoVDB's GPU builders are CUDA only (`doc/plans/geometry_graph/openvdb_sdf.md` V2). Sampling runs on all cores in batches. The cross-check test logs samples per second of both forms: on a Radeon 890M one CPU thread evaluates 0.8e8 (twist) to 1.6e9 (sphere), the GPU 6e8 - 1e9 timed around submit and wait | CPU |
| Transfer | A band of N voxels reads back 4 N bytes (about 25 MB for 6 million voxels) and is then inserted leaf by leaf on the CPU, the same insertion the CPU path does | neutral |
| Determinism | GPU results differ by driver and backend in the last bits (contraction, `sin` / `cos`), and a value that crosses zero or the band edge changes the voxel set and so facet counts. Graph tests and saved prepared results then depend on the GPU. The CPU result depends only on the build | CPU |
| Headless and tests | Compute works in the headless Vulkan tree (`erhe_graphics_gpu_tests`); `erhe_sdf_tests` and `erhe_voxel_tests` have no device. Android has no OpenVDB, so no grid to fill | CPU for grids |
| Lipschitz culling on the GPU | Needs a hierarchical dispatch with a readback or a compaction pass per level; the bounds of D2 are CPU code in any case | CPU |
| Raymarching | A pixel's march is 50 - 100 dependent evaluations with no readback; only the GPU does it at frame rate | GPU for the preview |

GLSL form:

- `emit_glsl` writes one GLSL function per tree node into an
  `Sdf_glsl_emitter`: `float` for a function without ids, and the emitter
  wraps the root as `vec2 sdf_map(vec3 p)` (distance, id). A shared subtree
  is emitted once. Library functions (the Material Maker `global` text) are
  emitted once per name.
- `float`, `vec3` and `int` parameters are slots of one `vec4` array in a
  uniform block of fixed capacity (256 `vec4`; layout per
  `doc/erhe/gpu_coding_rules.md`), written in tree order; a tree that needs
  more shows a warning in place of the preview. An array parameter (the
  polyline of D6) takes a run of slots of fixed capacity. Enum and bool
  parameters and the topology are in the source.
- The emitter returns the source, a hash of it, and the parameter values. A
  parameter edit changes only the values; the shader is recompiled when the
  hash changes.
- `Sdf_glsl.cross_check` composes each descriptor (with primitive children
  where it has inputs) into a compute shader, evaluates a seeded point set,
  reads the distances and ids back and compares them with `evaluate()`:
  absolute difference at most `1e-4` of the point set's extent away from
  discontinuities (infinite `get_lipschitz`), ids equal away from ties. It
  covers the defaults, the sample sets and every enum and bool value. It runs on the backend of the tree it is built in (Vulkan
  headless; OpenGL and Metal where a GPU test device exists).

### D11 Raymarched preview

One renderer, `Sdf_raymarch_renderer` (editor), sphere-traces `sdf_map` in a
fragment shader: step `d / L` with `L` the function's largest finite
Lipschitz bound over its box (1 where it is infinite), at most 96 steps, the
normal by central differences, a head light, and a fixed palette indexed by
the id. It is built in every configuration and holds a cache of compiled
shaders keyed by the source hash, compiled on the main thread when the
graph run that changed the source finishes (as `Texture_renderer` compiles a
texture graph). Its shader file is ported from `preview_sdf3d.gdshader`.

| Where | What is shown | Driven by | Checked by |
|---|---|---|---|
| Node thumbnail in the geometry graph window | The function on output 0 of any node whose output is an `sdf_function`, in the per-node preview slot (texture, tumble orientation, per-frame render budget of `update_node_previews`) | `take_preview` of the finished run arms `preview_needs_render` | `capture_screenshot` of the graph window, read by the agent |
| Scene viewport | The function connected to an `sdf_raymarch` sink node, drawn at the transform of the scene node that the `Graph_mesh` controls | The sink publishes the function and its box as a product of the run; `Geometry_graph_mesh_system` keeps it per controlled node and updates source hash and parameter block when a run finishes | `render_scene_image` |

Viewport pass: for each published function the renderer draws its box (back
faces, so a camera inside the box works) in the viewport's composition
passes after the opaque content, marches the ray in the node's local space
from the box entry point, discards a miss and writes the hit depth in the
viewport's depth convention, so the shape is occluded by and occludes scene
meshes. `sdf_raymarch` has the same auto / explicit box as `sdf_rasterize`
and shows `max(f, box_distance)`, so the preview is the shape that
`sdf_rasterize` with that box meshes. The pass does nothing per frame beyond
the draw; with no published function it is skipped.

Headless check (`scripts/sdf_function_verify.py --only-preview`): a graph
with a smooth union feeding both `sdf_raymarch` and `sdf_rasterize` ->
`sdf_mesh` -> output; `render_scene_image` once with only the raymarch
shown and once with only the mesh; the two silhouettes (pixels that differ
from the background, decoded in pure Python) overlap by at least 97 %. A
second image after an undo of a parameter edit equals the first.

Grids: a tree that contains `sdf_function_from_grid` is previewed when its
grid is on the GPU, which needs V2 (NanoVDB conversion) and V3 (PNanoVDB in
shaders) of `doc/plans/geometry_graph/openvdb_sdf.md` (item 36 of
`doc/plans/open_items.md` "Work order"). Phases 1 - 7 need nothing from
item 36; phase 8 follows V2 and V3 and is that plan's V4. Until phase 8 such
a tree shows a warning in place of its preview.

### D12 License of ported code

Material Maker is MIT licensed (Copyright (c) 2018-present Rodolphe Suescun
and contributors). The full license text is committed once as
`src/erhe/sdf/material_maker_license.txt`. Every source file that holds
ported code (the tree node classes, the GLSL strings, the preview shader)
names Material Maker, its URL, "MIT license", the copyright line and that
file in a header comment, as `erhe_texgen/common_library.cpp` does. A
function that Material Maker took from another author keeps the URL comment
it has in the `.mmg` (the Inigo Quilez distance functions).

## Phases

Each phase is one or more commits ("Execution" lists them) that build and
pass their own checks. A commit that changes the public API of `erhe::sdf`
or `erhe::voxel` adds its `CHANGELOG.md` line.

1. **Function library.** `erhe::sdf` with the base class, `Sdf_scratch`, the
   descriptor table and its two deviceless suites (D5), and the exemplar
   descriptors in `sdf_exemplars.cpp`: `sdf3d_sphere`, `sdf3d_box`, `sdf3d_torus`,
   `sdf3d_boolean`, `sdf3d_smoothboolean`, `sdf3d_translate`,
   `sdf3d_rotate`, `sdf3d_scale`, `twist`.
2. **Rasterizer.** `Grid::from_function` (D3) and the batch `sample`. Tests
   in `erhe_voxel_tests` (`Sdf_rasterize.*`): a rasterized sphere against
   `Grid::make_sphere` (volume within 1 %, `sample()` within half a voxel on
   a point set); a twisted box loses no leaf against a dense reference
   sampling; a plane and a too-small box give a closed mesh
   (`to_geometry`, no boundary edge) with `clipped` set; a smooth union's
   auto box loses no negative sample.
3. **GLSL.** `Sdf_glsl_emitter`, `emit_glsl` of the exemplars, and
   `Sdf_glsl.cross_check` (D10).
4. **Graph.** The payload alternative and pin key (D1), `Sdf_function_node`
   (D5), `sdf_rasterize`, factory and palette registration, JSON and
   UsdShade round trip. Checks: `scripts/sdf_function_verify.py` with the
   groups `nodes` (every descriptor the factory lists: add, connect to
   `sdf_rasterize` -> `sdf_mesh` -> output, parameter edit with undo / redo,
   save / load) and `rasterize` (warnings, `clipped`, one
   `render_scene_image` of a smooth union).
5. **Descriptor ports.** The remaining Primitives, Booleans, Transforms and
   Domain operations rows of D7, each with C++, GLSL, bounds, Lipschitz
   bound and `sample_sets`; the three table suites cover them.
6. **Raymarched preview.** D11: the renderer and the node thumbnail, then
   the `sdf_raymarch` node and the viewport pass.
7. **Profiles.** D6 and the "From profiles" row.
8. **Grids as functions.** D8; with V2 and V3 of
   `doc/plans/geometry_graph/openvdb_sdf.md` built, the PNanoVDB leaf in the
   preview shader and its check (the raymarched grid where `sdf_mesh` of the
   same grid puts the mesh).
9. **Material ids.** `sdf3d_color` and D9.

The documents change with the code: phase 1 creates the `erhe_sdf` document
in `doc/erhe/` (with its `doc/README.md` index line and dependency-graph
edge); phase 2 adds `from_function` to `doc/erhe/voxel.md`; phase 4 moves
the node list into `doc/editor/geometry_nodes.md` "SDF"; phase 6 describes
the preview there; this plan keeps the remaining phases.

## Execution

The orchestrator follows `doc/agents/orchestration_harness.md`; this section
states only what is specific to this plan.

### Units

One unit is one commit. Size: S under 200 changed lines, M under 600, L
above. "Lane" names the worktree a unit may run in beside another unit;
units in one row of the lane table run at the same time.

| Unit | Content | Size | Coder | Needs |
|---|---|---|---|---|
| 5b | `sdf_primitives.cpp`: `sdf3d_box_frame`, `sdf3d_cut_sphere`, `sdf3d_hex_prism`, `sdf3d_link`, `sdf3d_pyramid`, `sdf3d_solid_angle`, `sdf3d_angle` | M | `sonnet` | - |
| 5c | `sdf_operations.cpp`: `sdf3d_morph`, `sdf3d_scale_xyz`, `sdf3d_elongation`, `sdf3d_rounded`, `sdf3d_bend` | M | `sonnet` (the 5a agent while under half its context) | 5b |
| 5d | `sdf_repeat.cpp`: `sdf_hash`, `sdf3d_repeat`, `sdf3d_circle_repeat`, `sdf3d_fbm` | M | `opus` | - |
| 6a | `Sdf_raymarch_renderer`, the preview shader, node thumbnails | M | `opus` | - |
| F2f | F2 review fixes: refuse a 2D / 3D mix in the multi-link union and warn from the link sources; `Sdf_function_node::get_warnings()`; float / vec3 clamp on load; the `geometry_graph_add_node` type enum; no per-frame `Sdf_parameter_value` copy in `imgui()`; `make_input_plan()` not per frame; `auto_box` read type-guarded; slot-shift and range rules in `doc/editor/geometry_nodes.md` | S | `opus` | 6a |
| 6b | `sdf_raymarch` node, the published product, the viewport pass, group `preview` | L | `opus` | 6a |
| 7a | `sdf_profiles.cpp`: `sdf2d_circle`, `sdf2d_box`, `sdf2d_ngon`, `sdf3d_revolution`, `sdf3d_extrusion`, the dimension rule of D6 in the booleans, `sdf3d_rounded`, `sdf3d_translate` and the node class; group `profiles` | M | `sonnet` | 5c, F2f |
| 7b | `sdf2d_from_curve` | M | `opus` | 7a |
| 8a | `sdf_function_from_grid`, batch-sample function class, group `grids` | S | `opus` | - |
| 8b | PNanoVDB leaf in the preview | M | `opus` | 8a, 6b, V2 and V3 of the OpenVDB plan |

Lanes (main clone, `../erhe-worker-a`, `../erhe-worker-b`; at most two
coders at once):

| Step | Lane A | Lane B |
|---|---|---|
| 3 | 6a | 5b, 5c |
| 4 | F2f, 6b | 5d |
| 5 | 8a | 7a |
| 6 | - | 7b |
| 7 | 8b (after item 36 V2, V3) | - |

The files of two units in one step do not overlap: every descriptor group
has its own source file, the table is assembled from one registration
function per file (declared and called in 1b), and the test suites and the
verify group `nodes` iterate the table. `CHANGELOG.md`, `doc/erhe/voxel.md`,
`doc/editor/geometry_nodes.md` and the `erhe_sdf` document are written by
the orchestrator at integration from the lines each coder reports.

### Scouts

Before the brief of a unit the orchestrator asks one scout, and puts the
answer (locations only) into the brief:

| Unit | Model | Question |
|---|---|---|
| 6a | `sonnet` | How `Texture_renderer` caches compiled shaders and renders into a texture; how `update_node_previews` renders a mesh preview and where a second kind of preview plugs in |
| 6b | `sonnet` | Where the viewport composition passes are listed and how `Sky_renderer` is called from them; how the output node's product reaches `Geometry_graph_mesh_system`; how `render_scene_image` builds its passes |
| 7b | `haiku` | Where the baked table of a scene curve is read and how `geometry_source_nodes` capture on the main thread |

### Build trees

- Every coder builds `build_ninja_linux_vulkan_headless` of its own
  checkout (Release, tests on); the main clone's tree is configured with
  OpenVDB.
- A worker worktree is reset to the main clone's head
  (`git checkout -B local/worker-a <head>`), then reconfigured with
  `CPM_SOURCE_CACHE=<main clone>/.cpm_cache scripts/configure_ninja_linux_vulkan_headless.sh -DERHE_VOXEL_LIBRARY=openvdb`
  (its cache holds `none`) and built in full once, before step 2. The
  orchestrator starts both worker builds while 1b runs.
- A unit that adds no file needs no reconfigure, since unit 1a (`b362f54db`) lists every file.
- GPU tests and a validation run need the Vulkan SDK environment of
  `memory-bank/local/context.md`. Verify scripts run in a worker worktree or
  a detached worktree at head, where `config/editor/` is the committed one.
- A build with `-DERHE_VOXEL_LIBRARY=none` (editor target, in the idle
  worker tree) runs twice: after 4b and in the final pass.

### Verification

| When | What runs |
|---|---|
| Units 1b, 5a - 5d, 7a (library part) | `erhe_sdf_tests --gtest_filter='*Sdf_descriptor.*/<name>'` for each descriptor of the unit (the suites are value-parameterized by descriptor name); for a unit that carries GLSL, `erhe_graphics_gpu_tests --gtest_filter='*Sdf_glsl.*/<name>'` as well |
| 4a, 4b, 6b, 7a, 7b, 8a, 9a | the unit's group of `scripts/sdf_function_verify.py` (`--only-<group>`) |
| 6a | one `capture_screenshot` of the graph window with three function nodes, read by the coder and by the orchestrator |
| 6b, 8b | `--only-preview`; the orchestrator reads the two images once |
| Final pass (once, after the last unit of the session) | `erhe_sdf_tests`, `erhe_voxel_tests`, `erhe_graphics_gpu_tests`, `erhe_texgen_tests`, all groups of `scripts/sdf_function_verify.py`, `scripts/geometry_nodes_smoke_test.py`, `ctest`, the OpenGL tree `build_ninja_linux` (build and editor start), the `none` build, `scripts/check_doc_links.py` |

Every brief states that the coder runs the checks of its row and nothing
else (`AGENTS.md` "When to run the slow test suites").

### Review

The orchestrator (Opus) reviews every unit's diff by the gates of the
harness document and re-runs the unit's riskiest check. A Fable reviewer
(a fresh `general-purpose` agent, `model: fable`, medium effort) runs at
four checkpoints only:

| Checkpoint | After | Given | Asked |
|---|---|---|---|
| F1 core API | 1b, 2a, 3a integrated | `git diff 5c933c189..<head> -- src/erhe/sdf src/erhe/voxel src/erhe/graphics/test`; D1 - D5, D10 | Is the interface sufficient for every node of D7 (bounds, local Lipschitz, GLSL)? Culling correctness of `from_function`; the closedness argument of D3; thread safety of `Sdf_scratch` |
| F2 graph plumbing | 4a, 4b integrated | the diff of `src/editor` since F1; D1, D5, `doc/editor/geometry_nodes.md` "SDF" | Shadow-clone rules (warnings from payloads, no state written in `evaluate()`), undo and serialization of descriptor parameters, the `none` configuration |
| F3 preview | 6a, 6b integrated | the diff since F2 of `src/editor` and `res/shaders`; D10, D11 | Recompile and update triggers (no per-frame work), depth composition, uniform block layout, behaviour on OpenGL and Metal as far as the source shows |
| F4 final | the last unit, before the final pass | `git diff 5c933c189..<head> --stat` and the files it picks; this plan | Anything the plan states that the code does not do; AGENTS.md rules across the series |

A Fable review returns at most 40 lines: findings with `file:line`, each
marked blocking, should fix or note, and one verdict line. The orchestrator
turns blocking findings into fix units for the coder that owns the code and
does not forward the review text.

### Briefs

A brief follows "Brief contents" of the harness document. For the opus
units it copies the unit's row, the phase text and the D sections named
there. For the descriptor ports (5a - 5c, 7a) one fixed brief serves every
batch; only its first three lines change:

```
Descriptors: <names>
Source file: src/erhe/sdf/erhe_sdf/<file>.cpp (registration function <name>)
Material Maker sources: <material-maker>/addons/material_maker/nodes/<name>.mmg each

Read doc/plans/geometry_graph/sdf3d.md D2, D4, D5, D10, D12 and the exemplar
descriptors in src/erhe/sdf/erhe_sdf/sdf_exemplars.cpp. For each descriptor:
- parameters: names, defaults, ranges and enum labels of the .mmg;
- C++ evaluate(): a batch loop over the .mmg expression, no allocation
  (buffers from Sdf_scratch);
- emit_glsl(): the .mmg global text and expression, parameters as slots;
- get_bounds(), get_lipschitz(), is_exact() by the D2 tables;
- sample_sets: at least 6 points (inside, outside, on the surface, on
  each axis) under the make_sdf_test_input() children, with distances
  from a float64 evaluation of the closed form (as sdf_exemplars.cpp);
- the D12 header comment in the file.
Scope: that one source file. No new test function, no CMake change.
Verify: erhe_sdf_tests --gtest_filter='*Sdf_descriptor.*/<name>' and
erhe_graphics_gpu_tests --gtest_filter='*Sdf_glsl.*/<name>' for each name
(Vulkan SDK environment of memory-bank/local/context.md); no other suite.
When a table suite fails for a bound the D2 table states, report the
measured value; keep the test and the stated bound as they are.
Report: the harness format, plus one line per descriptor for
doc/editor/geometry_nodes.md and any deviation from the .mmg.
Commit nothing.
```

The next batch goes to the same agent with `SendMessage` holding only the
three changed lines.

### State

After each commit the orchestrator removes the done unit's row from
"Units" and "Lanes" and keeps this plan's status line current; when phase 6 is integrated the
V4 entry of `doc/plans/geometry_graph/openvdb_sdf.md` and item 36 of
`doc/plans/open_items.md` are rewritten to what remains (phase 8).

## Later

- A GPU rasterize path, if the samples-per-second log of
  `Sdf_glsl.cross_check` and a profile of `sdf_rasterize` show sampling to
  dominate a real graph's evaluation; D10 lists what it has to solve.
- The `variations` toggle of the repeats (a per-point seed stream through
  `evaluate`).
- A field input leaf that samples an `Sdf_function` at element positions,
  once the field system of `doc/plans/geometry_graph/geometry_nodes.md`
  exists; the two expression trees share the bulk-evaluation shape.
- `sdf3d` in the texture graph: an `erhe::texgen` value type whose
  expression calls the emitted `sdf_map`, from the same descriptor table.
- Scene lights and shadows on the viewport preview.
- Volume loss at `narrow_band_width` 1: an inexact function (even a twist
  of 0 deg) rasterizes to 0.76 - 0.84 of its volume, likely
  `levelSetRebuild` at half-width 1; to be measured and fixed or the
  width floored at 2.
- Phase 9, material ids (D9; ruling of 2026-12-04).
- Cross-build asset compatibility of graphs with conversion nodes
  (ruling of 2026-12-04).
