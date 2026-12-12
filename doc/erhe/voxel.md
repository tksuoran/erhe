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
   others inactive. A voxel whose `f` lies at or beyond the function's
   trusted band `T` (`get_clamp_distance()`, `doc/erhe/sdf.md` "Trusted
   band") is outside the band when `L * voxel_size < T`: no voxel next to a
   zero crossing has such a value, so the clamp plateau of a grid function
   stays unwritten whatever `L` is (inside the shape only where `g` takes
   `f`, not where the box cuts). `T` must be above 0. Each voxel stores `g / L` (a lower bound of the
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
`get_lipschitz()` reports sqrt(3). A level set's neighbor values differ by
at most one voxel (its values are distances, clamped to the band), and each
partial derivative of the trilinear sample is an interpolation of such edge
differences divided by the voxel size, so each is at most 1 and the gradient
length at most sqrt(3). The bound is reached: at a cell corner whose three
neighbors along the axes are each one voxel larger, the gradient is
(1, 1, 1). Trilinear sampling of a smooth surface's band measures at most
about 1.015 (`Sdf_grid_function.gradient_bounded_inside_band`); at the edges
and corners of a voxelized box it measures about 1.2. `from_function` keeps
the blocks and leaves of a clamped function wherever it is clamped (the
background passes every block test), so its work is the box volume; the
voxels of the clamp plateau stay unwritten by the trusted band test of step
3, so the band test's `L` of sqrt(3) does not make the output dense
(`Sdf_grid_function.same_voxels_stay_a_band`, `finer_voxels_keep_box_edges`,
`scaled_keeps_box_edges`).
`emit_glsl()` adds the library text `#define ERHE_PNANOVDB_VALUE_TYPE <n>`
and `#include "erhe_pnanovdb.glsl"` once per program, attaches the grid's
NanoVDB words with `add_buffer_data` and the slot `1 / voxel_size`, and
returns `vec2(erhe_pnanovdb_sample(offset, p * inverse voxel size), 0)`: the
same values as `evaluate()`, plateau included, since the stored values and
the inactive background already lie within the band. The value type is
`c_preview_value_type` (float32) unless the constructor is given one; a tree
holds grids of one value type: a grid of a second type finds the first
one's library text (`find_library_function`) and marks the program
unsupported. A grid is converted once per value type: a process-wide cache,
keyed by the grid's owner, gives every `Grid_function` of a grid the same
data object (one buffer entry), and each `Grid_function` keeps its data
alive. The cache mutex only finds or creates the entry of a grid and value
type; the conversion runs under that entry's own mutex, inside
`tbb::this_task_arena::isolate`, so other grids convert in parallel and a
conversion's waiting thread never re-enters an emit.
`Sdf_grid_glsl.cross_check` (`erhe_voxel_gpu_tests`) compares the GLSL form
with `evaluate()` for grid leaves alone and inside analytic trees.

## Logging

`erhe::voxel::initialize_logging()` creates `log_openvdb` (category
`erhe.voxel.openvdb`); it runs before the first `Grid` is created. The first
`Grid` registers an `openvdb::logging::Sink` that forwards OpenVDB messages
to that logger at the matching level, and removes OpenVDB's default sink,
which writes to `std::cerr`.

## NanoVDB

The OpenVDB package is configured with NanoVDB (`OPENVDB_BUILD_NANOVDB`, the
OpenVDB and TBB conversion switches on; tools, tests, examples, Python,
Blosc, zlib, CUDA and intrinsics off). `nanovdb` is a header-only target
that `erhe_voxel` links PRIVATE, so no public header includes NanoVDB.
`res/shaders/pnanovdb/PNanoVDB.h` is a byte-identical copy of the pinned
source's `nanovdb/nanovdb/PNanoVDB.h`, with the OpenVDB Apache-2.0 license
beside it; the top-level configure compares the two files' SHA-256 and
stops when they differ, so after a pin bump the pinned file is copied over
the vendored one. A change the header needs goes into the OpenVDB fork
first.

`Grid::to_nanovdb(value_type)` converts the grid with
`nanovdb::tools::createNanoGrid` (checksum off, dithering off, default
statistics). It is a cold path that allocates, and it is safe to call
concurrently on a grid nothing writes. The result is whole 32-bit words with
the grid at word 0, so consumers include no NanoVDB header; the words are
not 32-byte aligned, so a CPU reader copies them to an aligned block first.
The root and the internal nodes are dense tables, so even a small grid
converts to about 2.5 MB. Measured worst `abs(NanoVDB - Grid::sample)` at
voxel size 0.05 (`Nanovdb.sample_matches_grid`): `float32` 3e-7 voxel,
`half16` 9e-4, `fp8` 1.1e-2, `fp16` 4e-5. NanoVDB's CPU sampler does not
compile for `nanovdb::Half`, so a `half16` reader interpolates itself.

`res/shaders/erhe_pnanovdb.glsl` includes `pnanovdb/PNanoVDB.h` with
`PNANOVDB_GLSL` over the read-only block `sdf_buffer { uint words[]; }` and
gives `float erhe_pnanovdb_sample(int grid_byte_offset, vec3
index_position)` (index = world position / voxel size) for the value type
`ERHE_PNANOVDB_VALUE_TYPE` (0 - 3, the order of `Nanovdb_value_type`):
NanoVDB's box-sampler trilinear interpolation through one read accessor,
with a single lookup when all 8 corners lie in one tile or the background.
It calls float functions only, so no `double` reaches a backend. Every
global it declares starts with `erhe_pnanovdb_` or `ERHE_PNANOVDB_`.
`Pnanovdb.sample_matches_grid` (`erhe_voxel_gpu_tests`) measures the worst
difference from `Grid::sample` in voxels: `float32` 2e-6, `half16` 9.6e-4,
`fp8` 1.1e-2, `fp16` 4.4e-5.

The 8 corner reads are one loop, marked `[[dont_unroll]]` on Vulkan
(`GL_EXT_control_flow_attributes`; OpenGL keeps a plain loop), and the
raymarch shaders take their 6 normal taps in one loop: a driver compiles
every inlined copy of `sdf_map`, and with the corners and taps unrolled
RADV took 25 s to create the grid thumbnail pipeline, 2.5 s with both
loops, with identical values. Keep both rolled.

The preview value type is float32 (`c_preview_value_type`). The other types
were measured (`Sdf_grid_glsl.DISABLED_value_type_table`, a sphere and a voxelized
box at voxel sizes 0.02 / 0.01 / 0.005): half16 and fp16 buffers are 0.91 /
0.78 / 0.63 of float32 for the sphere and 0.93 / 0.84 / 0.68 for the box,
within 7e-4 voxel of `Grid::sample`; fp8 buffers are 0.87 / 0.66 / 0.45 and
0.90 / 0.76 / 0.52 but 0.011 - 0.012 voxel off. None is both at least 40 %
smaller and within 0.01 voxel, and the GPU sample rates lie within
run-to-run noise of each other. The GPU tests run per value type
(`--gtest_filter='*/half16'`).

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
- [plans/geometry_graph/nanovdb_preview.md](../plans/geometry_graph/nanovdb_preview.md) -
  NanoVDB conversion, PNanoVDB shader access and the raymarched grid preview.
