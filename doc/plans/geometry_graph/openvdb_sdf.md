# SDF / OpenVDB: remaining work

Status: in progress

This plan extends `doc/erhe/voxel.md` (the `erhe::voxel` library) and the SDF
node section of `doc/editor/geometry_nodes.md`. SDF support is built on OpenVDB behind
the `ERHE_VOXEL_LIBRARY` CMake option (`openvdb` or `none`): oneTBB and the
OpenVDB static core come in through CPM, `erhe::voxel` wraps them, and the
geometry graph has SDF primitive, voxelize, mesh, boolean, offset and smooth
nodes. What is left is below.

## Known debt: cross-build asset compatibility

A graph asset containing SDF nodes fails to load in an
`ERHE_VOXEL_LIBRARY=none` build, and `read_graph_asset_json` drops the WHOLE
graph on any unknown node type rather than the offending nodes. Graph
serialization needs a placeholder-node or skip-with-warning policy. The problem
is generic - an asset from a newer editor carrying node types an older build
lacks hits it the same way - and SDF just makes it easy to reach.

## Node gaps

- An SDF box primitive node (sphere and capsule exist).
- Narrow band width as a node parameter; it is fixed at 3 voxels everywhere.
- Resampling, to combine grids of mismatched voxel sizes. `sdf_boolean`
  currently passes input a through and warns.
- The mesh `Boolean_node` could adopt the multi-link b-pin pattern that
  `sdf_boolean` uses.

## OpenVDB log sink, NanoVDB and the raymarched grid preview

The OpenVDB log sink, NanoVDB in the build with the CPU conversion,
PNanoVDB in erhe shaders and the grid leaf of the raymarched preview are
planned in `doc/plans/geometry_graph/nanovdb_preview.md`.

## Later ideas

- Implicit-function nodes rendered into a grid, as PicoGK's `RenderImplicit`
  does: `doc/plans/geometry_graph/sdf3d.md`.
- Lattice and beam nodes - PicoGK-style engineering lattices; its round and
  flat-cone SDFs are the recipe.
- `.vdb` asset import and export, which means revisiting `USE_ZLIB` and
  `USE_ZSTD` for file compatibility with DCC tools (Blosc is bundled in the
  core since OpenVDB 14), through the `openvdb::codecs` I/O of OpenVDB 13.2.
- Fog volumes (density grids from `.vdb` files) rendered through the
  PNanoVDB shader access of `doc/plans/geometry_graph/nanovdb_preview.md`,
  after `.vdb` import.
- A baked scene SDF read on the GPU through that shader access for distance
  queries (soft
  shadows, ambient occlusion, particle or foliage collision); nothing asks
  for it yet.
- Wider TBB adoption where other dependencies benefit. Geogram already adopts
  the shared `TBB::tbb` target through `GEOGRAM_WITH_TBB`, which follows the
  voxel option; promote it to an independent `ERHE_USE_TBB` option when
  something needs TBB without voxels.

## Build traps to keep in mind

These cost real time when the dependency is touched again:

- **Releases v13.1.0 to v14.0.0 cannot be `add_subdirectory`'d**: their
  core CMake uses `CMAKE_SOURCE_DIR`-relative paths. Upstream PR #2416 (on
  master after v14.0.0) fixes it, so erhe pins the fork `tksuoran/openvdb`
  at a tag (`erhe-<date>`) on an unmodified upstream master commit; the first
  upstream release with the fix brings the pin back to
  `AcademySoftwareFoundation/openvdb`.
- **The OpenVDB core installs an export set** (`OpenVDBTargets`, since 14).
  CMake then requires every target `openvdb_static` links to be in an export
  set, so oneTBB is configured with `TBB_INSTALL ON`.
- **OpenVDB writes its ABI back to the cache**: a tree configured with an
  older release keeps `OPENVDB_ABI_VERSION_NUMBER` at the old value and fails
  the deprecated-ABI check, so the option block sets the ABI explicitly;
  bump it with the pin.
- **`USE_ZSTD` defaults ON** and finds a system libzstd; the option block
  turns it off to keep the core free of host packages.
- **OpenVDB static on MSVC force-switches consumers to `/MT`** unless
  `CMAKE_MSVC_RUNTIME_LIBRARY` is set; the option block pins `/MD`.
- **Upstream OpenVDB calls `find_package(TBB REQUIRED)`** rather than checking
  for an existing target, which is why the build supplies a
  `CMAKE_FIND_PACKAGE_REDIRECTS_DIR` shim that asserts the CPM-provided target
  exists.
- The Boost dependency is only inside the `OPENVDB_USE_DELAYED_LOADING` guard,
  ZLib and Zstd only affect `.vdb` compression, and `USE_IMATH_HALF=OFF` uses
  the internal half type - so the minimal core needs TBB and nothing else.
- `CONCURRENT_MALLOC` only selects the allocator of OpenVDB's own binaries
  and unit tests, which are not built; erhe's allocator is
  `ERHE_MALLOC_LIBRARY`.
