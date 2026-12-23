# erhe

> A C++ 3D graphics library and sandbox editor, with a Vulkan/Metal-style rendering abstraction over OpenGL, Vulkan, and Metal.

[![build](https://github.com/tksuoran/erhe/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/tksuoran/erhe/actions/workflows/build.yml)
[![tests](https://github.com/tksuoran/erhe/actions/workflows/tests.yml/badge.svg?branch=main)](https://github.com/tksuoran/erhe/actions/workflows/tests.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](https://opensource.org/licenses/MIT)
![C++20](https://img.shields.io/badge/C%2B%2B-20-blue.svg)
![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20Linux%20%7C%20macOS%20%7C%20Quest-lightgrey.svg)

![screenshot](https://github.com/tksuoran/erhe/wiki/images/13.png)

erhe is an actively-developed personal research project for real-time rendering and geometry. Its editor is a sandbox for 3D scene creation, manipulation, and procedural mesh generation. erhe is the evolution of [RenderStack](https://github.com/tksuoran/RenderStack).

[![erhe summer 2024](https://img.youtube.com/vi/8hnKr348qt8/0.jpg)](https://www.youtube.com/watch?v=8hnKr348qt8)

## Quick start

```sh
git clone https://github.com/tksuoran/erhe
cd erhe

# Windows (from an x64 Native Tools Command Prompt)
scripts\configure_vs2026_vulkan.bat

# Linux
scripts/configure_ninja_linux_vulkan.sh && cmake --build build_ninja_linux_vulkan --target editor

# macOS
scripts/configure_xcode_metal.sh && cmake --build build_xcode_metal --target editor --config Debug
```

Vulkan is the default backend; the OpenGL build uses the `*_opengl` scripts instead (e.g. `scripts\configure_vs2026_opengl.bat`). See [doc/building.md](doc/building.md) for all backends, CMake options, and IDE setup.

## Platforms

| Platform | Graphics backends | Status |
| :--- | :--- | :--- |
| Windows | OpenGL, Vulkan | Primary |
| Linux | OpenGL, Vulkan | Supported |
| macOS | Vulkan, Metal | Supported |
| Meta Quest / Android | Vulkan + OpenXR | Supported |

The OpenGL backend requires OpenGL 4.5 (with Direct State Access) at minimum; 4.6 is recommended. It is not available on Apple platforms.

## Editor

The editor is a sandbox application for 3D scene creation and manipulation.

### Scene and Viewport

-   Multiple 3D viewports with independent camera and rendering settings
-   Hierarchical scene graph with node parenting
-   glTF import and export
-   Partial USD support: open, edit and save `.usd` / `.usda` / `.usdc` / `.usdz` stages, with references and payloads shown as prefab instances, variant sets, class prims as styles, and UsdPhysics / UsdSkel content
-   Scenes save as a single glTF binary carrying `ERHE_*` extensions, or as USD; a scene stays in the format it was opened from
-   Multi-scene support
-   Post-processing pipeline (bloom, tonemapping)
-   Shadow mapping
-   PBR material system with metallic/roughness workflow
-   Material library with preview rendering

### Tools

-   **Fly camera** -- 6DOF camera navigation with WASD, orbit, tumble, track, zoom
-   **Selection** -- click-to-select with shift/ctrl multi-select, GPU ID buffer or raytrace picking
-   **Transform gizmo** -- translate, rotate, scale with axis/plane constraints and snapping
-   **Brush placement** -- place shapes on surfaces with snap-to-face, rotation, and scale-to-match
-   **Vertex painting** -- paint vertex colors directly on meshes
-   **Material painting** -- assign materials to individual mesh faces
-   **Physics interaction** -- drag, push, and pull rigid bodies in the scene
-   **Grid** -- configurable grid display and snap-to-grid

### Geometry Operations

-   **Subdivision**: Catmull-Clark, sqrt3
-   **Conway operators**: ambo, chamfer, dual, gyro, join, kis, meta, truncate, chamfer/bevel
-   **CSG / boolean**: union, intersection, difference (experimental, via Geogram)
-   **Utilities**: triangulate, normalize, reverse, weld, repair, generate tangents, bake transform
-   Full undo/redo for all operations

### Mesh Creation

-   Parametric shapes: sphere, box, cone, torus, disc, cylinder
-   Brush system with reusable shape templates
-   180+ built-in polyhedra (Platonic solids, Johnson solids, geodesic domes, etc.)
-   Procedural scene generation

### Node Graphs

-   **Texture graph** -- Material Maker-style procedural texture authoring with ~75 node types (noises, patterns, gradients, transforms, color operations); nodes compose into a single fragment shader evaluated on the GPU, with live per-node previews, and bake to textures and PBR material channels
-   **Geometry graph** -- node-based procedural modeling: parametric generators, subdivision, Conway operators, lattice deform, boolean CSG, point scattering and instancing, nested node groups; evaluated asynchronously on worker threads so editing stays interactive
-   Shared node-editor canvas with a dockable node palette, undo/redo, and JSON serialization; graphs are content-library assets

### Ray Tracing

-   CPU ray tracing library with swappable backends (madmann91 bvh, tinybvh, Embree 4) and BVH disk caching, used for mouse picking and spatial queries
-   GPU ray tracing renderer (Vulkan ray query compute): PBR material shading, real scene lights, ray-traced shadows, reflection and refraction for transmissive materials

### File Format Support

-   glTF 2.0 import and export (via fastgltf), including `KHR_physics_rigid_bodies`, `KHR_materials_variants` and the erhe-specific [`ERHE_*` extensions](doc/gltf_extensions/README.md)
-   Partial OpenUSD import and export (via LightUSD; optional, `ERHE_USD_LIBRARY=lightusd`): meshes, UsdPreviewSurface and OpenPBR materials, cameras, lights, xformOp stacks, time samples, skinning, physics, point instancers, composition arcs and variants; MaterialX documents are not read. See [doc/erhe/usd_compatibility.md](doc/erhe/usd_compatibility.md)
-   Partial support for Wavefront OBJ import

### VR / OpenXR

-   Headset rendering with OpenXR
-   Hand and controller tracking with visualization
-   Floating HUD and hotbar UI in VR
-   Passthrough support

### Input

-   Keyboard and mouse with configurable bindings
-   SpaceMouse 6DOF input
-   OpenXR controllers

### Debug and Development

-   Debug line and text rendering in 3D viewports
-   Physics shape visualization
-   Render graph visualization window
-   Shader hot-reload via shader monitor
-   GL state dump to clipboard
-   Tracy profiler integration

### MCP Server

The editor embeds an [MCP](https://modelcontextprotocol.io/) server (JSON-RPC over HTTP on `127.0.0.1:3743`), so AI agents and scripts can drive a running editor. It works in the windowed build, in the headless build (no display needed) and on Quest over `adb forward`. See [doc/agents/mcp_server_usage.md](doc/agents/mcp_server_usage.md) for the API reference.

-   **Scene queries** -- scenes, nodes, cameras, lights, materials, textures, brushes, selection, undo/redo stack, physics items, async load status
-   **Scene editing** -- create shapes and nodes, place brushes, select, transform, reparent, edit materials, geometry operations, mesh component (face / edge / vertex) editing, physics bodies and joints, node graphs; edits go through the undo stack
-   **Properties** -- generic read / write access to the registered properties of any item, including styles and expressions
-   **Files** -- open, save and close scenes; glTF and USD import and export
-   **Screenshots** -- the editor's own composited frame, in both windowed and headless builds, optionally annotated with ImGui item rectangles
-   **ImGui introspection** -- list ImGui hosts, windows and items with their rectangles, and click, hover or scroll an item addressed by its label
-   **Input event injection** -- mouse clicks, drags and wheel, key presses and text are injected as real window input events, so menus, docking, property rows, gizmo drags and viewport gestures are driven the way a user drives them; see the [UI driving run-book](doc/agents/mcp_ui_driving.md)
-   All registered editor commands (undo, redo, delete, ...) are callable as tools
-   The MCP test suite (`mcp_server_tests`) and the scene round-trip verification scripts run against this server
-   [AI creations](doc/agents/creations.md) catalogs agent-built showcase scenes and the editor features each exercises

## Programs

| Program | What it is |
| :--- | :--- |
| `editor` | The 3D scene and geometry editor described above; [doc/editor/editor.md](doc/editor/editor.md) |
| `hextiles` | A turn based strategy game for 2 - 4 players on a hex map; [doc/hextiles.md](doc/hextiles.md) |
| `bfxr` | A sound effect editor for `.bfxr` assets; [doc/bfxr.md](doc/bfxr.md) |

## Libraries

erhe is organized as a set of independent libraries under `src/erhe/`. Each has a `doc/erhe/<name>.md` document with details on purpose, API, and design; [doc/README.md](doc/README.md) indexes them.

| Library | Description |
| :--- | :--- |
| `erhe::graphics` | Vulkan/Metal-style graphics abstraction: pipelines, buffers, textures, shaders, ring buffers, shader monitor |
| `erhe::rendergraph` | DAG of render nodes with typed inputs/outputs, executed in dependency order |
| `erhe::scene` | glTF-like scene graph: nodes, meshes, cameras, lights, animations, skins |
| `erhe::gltf` | glTF 2.0 import and export via fastgltf, including KHR physics extensions |
| `erhe::usd` | Partial OpenUSD (`.usd` / `.usda` / `.usdc` / `.usdz`) import and export via LightUSD: meshes, materials, cameras, lights, xformOp stacks, time samples, skinning, physics, composition arcs, variants; optional (`ERHE_USD_LIBRARY=lightusd`) and the only library that includes LightUSD headers |
| `erhe::raytrace` | CPU ray tracing abstraction with swappable bvh / tinybvh / Embree backends and BVH disk caching |
| `erhe::texgen` | Procedural texture generation: data-driven node descriptors composed into GLSL fragment shaders (Material Maker port) |
| `erhe::graph` | Generic node graph: nodes, pins, links, topological-order evaluation; base for the geometry, texture, and shader graphs |
| `erhe::xr` | OpenXR integration: session and swapchain management, action-based input, hand tracking, stereo rendering |
| `erhe::scene_renderer` | Forward renderer, shadow renderer, ID picking, camera/light/material/joint GPU buffers |
| `erhe::renderer` | Debug line renderer (compute, geometry shader, or GL_LINES), text renderer, texture blit |
| `erhe::geometry` | Polygon mesh manipulation via Geogram: subdivision, Conway operators, CSG, shape generators |
| `erhe::primitive` | Converts geometry meshes to GPU vertex/index buffers; PBR material definitions |
| `erhe::physics` | Thin abstraction over Jolt and Box3D physics: rigid bodies, collision shapes, constraints |
| `erhe::imgui` | Custom ImGui backend with per-host ImGui contexts and window management |
| `erhe::bfxr` | Sound effects from bfxr assets: decodes `.bfxr` text to samples with C++ ports of the bfxr2 synths |
| `erhe::commands` | Input command system with state machine, priority dispatch, and bindings for all input types |
| `erhe::window` | SDL / GLFW windowing abstraction with input event handling |
| `erhe::item` | Base `Item` (name, id, flags) and `Hierarchy` (parent/child tree) classes |
| `erhe::property` | Dependency-property system (modeled on WPF): registered typed properties with layered values (local, style, reference, inherited, default), expressions, computed and animated values, change notification; every scene item carries a property store |
| `erhe::gl` | Generated type-safe OpenGL wrappers with call logging and extension queries |
| `erhe::math` | Bounding volumes, viewport projection, input axis filtering, vector/matrix helpers |
| `erhe::dataformat` | Graphics-API-agnostic pixel and vertex format definitions |
| `erhe::message_bus` | Typed publish-subscribe bus used to decouple editor subsystems |
| `erhe::profile` | Unified profiling macros dispatching to Tracy, Superluminal, or NVTX |
| `erhe::ui` | FreeType glyph rasterization and HarfBuzz shaping into GPU font atlases |
| `erhe::log` | spdlog wrappers |
| `erhe::licenses` | The third-party licence data compiled into a program |
| `erhe::verify` | `VERIFY(condition)` and `FATAL(format, ...)` macros |
| `erhe::codegen` | Python code generator for C++ structs with versioned JSON serialization via simdjson |

### OpenGL Compatibility

erhe requires OpenGL 4.5 with DSA (Direct State Access); device creation fails on older versions. DSA, SSBOs, compute shaders and clip control are used unconditionally. The former OpenGL 4.1 (macOS) runtime compatibility layer has been removed.

## Documentation

All documentation lives under [doc/](doc/README.md); `doc/README.md` states the layout and indexes every document with its stability level.

| Where | What |
| :--- | :--- |
| [doc/building.md](doc/building.md) | Build instructions, platform requirements, CMake options; also [Quest](doc/quest.md) and [Android](doc/android.md) |
| [doc/erhe/](doc/README.md#libraries-and-library-level-subsystems-erhe) | One document per `erhe::*` library, plus library-level subsystems: [Vulkan backend](doc/erhe/vulkan_backend.md), [Metal backend](doc/erhe/metal_backend.md), [draw list renderer](doc/erhe/draw_list_renderer.md), [shadows](doc/erhe/shadows.md), [property system](doc/erhe/property_system.md), [USD compatibility](doc/erhe/usd_compatibility_design.md) |
| [doc/editor/](doc/README.md#editor-editor) | The editor: [application overview](doc/editor/editor.md), one document per source subdirectory, and one per feature, e.g. [scene serialization](doc/editor/scene_serialization.md), [texture graph](doc/editor/texture_graph.md), [geometry nodes](doc/editor/geometry_nodes.md), [ray tracing](doc/editor/raytrace.md), and experimental features such as [lightmap baking](doc/editor/lightmap_baking.md) and [DDGI](doc/editor/ddgi.md) |
| [doc/frame_pacing/](doc/README.md#frame-pacing-frame_pacing) | Frame pacer requirements, algorithm and behavior |
| [doc/gltf_extensions/](doc/gltf_extensions/README.md) | Specification and JSON schemas of the `ERHE_*` glTF extensions |
| [doc/agents/](doc/README.md#agents-agents) | Documentation for AI coding agents: MCP guidelines and UI driving, orchestration harness, RenderDoc run-books; [AGENTS.md](AGENTS.md) holds the project rules |
| [doc/plans/](doc/README.md#plans-plans) | Future work |
| [doc/reference/](doc/README.md#reference-reference) | Material erhe does not own: upstream bug reports, comparisons, transcribed specifications |

## License

erhe's own source is MIT-licensed -- see [src/erhe/LICENSE](src/erhe/LICENSE). Bundled and fetched third-party dependencies retain their own licenses; see [License.txt](License.txt) for the list and [res/NOTICES.md](res/NOTICES.md) for the resource files.

## Third-party libraries

erhe stands on many excellent open-source projects. Each keeps its own license; [License.txt](License.txt) says how each one comes in and names its licence file. Several are built from erhe-specific forks. Which ones a program contains depends on the CMake options ([doc/building.md](doc/building.md)).

<!-- third-party-begin: generated by scripts/third_party_licenses.py -->

### In the programs

| Library | License | Used for |
| :--- | :--- | :--- |
| [Adventure Kid Waveforms](https://www.adventurekid.se/akrt/waveforms/adventure-kid-waveforms/) | CC0-1.0 | sampled waveforms |
| [astcenc](https://github.com/ARM-software/astc-encoder) | Apache-2.0 | ASTC texture coding |
| [avir](https://github.com/avaneev/avir) | MIT | image resizing |
| [basis_universal](https://github.com/tksuoran/basis_universal) | Apache-2.0 | KTX2 / Basis texture coding |
| [basis_universal: encoder third party](https://github.com/BinomialLLC/basis_universal) | Apache-2.0 AND MIT AND BSD-3-Clause | ASTC decoding, QOI, DDS and EXR reading |
| [basis_universal: zstd](https://github.com/facebook/zstd) | BSD-3-Clause | supercompression of KTX2 |
| [bfxr2 port and data](https://github.com/increpare/bfxr2) | MIT | sound synthesizers |
| [box3d](https://github.com/erincatto/box3d) | MIT | physics (Box3D backend) |
| [bvh](https://github.com/madmann91/bvh) | MIT | CPU ray tracing |
| [Compile-time XXH32](https://github.com/Cyan4973/xxHash/issues/496) | no licence stated | string hashing at compile time |
| [concurrentqueue](https://github.com/cameron314/concurrentqueue) | BSD-2-Clause OR BSL-1.0 | lock-free queue of buffer transfers |
| [cpp-terminal](https://github.com/jupyter-xeus/cpp-terminal) | MIT | terminal input |
| [cpptrace](https://github.com/jeremy-rifkin/cpptrace) | MIT | stack traces in error reports |
| [cxxopts](https://github.com/jarro2783/cxxopts) | MIT | command line parsing |
| [dds_image](https://github.com/spnda/dds_image) | MIT | DDS texture loading |
| [Dear ImGui](https://github.com/ocornut/imgui) | MIT | user interface |
| [Dear ImGui node editor](https://github.com/thedmd/imgui-node-editor) | MIT OR LicenseRef-public-domain | node graph canvas |
| [embree](https://github.com/RenderKit/embree) | Apache-2.0 | CPU ray tracing |
| [etl](https://github.com/ETLCPP/etl) | MIT | fixed-capacity containers |
| [fastgltf](https://github.com/tksuoran/fastgltf) | MIT | glTF reading and writing |
| [FastNoiseLite](https://github.com/Auburn/FastNoiseLite) | MIT | map generator |
| [fivekogfx](https://github.com/fiveko/fivekogfx) | MIT | symmetric nearest neighbor node |
| [fmt](https://github.com/fmtlib/fmt) | MIT | string formatting |
| [Footsteppr patches (Andy Farnell)](https://gist.github.com/increpare/dc5d54d7484211b259de9ef9fb0d140c) | no licence stated | footstep sounds |
| [fpng](https://github.com/richgel999/fpng) | Unlicense | PNG writing |
| [freetype](https://github.com/freetype/freetype) | FTL OR GPL-2.0-only | font rasterization |
| [Garrett Gunnell Post-Processing](https://github.com/GarrettGunnell/Post-Processing) | MIT | Kuwahara filter nodes |
| [geogram](https://github.com/tksuoran/geogram) | BSD-3-Clause | polygon meshes, remeshing, boolean operations |
| [geogram: amgcl](https://github.com/ddemidov/amgcl) | MIT | algebraic multigrid headers |
| [geogram: HLBFGS](http://www.loria.fr/~liuyang/software/HLBFGS/) | LicenseRef-HLBFGS-noncommercial | quasi-Newton optimizer |
| [geogram: libMeshb](https://github.com/LoicMarechal/libMeshb) | MIT | mesh file format |
| [geogram: OpenNL](https://github.com/BrunoLevy/geogram) | BSD-3-Clause | sparse linear solvers |
| [geogram: PoissonRecon](https://github.com/mkazhdan/PoissonRecon) | BSD-3-Clause | surface reconstruction |
| [geogram: rply](http://www.impa.br/~diego/software/rply) | MIT | PLY file format |
| [geogram: stb](https://github.com/nothings/stb) | MIT OR Unlicense | image file formats |
| [geogram: xatlas](https://github.com/jpcy/xatlas) | MIT | texture atlas |
| [geogram: zlib](https://github.com/madler/zlib) | Zlib | compression |
| [glfw](https://github.com/glfw/glfw) | Zlib | windows and input |
| [glm](https://github.com/g-truc/glm) | MIT | vector and matrix math |
| [glsl-luma](https://github.com/hughsk/glsl-luma) | MIT | luminance in shaders |
| [glslang](https://github.com/tksuoran/glslang) | BSD-3-Clause AND BSD-2-Clause AND MIT AND Apache-2.0 | GLSL to SPIR-V compiler |
| [glslSmartDeNoise](https://github.com/BrutPitt/glslSmartDeNoise) | BSD-2-Clause | denoise node |
| [Godot lightmap denoiser and YoctoImageDenoiser](https://github.com/godotengine/godot) | MIT | lightmap denoise |
| [gpu-font-rendering](https://github.com/GreenLightning/gpu-font-rendering) | MIT | glyph rendering |
| [harfbuzz](https://github.com/harfbuzz/harfbuzz) | MIT-Modern-Variant | text shaping |
| [httplib](https://github.com/yhirose/cpp-httplib) | MIT | HTTP server of the editor, HTTPS downloads |
| [imgui_gradient](https://github.com/Coollab-Art/imgui_gradient) | BSL-1.0 | gradient editor |
| [ImViewGuizmo](https://github.com/Ka1serM/ImViewGuizmo) | MIT | viewport orientation gizmo |
| [Inigo Quilez shader functions](https://iquilezles.org/) | MIT | distance and noise functions |
| [jemalloc](https://github.com/jemalloc/jemalloc) | BSD-2-Clause | memory allocator |
| [JoltPhysics](https://github.com/jrouwe/JoltPhysics) | MIT | physics (Jolt backend) |
| [libdwarf](https://github.com/davea42/libdwarf-code) | LGPL-2.1-only | debug symbols for stack traces (fetched by cpptrace) |
| [libnatpmp](https://github.com/miniupnp/libnatpmp) | BSD-3-Clause | opening a router port by NAT-PMP |
| [LightUSD](https://github.com/tksuoran/LightUSD) | Apache-2.0 | USD reading and writing |
| [Line intersection (softSurfer)](https://wiki.secondlife.com/wiki/Geometric) | CC-BY-SA-3.0 | brick pattern of the texture graph |
| [mango](https://github.com/tksuoran/mango) | Zlib | memory mapped files, image codecs |
| [mango: AES (Brad Conte)](https://github.com/B-Con/crypto-algorithms) | no licence stated | AES decryption |
| [mango: BC block compression](https://github.com/microsoft/DirectXTex) | MIT | BC texture coding |
| [mango: concurrentqueue](https://github.com/cameron314/concurrentqueue) | BSD-2-Clause OR BSL-1.0 | lock-free queue |
| [mango: ETC coding (Google)](https://github.com/google/etc1) | Apache-2.0 | ETC texture coding |
| [mango: fast_float](https://github.com/fastfloat/fast_float) | no licence stated | number parsing |
| [mango: inflatelib](https://github.com/microsoft/inflatelib) | MIT | deflate64 decompression |
| [mango: lzav](https://github.com/avaneev/lzav) | MIT | compression |
| [mango: UnRAR](https://www.rarlab.com/rar_add.htm) | LicenseRef-unRAR | RAR archive reading |
| [mango: xxHash](https://github.com/Cyan4973/xxHash) | BSD-2-Clause | hashing |
| [Material Maker](https://github.com/RodZill4/material-maker) | MIT | texture graph nodes and distance fields |
| [MathGeoLib](https://github.com/juj/MathGeoLib) | Apache-2.0 | bounding sphere code |
| [meshoptimizer](https://github.com/zeux/meshoptimizer) | MIT | mesh optimization |
| [metal-cpp](https://github.com/bkaradzic/metal-cpp) | Apache-2.0 | Metal C++ bindings |
| [MikkTSpace](https://github.com/mmikk/MikkTSpace) | Zlib | tangent space |
| [mimalloc](https://github.com/tksuoran/mimalloc) | MIT | memory allocator |
| [miniaudio](https://github.com/mackron/miniaudio) | Unlicense OR MIT-0 | sound |
| [miniupnpc](https://github.com/miniupnp/miniupnp) | BSD-3-Clause | opening a router port by UPnP |
| [miniz](https://github.com/richgel999/miniz) | MIT | zip extraction |
| [Morgan McGuire colour map](https://www.shadertoy.com/view/4dsSzr) | LicenseRef-BSD-unspecified | depth colouring |
| [nlohmann_json](https://github.com/nlohmann/json) | MIT | JSON |
| [nvtx](https://github.com/NVIDIA/NVTX) | Apache-2.0 WITH LLVM-exception | profiler annotations |
| [oneTBB](https://github.com/uxlfoundation/oneTBB) | Apache-2.0 | parallel tasks of OpenVDB and Geogram |
| [OpenGL-Registry (gl.xml)](https://github.com/KhronosGroup/OpenGL-Registry) | Apache-2.0 | source of the generated OpenGL wrappers |
| [openssl](https://github.com/openssl/openssl) | Apache-2.0 | TLS |
| [openvdb](https://github.com/tksuoran/openvdb) | Apache-2.0 | sparse signed distance fields |
| [openvdb: blosc](https://github.com/Blosc/c-blosc) | BSD-3-Clause | compression |
| [openvdb: Imath half](https://github.com/AcademySoftwareFoundation/Imath) | BSD-3-Clause | 16-bit floats |
| [openvdb: LZ4](https://github.com/lz4/lz4) | BSD-2-Clause | compression |
| [OpenXR-SDK](https://github.com/tksuoran/OpenXR-SDK-Source) | Apache-2.0 | headset support (loader) |
| [OpenXR-SDK: JsonCpp](https://github.com/open-source-parsers/jsoncpp) | MIT | JSON of the loader |
| [plutosvg](https://github.com/sammycage/plutosvg) | MIT | SVG icons and colour emoji |
| [PNanoVDB shader header](https://github.com/AcademySoftwareFoundation/openvdb) | Apache-2.0 | sampling distance fields in shaders |
| [Pure Data parts](https://github.com/pure-data/pure-data) | BSD-3-Clause | filters of Footsteppr |
| [quickhull](https://github.com/akuukka/quickhull) | LicenseRef-public-domain | convex hulls |
| [RapidJSON](https://github.com/Tencent/rapidjson) | MIT | JSON |
| [recastnavigation](https://github.com/recastnavigation/recastnavigation) | Zlib | navigation meshes |
| [RectangleBinPack](https://github.com/juj/RectangleBinPack) | LicenseRef-public-domain | atlas packing |
| [RenderDoc API header](https://github.com/baldurk/renderdoc) | MIT | frame capture |
| [robin-hood-hashing](https://github.com/martinus/robin-hood-hashing) | MIT | hash map |
| [sdl](https://github.com/tksuoran/SDL) | Zlib | windows and input |
| [sdl: fdlibm](https://github.com/libsdl-org/SDL) | SunPro | math functions |
| [sdl: HIDAPI](https://github.com/libusb/hidapi) | BSD-3-Clause | game controllers |
| [sdl: yuv2rgb](https://github.com/descampsa/yuv2rgb) | BSD-3-Clause | colour conversion |
| [SfxrSynth](https://github.com/increpare/bfxr2) | Apache-2.0 | Bfxr synthesizer |
| [Shadertoy shading functions](https://www.shadertoy.com/view/3tyXRt) | no licence stated | BRDF and tone mapping |
| [Shadertoy shard FBM and triangle Voronoi](https://www.shadertoy.com/view/dlKyWw) | no licence stated | texture graph nodes |
| [simdjson](https://github.com/simdjson/simdjson) | Apache-2.0 OR MIT | JSON parsing |
| [simdutf](https://github.com/simdutf/simdutf) | Apache-2.0 OR MIT | Unicode and base64 conversion of fastgltf |
| [spdlog](https://github.com/gabime/spdlog) | MIT | logging |
| [SPIRV-Cross](https://github.com/tksuoran/SPIRV-Cross) | Apache-2.0 | SPIR-V to Metal shading language |
| [SPIRV-Headers](https://github.com/KhronosGroup/SPIRV-Headers) | MIT | SPIR-V definitions |
| [SPIRV-Tools](https://github.com/KhronosGroup/SPIRV-Tools) | Apache-2.0 | SPIR-V optimizer |
| [sqlite3](https://www.sqlite.org/) | blessing | asset store database |
| [Superluminal PerformanceAPI](https://superluminal.eu/) | BSD-2-Clause | profiler annotations |
| [taskflow](https://github.com/taskflow/taskflow) | MIT | task-parallel worker threads |
| [The Best Darn Grid Shader (Ben Golus)](https://bgolus.medium.com/the-best-darn-grid-shader-yet-727f9278b9d8) | no licence stated | grid rendering |
| [tinybvh](https://github.com/jbikker/tinybvh) | MIT | CPU ray tracing |
| [TinyExpr](https://github.com/codeplea/tinyexpr) | Zlib | property expressions |
| [tracy](https://github.com/wolfpld/tracy) | BSD-3-Clause | profiler client |
| [tracy: libbacktrace](https://github.com/ianlancetaylor/libbacktrace) | BSD-3-Clause | stack traces of the profiler |
| [tracy: LZ4](https://github.com/lz4/lz4) | BSD-2-Clause | compression |
| [volk](https://github.com/zeux/volk) | MIT | Vulkan function loader |
| [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) | Apache-2.0 OR MIT | Vulkan API headers |
| [VulkanMemoryAllocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) | MIT | Vulkan memory allocation |
| [wuffs](https://github.com/google/wuffs) | Apache-2.0 OR MIT | PNG and JPEG decoding |
| [xxhash](https://github.com/Cyan4973/xxHash) | BSD-2-Clause | content hashes |
| [zstd](https://github.com/facebook/zstd) | BSD-3-Clause OR GPL-2.0-only | decompression of debug sections (fetched by cpptrace) |

### Build and test tools only

| Library | License | Used for |
| :--- | :--- | :--- |
| [CPM.cmake](https://github.com/cpm-cmake/CPM.cmake) | MIT | fetches the packages |
| [flip](https://github.com/NVlabs/flip) | BSD-3-Clause | image difference metric of the GPU tests |
| [googletest](https://github.com/google/googletest) | BSD-3-Clause | unit tests |
| [vcpkg](https://github.com/microsoft/vcpkg) | MIT | builds OpenSSL, miniupnpc and libnatpmp |

### In the source tree, not built

| Library | License | Used for |
| :--- | :--- | :--- |
| [HIDAPI](https://github.com/libusb/hidapi) | GPL-3.0-only OR BSD-3-Clause OR LicenseRef-HIDAPI | HID devices |
| [Khronos OpenGL headers](https://github.com/KhronosGroup/OpenGL-Registry) | MIT | OpenGL headers |
| [mINI](https://github.com/metayeti/mINI) | MIT | INI files |
| [spng](https://github.com/randy408/libspng) | BSD-2-Clause AND libpng-2.0 | PNG |

<!-- third-party-end -->

Static analysis provided by [PVS-Studio](https://pvs-studio.com/en/pvs-studio/?utm_source=website&utm_medium=github&utm_campaign=open_source) - static analyzer for C, C++, C#, and Java code, free for open-source projects.
