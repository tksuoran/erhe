# Raymarched preview of voxel grids (NanoVDB)

Status: in progress

Written 2026-12-04. "Execution" is the run-book for the session that builds
it.

This plan extends `doc/erhe/voxel.md`, the "GLSL emitter" section of
`doc/erhe/sdf.md` and the "Node previews" and "Viewport preview" paragraphs
of `doc/editor/geometry_nodes.md`. It makes a tree that contains an
`sdf_function_from_grid` leaf show in the raymarched preview: the grid is
converted to a NanoVDB buffer on the CPU, uploaded as a storage buffer, and
sampled in the emitted `sdf_map` through `PNanoVDB.h`. It is phase 8b of
`doc/plans/geometry_graph/sdf3d.md` and the NanoVDB steps of
`doc/plans/geometry_graph/openvdb_sdf.md`, which both point here.

## Rulings

The user ruled on the open decisions on 2026-12-04:

- R1 Vendor `PNanoVDB.h` under `res/shaders/` (D3). Android support of the
  grid preview is future work; the vendored copy is still the way, since
  the desktop editor also loads shaders from `res/` at run time.
- R2 Apply the value-type switch rule of D5 without a further question and
  report the table.
- R3 When `PNanoVDB.h` does not compile unmodified on a backend, V3 stops
  and reports; the fix goes through the user's `tksuoran/openvdb` fork,
  which only the user pushes. The vendored file stays byte-identical.
- R4 Accept the step cap of 768 (D16); keep `assembleQuestRelease` (build
  only) in the final pass.
- R5 (2026-12-04) The raymarch programs are created off the main thread:
  "fix the root cause instead of tolerating it". The preview appears when
  its program is ready and nothing blocks; `call_patient()` of
  `scripts/sdf_function_verify.py` goes (D20 - D27, phase 8).

## Source facts

What the decisions rest on, read from the pinned sources (OpenVDB fork tag
`erhe-2026-12-03`, NanoVDB 32.11.0, in `.cpm_cache/openvdb/`) and the erhe
tree at `a8ea72d95`.

- S1 `nanovdb` is an INTERFACE (header-only) target. With
  `NANOVDB_USE_OPENVDB ON` its CMake stops with a fatal error unless
  `NANOVDB_USE_TBB` is ON; `NANOVDB_USE_BLOSC` defaults ON and builds a
  static `nanovdb_blosc`; `NANOVDB_BUILD_TOOLS` defaults ON; the target adds
  `/bigobj`, `NOMINMAX` and `_USE_MATH_DEFINES` on Windows and
  `-Wno-invalid-offsetof` on GCC to whatever links it. It is installed into
  an export set `NanoVDBTargets`, and it links `TBB::tbb` (already in an
  export set, `TBB_INSTALL ON`).
- S2 `PNanoVDB.h` in GLSL mode (`PNANOVDB_GLSL`): `pnanovdb_buf_t` is an
  empty tag struct and every read goes to ONE global array named
  `pnanovdb_buf_data`, indexed by `byte_offset >> 2`. Addresses are 32-bit
  byte offsets, 64-bit values are `uvec2`. Every global it declares starts
  with `pnanovdb_` or `PNANOVDB_`. The file is ASCII, 3652 lines, Apache-2.0.
- S3 `PNanoVDB.h` has no trilinear sampler; it gives a read accessor
  (`pnanovdb_readaccessor_get_value_address_and_level`) and per-type value
  reads (`pnanovdb_read_float`, `pnanovdb_read_half`,
  `pnanovdb_root_fp8_read_float`, `pnanovdb_root_fp16_read_float`).
- S4 `pnanovdb_hdda_zero_crossing` reads values with
  `PNANOVDB_GRID_TYPE_FLOAT` hard-coded and reports the first voxel whose
  nearest-voxel value changes sign.
- S5 `PNanoVDB.h` declares GLSL functions that use `double`
  (`packDouble2x32`). erhe links shaders without `EShMsgKeepUncalled`, so
  glslang removes the bodies of uncalled functions before SPIR-V is
  generated; the Vulkan device is created with `shaderFloat64` off, and
  Metal Shading Language has no `double`.
- S6 NanoVDB node offsets are relative to the grid's own start, so several
  grids can lie in one buffer, each addressed by its start offset.
- S7 The Android APK stages only the git-tracked files of `res/`
  (`android-project/app/build.gradle`), and `ERHE_VOXEL_LIBRARY` is forced
  to `none` there, so no OpenVDB source exists in an Android configure.
- S8 A shader given as a source string (the raymarch fragment shader: emitted
  source plus host text) has its `#include` lines resolved by the glslang
  includer on Vulkan and Metal; on OpenGL only a shader given as a file
  path goes through `Glsl_file_loader`
  (`shader_stages_create_info.cpp`, `final_source()`).
- S9 `Sdf_raymarch_input` (emitted program, box, step scale) is built on
  the evaluation worker; `Sdf_raymarch_renderer::prepare()` and
  `prepare_viewport()` run on the main thread when a run finishes; the
  composition prepare looks the viewport program up by source hash each
  frame and stores the pointer in `Sdf_raymarch_draw`.
- S10 `get_step_scale()` already takes 1 / L from `get_lipschitz()`, and
  `Grid_function` reports sqrt(3), so a tree with a grid leaf marches with
  the sqrt(3) bound today. Outside the narrow band the grid value is the
  plateau +/- background (3 voxels), so one march step there is
  `background / sqrt(3)`, about 1.73 voxels.
- S11 `Grid::sample` transforms world to index space in double precision
  and interpolates in float; a voxel (i, j, k) has its center at
  `(i, j, k) * voxel_size`.
- S12 Vulkan guarantees `maxStorageBufferRange` of at least 2^27 bytes;
  `Device_info` has no field for the actual limit.

S13 - S27 are read from the erhe tree at `8493d64d3`, for phase 8.

- S13 What blocks. `prepare()` builds the thumbnail program
  (`build_shader_stages`, `Shader_stages`, a `Render_pipeline` of the fixed
  thumbnail format; `sdf_raymarch_renderer.cpp:337-358`) and
  `prepare_viewport()` the viewport program (`Shader_stages` and a
  `Base_render_pipeline`, which creates no backend object; `:401-425`),
  both called from `finish_evaluation()` on the main thread
  (`geometry_graph_window.cpp:834-843`). The viewport pass creates its
  backend pipeline at the first draw of each key (render pass format, front
  face flip): `get_pipeline_for()` in `render_viewport()`
  (`sdf_raymarch_renderer.cpp:683-690`), in phase R, which the main thread
  joins. `call_patient()` wraps `render_scene_image` too
  (`sdf_function_verify.py:542, 629, 639, 752`).
- S14 One evaluation run is in flight at a time (`m_evaluation_run`,
  `geometry_graph_window.cpp:913-923`), it evaluates its nodes one after
  another on one thread, and it already holds a `Scoped_worker_context`
  (`:780`). The inputs are made inside it:
  `Geometry_graph_node::build_preview_primitive()`
  (`geometry_graph_node.cpp:309`) and `Sdf_raymarch_node::evaluate()`
  (`sdf_raymarch_node.cpp:142`). The shadow graph already carries a
  renderer-side pointer for the worker (`set_preview_mesh_memory`,
  `geometry_graph.hpp:77`).
- S15 A device without worker contexts runs the same run inline on the main
  thread (`geometry_graph_window.cpp:794-801`).
  `Device::supports_worker_contexts()` is true on Vulkan and Metal
  (`device.cpp:221-226`, so on Quest too) and on OpenGL with a window; it
  is false on OpenGL with no window (`gl_device.cpp:1888-1929`).
- S16 Vulkan, any thread: `Shader_stages_prototype` (glslang, the SPIR-V
  cache), `Shader_stages` (`vkCreateShaderModule`, a debug label) and
  `Render_pipeline` touch no unguarded device member. The compatible render
  pass map has `m_compatible_render_pass_mutex`
  (`vulkan_device.hpp:911`); `vkCreateGraphicsPipelines` takes the device's
  one `VkPipelineCache` (`vulkan_render_pipeline.cpp:301-304`), created
  with flags 0 (`vulkan_device_init.cpp:2440-2447`), so the driver
  synchronizes it; destruction is a completion handler (`:325-334`). The
  shader program observer is copied under a mutex and runs on the building
  thread (`device.cpp:438-448`). `doc/erhe/graphics.md` "Thread safety"
  lists the caches.
- S17 The SPIR-V cache has no in-memory state; it writes
  `<key>.spv.tmp.<process id>` and renames (`spirv_cache.cpp:146-170`). Two
  threads of one process storing the same key at once share that temporary
  file.
- S18 `Base_render_pipeline::get_pipeline_for()` looks its variant map up
  under `m_mutex`, creates outside the lock and emplaces under it, so two
  threads creating one key leave one variant and destroy the other
  (`render_pipeline.cpp:296-312`). It has no lookup that creates nothing,
  and the key is derived from a `Render_pass_descriptor`, which exists at
  the draw only (`set_format_from_render_pass`, `render_pipeline.cpp:24`).
- S19 OpenGL: `Render_pipeline` creates no GL object
  (`gl_render_pipeline.cpp:5-18`), so a variant costs nothing and needs no
  context. A program is a shared object and may be created on a worker
  context (`doc/erhe/gl_worker_thread_contexts.md` requirement 1,
  `Device_impl::create_program`), but the cross-context publication (fence
  and flush on the producer, wait on the consumer) exists for buffers and
  textures only (`Gl_publication_sync`, `gl_buffer.hpp:102`,
  `gl_texture.hpp:86`), and no worker call site builds a program today
  (same document, "The worker call sites").
- S20 Metal: pipeline states are created per call with no backend cache and
  destroyed through completion handlers (`doc/erhe/metal_backend.md`
  "Thread safety"); no Metal machine is in this plan's runs (D19).
- S21 The renderer's members a compile reads (`m_fragment_text`, the four
  blocks, the four bind group layouts, `m_fragment_outputs`) are written in
  the constructor only. `m_cache` is an `unordered_map` whose entries the
  render phase reads through pointers stored by the composition prepare
  (`sdf_raymarch_renderer.hpp`, the comment on `m_cache`;
  `geometry_graph_mesh_system.cpp:212`); `m_buffers` is main thread only.
- S22 The editor's shader error callback is fatal
  (`editor.cpp:3108-3115`), on whichever thread compiles, so
  `Sdf_raymarch_status::compile_failed` is reached only through an invalid
  pipeline.
- S23 The MCP server expires a request 5 s after its last progress, a
  running one never (`mcp_server.cpp:428-447`). `get_geometry_graph` is the
  evaluation barrier: it waits on the run's condition variable on the main
  thread (`mcp_server_graphs.cpp:303`,
  `geometry_graph_window.cpp:1198-1214`).
- S24 `App_context::get_async_in_flight_count()` sums the two async
  counters with mutex-guarded counts of other owners
  (`app_context.cpp:122-131`); `get_async_status` reports each term
  (`mcp_server_scene_query.cpp:3594-3600`).
- S25 `render_scene_image` spans frames through a deferred request:
  `Scene_image_capture::poll()` gives `rendering`, `in_flight`, `complete`
  or `failed`, and the action defers itself while the first two hold
  (`mcp_server_file_io.cpp:1890-1900`, `scene_image_capture.hpp:252-257`).
- S26 `spirv_cache/` and `pipeline_cache/` are directories under the
  editor's working directory (`device.cpp:92`,
  `vulkan_device_init.cpp:827`); Mesa keeps its own shader cache, off with
  `MESA_SHADER_CACHE_DISABLE=true`.
- S27 No source file calls a glslang process or thread initialization by
  name, and every `build_shader_stages` call of the editor runs on the main
  thread today (the parallel compile of `programs.cpp:106-127` is commented
  out); scout A1 settles what glslang needs on a second thread.

## Decisions

### Build

**D1 NanoVDB options and linkage.** The OpenVDB option block of the
top-level `CMakeLists.txt` sets `OPENVDB_BUILD_NANOVDB ON`,
`NANOVDB_USE_OPENVDB ON`, `NANOVDB_USE_TBB ON`, and OFF for
`NANOVDB_BUILD_TOOLS`, `NANOVDB_BUILD_UNITTESTS`, `NANOVDB_BUILD_EXAMPLES`,
`NANOVDB_BUILD_PYTHON_MODULE`, `NANOVDB_USE_BLOSC`, `NANOVDB_USE_ZLIB`,
`NANOVDB_USE_CUDA` and `NANOVDB_USE_INTRINSICS`. `erhe_voxel` links
`nanovdb` PRIVATE; NanoVDB headers are included by one source file,
`erhe_voxel/nanovdb_grid.cpp`, and by the voxel tests (which link `nanovdb`
themselves, as they link `openvdb`). Reason: S1 - the conversion needs the
OpenVDB and TBB switches, everything else would add a library or a host
dependency; PRIVATE keeps the target's compile options and the headers
behind the `Grid_impl` pimpl rule of `doc/erhe/voxel.md`.

**D2 The `none` build and Android.** Nothing of NanoVDB is configured there.
The parts of this plan in `erhe::sdf` (D6), `erhe::graphics` (D12) and the
editor's `Sdf_raymarch_renderer` (D7 - D10, D16) are built in every
configuration and stay dormant: only `erhe::voxel::Grid_function` creates
buffer data, and it exists only with OpenVDB. The shader files of D3 and D11
ship in the APK as tracked `res/` files and are never included there.
Reason: the renderer and the emitter are already unconditional
(`doc/plans/geometry_graph/sdf3d.md` D1); a second conditional path in them
would be code that only the `none` build compiles.

**D3 `PNanoVDB.h` is vendored.** `res/shaders/pnanovdb/PNanoVDB.h` is a
byte-identical copy of `nanovdb/nanovdb/PNanoVDB.h` of the pinned source,
committed with `res/shaders/pnanovdb/openvdb_license.txt` (the Apache-2.0
`LICENSE` of the OpenVDB repository). When `ERHE_VOXEL_LIBRARY` is `openvdb`
the configure compares the SHA-256 of the vendored file with the file in
`${openvdb_SOURCE_DIR}` and stops with a fatal error that names both paths
when they differ, so a pin bump cannot leave the shader reading another
format version than the CPU writes. A change the header needs goes into the
fork (`doc/cmake_conventions.md` "Dependencies") and reaches the vendored
copy by the same copy. Reason: S7 - a file copied at configure time is
untracked, so it would not ship in the APK, and it would be a generated file
in the source tree that desktop builds run from; `res/shaders/` is the
include path both the editor and the library GPU tests can name.

### Value type

**D4 Conversion API.** `erhe_voxel/voxel.hpp` gains

```
enum class Nanovdb_value_type : unsigned int { float32 = 0, half16, fp8, fp16 };
[[nodiscard]] auto Grid::to_nanovdb(Nanovdb_value_type value_type) const -> std::vector<std::uint32_t>;
```

The result is the NanoVDB grid buffer as whole 32-bit words (a NanoVDB
buffer is a multiple of 32 bytes), built with
`nanovdb::tools::createNanoGrid` with the checksum disabled and dithering
off. It is a cold path (once per grid, on the evaluation worker) and may
allocate. `FpN` is left out: its bit width varies per leaf, which costs a
branch per read, and `fp8` and `fp16` bracket it. Reason for words: the
shader array is `uint` (S2), and consumers include no NanoVDB header.

**D5 The default is `float32`; the others are measured in unit M1.**
`float32` stores the grid's own values, so the GPU sample equals
`Grid::sample` up to float rounding (D17) and the preview check does not
depend on a quantization error. M1 runs after the GPU cross-check exists
(E2) and records, for a sphere and a voxelized box at voxel sizes 0.02,
0.01 and 0.005, per value type: buffer bytes, the largest
`abs(NanoVDB CPU sample - Grid::sample)` in voxels over the D17 point set,
and the GPU samples per second the cross-check logs. The preview type
(`erhe::voxel::c_preview_value_type`, one constant in `grid_function.cpp`)
changes only when a type gives a buffer at least 40 % smaller, an error of
at most 0.01 voxel and at least 0.8 of the `float32` sample rate; among
several, the smallest buffer wins. The measured table goes into
`doc/erhe/voxel.md`.

### GPU binding

**D6 Buffer data in the emitter.** `erhe::sdf` (no OpenVDB) gains a generic
read-only data buffer beside the parameter block:

- `Sdf_glsl_buffer_data`: `std::vector<std::uint32_t> words` and a
  process-unique `std::uint64_t id` (a counter under a mutex in
  `make_sdf_glsl_buffer_data(words)`); immutable once shared.
- `Sdf_glsl_emitter::add_buffer_data(std::shared_ptr<const Sdf_glsl_buffer_data>)`
  returns the GLSL `int` expression of the data's first BYTE offset in the
  program's buffer. The offset is an `int` parameter slot
  (`add_int_parameter`), so the source does not depend on it. The same data
  object added twice gets one entry. Each entry starts at a multiple of 8
  words (NanoVDB's 32-byte alignment).
- `Sdf_glsl_program` gains `buffer_entries` (data pointer, word offset, in
  emission order), `buffer_word_count`, `buffer_key` (FNV-1a over the ids
  in order; 0 with no entry) and `over_buffer_capacity` (the total exceeds
  `sdf_glsl_buffer_capacity_bytes`, D10).
- The consumer declares the storage block: `c_sdf_glsl_buffer_block`
  `"sdf_buffer"` with the member `uint words[]`
  (`c_sdf_glsl_buffer_member`), read-only.

Reason: `erhe::sdf` stays free of NanoVDB, and the texture-graph and field
users of the emitter ("Later" of `doc/plans/geometry_graph/sdf3d.md`) get
the same mechanism.

**D7 One binding, one immutable GPU buffer per distinct data list.** A
program with buffer entries reads one storage buffer that holds its entries
at their offsets. Every thumbnail and viewport input with the same list
shares one buffer: the nodes downstream of one grid all have the list
{grid}. Reason: S2 - PNanoVDB in GLSL reads one global array, so several
bindings need a custom buffer type with a branch per read and a fixed
binding count; one shared arena for all grids needs an allocator, offsets
patched on the main thread and writes ordered against frames in flight. A
list is immutable, so its buffer is written once at creation and never
again; the price is that a grid used in two different lists is on the GPU
twice.

**D8 The buffer lives with the inputs that read it.** `prepare()` and
`prepare_viewport()` (S9), when a run finishes, return the
`Sdf_raymarch_buffer` of the input's `buffer_key`: a live one from the
renderer's map of weak references, or a new one (one `Buffer` of
`buffer_word_count * 4` bytes with storage usage, filled from the entries,
and one log line with key and bytes). Each holder of an input for drawing
stores the buffer beside it, so the buffer is released, with its log line,
when the last holder drops; the backend defers the free past the frames in
flight. No frame uploads, compares or sweeps; expired map entries are
pruned when a key is inserted. The never-evicted program cache holds no
buffer and no data pointer: a program is the source of a topology (D13),
and any buffer of a matching list can be bound to it. The plan's first
version swept the map at named release points; ownership replaced it (unit
R1), since the composition slots hold draws for frames after a run.

**D9 A program with buffer data uses its own layouts.** The renderer gets a
second pair of bind group layouts (thumbnail, viewport) that add binding 2,
`storage_buffer`, fragment stage, and the `sdf_buffer` block joins
`interface_blocks` for such a program only. A program without entries is
compiled and drawn exactly as today. Reason: no dummy buffer has to be
bound for the analytic trees, and the Android and `none` builds run the
unchanged path.

**D10 Size limit.** `sdf_glsl_buffer_capacity_bytes` is 2^27 (128 MiB), the
`maxStorageBufferRange` every Vulkan device has (S12); 32-bit PNanoVDB
addresses allow 4 GiB. A program over it sets `over_buffer_capacity`, the
renderer reports `Sdf_raymarch_status::over_buffer_capacity` ("Grid too
large for the preview") in place of the preview, and nothing is uploaded. A
`float32` narrow band of 6 million voxels is about 25 MB.

### Emitter

**D11 The grid leaf.** `res/shaders/erhe_pnanovdb.glsl` is erhe's wrapper:
it defines `PNANOVDB_GLSL`, defines `pnanovdb_buf_data` as
`sdf_buffer.words`, includes `pnanovdb/PNanoVDB.h`, and defines

```
float erhe_pnanovdb_sample(int grid_byte_offset, vec3 index_position);
```

for the value type `ERHE_PNANOVDB_VALUE_TYPE` (0 - 3, the
`Nanovdb_value_type` values; a preprocessor branch selects the read). It
returns the trilinear interpolation of the 8 voxels around
`index_position` (base corner `floor`, weights the fraction, S11), read
through one `pnanovdb_readaccessor_t`; an inactive voxel or tile gives its
stored value, which is +/- background in a level set, so the result equals
`Grid::sample`. When the base corner lies in a tile and the other 7 corners
lie in the same tile, the tile value is returned after that one lookup; the
result is the same.

`Grid_function::emit_glsl()` adds the library text
`#define ERHE_PNANOVDB_VALUE_TYPE <n>` and `#include "erhe_pnanovdb.glsl"`
once (`add_library_function`), adds the grid's buffer data (D6; converted
once per `Grid_function` under `std::call_once`, with
`c_preview_value_type`) and one float slot `1 / voxel_size`, and sets the
body `return vec2(erhe_pnanovdb_sample(<offset>, p * <inverse voxel size>), 0.0);`.
The leaf is one more `sdf_node_<n>` inside `sdf_map`, so booleans and domain
operations compose with it as with any node. `set_unsupported` stays in the
emitter API for a node without a GLSL form and has no caller in the tree
after this.

**D12 Includes in a string source on OpenGL.** `final_source()` resolves the
`#include` lines of a string source with `Glsl_file_loader::process_includes`
against `extra_include_paths`, as it does for a file (S8), so the same
emitted source compiles on the three backends. The raymarch programs add
`res/shaders` to their include paths.

**D13 Reserved names.** The rule of `doc/erhe/sdf.md` "GLSL emitter" gains:
globals whose names start with `pnanovdb_`, `PNANOVDB_`, `NANOVDB_`,
`erhe_pnanovdb_` or `ERHE_PNANOVDB_` belong to the included files (S2); the block name
`sdf_buffer` belongs to the emitter. No library function, host global or
node-local name starts with those prefixes. The deviceless emit test checks
the library names of every descriptor against the prefixes.

**D14 The source hash depends on the topology only.** The grid's offset,
its voxel size and every word of its data are parameter slots or buffer
contents; the hash covers the source text, which holds the include line
and the value type. A new grid under the same tree shape (a voxel size
edit upstream of `voxelize`) reuses the compiled program and uploads one
buffer (D8); a parameter edit downstream of the grid reuses both.

**D15 No `double` reaches a backend.** The wrapper calls only the float
paths of `PNanoVDB.h` (the index position is computed from the voxel size
slot, not from the grid's double-precision map), so S5 removes every
`double` function. The validation run of D18 is the gate on Vulkan
(a `Float64` capability is a validation error with `shaderFloat64` off); on
Metal the SPIRV-Cross compile is (D19).

### March

**D16 One sphere-trace path with a step budget from the band.** The
fragment shaders keep their loop: step `d * step_scale` with `step_scale`
1 / sqrt(3) for a tree with a grid leaf (S10), hit test and normal
unchanged. HDDA zero crossing is not used: it reads `float32` only and
finds a nearest-voxel crossing, not the trilinear surface (S4), it applies
to a tree that is one grid and nothing else, and a second march path would
have to agree with the first at every pixel. The step count becomes a value
of the input: `Sdf_raymarch_input::max_steps` is 96 for a tree with an
infinite trusted band, else
`min(96 + ceil(length(box diagonal) / (T * step_scale)), 768)` with `T` the
root's `get_clamp_distance()`; it is computed on the worker and written to
the view blocks (a new `vec4` in the thumbnail block; `depth_mode.z` in the
viewport block). Reason: on the plateau the function returns `T`, so
crossing the box takes `diagonal / (T * step_scale)` steps (S10); a 512^3
voxel box needs about 610. The tile shortcut of D11 keeps a plateau step at
one lookup.

**D17 CPU / GPU agreement.** `sdf_map` of a tree with a grid leaf is the
same function as `evaluate()` everywhere, plateau included, so the
cross-check compares all points:

- the leaf alone, over a seeded point set in `get_bounds()` grown by twice
  the background: `abs(GPU - Grid::sample) <= 1e-3 * voxel_size` with
  `float32` (the float index transform against the double one of S11, at
  gradient at most sqrt(3)); for another value type the bound is that plus
  the error M1 measures;
- trees over the leaf, by the rule of `Sdf_glsl.cross_check` (1e-4 of the
  point set's extent, ids equal): `sdf3d_translate`, `sdf3d_scale`, `twist`,
  `sdf3d_smoothboolean` with an `sdf3d_sphere`, `sdf3d_boolean` of two grids
  of different voxel sizes (two entries in one buffer), and one grid
  function referenced twice (one entry).

### Tests and verification

**D18 Checks.**

| Check | Where | What |
|---|---|---|
| `Voxel_log.openvdb_warning_reaches_erhe_log` | `erhe_voxel_tests` | V1 |
| `Nanovdb.sample_matches_grid` | `erhe_voxel_tests` | each value type: `nanovdb::math` trilinear sampler on the `to_nanovdb` buffer against `Grid::sample` on a seeded point set (`float32` within 1e-4 voxel; the others within their documented quantization step); the buffer is whole words and starts with the NanoVDB magic |
| `Sdf_glsl_emit.buffer_*` | `erhe_sdf_tests` | D6: offsets are int slots and the source and hash do not change with the data; one entry for data added twice; 8-word alignment; `buffer_key` differs for different lists; over capacity is reported; D13 prefixes |
| `Sdf_grid_function.emit_glsl_*` | `erhe_voxel_tests` | D11, D14: the program is supported, has one entry per distinct grid, and two grids under the same tree shape give the same source hash |
| `Pnanovdb.sample_matches_grid` | `erhe_voxel_gpu_tests` (new, device-backed, labeled `gpu`) | a compute shader that includes `erhe_pnanovdb.glsl` samples an uploaded sphere grid and a voxelized box; D17 first bullet; two grids in one buffer at different offsets |
| `Sdf_grid_glsl.cross_check` | `erhe_voxel_gpu_tests` | D17 second bullet, through the `sdf_map` evaluation helper of `Sdf_glsl.cross_check` (moved into `erhe::gpu_test_support`, not copied); logs samples per second |
| `--only-grids` | `scripts/sdf_function_verify.py` | below |
| `--only-preview` | `scripts/sdf_function_verify.py` | unchanged; shows the analytic path still draws |
| Validation run | Vulkan SDK environment of `memory-bank/local/context.md` | `erhe_voxel_gpu_tests`, and `--only-grids` with `vulkan_validation_layers` true in the run's copy of `config/editor/erhe_graphics.json`; a validation error aborts the run |

The `grids` group keeps its trusted-band checks and replaces its two "no
preview" expectations with:

1. `sdf_sphere` grid -> `sdf_function_from_grid`: the node reports no
   preview warning; one `capture_screenshot` of the graph window shows the
   thumbnail (read by the orchestrator).
2. `box` -> `voxelize` -> `sdf_function_from_grid` -> `sdf_raymarch`, and
   the same grid -> `sdf_mesh` -> output: `render_scene_image` with only the
   raymarch and with only the mesh, and the silhouettes overlap by at least
   97 %, by the functions of the `preview` group.
3. `sdf3d_smoothboolean` of the grid function and an `sdf3d_sphere` ->
   `sdf_raymarch`, against `sdf_rasterize` -> `sdf_mesh` of the same
   function: the same overlap.
4. A smooth union of two grid functions with different voxel sizes draws
   (covered pixels above a floor) with no warning on the sink.
5. Upload triggers, counted from the D8 log lines in `logs/log.txt`: a
   parameter edit downstream of the grid adds no upload line; a voxel size
   edit upstream adds one and a release line for the old buffer; its undo
   gives the first image again.

The over-capacity path of D10 is covered by `Sdf_glsl_emit.buffer_*` (the
flag) and by the K2 review (the status and its text); the script builds no
128 MiB grid.

### Programs off the main thread

**D20 The evaluation run compiles.** The run that emits a source also
builds its program, so a run finishes with its programs in the cache.
`Sdf_raymarch_renderer` gains two functions any thread may call,
`compile_thumbnail(const Sdf_raymarch_input&)` and
`compile_viewport(const Sdf_raymarch_input&)`: a refused input (D10, over
capacity, unsupported) compiles nothing, a cached hash returns at once.
`build_preview_primitive()` calls the first and
`Sdf_raymarch_node::evaluate()` the second, right after
`make_sdf_raymarch_input()`; the shadow graph carries the renderer pointer
as it carries the preview mesh memory (S14). Reason: S14 - one run at a
time, sequential, already under a worker context, and the main thread
already waits for `done`, so no new task, state or wait exists; S15 - a
device without worker contexts takes the existing inline branch, a
capability the code already asks for, with no branch of its own.

**D21 A pipeline variant by format, and a lookup that creates nothing.**
`erhe::graphics` gains (`render_pipeline.hpp`):

```
class Render_pass_format; // what set_format_from_render_pass() derives: attachment count and formats, sample count, view mask, fragment density map
[[nodiscard]] auto make_render_pass_format(const Render_pass_descriptor& descriptor) -> Render_pass_format;
enum class Front_face_flip : unsigned int { disabled = 0, enabled };
// Base_render_pipeline:
[[nodiscard]] auto find_pipeline_for(const Render_pass_format&, const Shader_stages*, const Vertex_input_state*, const erhe::dataformat::Vertex_format*, Front_face_flip) const -> Render_pipeline*; // null when the variant does not exist
[[nodiscard]] auto get_pipeline_for (const Render_pass_format&, const Shader_stages*, const Vertex_input_state*, const erhe::dataformat::Vertex_format*, Front_face_flip) -> Render_pipeline*;       // creates; any thread
```

Both hash as the existing `get_pipeline_for()` does, which keeps its
signature and derives its format through `make_render_pass_format()`.
`Render_pass_format` holds values only, so a worker keeps it past the pass.
Reason: S18.

**D22 OpenGL: a program linked on a worker context is published.** The GL
`Shader_stages_impl` gets a `Gl_publication_sync` as `Buffer_impl` has:
fence then flush once the link result is read on a worker context, and
the consumer waits once before the program's first use in a render or
compute encoder. A program built on the main context has no sync. Reason:
S19 - with D20 the windowed OpenGL editor links on a share context, and the
publication rule of `doc/erhe/gl_worker_thread_contexts.md` is a rule about
every producer.

**D23 The program cache is filled under a mutex with whole entries.** The
thumbnail and the viewport form are separate entries (two maps keyed by
source hash, one `m_cache_mutex`). A compile looks its hash up under the
lock, builds outside it, and emplaces under it; the first entry stays and a
second build of the same hash is destroyed (the backend defers the free,
S16). An entry is never written after it is inserted and never evicted, so
the pointers the composition prepare stores stay valid (S21); a failed
build is an entry too. Two builds of one hash cannot overlap today (S14: one
run, sequential; an inline run is the only run); the lock and the
first-wins insert make it correct without that. The compile logs one line:
form, source hash, milliseconds, and whether the thread is the main thread.

**D24 Viewport variants are created by workers only.** The renderer keeps,
under `m_cache_mutex`, the list of `Render_pass_format` values its viewport
pass has drawn into (a few: the viewports, `render_scene_image`).
`compile_viewport()` creates the unflipped variant of each listed format
(D21) before it inserts the entry. `render_viewport()` calls
`find_pipeline_for()`; on a miss it skips the draw and requests the variant:
under the lock the format joins the list and the key (source hash, format,
flip) joins a pending list unless it is there, and a task on the editor's
executor calls `get_pipeline_for()` and removes the key. The hit path
allocates nothing. Without worker contexts (S15) the request creates the
variant in place, which costs nothing there (S19). The pending count is one
more term of `get_async_in_flight_count()` and its own field of
`get_async_status` (S24); it is mutex-guarded, no atomic is added. Reason:
S13, S18 - the format is known at the draw only, and the draw is in the
render phase, which the main thread joins.

**D25 The main thread looks up.** `prepare()` and `prepare_viewport()` keep
their callers (`finish_evaluation()`, `take_evaluated()`), compile nothing
and return the status of the cached entry, `pending` when there is none;
they still give the source its buffer (D8), so upload and release stay main
thread work at run finish and their log lines keep their order.

**D26 `render_scene_image` returns a pass that requested nothing.** When
the frame that rendered the capture requested a variant (D24), the capture
stays `rendering` until the renderer's pending count is zero and renders
again; the request keeps deferring (S25). Reason: an image taken on the
first draw of a format would lack the function, and the script would have
to render twice.

**D27 Checks.** `call_patient()` is removed; `Graph.call` and the
`render_scene_image` calls use `editor.call`. A new group `responsive` of
`scripts/sdf_function_verify.py` builds a grid tree with the non-barrier
tools, then polls `get_async_status` until the D23 log line of the tree's
thumbnail program appears (`logs/log.txt`, 120 s), timing every reply. It
checks: no reply took longer than 1 s; the log line names a thread other
than the main thread (on a device with worker contexts); the thumbnail then
draws (the check of `grids` case 1). It prints the compile milliseconds. A
cold run is the recipe of the verification row, not script logic: a fresh
working directory without `spirv_cache/` and `pipeline_cache/`, and
`MESA_SHADER_CACHE_DISABLE=true` (S26). `grids` and `preview` keep their
checks: a thumbnail is ready when its run is, and case 5 counts the same
upload lines (D25).

### Metal and OpenGL

**D19 What each machine checks.** On this Linux machine: Vulkan (headless
tree, all of D18, validation on) and OpenGL (`build_ninja_linux`, tests on:
build, `erhe_voxel_gpu_tests`, `erhe_graphics_gpu_tests --gtest_filter='*Sdf_glsl.*'`
for the D12 change, `scripts/sdf_function_verify.py --editor build_ninja_linux/bin/editor` once
with `--only-grids` and once with `--only-preview`).
Left for a macOS session, listed in "Later": the Metal build,
`erhe_voxel_gpu_tests` and `--only-grids` there. What the source shows for
Metal: the storage block is a read-only unsized `uint` array in the fragment
stage, which the existing renderers with storage blocks already pass
through SPIRV-Cross; D15 keeps `double` out.

## Open decisions

- O1 The `get_geometry_graph` barrier blocks the main thread for the whole
  run (S23), and with D20 a run with a new grid tree is 2.5 - 5 s longer on
  a cold cache. The request is running, so it does not expire, but the
  window is frozen and a request of another client queued behind it for
  more than 5 s expires. Recommendation: make the barrier a deferred
  request that is answered in the frame the last run finished, as
  `render_scene_image` defers (S25); unit A3 below does it and is dropped
  when the user keeps the blocking barrier.

## Phases

Each phase is one or more commits ("Execution" lists them). A commit that
changes the public API of `erhe::voxel`, `erhe::sdf` or `erhe::graphics`
adds its `CHANGELOG.md` line.

1. **Build.** D1, D3; the file lists of the later units.
2. **OpenVDB log sink.** `erhe::voxel` gets its own logger,
   `erhe_voxel/voxel_log.hpp` / `voxel_log.cpp` after
   `erhe_geometry/geometry_log.cpp`, category `erhe.voxel.openvdb`,
   initialized wherever the other library loggers are.
   `ensure_openvdb_initialized()` registers, once, a subclass of
   `openvdb::logging::Sink` whose `append(level, message, file, line)`
   forwards to that logger (`Debug`, `Info`, `Warn`, `Error`, `Fatal` to
   debug, info, warn, error, critical), then removes the default sink with
   `removeSink(ConsoleSink::defaultName())`. `append` runs on the thread
   that logged and does not throw. Reason: OpenVDB's default `ConsoleSink`
   writes to `std::cerr`, outside `logs/log.txt` (`AGENTS.md` "Logging").
3. **CPU conversion.** D4.
4. **Shader access.** D11 (the wrapper and the sampler), D12, D15, and
   `Pnanovdb.sample_matches_grid`.
5. **Emitter.** D6, D13, then the grid leaf of D11 with D14 and
   `Sdf_grid_glsl.cross_check`.
6. **Preview.** D7 - D10 and D16 in `Sdf_raymarch_renderer` and the two
   fragment shaders, then the `grids` group of D18.
7. **Value type measurement.** D5.
8. **Programs off the main thread.** D21 and D22 in `erhe::graphics`, then
   D20 and D23 with D25 (the run compiles, the main thread looks up), then
   D24 with D26 (no variant is created in the render phase), with the
   checks of D27; O1 as ruled. The NanoVDB word assembly at run finish
   stays on the main thread ("Later").

The documents change at integration: `doc/erhe/voxel.md` (the logger,
`to_nanovdb`, the GLSL form of "Grid function", the M1 table, the vendored
header under a "Third-party material" heading, its "Future work" link),
`doc/erhe/sdf.md` "GLSL emitter" (D6, D13), `doc/erhe/graphics.md` (D12),
`doc/editor/geometry_nodes.md` "Node previews", "Viewport preview" and
"Verification" (D7 - D10, D16, the `grids` group; for phase 8 D20, D23 -
D27 and the `responsive` group), `doc/erhe/graphics.md` (D21),
`doc/erhe/gl_worker_thread_contexts.md` (D22: the publication point, the
call site, the test), and the NanoVDB build
traps the units meet into `doc/plans/geometry_graph/openvdb_sdf.md` "Build
traps to keep in mind". This plan keeps what is left.

## Execution

The orchestrator follows `doc/agents/orchestration_harness.md`; this section
states only what is specific to this plan.

### Units

One unit is one commit. Size: S under 200 changed lines, M under 600, L
above (the vendored header of P0 is not counted).

| Unit | Content | Size | Coder | Needs |
|---|---|---|---|---|
| G1 | D21 and `Base_render_pipeline_variants.*` in `erhe_graphics_gpu_tests`: `find_pipeline_for` is null before and the pointer of `get_pipeline_for` after; two threads creating one key leave one variant; the descriptor overload returns the same variant | S | `sonnet` | - |
| G2 | D22 and a `Worker_context_gl_test` case: a program linked on a worker context draws on the main context | S | `opus` | - |
| A1 | D20, D23, D25; the `responsive` group of D27 | M | `opus` | G1, G2 |
| A2 | D24, D26; `call_patient()` removed (D27) | M | `opus` | A1 |
| A3 | O1, when accepted: the deferred barrier | S | `opus` | A1 |

`sonnet` units are the ones this plan specifies down to the interface;
when one stops on something the plan did not foresee (P0: a configure
failure the S1 notes do not explain), the orchestrator hands the same brief
with the coder's finding to an `opus` coder. V3 stops and reports the
diagnostics, without editing the vendored file, if `PNanoVDB.h` does not
compile unmodified on a backend (ruling R3).

Lanes (main clone, `../erhe-worker-a`, `../erhe-worker-b`; at most two
coders at once):

| Step | Lane A | Lane B |
|---|---|---|
| 1 | G1 (`../erhe-worker-a`) | G2 (main clone, the OpenGL tree) |
| 2 | A1 (`../erhe-worker-a`) | - |
| 3 | A2 (`../erhe-worker-a`) | A3 (`../erhe-worker-b`) |
| 4 | K3, its fix units, the final pass | - |

The files of two units in one step do not overlap: V1 has `voxel_log.*`,
`grid_impl.hpp`, `test_voxel_log.cpp`, the voxel test `main.cpp` and the
logger initialization site; V2 has `voxel.hpp`, `nanovdb_grid.cpp`,
`test_nanovdb.cpp`; V3 has `res/shaders/erhe_pnanovdb.glsl`,
`shader_stages_create_info.cpp`, `test_pnanovdb_gpu.cpp`; E1 has
`src/erhe/sdf/`; R1 has `src/editor/` and `res/editor/shaders/`; M1 has the
voxel tests. Phase 8: G1 has `render_pipeline.hpp` / `.cpp` and its test
file; G2 has `gl/gl_shader_stages.*`, the two GL encoders and
`test_worker_context_gl.cpp`; A1 has `sdf_raymarch_renderer.*`,
`src/editor/geometry_graph/` and the script; A2 has
`sdf_raymarch_renderer.*`, `app_context.cpp`, `scene_image_capture.*`, the
`render_scene_image` and `get_async_status` actions and the script; A3 has
`mcp_server_graphs.cpp` and the barrier of `geometry_graph_window.*`, which
A2 leaves alone. `CHANGELOG.md` and the documents are written by the
orchestrator at integration from the lines each coder reports.

### Scouts

Before the brief of a unit the orchestrator asks one scout, and puts the
answer (locations only, unless stated) into the brief:

| Unit | Model | Question |
|---|---|---|
| V1 | `haiku` | Where the library loggers (`erhe::geometry`, `erhe::sdf`) are initialized: the editor call site and each test `main.cpp` |
| V3 | `haiku` | Where `final_source()` appends a string source, where `Glsl_file_loader::process_includes` is called, and which GPU test passes `extra_include_paths` under `res/shaders` |
| R1 | `sonnet` | How a `Buffer` destroyed on the main thread is kept alive for frames in flight on Vulkan and Metal, and which editor renderer binds a persistent (not ring) storage buffer inside a render pass: the calls it makes, in order |
| R1 | `haiku` | Where the graph window's run-finished handling calls `prepare()` and `prepare_viewport()`, and every place a `Sdf_raymarch_input` reference is dropped (`Geometry_graph_node`, `Graph_mesh`, `Geometry_graph_mesh_system`) |
| R2 | `haiku` | Line ranges of `run_preview`, `run_grids`, `Mesh_chain`, `pfm_coverage` and the log-reading helper (if any) of `scripts/sdf_function_verify.py` |
| G2 | `sonnet` | Where the GL backend first uses a program of a `Shader_stages` (render and compute encoders, state tracker), where `Buffer_impl` publishes and waits (the calls, in order), and whether the GL `Shader_stages_prototype` path touches anything main-context only (`ERHE_VERIFY_GL_THREAD_MAIN_CONTEXT`, the shader monitor) |
| A1 | `sonnet` | S27: what glslang needs before a second thread compiles (process and thread initialization in the pinned glslang, where erhe calls it), and whether any erhe path compiles a shader off the main thread today; how a thread reports that it is the main thread (`erhe::utility::Thread_roles`) |
| A1 | `haiku` | How a shadow node reaches renderer-side objects during a run (`set_preview_mesh_memory` and its readers), and which group nodes evaluate a subgraph inside the run |
| A2 | `sonnet` | The states of `Scene_image_capture` and where the main thread learns that the capture's frame finished rendering; how a task is spawned from the render thread and drained at shutdown (`erhe::task::spawn`, the spawn guard of `doc/erhe/gl_worker_context_enforcement.md`); whether a scene viewport redraws every frame |

### Build trees

- Every coder builds `build_ninja_linux_vulkan_headless` of its own
  checkout (Release, tests on). P0 changes the option block, so each tree
  is configured again after P0 is integrated
  (`CPM_SOURCE_CACHE=<main clone>/.cpm_cache scripts/configure_ninja_linux_vulkan_headless.sh -DERHE_VOXEL_LIBRARY=openvdb`);
  NanoVDB is header-only, so OpenVDB is not rebuilt.
- A worker worktree is reset to the main clone's head
  (`git checkout -B local/worker-a <head>`), configured and built in full
  once; the orchestrator starts both worker builds while it reviews P0.
- A unit after P0 adds no file, so it needs no reconfigure.
- GPU tests and a validation run need the Vulkan SDK environment of
  `memory-bank/local/context.md`. Verify scripts run in a worker worktree
  or a detached worktree at head, where `config/editor/` is the committed
  one.
- The OpenGL tree is the main clone's `build_ninja_linux`; the `none` build
  (editor target, `-DERHE_VOXEL_LIBRARY=none`) runs in the idle worker
  tree. Both run in the final pass only, except that G2 is built and
  checked in the OpenGL tree (tests on).
- Phase 8 adds one file (the G1 test), so the tree of G1 is configured
  again; the other units add none.
- A cold run (D27) starts the editor in a detached worktree at head whose
  `spirv_cache/` and `pipeline_cache/` are removed, with
  `MESA_SHADER_CACHE_DISABLE=true`.

### Verification

| When | What runs |
|---|---|
| P0 | configure; build `erhe_voxel`, `erhe_voxel_tests`, `erhe_voxel_gpu_tests`; the configure check fails when one byte of a scratch copy of the vendored header is changed (then restored) |
| V1 | `erhe_voxel_tests --gtest_filter='Voxel_log.*'` |
| V2 | `erhe_voxel_tests --gtest_filter='Nanovdb.*'` |
| V3 | `erhe_voxel_gpu_tests --gtest_filter='Pnanovdb.*'` with validation; `erhe_graphics_gpu_tests --gtest_filter='*Sdf_glsl.*/sdf3d_sphere'` (D12 leaves a string source without includes unchanged) |
| E1 | `erhe_sdf_tests --gtest_filter='Sdf_glsl_emit.*'` |
| E2 | `erhe_voxel_tests --gtest_filter='Sdf_grid_function.*'`; `erhe_voxel_gpu_tests --gtest_filter='Sdf_grid_glsl.*'` with validation; `erhe_graphics_gpu_tests --gtest_filter='*Sdf_glsl.*/twist'` (the moved helper) |
| R1 | `scripts/sdf_function_verify.py --only-preview`; one `render_scene_image` of case 2 of the `grids` group built by hand over MCP, read by the coder and by the orchestrator; the same run once with validation on |
| R2 | `scripts/sdf_function_verify.py --only-grids`; the orchestrator reads the thumbnail screenshot and the two images of case 2 once |
| M1 | the measurement test and `erhe_voxel_gpu_tests` once per value type; no other suite |
| G1 | `erhe_graphics_gpu_tests --gtest_filter='Base_render_pipeline_variants.*'` with validation |
| G2 | OpenGL tree: `erhe_graphics_gpu_tests --gtest_filter='Worker_context_gl_test.*'` |
| A1 | `scripts/sdf_function_verify.py --only-responsive`, cold, then `--only-grids`; `--only-responsive` once more with validation on. The coder reports the compile milliseconds and the longest reply |
| A2 | `--only-preview` and `--only-grids`, each cold, with no `Request timed out` in the run; `--only-responsive`; `--only-preview` once with validation on; the orchestrator reads one raymarch image of `preview` |
| A3 | `--only-responsive` extended by one `get_geometry_graph` sent during the cold compile, with `get_async_status` replies under 1 s beside it; `scripts/geometry_nodes_smoke_test.py` |
| Final pass (once, after the last unit) | `erhe_sdf_tests`, `erhe_voxel_tests`, `erhe_graphics_tests`, `erhe_voxel_gpu_tests` and `erhe_graphics_gpu_tests` (validation on), all groups of `scripts/sdf_function_verify.py` (cold, D27), `--only-grids`, `--only-preview` and `--only-responsive` again with validation on, `scripts/geometry_nodes_smoke_test.py`, `mcp_server_tests` when A3 ran, `ctest`, the OpenGL list of D19 with `--only-responsive` and `Worker_context_gl_test.*`, the `none` build, `assembleQuestRelease` (build only: the unconditional renderer and emitter compile for Android and the tracked shader files stage), `scripts/check_doc_links.py` |

Every brief states that the coder runs the checks of its row and nothing
else (`AGENTS.md` "When to run the slow test suites").

### Review

The orchestrator (Opus) reviews every unit's diff by the gates of the
harness document and re-runs the unit's riskiest check. A Fable reviewer
(a fresh `general-purpose` agent, `model: fable`, medium effort) runs at
three checkpoints only:

| Checkpoint | After | Given | Asked |
|---|---|---|---|
| K1 data path | V1 - V3, E1, E2 integrated | `git diff <P0 parent>..<head> -- CMakeLists.txt src/erhe res/shaders/erhe_pnanovdb.glsl` (the vendored header left out); D1 - D6, D11 - D15, D17 | Does the sampler equal `Grid::sample` at negative coordinates, cell faces, tile borders and the tile shortcut? Is the source hash free of grid content? Are the reserved prefixes enforced? Thread safety of the conversion cache and the id counter; the pimpl rule; the D12 change on the OpenGL path |
| K2 preview, final | R1, R2, M1 integrated, before the final pass | `git diff <K1 head>..<head> -- src/editor res/editor scripts`, and `git diff <P0 parent>..<head> --stat` with the files it picks; D7 - D10, D16, D18, D19 | Upload and release triggers (nothing per frame); buffer lifetime against frames in flight and against the program cache; binding validity on Vulkan, OpenGL and Metal as far as the source shows; the step budget; the `none` and Android paths; anything this plan states that the code does not do; `AGENTS.md` rules across the series |
| K3 threads, before the final pass | G1, G2, A1, A2 (and A3) integrated | `git diff <G1 parent>..<head> -- src/erhe/graphics src/editor scripts`; S13 - S27, D20 - D27, O1 as ruled | Is anything of a program still built on the main thread or in the render phase (thumbnail, viewport, flipped variant, a new format)? Every member a worker compile reads or writes and its guard; entry immutability against the pointers the render phase holds; the pending list against shutdown and against a failed variant; the SPIR-V temporary file of S17 with two compiling threads; the GL publication against use before completion; the inline branch without worker contexts; allocations on the draw path; whether `responsive` can pass while the main thread blocks; `AGENTS.md` rules (no per-frame polling, no new atomics) |

A Fable review returns at most 40 lines: findings with `file:line`, each
marked blocking, should fix or note, and one verdict line. The orchestrator
turns blocking findings into fix units for the coder that owns the code and
does not forward the review text.

### Briefs

A brief follows "Brief contents" of the harness document. It copies the
unit's row, the phase text, the D sections the row names and, for P0, V2
and V3, the S facts those sections cite. For a `sonnet` unit it also names
the exemplar to follow: `erhe_geometry/geometry_log.cpp` (V1),
`test_sdf_rasterize.cpp` (V2), `add_vec4_array_parameter` and its tests
(E1), `run_preview` (R2).

### State

After each commit the orchestrator removes the done unit's row from
"Units" and "Lanes" and keeps this plan's status line current.

## Later

- A compile error of an emitted source is fatal like every shader error
  (S22); a warning on the node needs a non-fatal path through the shader
  error callback.
- Metal: phase 8 is checked from the source only (S20); the macOS session
  below runs `--only-responsive` too.
- The NanoVDB words of a new buffer are assembled on the main thread at run
  finish (up to 128 MiB, copied once more into the upload); the worker can
  assemble them.
- macOS session: the Metal build, `erhe_voxel_gpu_tests` and
  `scripts/sdf_function_verify.py --only-grids` on Metal (D19).
- A coarse conservative distance grid beside the level set (built at
  conversion), sampled outside the band so a march step there is larger
  than the band; it lifts the step cap of D16.
- A normal epsilon tied to the voxel size, if the thumbnails show voxel
  facets at fine box sizes.
- `Device_info::max_storage_buffer_range`, to raise D10 above 128 MiB on
  devices that allow it.
- `FpN`, if M1 shows `fp8` too coarse and `fp16` too large.
- The multiview (headset) viewport pass, which the raymarch pass leaves out
  today for every tree.
- The other users of the shader access: fog volumes and a baked scene SDF
  (`doc/plans/geometry_graph/openvdb_sdf.md` "Later ideas").
