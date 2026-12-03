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

## OpenVDB 14 and NanoVDB steps

Built in this order. Each step is checked by the test named in it alone
(`AGENTS.md` "When to run the slow test suites").

### V1 OpenVDB log into erhe logging

OpenVDB logs through `openvdb::logging` (`openvdb/util/logging.h`), whose
default `ConsoleSink` writes to `std::cerr` - outside `logs/log.txt` and the
Android logcat `erhe` tag (`AGENTS.md` "Logging").

- `erhe::voxel` gets its own logger, `voxel_log.hpp` / `voxel_log.cpp`
  following `erhe_geometry/geometry_log.cpp`, with the category
  `erhe.voxel.openvdb`, initialized wherever the other library loggers are.
- `ensure_openvdb_initialized()` (`voxel.cpp`) registers, once, a subclass
  of `openvdb::logging::Sink` whose `append(level, message, file, line)`
  forwards to that logger at the matching level (`Debug`, `Info`, `Warn`,
  `Error`, `Fatal` to debug, info, warn, error, critical), then removes the
  default sink with `removeSink(ConsoleSink::defaultName())`. `append` runs
  on the thread that logged and does not throw.
- Check: an `erhe_voxel_tests` case logs through `OPENVDB_LOG_WARN` and finds
  the message in the erhe log.

### V2 NanoVDB in the build, CPU conversion

- The OpenVDB option block in the top-level `CMakeLists.txt` adds
  `OPENVDB_BUILD_NANOVDB ON`, `NANOVDB_BUILD_TOOLS OFF` (default ON),
  `NANOVDB_USE_BLOSC OFF` (default ON; it builds a static `nanovdb_blosc`),
  `NANOVDB_USE_OPENVDB ON` (conversion from OpenVDB grids) and leaves
  `NANOVDB_USE_CUDA` at its default OFF. `nanovdb` is an INTERFACE target;
  `erhe_voxel` links it PRIVATE.
- `erhe::voxel::Grid` gains a conversion to a NanoVDB grid buffer through
  `nanovdb::tools::createNanoGrid`, returned as bytes so consumers include no
  NanoVDB header (the `Grid_impl` pimpl rule of `doc/erhe/voxel.md`). It is
  a cold path (once per grid change); it may allocate. Grids are built on
  the CPU with OpenVDB: NanoVDB's GPU builders (`MeshToGrid`,
  `PointsToGrid`, `DilateGrid`, `MergeGrids`) are CUDA only.
- The value type is a choice measured in V4: `float`, `Half` (NanoVDB 13.2)
  or the quantized `Fp8` / `Fp16` / `FpN`; `PNanoVDB.h` reads all of them.
- Check: an `erhe_voxel_tests` case converts a sphere grid and compares
  NanoVDB samples on the CPU against `Grid::sample` at the same points.

### V3 PNanoVDB in erhe shaders

`nanovdb/PNanoVDB.h` compiles as GLSL with `PNANOVDB_GLSL` defined: 32-bit
addressing, 64-bit values read as `uvec2` (no 64-bit integer extension), the
grid read from a `uint` storage buffer the including shader declares as
`pnanovdb_buf_data`, and HDDA ray stepping with
`pnanovdb_hdda_zero_crossing` enabled by default.

- Shaders are runtime files under `res/shaders/` resolved by
  `erhe::graphics` `Glsl_includer`, and ship in the Android APK, so the
  header has to be reachable there; how it gets there (vendored copy with
  its license, or copied from the CPM source at configure time) is decided
  in this step.
- Check: a compute shader that includes it and samples a grid uploaded from
  V2 compiles through glslang on Vulkan and OpenGL and through SPIRV-Cross
  on Metal, and returns the V2 test's values.

### V4 Raymarched SDF preview

A viewport preview of an `sdf` pin's grid, raymarched through V3 instead of
meshed with `sdf_mesh`, so parameter edits show without `volumeToMesh`.
Its editor design (which node's grid is shown, the renderer it hooks into,
when the buffer is re-uploaded - on the graph's change, `AGENTS.md` "No
'update each frame' patterns") is written into this plan before it is
built. The analytic function preview of `doc/plans/geometry_graph/sdf3d.md`
"Later" shares the raymarcher.

- Check: `render_scene_image` of a graph with an SDF node shows the
  raymarched surface where `sdf_mesh` of the same grid puts the mesh.

## Later ideas

- Implicit-function nodes rendered into a grid, as PicoGK's `RenderImplicit`
  does: `doc/plans/geometry_graph/sdf3d.md`.
- Lattice and beam nodes - PicoGK-style engineering lattices; its round and
  flat-cone SDFs are the recipe.
- `.vdb` asset import and export, which means revisiting `USE_ZLIB` and
  `USE_ZSTD` for file compatibility with DCC tools (Blosc is bundled in the
  core since OpenVDB 14), through the `openvdb::codecs` I/O of OpenVDB 13.2.
- Fog volumes (density grids from `.vdb` files) rendered through the V3
  shader access, after `.vdb` import.
- A baked scene SDF read on the GPU through V3 for distance queries (soft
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
