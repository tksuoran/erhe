# erhe_voxel

Stability: experimental

## Purpose
Sparse voxel signed distance fields (SDF) built on OpenVDB narrow-band level
sets. Provides SDF primitives, booleans, offset/smooth filtering, and
conversion to/from `erhe::geometry::Geometry`. Foundation for SDF geometry
graph nodes (see doc/plans/geometry_graph/openvdb_sdf.md).

Only built when `ERHE_VOXEL_LIBRARY=openvdb` (CMake option, default `openvdb`;
forced `none` on Android).

## Key Types
- `Grid` -- A narrow-band signed distance field over an `openvdb::FloatGrid`.
  Pimpl (`Grid_impl`) so consumers never include OpenVDB headers. Deep-copy
  copy semantics.
- `Grid_create_info` -- Voxel size (world units) + narrow band half width in
  voxels (default 3). Follows the PicoGK-style level-set contract: uniform
  voxel size, axis-aligned linear transform, values clamped to +/- background.

## Public API
- `Grid::make_sphere(create_info, center, radius)` / `Grid::make_capsule(create_info, p0, p1, r0, r1)` -- SDF primitives.
- `Grid::from_geometry(create_info, geometry)` -- Voxelize a closed mesh (polygon facets are fan-triangulated) via `meshToLevelSet`.
- `grid.to_geometry(destination, adaptivity)` -- Extract the zero isosurface via `volumeToMesh` into quad-dominant facets, wound outward (OpenVDB output winding is reversed).
- `grid.union_with(other)` / `subtract(other)` / `intersect(other)` -- Grid CSG; operand is deep-copied, voxel sizes must match.
- `grid.offset(distance)` -- Positive grows outward (sign flipped from OpenVDB's inward-positive convention).
- `grid.smooth(iterations)` -- Gaussian level-set filter.
- `Grid::from_function(create_info, function, box)` -- Rasterize an `erhe::sdf::Sdf_function` into a level set over `box` (world units); returns `Function_rasterize_result`: the `grid`, `clipped` and `statistics` (`Function_rasterize_statistics`: block, kept block, kept leaf and written leaf counts, evaluated points). See "Rasterizing a function".
- `get_function_auto_box(create_info, function, unbounded_box)` -- The box `from_function` takes when the caller has none: the function's `get_bounds()` grown by the narrow band plus one voxel, or `unbounded_box` for an unbounded function.
- `grid.sample(position)` -- Trilinear world-space signed distance, clamped to +/- background.
- `grid.sample(positions, distances)` -- Batch form of `sample`; one OpenVDB accessor serves the whole batch, so nearby positions reuse its cached tree nodes. The accessor is unregistered (no insert into the tree's accessor registry, so no allocation), and the call is safe from several threads at once while nothing modifies the grid.
- `Grid_function` (`erhe_voxel/grid_function.hpp`) -- A grid as an `erhe::sdf::Sdf_function`; see "Grid function".
- `grid.get_volume()` / `get_aabb()` / `get_active_voxel_count()` / `get_memory_usage()` / `is_empty()`.

## Rasterizing a function
`from_function` samples `g = max(f, box_distance)`, where `box_distance` is
the exact distance to `box` shrunk inward by the narrow band. The zero set of
`g` is closed inside the box for every `f`: an unbounded function or a box
too small for the shape gives a shape cut flat at the shrunk box.
`clipped` is true when a voxel within one voxel of the surface takes its
value from `box_distance` where `f` is negative (the box cuts the interior).
The band is defined in distance: a voxel is in the band when
`abs(g) < L * background`, `L` the bound of its leaf, so a function whose
gradient exceeds 1 still has every voxel next to its surface in the band.

1. The box is covered with blocks of 32^3 voxels aligned to the OpenVDB leaf
   lattice. `g` is evaluated at the block centers in one batch and
   `get_lipschitz` over their bounding spheres (radius `R`, the half
   diagonal of the voxel centers); a block is kept when
   `abs(g) <= L * (R + background)`, with `L` the larger of the function's
   bound and 1 (the bound of `box_distance`). An infinite bound keeps the
   block.
2. The 64 leaves (8^3 voxels) of a kept block are tested the same way.
3. The 512 voxels of a kept leaf are evaluated in one batch. A leaf with a
   voxel inside the band is written: voxels inside the band active, the
   others inactive. Each voxel stores `g / L` (a lower bound of the
   distance, with the zero crossings of `g` inside the leaf) clamped to
   +/- background; with an infinite `L` every voxel is active and stores
   `g` clamped.
4. Blocks run under `tbb::parallel_for` in tasks of 8; each thread owns an
   OpenVDB tree and an `erhe::sdf::Sdf_scratch`, and its batch buffers keep
   their capacity, so the evaluation allocates nothing in steady state. The
   trees are merged afterwards (leaves are disjoint).
5. The tree is sign-flood-filled and pruned. When `function.is_exact()` is
   false or the result is clipped (`g` is not a distance outside the box),
   `openvdb::tools::levelSetRebuild` replaces the grid with one that holds
   a true distance, so `offset` and `smooth` see a level set.

The work is proportional to the surface area in voxels where the Lipschitz
bound is finite, and to the box volume where it is infinite.

## Grid function
`Grid_function` wraps a `std::shared_ptr<const Grid>` (grids are immutable
while shared). `evaluate()` is the batch `Grid::sample`, one accessor per
call, with ids 0; it runs on the TBB threads of `from_function`, which is
safe because the accessor reads the tree and nothing writes it. The bounds
are the active voxel box grown by the background (computed once; a grid
with no active voxel gives a zero-size box). `get_clamp_distance()` is the
background: the value is clamped to the band, so `is_exact()` is false.
`get_lipschitz()` reports 1 (D2 of `doc/plans/geometry_graph/sdf3d.md`).
Trilinear sampling of a smooth surface's band measures at most about 1.015
(`Sdf_grid_function.gradient_bounded_inside_band`); at the edges and corners
of a voxelized box it measures about 1.2, below the sqrt(3) bound of
trilinear interpolation of samples whose neighbor differences are at most a
voxel. `from_function` keeps the blocks and leaves of a clamped function wherever
it is clamped (the background passes every block test), so its work is the
box volume and does not depend on the bound;
the voxels outside the band (`abs(g) >= background`) stay unwritten.
`emit_glsl()` marks the program unsupported ("No preview for a grid
function yet") until phase 8b reads the grid through PNanoVDB.

## Dependencies
- OpenVDB (static core, PRIVATE; see top-level CMakeLists ERHE_VOXEL_LIBRARY block)
- erhe::geometry (PUBLIC, `Geometry` in conversion API)
- erhe::math (PUBLIC, `Aabb`)
- erhe::sdf (PUBLIC, `Sdf_function` in `from_function`)
- oneTBB (through OpenVDB; `from_function` runs `tbb::parallel_for`)

## Implementation Notes
- `Grid_impl` and the OpenVDB setup helpers live in the private header
  `erhe_voxel/grid_impl.hpp`, shared by `voxel.cpp` and `sdf_rasterize.cpp`.
- `openvdb::initialize()` is handled internally (std::call_once) -- callers
  need no OpenVDB setup.
- `is_empty()` treats grids with no value below 0 as empty (0 values are
  left behind by boolean operations; same check PicoGK uses).
- Conversions only touch mesh-local geogram state (create_vertices,
  facets.connect) so they do not need `erhe::geometry::geogram_lock()`.
- MSVC: C4701 is disabled for voxel.cpp (fires inside OpenVDB's
  ConvexVoxelizer.h at template instantiation time) and consumers of the
  OpenVDB headers need `/bigobj`.
- Tests: src/erhe/voxel/test (`erhe_voxel_tests`; includes an OpenVDB smoke
  test). Test main must initialize Geogram + geometry logs (same as geometry
  tests).

## Future work

- [plans/geometry_graph/openvdb_sdf.md](../plans/geometry_graph/openvdb_sdf.md) -
  SDF geometry graph nodes built on this library.
