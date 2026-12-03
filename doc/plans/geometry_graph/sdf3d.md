# Analytic 3D SDF nodes in the geometry graph

Status: proposed

This plan extends the SDF node section of `doc/editor/geometry_nodes.md` and
`doc/erhe/voxel.md`. It brings the Material Maker `sdf3d` node family
(`doc/editor/texture_graph.md` "3D SDF + raymarching" row; sources in
`<material-maker>/addons/material_maker/nodes/sdf3d_*.mmg` and `twist.mmg`)
into the geometry graph, where its result is a mesh instead of a raymarched
image. It is the "implicit-function node" of
`doc/plans/geometry_graph/openvdb_sdf.md` "Later ideas", worked out.

## Fit

A Material Maker `sdf3d` value is a function `float f(vec3 p)` composed as
GLSL and consumed by a raymarcher. The geometry graph already has the
consumer side of a mesh pipeline: `erhe::voxel::Grid` (narrow-band level set)
with `sdf_mesh`, `sdf_boolean`, `sdf_offset`, `sdf_smooth` and `voxelize`. The
missing piece is the function itself as a pin value, plus one node that
samples a function into a grid. With those two, every `sdf3d` node is a small
function-composition node, and its output joins the existing grid nodes.

## Design

### D1 Function payload

`erhe::voxel::Sdf_function` is an immutable expression tree shared through
`std::shared_ptr<const Sdf_function>`. It flows on pin key
`Geometry_pin_key::sdf_function` (12) as a new `Geometry_payload::Variant`
alternative with accessor `get_sdf_function()`. A function node's
`evaluate()` builds one tree node that references the trees on its inputs;
that is the node's whole cost. Trees are graph topology plus parameter
values, so they are never serialized and need no hook in the shadow-clone
snapshot, as grids (`doc/editor/geometry_nodes.md` "SDF").

Multi-link accumulation on an `sdf_function` pin is a union (minimum) into a
new tree node, matching the `sdf` pin.

### D2 Evaluation on the CPU, in batches

The tree is evaluated on the CPU by C++ ports of the Material Maker GLSL,
on the evaluation worker that runs the rest of the graph:

- a tree is rebuilt at once on any topology or parameter edit, where a
  composed shader recompiles on each topology or enum change;
- the grid, and so the mesh, is the same on every machine and backend;
- the checks run in `erhe_voxel_tests` without a device;
- grids are built on the CPU in any case: NanoVDB's GPU grid builders are
  CUDA only (`doc/plans/geometry_graph/openvdb_sdf.md` V2), and the level
  set rebuild and `volumeToMesh` that follow the sampling are OpenVDB CPU
  tools.

The GPU has its place in the preview ("Later").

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
    virtual auto get_bounds   () const -> erhe::math::Aabb; // empty Aabb = unbounded
    virtual auto get_lipschitz() const -> float;            // 1 for an exact distance
    virtual auto get_dimension() const -> int;              // 3, or 2 for a profile (D6)
};
```

- A primitive fills `distances` from `positions`. A domain operation
  (translate, twist, repeat) writes transformed positions into a buffer taken
  from `scratch` and evaluates its child on that buffer. A combiner evaluates
  each child into scratch buffers and combines them.
- `Sdf_scratch` is a per-thread stack of `std::vector` buffers that keeps its
  capacity between batches; the rasterizer (D3) owns one per worker thread.
- `ids` carries the Material Maker `sdf3dc` color index: the id of the
  nearest primitive, chosen by the same rule as the `.mmg` boolean code. erhe
  has one function type; a function that has passed through no
  `sdf3d_color` node reports id 0.
- `get_lipschitz()` is the bound on the gradient length: 1 for primitives and
  rigid transforms, the larger child's value for booleans and smooth
  booleans, and a value computed from the parameters for `sdf3d_scale_xyz`,
  `sdf3d_bend`, `twist`, `sdf3d_morph` and `sdf3d_fbm`.
- `get_bounds()` is a conservative box of the negative region: analytic for
  primitives, union / intersection / first operand for the booleans, the
  transformed box for transforms, grown by the parameter for
  `sdf3d_rounded` and `sdf3d_elongation`, unbounded for `sdf3d_plane`,
  `sdf3d_repeat` and an unconnected input.

### D3 Rasterizing a function into a grid

`Grid::from_function(create_info, function, bounds)` in `erhe::voxel`, and
the node `sdf_rasterize` (function in, `sdf` out) over it. The node has the
shared `Sdf_create_parameters` voxel size and a bounds box (center, size)
with an "auto" toggle: auto uses `get_bounds()` grown by the narrow band and
shows a warning derived from the output payload when the function is
unbounded, in which case the explicit box is used.

Steps of `from_function`:

1. Cover the bounds with blocks of 32^3 voxels aligned to the OpenVDB leaf
   lattice. Evaluate the function at the block centers in one batch. A block
   is kept when `abs(d) <= lipschitz * half_diagonal + background`.
2. Split each kept block into its 64 leaves (8^3 voxels) and repeat the test
   at the leaf centers.
3. For each kept leaf, evaluate its 512 voxel centers in one batch and write
   the distances, clamped to +/- background, into the leaf.
4. Steps 1 - 3 run under `tbb::parallel_for` over the 32^3 blocks, each
   thread filling its own tree; the trees are merged afterwards.
5. Sign-flood-fill and prune the grid. When `lipschitz != 1` or the tree
   contains a smooth boolean, rebuild the level set
   (`openvdb::tools::levelSetRebuild`) so the grid holds a true distance for
   `sdf_offset` and `sdf_smooth`.

The sample count is proportional to the surface area in voxels, not to the
volume of the bounds.

### D4 Coordinates and units

A function is in the graph's local space in world units, Y up, like the
existing grid creators. Material Maker's parameter values are kept as they
are (its shapes fit the unit cube around the origin, default radius 0.5), and
so are its `axis` enums. The `sdf3d_revolution` and `sdf3d_extrusion` profile
plane maps `uv - 0.5` to the profile's local xy so that a profile is
centered on the origin.

### D5 One descriptor-driven node class

`Sdf_function_node` is one `Geometry_graph_node` subclass instantiated from a
table of `Sdf_function_descriptor` records, in the manner of the texture
graph's `erhe::texgen::Node_descriptor`:

- `name` (factory type name, the Material Maker name), `label`;
- `inputs`: function pins, each single-link or multi-link;
- `parameters`: `float`, `vec3`, `enum` (with value labels), `bool`, each
  with default, range and step; a `float` or `vec3` parameter also has an
  input pin of the matching value key, as the existing SDF nodes have;
- `make`: a function pointer that builds the tree node from the input trees
  and the parameter values.

The node class implements `imgui()` (drag widgets and `imgui_enum_stepper`),
`write_parameters` / `read_parameters`, the property bridge, and the UsdShade
form (`doc/erhe/usd_node_graphs.md`) once for all descriptors. The nodes sit
in a palette category "SDF Function" with their own pin color and compile
under `ERHE_VOXEL_LIBRARY_OPENVDB` with the other SDF nodes.

### D6 2D profiles

`sdf3d_revolution*` and `sdf3d_extrusion*` take a Material Maker `sdf2d`
input. In erhe a profile is an `Sdf_function` with `get_dimension() == 2`
that reads `positions.xy`; it uses the same pin key, and a node that needs a
3D function shows a warning and outputs nothing when given a profile (and
the reverse). Profile sources:

- `sdf2d_circle`, `sdf2d_box`, `sdf2d_polygon` (regular n-gon), with
  `sdf3d_boolean`, `sdf3d_smoothboolean`, `sdf3d_rounded` and
  `sdf3d_translate` accepting either dimension;
- `sdf2d_from_curve`: the closed curve path of a scene curve node
  (`doc/editor/curves.md`), read from its baked table as a polyline in the
  curve's local xy plane, captured on the main thread as the external-item
  source nodes do.

### D7 Node list

Every node below is a descriptor (D5). Names are Material Maker's.

| Group | Nodes |
|---|---|
| Primitives | `sdf3d_sphere`, `sdf3d_box`, `sdf3d_box_frame`, `sdf3d_capsule`, `sdf3d_cone`, `sdf3d_cone2`, `sdf3d_cut_sphere`, `sdf3d_cylinder`, `sdf3d_ellipsoid`, `sdf3d_hex_prism`, `sdf3d_link`, `sdf3d_octahedron`, `sdf3d_plane`, `sdf3d_pyramid`, `sdf3d_solid_angle`, `sdf3d_torus`, `sdf3d_angle` |
| Booleans | `sdf3d_boolean`, `sdf3d_smoothboolean` (input a single-link, input b multi-link; these cover Material Maker's `_v` variadic forms), `sdf3d_morph` |
| Transforms | `sdf3d_translate`, `sdf3d_rotate`, `sdf3d_scale`, `sdf3d_scale_xyz` |
| Domain operations | `sdf3d_elongation`, `sdf3d_rounded`, `sdf3d_repeat`, `sdf3d_circle_repeat`, `twist`, `sdf3d_bend`, `sdf3d_fbm` (the `mode` enum covers `sdf3d_fbm2`) |
| From profiles | `sdf3d_revolution`, `sdf3d_extrusion` (each with the `axis` enum of the `2` variant), and the profile sources of D6 |
| Material id | `sdf3d_color` |
| Conversion | `sdf_rasterize` (D3), `sdf_function_from_grid` (D8) |

`sdf3d_capsule` has the two end radii of erhe's `sdf_capsule` in place of
Material Maker's `profile` curve parameter; a curve-valued parameter arrives
with the 2D Bezier editor widget of `doc/plans/curves.md`, and
`sdf3d_capsule2` with it.

The rest of the Material Maker row stays in the texture graph's scope
decision: `raymarching`, `material_raymarching`, `raymarching_preview`,
`variations_sdf3dc` and the `tex3d_*` family produce images.

### D8 Grids as functions

`sdf_function_from_grid` wraps a grid as a function that returns
`Grid::sample()`. It lets a voxelized mesh take part in `sdf3d_smoothboolean`
and the domain operations. Its distance is clamped to the narrow band, so the
node reports the band width, and a smooth boolean whose `k` exceeds it shows
a warning. `Grid::sample()` gets a batch form with one OpenVDB accessor per
call for this.

### D9 Material ids on the mesh

`sdf_material_ids` takes a geometry and a function and writes the function's
id, evaluated at each facet centroid, to a facet attribute; the graph output
node maps the attribute to material slots. Which facet attribute and how the
output node assigns materials per facet is decided when phase 5 starts, from
the state of "set material" in `doc/plans/geometry_graph/geometry_nodes.md`
"Further node types".

## Phases

Each phase is one or more commits that build and pass their own checks. A
commit that changes `erhe::voxel` adds its `CHANGELOG.md` line.

1. **Core.** `src/erhe/voxel/erhe_voxel/sdf_function.{hpp,cpp}` with the base
   class, `Sdf_scratch`, and the tree nodes for sphere, box, torus, boolean,
   smooth boolean, translate, rotate and scale; `Grid::from_function` (D3).
   Tests in `erhe_voxel_tests`: function values against closed forms at
   fixed points; a rasterized sphere against `Grid::make_sphere` (volume
   within 1 %, `sample()` within half a voxel on a point set); a twisted box
   (`lipschitz > 1`) loses no leaf against a dense reference sampling;
   bounds contain the negative region on a random point set.
2. **Graph.** The payload alternative and pin key (D1), `Sdf_function_node`
   and the descriptor table (D5) with the phase 1 functions,
   `sdf_rasterize`, factory and palette registration, JSON and UsdShade
   round trip. Checks: a new SDF function section in
   `scripts/geometry_nodes_smoke_test.py` (every descriptor: add, connect to
   `sdf_rasterize` -> `sdf_mesh` -> output, parameter edit with undo / redo,
   save / load), and one headless `render_scene_image` of a smooth union.
3. **Primitives and operations.** The remaining rows of the D7 table except
   profiles, material id and `sdf_function_from_grid`: one test case per
   descriptor (value at fixed points, bounds, Lipschitz bound by finite
   differences on a random point set) and its line in the smoke section.
4. **Profiles.** D6 and the "From profiles" row.
5. **Material ids.** `sdf3d_color` and D9.
6. **Grids as functions.** D8.

After phase 2 the documents change with the code: the node list moves into
`doc/editor/geometry_nodes.md` "SDF", `Sdf_function` and `from_function`
into `doc/erhe/voxel.md`, and this plan keeps the remaining phases.

## Later

- A raymarched viewport preview of a function before rasterizing, in the
  raymarcher of `doc/plans/geometry_graph/openvdb_sdf.md` V4. Each
  descriptor carries the Material Maker GLSL beside its C++ function, the
  function's GLSL is composed by `erhe::texgen` with an `sdf3d` value type
  (`vec3 p`), and a `sdf_function_from_grid` node (D8) reads its grid in the
  shader through PNanoVDB (V3). A test evaluates both forms of each
  descriptor on one point set.
- A field input leaf that samples an `Sdf_function` at element positions,
  once the field system of `doc/plans/geometry_graph/geometry_nodes.md`
  exists; the two expression trees share the bulk-evaluation shape.
- `sdf3d` in the texture graph from the same descriptor table, each
  descriptor carrying its GLSL beside its C++ function.
