# erhe documentation

Stability: stable

This directory holds erhe's documentation. Each file describes how the code
behaves now; outstanding work lives under `plans/` and is linked from the
document it extends. `py -3 scripts/check_doc_links.py` verifies the rules
below and is part of every documentation change.

## Layout

- `doc/erhe/<name>.md` is the document of the library built by CMake target
  `erhe_<name>` (purpose, key types, public API, dependencies, implementation
  notes). Every other subject whose code lives in `src/erhe/` (a renderer
  design, a backend, a geometry algorithm, the property system) is a document
  in `doc/erhe/` too.
- `doc/editor/` holds the editor: `editor.md` for the application, one
  document per source subdirectory (`tools.md`, `windows.md`, ...) and one
  per editor feature (`selection.md`, `lightmap_baking.md`, ...).
- `doc/agents/` holds documentation written primarily for AI coding agents:
  the orchestration harness, MCP tool guidelines, RenderDoc and survey
  run-books, the catalog of agent-built creations, MCP server setup guides.
  A document a human developer needs as often as an agent does stays with
  its subject.
- `doc/<subject>.md` at the top level is a cross-cutting workflow: building,
  testing, CMake conventions and platforms.
- `AGENTS.md` holds only the rules every agent session needs; its "Topic
  documents" table routes each platform and topic to its document. A rule
  that only some sessions need goes into the topic's document and, when it
  is a new topic, gets a row in that table.
- A landed design record stays a current document; its numbered section
  labels (`D5`, `R3`, `C7`) are cited from source comments and stay stable
  across edits.
- `doc/<topic>/` groups a subject that needs several documents
  (`frame_pacing/`). Create a topic directory only when one document would
  not do.
- `doc/plans/` holds future work: a design that is not built, the remaining
  phases of one that is, a session handoff. `doc/plans/<topic>/` groups plans
  of one subject. A plan names the current document it extends; that
  document links to the plan from its "Future work" section. A plan that
  divides its work into steps or phases also carries a "Harness" section
  naming the coding model of each unit and the review points
  (`doc/agents/orchestration_harness.md`); `scripts/check_doc_links.py`
  checks that it is there.
- `doc/reference/` holds material erhe does not own: bug reports and feature
  requests written for other projects, comparisons with other software,
  transcribed specifications, dated measurement reports.
- `doc/gltf_extensions/` is the specification of erhe's `ERHE_*` glTF
  extensions with their JSON schemas.
- `doc/images/` holds the images the documents embed.

## Header line

Every document states its standing in its first ten lines:

- A current document carries `Stability: stable`, `Stability: mostly stable`
  or `Stability: experimental`. The level describes the subsystem the document
  covers (its API and behavior), not the completeness of the text. `stable`:
  the design is settled and changes are additive. `mostly stable`: the design
  is settled but parts are still moving. `experimental`: expect the design
  itself to change. `mothballed`: the code stays and builds, and nobody works
  on it, tests it or keeps it working; its UI shows in developer mode only.
- A plan carries `Status: proposed`, `Status: in progress`, `Status: blocked`
  or `Status: mothballed`.
- Reference material carries neither.

## Writing rules

- A document describes the present, not the past. A live document states
  the subsystem's CURRENT state - requirements, design, verification status -
  and the REMAINING future work. It never narrates history: no commit hashes
  or commit tables, no dated progress or "follow-up series" sections, no
  phase-by-phase records of work already landed, no "an earlier revision did
  X" or before/after narration. History belongs in commit messages
  (`git log --follow` on the document and the code it covers). When updating
  a document after landing work, rewrite the affected statements in the
  present tense and move anything still outstanding into its plan - never
  append a dated record. Settled decisions and traps stay, stated as standing
  rules with their rationale, not as stories; measured results stay only
  while they describe current behavior or are needed to interpret a future
  re-run.
- A document states what to do, not what to avoid. Plans and requirement
  lists above all specify their subject positively: the dependencies a type
  may name, the call sites that may reach an API, the states a value may
  hold, the steps a phase performs. Give the closed list of what is allowed
  and let everything outside it be excluded by omission; a requirement that
  enumerates forbidden alternatives is both longer and weaker, because the
  enumeration is never complete and the reader still has to infer the rule
  behind it. A requirement, a design constraint and a phase step each read as
  an instruction that can be carried out and checked as written. Reserve the
  negative form for a trap that has actually been hit and would otherwise be
  walked into again, state it once with the evidence for it, and give the
  positive rule to follow in its place.
- Each fact belongs in exactly one place. A document states each fact once,
  in the section that owns it, and every other section that needs it refers
  to that section by its label. This matters most in plans and requirement
  lists, where a summary, an overview, a design note and a phase step can
  each restate the same rule: the copies drift the moment one is edited, and
  a reader who finds two versions of a rule has no way to tell which is
  current. Prefer a reference (`R4`, `D9`, "the phase 3 sizing note") over a
  restatement, even a short one; where a fact genuinely reads better
  repeated, name the owning section in both places so the next edit updates
  both. A section whose whole content is a restatement of other sections - an
  overview, a summary of the design, a recap of requirements - is the form
  that drifts fastest, so write the document without one.
- File names are `snake_case.md`, named after the subject (a library after
  its CMake target). A plan is named after the work, without a `-plan`
  suffix; its directory already says what it is.
- Only ASCII characters.
- A current document's "Future work" section is a list of links into
  `doc/plans/`, one line per link. The work itself is described in the plan.

## Changelog

`CHANGELOG.md` at the repository root records the public API changes of the
erhe libraries (`src/erhe/`, CMake targets `erhe_<name>`) and, per released
version, the changes of the programs. It follows Keep a Changelog: library
entries go under `## [Unreleased]`, grouped as `Added`, `Changed`,
`Deprecated`, `Removed` or `Fixed`, one bullet per change, starting with the
library (`` `erhe::scene`: ``) and naming the affected types and functions.

- A commit that changes a library's public API (a type, function, enum value,
  or the documented behavior of one in a header under `src/erhe/<name>/`)
  adds its bullet to `CHANGELOG.md` in the same commit.
- A version's section has a `### Programs` group: what a user of the editor,
  power_deluxe and bfxr notices, in the user's words, without names of the source.
  It is written at the release, from the commits since the previous one and from
  the lines that `[Unreleased]` already has, and is the text of the release ([building.md](building.md) "Releases").
- A release renames `[Unreleased]` to `[<major>.<minor>.<patch>] - <date>` and
  opens a new empty `[Unreleased]` above it.

## Library dependencies

How the `erhe_<name>` libraries link to each other, from the
`target_link_libraries` calls in `src/erhe/<name>/CMakeLists.txt`. An arrow
points from a library to a library it links. The graph is transitively
reduced: a link that is also reachable through another path is left out
(`erhe::scene_renderer` links `erhe::graphics` directly, and the graph shows
it through `erhe::renderer`). Dashed arrows exist only with the named backend
(`ERHE_GRAPHICS_API=opengl`, `ERHE_XR_LIBRARY=openxr`). `erhe_pch`,
`erhe_licenses` (no link to another library) and the `erhe_smoke` executable are
not shown. The diagram uses the ELK layout engine with model order ignored, so
ELK's layer sweep is free to reorder nodes to minimize edge crossings.

```mermaid
---
config:
  layout: elk
  elk:
    considerModelOrder: NONE
---
flowchart TD
    asset_store --> file
    bfxr --> log
    buffer --> verify
    circular_ring_buffer --> utility
    codegen --> file
    commands --> window
    commands -. OpenXR .-> xr
    dataformat --> hash
    dataformat --> log
    file --> defer
    file --> log
    frame_pacing --> profile
    frame_pacing --> verify
    geometry --> math
    geometry_renderer --> renderer
    gl --> dataformat
    gltf --> scene
    gltf --> task
    erhe_graph["graph"] --> item
    graphics --> circular_ring_buffer
    graphics --> file
    graphics --> frame_pacing
    graphics --> item
    graphics --> math
    graphics --> version
    graphics --> window
    imgui --> codegen
    imgui --> commands
    imgui --> rendergraph
    item --> property
    log --> verify
    math --> dataformat
    math --> profile
    message_bus --> profile
    net --> log
    net --> time
    physics --> item
    physics --> math
    primitive --> geometry
    primitive --> graphics
    primitive --> raytrace
    profile -. OpenGL .-> gl
    property --> log
    property --> profile
    property --> utility
    raytrace --> buffer
    raytrace --> math
    raytrace --> time
    renderer --> codegen
    renderer --> scene
    renderer --> ui
    rendergraph --> erhe_graph
    rendergraph --> graphics
    scene --> primitive
    scene_renderer --> renderer
    scene_renderer --> task
    sdf --> math
    task --> graphics
    terrain --> hash
    terrain --> log
    texgen --> verify
    time --> log
    time --> profile
    ui --> graphics
    usd --> scene
    utility --> verify
    voxel --> geometry
    voxel --> sdf
    window --> dataformat
    window --> defer
    window --> time
    window --> utility
    xr --> codegen
    xr --> graphics
```

## Index


### Libraries and library-level subsystems (`erhe/`)

- [erhe/asset_store.md](erhe/asset_store.md) (experimental): Content-addressed item store in one SQLite file (keys, XXH3-128 key builder, transactions, range reads), the container of editor and prepared assets
- [erhe/bfxr.md](erhe/bfxr.md) (experimental): Sound effects from bfxr assets: decoding a `.bfxr` text to samples, the synths and their data, how a synth is ported from bfxr2, the parity test
- [erhe/box3d_physics.md](erhe/box3d_physics.md) (experimental): Box3D physics backend: capabilities, behavior, verification status
- [erhe/buffer.md](erhe/buffer.md) (stable): Provides buffer allocation primitives used by both GPU and CPU buffer systems
- [erhe/bvh_scene_acceleration.md](erhe/bvh_scene_acceleration.md) (mostly stable): Hybrid asynchronous TLAS acceleration for the bvh raytrace backend
- [erhe/catmull_clark.md](erhe/catmull_clark.md) (mostly stable): Catmull-Clark subdivision performance: measured costs and optimization backlog
- [erhe/circular_ring_buffer.md](erhe/circular_ring_buffer.md) (stable): Provides `Circular_ring_buffer_algorithm`: the pure-arithmetic core of a circular ring buffer with producer/consumer wrap counts and deferred, frame-indexed reclamation
- [erhe/codegen.md](erhe/codegen.md) (stable): A Python code generator that produces C++ structs with versioned JSON serialization, deserialization, and rich reflection from Python definitions
- [erhe/commands.md](erhe/commands.md) (stable): Input command system that maps physical input events (keyboard, mouse, controller, XR actions, menus) to application commands
- [erhe/dataformat.md](erhe/dataformat.md) (stable): Graphics-API-agnostic pixel and vertex data format definitions
- [erhe/debug_renderer_multiview.md](erhe/debug_renderer_multiview.md) (stable): Multiview port of Debug_renderer: view UBO, pipelines, bucket internals
- [erhe/defer.md](erhe/defer.md) (stable): Provides a scope-guard utility for deferred execution
- [erhe/draw_list_material_set.md](erhe/draw_list_material_set.md) (stable): Material_set: material buffer and texture heap owned per draw-list set (D-labels cited from code)
- [erhe/draw_list_performance_improvements.md](erhe/draw_list_performance_improvements.md) (mostly stable): Caching of primitive records in the draw-list renderer, with measured results
- [erhe/draw_list_renderer.md](erhe/draw_list_renderer.md) (stable): Persistent Draw_list_scene renderer: requirements, scope, components
- [erhe/file.md](erhe/file.md) (stable): Filesystem utility library providing file read/write, path conversion, file existence checks, directory creation, and native file open/save dialogs
- [erhe/frame_pacing.md](erhe/frame_pacing.md) (mostly stable): Frame pacing algorithm core: decides how many display refresh periods each frame is visible (cadence), when the CPU may start per-frame work (release scheduling), which vsync slot each frame targets, and how many images may be queued for presentation
- [erhe/geogram.md](erhe/geogram.md) (mostly stable): Geogram contract: FMA build rule, serialization lock, degenerate-hull guard, diagnosis tooling
- [erhe/geometry.md](erhe/geometry.md) (mostly stable): Polygon mesh geometry library built on Geogram
- [erhe/geometry_renderer.md](erhe/geometry_renderer.md) (stable): Debug visualization of `erhe::geometry::Geometry` meshes
- [erhe/gl.md](erhe/gl.md) (stable): Python-generated type-safe OpenGL API wrappers
- [erhe/gl_worker_context_enforcement.md](erhe/gl_worker_context_enforcement.md) (mostly stable): Enforcing the GL worker-context blocking invariant against taskflow deadlocks
- [erhe/gl_worker_thread_contexts.md](erhe/gl_worker_thread_contexts.md) (stable): OpenGL worker-thread contexts: publication fencing, per-context containers, traps
- [erhe/gltf.md](erhe/gltf.md) (mostly stable): glTF file import and export using the fastgltf library
- [erhe/gpu_coding_rules.md](erhe/gpu_coding_rules.md) (stable): Rules for graphics backend and shader code: Vulkan validation cleanliness, UBO/SSBO layout
- [erhe/graph.md](erhe/graph.md) (stable): Generic directed acyclic graph (DAG) framework
- [erhe/graphics.md](erhe/graphics.md) (stable): Vulkan-style abstraction over OpenGL, Vulkan, and Metal
- [erhe/graphics_test_coverage.md](erhe/graphics_test_coverage.md) (stable): GPU test coverage matrix for erhe::graphics
- [erhe/graphics_test_nonheadless_port.md](erhe/graphics_test_nonheadless_port.md) (stable): Running erhe_graphics_gpu_tests on non-headless OpenGL and Metal
- [erhe/hash.md](erhe/hash.md) (stable): Provides lightweight hashing utilities for runtime FNV-1a hashing of floats and glm vectors, plus a compile-time constexpr XXH32 implementation used to hash string literals at compile time (e.g., for fast string-to-ID mapping)
- [erhe/imgui.md](erhe/imgui.md) (stable): Custom ImGui backend and window management layer for erhe
- [erhe/item.md](erhe/item.md) (stable): Foundational entity system for erhe
- [erhe/khr_physics_rigid_bodies_support.md](erhe/khr_physics_rigid_bodies_support.md) (mostly stable): KHR_physics_rigid_bodies and KHR_implicit_shapes glTF support and limitations
- [erhe/layout.md](erhe/layout.md) (stable): Layout nodes (Stack / Grid / Flow) design and behavior
- [erhe/licenses.md](erhe/licenses.md) (experimental): The third-party licence data a program carries
- [erhe/log.md](erhe/log.md) (stable): Logging infrastructure built on spdlog
- [erhe/math.md](erhe/math.md) (stable): Collection of math utilities for 3D graphics: AABB and bounding sphere types, viewport projection/unprojection, input axis smoothing, and various vector/matrix helper functions used throughout erhe
- [erhe/mesh_memory.md](erhe/mesh_memory.md) (stable): Mesh_memory GPU vertex / index pools
- [erhe/mesh_memory_deferred_free.md](erhe/mesh_memory_deferred_free.md) (stable): Shared-primitive draw-list records and deferred free of render shapes
- [erhe/leaf_material.md](erhe/leaf_material.md) (experimental): Leaf BxDF: per-face reflection and diffuse transmission of thin double-sided surfaces
- [erhe/meshoptimizer_attribute_encodings.md](erhe/meshoptimizer_attribute_encodings.md) (mostly stable): Compact optimized-vertex attribute encodings (TBN quaternion, UV affine, weights)
- [erhe/meshoptimizer_integration.md](erhe/meshoptimizer_integration.md) (stable): meshoptimizer-based mesh optimization: source / optimized separation, caching, edit bracket
- [erhe/message_bus.md](erhe/message_bus.md) (stable): Generic typed publish-subscribe message bus
- [erhe/metal_backend.md](erhe/metal_backend.md) (mostly stable): Metal graphics backend architecture
- [erhe/metal4_backend.md](erhe/metal4_backend.md) (experimental): Metal 4 graphics backend beside Metal 3, ported subsystem by subsystem
- [erhe/metal_headless.md](erhe/metal_headless.md) (experimental): Metal backend in headless runs (`--headless`) through an emulated swapchain
- [erhe/multiview.md](erhe/multiview.md) (stable): Single-pass stereo (Vulkan multiview) for OpenXR on Quest 3
- [erhe/net.md](erhe/net.md) (experimental): TCP messages between a server and its clients, over IPv4 or IPv6 and optionally encrypted with TLS
- [erhe/pch.md](erhe/pch.md) (stable): Precompiled header (PCH) target for the erhe project
- [erhe/physics.md](erhe/physics.md) (stable): Thin abstraction layer over physics engines (Jolt Physics and Box3D, plus a null backend)
- [erhe/point_light_shadows.md](erhe/point_light_shadows.md) (stable): Cube-map point-light shadows and the resolved face-flip defect
- [erhe/primitive.md](erhe/primitive.md) (stable): Converts geometric data (from `erhe::geometry` Geometry or Triangle_soup) into GPU-ready vertex/index buffers
- [erhe/primitive_shape_locking.md](erhe/primitive_shape_locking.md) (stable): Primitive_shape build / state lock split for async geometry and BVH builds
- [erhe/procedural_sky.md](erhe/procedural_sky.md) (mostly stable): Hillaire atmospheric-scattering sky mode
- [erhe/profile.md](erhe/profile.md) (stable): Profiling abstraction layer that provides a unified macro API for instrumenting code with scoped profiling zones, GPU profiling, memory tracking, and mutex annotation
- [erhe/property.md](erhe/property.md) (mostly stable): A port of the WPF dependency-property system (`DependencyProperty`, `PropertyMetadata`, `DependencyObject`, `EffectiveValueEntry`, `DependencyPropertyKey`, the `Inherits` metadata flag) restricted to the value types erhe items need
- [erhe/property_inventory.md](erhe/property_inventory.md) (stable): Inventory of every property-system registration per item type
- [erhe/property_system.md](erhe/property_system.md) (stable): erhe::property dependency-property system design record (D-labels cited from code)
- [erhe/raytrace.md](erhe/raytrace.md) (stable): GPU ray-query raytracing
- [erhe/region_2d.md](erhe/region_2d.md) (experimental): 2D regions with holes: fixed-point grid, canonical form, booleans, offsets, fillets, edge names, triangulation
- [erhe/renderer.md](erhe/renderer.md) (stable): GPU rendering utilities for debug visualization and text overlay in 3D viewports
- [erhe/rendergraph.md](erhe/rendergraph.md) (stable): A directed acyclic graph (DAG) framework for organizing rendering operations
- [erhe/ring_buffer_memory.md](erhe/ring_buffer_memory.md) (mostly stable): Bounded ring-buffer memory for scene loads
- [erhe/scene.md](erhe/scene.md) (mostly stable): A glTF-like 3D scene graph providing hierarchical transforms, prim classes (see "Prim levels"), per-node value groups (physics, layout, grid, ...), animations, and scene management
- [erhe/scene_format_support.md](erhe/scene_format_support.md) (mostly stable): glTF and USD feature support matrix: what erhe reads and writes of each format, and the gaps
- [erhe/scene_renderer.md](erhe/scene_renderer.md) (stable): Renders `erhe::scene` content (meshes, lights, shadows, skinning) to the GPU
- [erhe/sdf.md](erhe/sdf.md) (experimental): Signed distance function library: function objects, descriptor table, GLSL emitter for the raymarched preview
- [erhe/shader_variants.md](erhe/shader_variants.md) (stable): standard.{vert,frag} uber-shader variant system
- [erhe/shader_workarounds.md](erhe/shader_workarounds.md) (stable): Driver-capability shader defines and workaround policy
- [erhe/shadow_tight_fit.md](erhe/shadow_tight_fit.md) (mostly stable): Shadow tight-fit optimization: landed steps and remaining candidates
- [erhe/shadows.md](erhe/shadows.md) (stable): Directional and point-light shadow mapping
- [erhe/smoke.md](erhe/smoke.md) (stable): A standalone smoke test executable that stress-tests the `erhe::item` hierarchy system
- [erhe/subdivision_crease_edges.md](erhe/subdivision_crease_edges.md) (stable): Catmull-Clark semi-sharp crease edges
- [erhe/task.md](erhe/task.md) (stable): Spawn-site guards for Taskflow work: the GL worker-context blocking check at every schedule point
- [erhe/terrain.md](erhe/terrain.md) (experimental): Height map terrain as data: sample grid of sparse regions, fills, brush dabs and the stroke record, height and normal queries, chunk meshes with levels of detail and skirts, the region byte form
- [erhe/texgen.md](erhe/texgen.md) (experimental): Procedural texture shader-code composition core: the codegen layer under the editor's texture graph (`doc/editor/texture_graph.md`)
- [erhe/time.md](erhe/time.md) (stable): Time-related utilities providing high-precision sleep, scoped timers for profiling initialization and frame phases, and timestamp string formatting
- [erhe/ui.md](erhe/ui.md) (stable): Font rasterization and text layout utilities
- [erhe/usd.md](erhe/usd.md) (mostly stable): `erhe::usd` is the only erhe library that includes LightUSD headers
- [erhe/usd_compatibility.md](erhe/usd_compatibility.md) (stable): erhe <-> OpenUSD concept and naming mapping tables
- [erhe/usd_compatibility_design.md](erhe/usd_compatibility_design.md) (mostly stable): USD compatibility design record and current state (C/U/M/X labels cited from code)
- [erhe/usd_node_graphs.md](erhe/usd_node_graphs.md) (mostly stable): Texture and geometry node graphs as UsdShade NodeGraph / Shader prims
- [erhe/utility.md](erhe/utility.md) (stable): Small standalone utility classes and functions used across the erhe codebase: memory alignment helpers, bitwise test functions, a fixed-size pimpl smart pointer, an interned debug label type backed by a thread-safe string pool, and the process-wide thread roles / frame phase asserts
- [erhe/version.md](erhe/version.md) (stable): The build identity (`project(VERSION)` plus `git describe`), stamped into one translation unit at every build and logged at editor startup
- [erhe/verify.md](erhe/verify.md) (stable): Provides two foundational assertion macros used throughout the entire erhe codebase: `ERHE_VERIFY(expression)` for runtime condition checks and `ERHE_FATAL(format, ...)` for unconditional abort with a formatted error message
- [erhe/vertex_position_quantization.md](erhe/vertex_position_quantization.md) (experimental): Quantized vertex positions across backends
- [erhe/voxel.md](erhe/voxel.md) (experimental): Sparse voxel signed distance fields (SDF) built on OpenVDB narrow-band level sets
- [erhe/vulkan_backend.md](erhe/vulkan_backend.md) (stable): Vulkan graphics backend: device, frame lifecycle, binding model, sync, swapchain
- [erhe/window.md](erhe/window.md) (stable): Platform windowing abstraction over SDL and GLFW
- [erhe/xr.md](erhe/xr.md) (stable): OpenXR integration for VR/AR headset support
- [erhe/xr_controller_render_model.md](erhe/xr_controller_render_model.md) (mostly stable): XR controller render models (XR_FB_render_model)

### Editor (`editor/`)

- [editor/active_item.md](editor/active_item.md) (stable): The one explicit active item in Selection: rules, message, undo, MCP
- [editor/asset_fetch.md](editor/asset_fetch.md) (experimental): Fetch Bistro / Intel Sponza / Khronos Sponza Scene buttons: HTTPS download (httplib + OpenSSL), zip extraction (miniz) or loose glTF files into res/editor/assets
- [editor/asset_browser_scan.md](editor/asset_browser_scan.md) (stable): Two-phase asset browser scan: worker directory walk, main-thread tree build
- [editor/asset_manager.md](editor/asset_manager.md) (mostly stable): Single-loader asset manager: identity, ownership, usership, workflow verbs
- [editor/async_asset_loading.md](editor/async_asset_loading.md) (mostly stable): Asynchronous glTF / asset loading pipeline: tasks, threads, budgets
- [editor/async_asset_loading_design.md](editor/async_asset_loading_design.md) (mostly stable): Design record behind async asset loading (numbered sections cited from code)
- [editor/brushes.md](editor/brushes.md) (stable): Implements the brush system for placing parametric mesh shapes onto surfaces
- [editor/character_controller.md](editor/character_controller.md) (experimental): Game character controller over erhe::physics::ICharacter: Character_input, Character_settings, Character_state, Character_driver, Scripted_driver, Character_controller; the Character value group of a node, Scene_characters, Scene_play (the play state), step order, ground probe, velocity model (acceleration, braking, air control, jump with coyote time and buffering, turn rate), settings, Bot_driver on the navigation mesh, debug visualization, character MCP tools, editor_game_tests, character_verify.py
- [editor/character_test_level.md](editor/character_test_level.md) (experimental): Character test level: terrain and level kit stations for the character controller and the navigation mesh, their table, rebuild, character_verify.py --only-stations
- [editor/child_prim_creation.md](editor/child_prim_creation.md) (stable): Creating a typed child prim under any prim from the Hierarchy context menu and MCP
- [editor/coding_rules.md](editor/coding_rules.md) (stable): Rules for editor code: part construction, logging, scene-hosted references, config JSON
- [editor/command_script.md](editor/command_script.md) (stable): Startup commands.json scene script: commands, execution and undo model
- [editor/config.md](editor/config.md) (stable): Editor configuration loading
- [editor/content_library.md](editor/content_library.md) (mostly stable): Indexes a scene's reusable resources - materials, brushes, styles, textures, physics items, animations, skins and node graphs - which live as prims in the scene's own tree
- [editor/content_library_folders.md](editor/content_library_folders.md) (stable): Folder scopes inside content-library kind scopes: creation, inheritance, persistence
- [editor/content_library_ownership.md](editor/content_library_ownership.md) (stable): Content_library ownership and host resolution; owning vs reference entries
- [editor/create.md](editor/create.md) (stable): Provides the Create tool and shape generator classes for interactively creating new mesh primitives in the scene
- [editor/curves.md](editor/curves.md) (experimental): Curve prims: one curve path (control points with handles and kinds, open or closed) per node, the baked table, change notification, users of a curve (a path kit layout is a curve node, laid out again in the edit's undo entry), glTF persistence (ERHE_curve), drawing, viewport editing (curve tool: pick, gizmo moves, handles, insert / add / remove / kind / closed), Properties rows, MCP create_curve / get_curves / get_curve / set_curve / curve_set_point_kind / curve_add_point / curve_remove_points / select_curve_points / get_curve_point_selection / evaluate_curve
- [editor/ddgi.md](editor/ddgi.md) (experimental): Dynamic diffuse global illumination: probe volume, tracing, atlases, sampling
- [editor/editor.md](editor/editor.md) (mostly stable): The editor is the main application built on the erhe C++ graphics engine
- [editor/four_view.md](editor/four_view.md) (experimental): Four linked viewports (top, front, right, perspective) docked as a 2 x 2 grid with a cross splitter
- [editor/game.md](editor/game.md) (experimental): Game play with a player: Game_play, the Game.* input commands and the input focus they take, Player_driver, the follow camera with its sphere-cast boom, the dynamic bodies, characters and camera a stop restores, the collection game's round (Game, pickups, bots chasing the player, HUD), game MCP fields, character_verify.py --only-play and --only-game
- [editor/grid.md](editor/grid.md) (mostly stable): Editor grid: rendering, per-view plane in orthographic views, hover and snap, depth mode
- [editor/geometry_spreadsheet.md](editor/geometry_spreadsheet.md) (experimental): Geometry Spreadsheet window: per-element attribute table with row caches, clipped drawing, selection sync and editing
- [editor/geometry_graph_mesh.md](editor/geometry_graph_mesh.md) (mostly stable): Geometry node graph as a first-class Graph_mesh asset
- [editor/geometry_graph_transform_from_node.md](editor/geometry_graph_transform_from_node.md) (mostly stable): transform_from_node geometry-graph node driven by a scene node
- [editor/geometry_nodes.md](editor/geometry_nodes.md) (mostly stable): Geometry Nodes status and Blender architecture analysis
- [editor/gltf_scene_roundtrip.md](editor/gltf_scene_roundtrip.md) (mostly stable): glTF-only scene persistence: build record and open items
- [editor/graph_editor.md](editor/graph_editor.md) (mostly stable): Shared graph-editor layer; geometry and texture graph editors; legacy shader graph
- [editor/graph_texture.md](editor/graph_texture.md) (mostly stable): Texture node graph as a first-class Graph_texture asset
- [editor/graphics.md](editor/graphics.md) (stable): Editor-level graphics utilities: icon management, thumbnail generation, and gradient textures
- [editor/import_undo_reference_clearing.md](editor/import_undo_reference_clearing.md) (mostly stable): Clearing stale editor references after an undo removes imported content
- [editor/input_bindings.md](editor/input_bindings.md) (mostly stable): User-editable input bindings: Input Bindings window, persistence in input_bindings.json, MCP tools
- [editor/lattice_deform_geometry_node.md](editor/lattice_deform_geometry_node.md) (mostly stable): Lattice free-form deformation geometry-graph node
- [editor/level_kit_shapes.md](editor/level_kit_shapes.md) (experimental): Level kit shapes: the ten kits, the material slots and the palette, derive ranges, and per shape its parameters, slots, connectors, body, mirror planes and mesh construction (basic, architecture, nature, prop, ruin, traversal, harbour, light, industrial and machine kits)
- [editor/level_tools.md](editor/level_tools.md) (experimental): Level kit-bashing: kit shapes, pieces sharing one mesh per parameter values, placement as one undo entry, material slots per shape, groups (group, ungroup, duplicate, mirror), kit layout nodes (a line, grid, ring or path run kept as one node with its values, count and gap modes, lock, a path layout being a curve node; values edited in the Properties window, the Level Kit window holding the initial values of a new one), parameter changes, surface placement, brush cache lifetime, level settings, spatial queries (region contents, height map, support report, overlap report, level check), the Level Kit window's shape thumbnails, the foliage shapes, radius, per-scene foliage index, palette, sampling and paint strokes, MCP level_get_kits / level_get_kit_thumbnails / level_place_pieces / level_group_nodes / level_ungroup / level_duplicate_group / level_mirror_group / level_create_layout / level_set_layout / level_get_layouts / level_set_layout_lock / level_refresh_layout / level_get_pieces / level_get_foliage / level_foliage_paint / level_set_piece_parameters / level_set_piece_material / level_snap_to_surface / level_get_region_contents / level_get_height_map / level_get_support_report / level_get_overlap_report / level_check
- [editor/lightmap_baking.md](editor/lightmap_baking.md) (experimental): Interactive lightmap baker: architecture, texel density, bake and sampling features
- [editor/lightmap_texture_viewer.md](editor/lightmap_texture_viewer.md) (stable): Lightmap Texture viewer window: atlas display, edge and hover overlays
- [editor/light_mixer.md](editor/light_mixer.md) (experimental): Light Mixer window: per-light table of the active scene with mute / solo, intensity, color, range and spot cone angles
- [editor/lod.md](editor/lod.md) (experimental): Mesh level of detail in the editor: LOD window (generation for the selection, chain table with pixel errors, forced level slider) and the `lod` config section
- [editor/mesh_component_selection.md](editor/mesh_component_selection.md) (mostly stable): Face / edge / vertex selection and viewport overlay
- [editor/mesh_modeling.md](editor/mesh_modeling.md) (experimental): Modal mesh modeling tools (loop cut, inset, bevel, knife): gesture lifecycle, keys, MCP tools
- [editor/navigation.md](editor/navigation.md) (experimental): Navigation mesh of a scene with Recast Navigation: the two CMake options, the build, the Detour mesh with its reachability flood and byte form, the per-scene navigation settings
- [editor/nsight_graphics.md](editor/nsight_graphics.md) (experimental): Nsight Graphics GPU Trace and Graphics Capture started by the editor (start_nsight_* MCP tools, ERHE_NSIGHT_GRAPHICS_SDK_DIR, scripts/nsight_graphics.py)
- [editor/operations.md](editor/operations.md) (stable): Implements the undo/redo operation system and all concrete editor operations
- [editor/parsers.md](editor/parsers.md) (mostly stable): File format importers for loading 3D content into the editor, plus the erhe-authored glTF scene persistence entry points (doc/editor/gltf_scene_roundtrip.md)
- [editor/joint_constraint_test_asset.md](editor/joint_constraint_test_asset.md) (stable): Joint constraint test scene: stations, what to look for, verification script
- [editor/level_kit_graph_shapes.md](editor/level_kit_graph_shapes.md) (experimental): Level kit shapes as geometry graphs: the nodes of a shape, its instances and threads, shape files and failed shapes, converting a C++ shape
- [editor/physics.md](editor/physics.md) (stable): Physics-related tools, UI, and collision shape generation for the editor
- [editor/point_set_editing.md](editor/point_set_editing.md) (experimental): Point set editing: the IPoint_set interface, Point_set_tool (pick, click selection, cancel, handle drawing) and the Point_set_transform gizmo adapter shared by the lattice and curve tools
- [editor/post_processing.md](editor/post_processing.md) (mostly stable): Bloom post-processing pipeline: textures, passes, synchronization
- [editor/prepared_assets.md](editor/prepared_assets.md) (experimental): Editor assets and prepared assets: locations, records, item keys, the Export job (Ensure, Copy) and the MCP prepare_scene / get_save_status fields
- [editor/prewarm.md](editor/prewarm.md) (stable): Init-time GPU shader and pipeline prewarming
- [editor/properties_window.md](editor/properties_window.md) (stable): Properties window single registered-property row path
- [editor/pvs.md](editor/pvs.md) (mothballed): Potentially visible sets: disocclusion-buffer bake per grid cell, its rules (D1 to D7), the bake steps, verification and the documents of its parts
- [editor/shader_analytics.md](editor/shader_analytics.md) (experimental): Background Mali / PowerVR offline compiler analysis, and the in-editor analysis of the session's programs from SPIR-V cache records of every program the editor builds, for the shader cost overdraw modes: enabling, compiler lookup, report cache, task limits
- [editor/radiance_cascades.md](editor/radiance_cascades.md) (experimental): Radiance cascades: indirect diffuse source selection, cascade layout and atlases, trace, merge, reduce, probe overlay, window and MCP tools
- [editor/raytrace.md](editor/raytrace.md) (experimental): GPU ray-query raytracing
- [editor/raytrace_materials.md](editor/raytrace_materials.md) (mostly stable): Material-aware ray-traced rendering: textures, glass, light sampling
- [editor/reloadable_asset_loads.md](editor/reloadable_asset_loads.md) (mostly stable): Undone glTF imports drop their payload and re-read on redo
- [editor/render_thread.md](editor/render_thread.md) (mostly stable): Editor render thread: frame phases M1 / M2 / M3 / R, frame pipelining, the handoff, the per-frame copies the render phase reads, enforcement, verification and future work
- [editor/renderers.md](editor/renderers.md) (stable): Low-level rendering infrastructure for the editor: shader programs, GPU memory management, ID-based picking, render pass composition, and viewport configuration
- [editor/rendergraph.md](editor/rendergraph.md) (stable): Editor-specific render graph nodes that extend `erhe::rendergraph` for shadow mapping, scene rendering, and post-processing
- [editor/rendering.md](editor/rendering.md) (stable): > This document was mostly written by Claude and may contain inaccuracies
- [editor/scene.md](editor/scene.md) (mostly stable): Manages 3D scene data for the editor: scene roots (the top-level scene container), scene views (camera + viewport rendering), viewport management, scene commands (create camera/light/rendertarget), physics-scene coupling, raytrace integration, and scene serialization
- [editor/scene_serialization.md](editor/scene_serialization.md) (stable): erhe glTF scene save / open pipeline and what is persisted
- [editor/schematic_view.md](editor/schematic_view.md) (experimental): Schematic of a scene: a geometry graph with a node per shown scene node (level kit pieces with their parameters as pins) and value nodes, how it follows the scene, save and load, MCP tools
- [editor/selection.md](editor/selection.md) (stable): Per-scene selection and active scene
- [editor/settings_codegen_scene_reference.md](editor/settings_codegen_scene_reference.md) (stable): Reference map for three subsystems that are easy to lose track of: the editor settings model, the `erhe_codegen` struct generator, and scene save / load
- [editor/style_library.md](editor/style_library.md) (mostly stable): Style items: live property inheritance, assignment, persistence
- [editor/terrain.md](editor/terrain.md) (experimental): Height map terrain in a scene: the Terrain item, its chunk meshes with the stored LOD chain and skirts, the per-scene Terrain_system and update_chunks, Terrain_create_operation, the chunk pick redirect, MCP terrain_create / terrain_get / terrain_get_height
- [editor/texture_graph.md](editor/texture_graph.md) (mostly stable): Procedural texture graph status against Material Maker
- [editor/tools.md](editor/tools.md) (stable): Defines the Tool abstraction and the Tools container, plus several concrete tools for interacting with the 3D scene
- [editor/transform.md](editor/transform.md) (stable): Transform gizmo system for interactive translate, rotate, and scale operations
- [editor/world_space_bake.md](editor/world_space_bake.md) (experimental): World-space bake of static meshes: per-scene export settings, which meshes bake, World-space mesh items and Bake World-Space Meshes, the two forms of an open scene and the viewport toolbar choice, validity, the Scene item's World Space node and Prepare at export time
- [editor/weight_paint.md](editor/weight_paint.md) (experimental): Blender-style weight painting
- [editor/window_target_items.md](editor/window_target_items.md) (mostly stable): Editor windows with independent target items
- [editor/windows.md](editor/windows.md) (stable): ImGui window implementations for the editor UI, including viewport display, property inspection, settings, and configuration
- [editor_manual.md](editor_manual.md) (experimental): The manual of the editor for its users, and the source of `manual.html` in its packages

### Bfxr

- [bfxr.md](bfxr.md) (experimental): The sound effect generator: options, the window and its panels, the script that drives it

### Power Deluxe

- [power_deluxe.md](power_deluxe.md) (experimental): The network strategy game: sources, how to play, running a game of AI agents, the script that drives it
- [power_deluxe_tilesets.md](power_deluxe_tilesets.md) (experimental) - Classic 2x terrain generation, live comparison, artwork rules and verification
- [power_deluxe_manual.md](power_deluxe_manual.md) (experimental): The manual of power_deluxe for players, and the source of `manual.html` in its packages
- [power_deluxe_android_manual.md](power_deluxe_android_manual.md) (experimental): The manual of power_deluxe for players with a touch screen, and the source of `manual.html` in the Android package
- [power_deluxe_changes_from_powerbattle.md](power_deluxe_changes_from_powerbattle.md) (experimental): What power_deluxe does differently from PowerBattle, the original of 1995: rules, values, additions, what is left out, graphics, sound and controls

### Building, testing and platforms

- [android.md](android.md) (experimental): Android (mobile flavor) port of the editor: build, packaging, verification ladder
- [building.md](building.md) (stable): Build instructions, platform requirements, CMake options, build scripts
- [cmake_conventions.md](cmake_conventions.md) (stable): CMake conventions, dependency pins and forks, code generation
- [msvc_build_issues.md](msvc_build_issues.md) (experimental): MSVC stale-object / ODR incident: diagnosis recipe and prevention options
- [quest.md](quest.md) (mostly stable): Building, installing and running the Quest 3 flavor
- [testing.md](testing.md) (stable): Unit test suites, the editor MCP test suite, test build trees, CI

### Agents (`agents/`)

- [agents/creations.md](agents/creations.md) (mostly stable): MCP-built showcase scenes and the editor features each exercises
- [agents/debugging.md](agents/debugging.md) (stable): Crash, hang and GPU debugging: Visual Studio MCP, lldb, RenderDoc, missing tools
- [agents/editor_runs.md](agents/editor_runs.md) (stable): Launching and driving the editor as an agent: MCP server, screenshots, user hand-off
- [agents/landing.md](agents/landing.md) (mostly stable): How one session brings the branches of the others onto main
- [agents/linux.md](agents/linux.md) (stable): Linux sessions: build trees, memory growth diagnostics
- [agents/lsai_usage_playbook.md](agents/lsai_usage_playbook.md) (mostly stable): LSAI usage playbook (erhe, C++)
- [agents/macos.md](agents/macos.md) (stable): macOS sessions: Xcode build trees, Xcode MCP, lldb
- [agents/mcp_api_guidelines.md](agents/mcp_api_guidelines.md) (stable): MCP tools take explicit parameters and never depend on UI state
- [agents/mcp_server_usage.md](agents/mcp_server_usage.md) (mostly stable): In-editor MCP server reference: transport, ports, auth, registration, Quest forwarding, every tool with its arguments
- [agents/mcp_ui_driving.md](agents/mcp_ui_driving.md) (mostly stable): Run-book for driving the editor user interface over MCP: ImGui introspection and input gestures
- [agents/orchestration_harness.md](agents/orchestration_harness.md) (stable): Orchestrator / coder / scout roles and brief format for delegated coding work
- [agents/quest.md](agents/quest.md) (stable): Quest / Android sessions: skills, launch protocol, validation, MCP over adb
- [agents/quest_renderdoc_capture.md](agents/quest_renderdoc_capture.md) (mostly stable): RenderDoc Meta Fork capture workflow on Quest
- [agents/releasing.md](agents/releasing.md) (experimental): How one session coordinates a release: roles, order of work, what needs the user
- [agents/renderdoc_fork.md](agents/renderdoc_fork.md) (mostly stable): Desktop GPU-debugging workflow with the RenderDoc fork MCP server
- [agents/semantic_cpp_mcp_setup_xmp4_lsai.md](agents/semantic_cpp_mcp_setup_xmp4_lsai.md) (mostly stable): Semantic C++ code intelligence for Claude Code: xmp4 + LSAI
- [agents/usd_survey_gap_loop.md](agents/usd_survey_gap_loop.md) (stable): How the USD-WG asset survey is driven to zero gaps
- [agents/usd_wg_assets.md](agents/usd_wg_assets.md) (mostly stable): Script-generated survey of the ASWF USD-WG sample assets
- [agents/windows.md](agents/windows.md) (stable): Windows sessions: build trees, edit-build loop, clangd database, shell hygiene

### Frame pacing (`frame_pacing/`)

- [frame_pacing/requirements.md](frame_pacing/requirements.md) (stable): Frame pacer requirements
- [frame_pacing/algorithm.md](frame_pacing/algorithm.md) (stable): Frame pacer scheduling algorithm (verified design)
- [frame_pacing/behavior.md](frame_pacing/behavior.md) (stable): Frame pacer normative behavior specification
- [frame_pacing/capability_tiers.md](frame_pacing/capability_tiers.md) (experimental): Capability tiers (W / A / S / OFF) and measured driver behavior
- [frame_pacing/control_model.md](frame_pacing/control_model.md) (stable): Control-theory model of the pacer
- [frame_pacing/inputs.md](frame_pacing/inputs.md) (stable): Inputs and data the pacer consumes
- [frame_pacing/user_interface.md](frame_pacing/user_interface.md) (mostly stable): Verification window and simulated workload
- [frame_pacing/implementation_plan.md](frame_pacing/implementation_plan.md) (stable): Implementation work order (to be trimmed to its standing content)

### glTF extensions (`gltf_extensions/`)

- [gltf_extensions/README.md](gltf_extensions/README.md) (mostly stable): Overview of the ERHE_* extensions
- [gltf_extensions/flags.md](gltf_extensions/flags.md) (mostly stable): Item flag encoding
- [gltf_extensions/ERHE_asset_reference.md](gltf_extensions/ERHE_asset_reference.md) (mostly stable): ERHE_asset_reference
- [gltf_extensions/ERHE_brushes.md](gltf_extensions/ERHE_brushes.md) (mostly stable): ERHE_brushes
- [gltf_extensions/ERHE_camera.md](gltf_extensions/ERHE_camera.md) (mostly stable): ERHE_camera
- [gltf_extensions/ERHE_collections.md](gltf_extensions/ERHE_collections.md) (mostly stable): ERHE_collections
- [gltf_extensions/ERHE_curve.md](gltf_extensions/ERHE_curve.md) (experimental): ERHE_curve
- [gltf_extensions/ERHE_geometry.md](gltf_extensions/ERHE_geometry.md) (mostly stable): ERHE_geometry
- [gltf_extensions/ERHE_light.md](gltf_extensions/ERHE_light.md) (mostly stable): ERHE_light
- [gltf_extensions/ERHE_material.md](gltf_extensions/ERHE_material.md) (mostly stable): ERHE_material
- [gltf_extensions/ERHE_mesh_lod.md](gltf_extensions/ERHE_mesh_lod.md) (experimental): ERHE_mesh_lod - a primitive's LOD request (the Lod_settings of the chain to generate)
- [gltf_extensions/ERHE_node.md](gltf_extensions/ERHE_node.md) (mostly stable): ERHE_node
- [gltf_extensions/ERHE_node_graphs.md](gltf_extensions/ERHE_node_graphs.md) (mostly stable): ERHE_node_graphs
- [gltf_extensions/ERHE_scene.md](gltf_extensions/ERHE_scene.md) (mostly stable): ERHE_scene
- [gltf_extensions/ERHE_texture_properties.md](gltf_extensions/ERHE_texture_properties.md) (experimental): ERHE_texture_properties

### Plans (`plans/`)

- [plans/android.md](plans/android.md) (proposed): Android: full editor on a phone
- [plans/animation.md](plans/animation.md) (proposed): Animation proposals for channel targets, clip playback, glTF interoperability and deferred USD additions
- [plans/animation_keyframing.md](plans/animation_keyframing.md) (in progress): Keyframing and timeline for the Animation window: outstanding work
- [plans/apple_gpu_shader_gap.md](plans/apple_gpu_shader_gap.md) (blocked): Apple GPU: the standard shader's cost through SPIRV-Cross vs KosmicKrisp
- [plans/asset_loading.md](plans/asset_loading.md) (proposed): Asset loading: outstanding work
- [plans/audit_2026_09_30_followups.md](plans/audit_2026_09_30_followups.md) (in progress): 2026-09-30 audit: medium-term set and follow-ups
- [plans/bfxr.md](plans/bfxr.md) (in progress): Bfxr: port of bfxr2 to C++, ImGui and erhe
- [plans/curves.md](plans/curves.md) (in progress): Curves: curve node type, control point editing in the 3D viewport, kit layouts along a curve, 2D Bezier editor widget
- [plans/prepared_assets.md](plans/prepared_assets.md) (proposed): Source, editor and prepared assets: requirements (three assets, content-addressed items, SQLite container, Export)
- [plans/prepared_assets_design.md](plans/prepared_assets_design.md) (proposed): Source, editor and prepared assets: design and incremental build plan (MVP first)
- [plans/prepare_pvs_export.md](plans/prepare_pvs_export.md) (mothballed): Prepare and the potentially visible set: PVS mode export setting, baking the PVS after the world-space bake
- [plans/bistro_load_profiling.md](plans/bistro_load_profiling.md) (in progress): Bistro load time: profile and optimization candidates
- [plans/bistro_viewport_gpu.md](plans/bistro_viewport_gpu.md) (in progress): Bistro main viewport GPU cost: measurements, light selection by scene order, options; clustered light culling chosen (clustered_lights.md), geometry open
- [plans/brushes.md](plans/brushes.md) (proposed): Brushes: outstanding work
- [plans/build_tooling.md](plans/build_tooling.md) (proposed): Build tooling: make a stale VS build fail loudly
- [plans/catmull_clark.md](plans/catmull_clark.md) (proposed): Catmull-Clark optimization candidates
- [plans/clustered_lights.md](plans/clustered_lights.md) (in progress): Clustered light culling: cluster grid, binning compute pass, light storage block, runtime-bounded forward loops, consumers, verification gates
- [plans/command_script.md](plans/command_script.md) (proposed): Editor command scripts: outstanding work
- [plans/content_library.md](plans/content_library.md) (proposed): Content library: outstanding work
- [plans/crash_signal.md](plans/crash_signal.md) (in progress): Positive crash signal for harness-run apps
- [plans/culling.md](plans/culling.md) (in progress): Culling: one classification for every pass, then on the GPU
- [plans/ddgi.md](plans/ddgi.md) (proposed): DDGI follow-ups
- [plans/debug_renderer_anti_aliasing.md](plans/debug_renderer_anti_aliasing.md) (in progress): Debug renderer: analytic anti-aliasing for wide lines
- [plans/draw_list_renderer.md](plans/draw_list_renderer.md) (proposed): Draw list renderer: outstanding work
- [plans/scene_roundtrip_failures.md](plans/scene_roundtrip_failures.md) (in progress): The three failing checks of `scripts/scene_roundtrip_verify.py` (physics drift, device loss on the draw-list path, two USD diffs): facts established, repro, next steps
- [plans/editor.md](plans/editor.md) (proposed): Editor: outstanding feature work
- [plans/editor_improvements.md](plans/editor_improvements.md) (proposed): Prioritized backlog of editor architecture improvements
- [plans/editor_manual.md](plans/editor_manual.md) (in progress): Editor manual: a user manual of the editor and a readme in each archive, for the release after v0.1.0
- [plans/frame_pacing.md](plans/frame_pacing.md) (proposed): Frame pacing: outstanding work
- [plans/frame_pacing_adaptive_sync.md](plans/frame_pacing_adaptive_sync.md) (in progress): Frame pacing on Adaptive-Sync displays (Metal tier M)
- [plans/frame_pacing_metal.md](plans/frame_pacing_metal.md) (in progress): Frame pacing on Metal: tier M to a reliable default
- [plans/power_save_pacing.md](plans/power_save_pacing.md) (in progress): Power save as an input of the frame pacer: the unfocused frame rate cap as a pacer cadence with a direct return on focus, the event wait stamped as an involuntary wait, a test hook for the window activity, enforcement back on; design decisions, open decisions, units of one commit, one review checkpoint, final pass
- [plans/geometry_graph/bevel_edges.md](plans/geometry_graph/bevel_edges.md) (in progress): Bevel on triangulated and crowded corners: what is right, the cases of the tests, what is left out, decisions for review
- [plans/geometry_graph/inset_faces.md](plans/geometry_graph/inset_faces.md) (in progress): Inset Faces on divided faces, sharp corners and too little room: what is right, the cases of the tests, what is left out, decisions for review
- [plans/geometry_graph/extrude_faces.md](plans/geometry_graph/extrude_faces.md) (in progress): Extrude Faces on divided faces, sharp folds, faces along the direction and too little room: what is right, the cases of the tests, what is left out, decisions for review
- [plans/geometry_graph/extrude_cut.md](plans/geometry_graph/extrude_cut.md) (in progress): The cut setting of Extrude Faces: faces that move into the solid take their swept volume out of it: what is right, the cases of the tests, what was rejected, decisions for review
- [plans/geometry_graph/extrude_cut_check.md](plans/geometry_graph/extrude_cut_check.md) (in progress): What to check of the cut: the work that Opus did alone after Fable ran out, what was tested, known results
- [plans/geometry_graph/attribute_projection.md](plans/geometry_graph/attribute_projection.md) (proposed): project_attribute geometry-graph node: design research
- [plans/geometry_graph/creation_tools.md](plans/geometry_graph/creation_tools.md) (in progress): AI creation tools and geometry-graph follow-ups
- [plans/geometry_graph/geometry_nodes.md](plans/geometry_graph/geometry_nodes.md) (proposed): Geometry nodes: field system and further node types
- [plans/geometry_graph/evaluation_speed.md](plans/geometry_graph/evaluation_speed.md) (in progress): Faster geometry graph tests, evaluation and loading, and less memory: test groups, a profile of time and bytes, previews, Subdivide, stored results, undo
- [plans/geometry_graph/groups.md](plans/geometry_graph/groups.md) (in progress): Reusable and nested groups in the geometry graph: definitions embedded in the Graph Mesh or in group files, typed interface, enter / leave, group and ungroup
- [plans/geometry_graph/regions_tags_selections.md](plans/geometry_graph/regions_tags_selections.md) (in progress): Geometry graph: mesh report, 2D regions on Clipper2, facet tags and selections, modifier nodes, with tests, demonstration graphs and level kit shapes
- [plans/geometry_graph/sdf3d.md](plans/geometry_graph/sdf3d.md) (proposed): Analytic 3D SDF nodes in the geometry graph: the Material Maker sdf3d family as function trees (new erhe::sdf library), rasterized into OpenVDB grids on the CPU and raymarched on the GPU for preview; with its execution run-book
- [plans/geometry_graph/one_implementation.md](plans/geometry_graph/one_implementation.md) (in progress): One implementation of each mesh operation for the geometry graph and the editor's own tools: every operation with the code it runs, the cases of the tests, what stays different, what is left out, decisions for review
- [plans/geometry_graph/openvdb_sdf.md](plans/geometry_graph/openvdb_sdf.md) (in progress): OpenVDB SDF support in the geometry graph: node gaps, known debt, build traps
- [plans/geometry_graph/nanovdb_preview.md](plans/geometry_graph/nanovdb_preview.md) (proposed): Raymarched preview of voxel grids: OpenVDB log sink, NanoVDB conversion, PNanoVDB in shaders, the grid leaf in the SDF raymarch preview; with its execution run-book
- [plans/gl_worker_contexts.md](plans/gl_worker_contexts.md) (proposed): GL worker contexts: outstanding work
- [plans/gltf.md](plans/gltf.md) (in progress): glTF: outstanding work
- [plans/gltf_fast_load.md](plans/gltf_fast_load.md) (in progress): glTF fast load: prepared mesh data in ERHE_* extensions
- [plans/gltf_prefabs.md](plans/gltf_prefabs.md) (in progress): glTF scene prefabs: remaining phases
- [plans/gltf_properties_extension.md](plans/gltf_properties_extension.md) (in progress): ERHE_*_properties glTF extensions (steps 2-5)
- [plans/graph_editor.md](plans/graph_editor.md) (proposed): Graph editor: remaining shared-layer work
- [plans/schematic_view_and_graph_shapes.md](plans/schematic_view_and_graph_shapes.md) (in progress): Schematic view and graph-defined kit shapes: the rulings, the source facts, the shared units S0 - S5 on the geometry graph, the data flow of all units with the waves it gives, and the harness of the two plans
- [plans/schematic_view.md](plans/schematic_view.md) (in progress): Schematic view: a graph editor window over the scene's nodes, a geometry graph per scene (kit pieces as nodes with their parameter rows and pins, value, math and handle nodes that drive them, connections as links)
- [plans/graphics_tests.md](plans/graphics_tests.md) (proposed): Graphics tests: outstanding work
- [plans/graphics_tests_agfx_port.md](plans/graphics_tests_agfx_port.md) (proposed): Port agfx GPU tests to erhe_graphics_gpu_tests: remaining work
- [plans/hdr_output.md](plans/hdr_output.md) (in progress): HDR and wide-gamut window output: requirements, steps (all built except the OpenXR mirror; Metal EDR run on macOS), verification on an HDR display and on macOS
- [plans/power_deluxe_android.md](plans/power_deluxe_android.md) (proposed): Power Deluxe on Android tablets: the floor device, Vulkan 1.1 and OpenGL ES 3.2 as capability paths of the existing backends, the package, touch input, four touch interface drafts, steps with models, open decisions
- [plans/power_deluxe_agents.md](plans/power_deluxe_agents.md) (in progress): Power Deluxe: LLM agents as players through MCP (`power_deluxe_agent`), a scripted bot, the observer on the host, recordings and the replay timeline; design, steps with models, one review before the final pass
- [plans/power_deluxe_balance.md](plans/power_deluxe_balance.md) (proposed): Power Deluxe: measurable targets for an interesting game, matchup matrix, mass bot games and LLM games as sources, definition variants, the analysis script and the change loop
- [plans/power_deluxe_bot_styles.md](plans/power_deluxe_bot_styles.md) (in progress): Power Deluxe bot: what was measured to make it smarter, what was kept and dropped, and styles that make the bots of a game differ
- [plans/power_deluxe_bot_fleet.md](plans/power_deluxe_bot_fleet.md) (in progress): Power Deluxe bot: production planned for all cities, every ship type, carriers as air bases, fleets with escorts
- [plans/power_deluxe_features.md](plans/power_deluxe_features.md) (in progress): Power Deluxe: diving and hiding, building, disband, turn limit, messages, continuing a game, and routes, standing orders and transport by sea and air for AI players; rules R16 - R21, steps F1 - F10
- [plans/power_deluxe_mvp.md](plans/power_deluxe_mvp.md) (in progress): Power Deluxe MVP: PowerBattle over the network
- [plans/id_renderer.md](plans/id_renderer.md) (proposed): ID renderer coverage
- [plans/init_status_display.md](plans/init_status_display.md) (proposed): Multi-threaded init status reporting
- [plans/leaf_material.md](plans/leaf_material.md) (proposed): Leaf material remaining work: textures, baked translucency, ray query path, USD
- [plans/lightmap/lightmap_baking.md](plans/lightmap/lightmap_baking.md) (in progress): Lightmap baking follow-ups
- [plans/lightmap/seam_driven_unwrap.md](plans/lightmap/seam_driven_unwrap.md) (in progress): Seam-driven lightmap unwrap (phases 2-4)
- [plans/lightmap/tiling.md](plans/lightmap/tiling.md) (in progress): Lightmap spatial tiling and world-space partition
- [plans/lod.md](plans/lod.md) (proposed): Mesh level of detail: generation, editor LOD window, Lod properties, runtime selection
- [plans/mango_texture_compression.md](plans/mango_texture_compression.md) (in progress): mango as an external CMake dependency, GPU block compression of texture graph bakes and glTF textures; on main, open points and the return to an upstream pin remain
- [plans/lod_gpu_selection.md](plans/lod_gpu_selection.md) (in progress): Automatic LOD selection in the culling classification (CPU lanes and cull_classify.comp, bit-identical), shadows (D3), hysteresis, CPU consumers
- [plans/metal_backend.md](plans/metal_backend.md) (in progress): Metal backend: parity work
- [plans/metal_block_compression.md](plans/metal_block_compression.md) (in progress): Block compression on native Metal: a scene property for the BC or ASTC family, CPU encoders for every bake format (ASTC with dual plane) with the encodes on workers, then a GPU encoder behind `Block_compressor` from mango's compute kernels
- [plans/mcp_image_resolution.md](plans/mcp_image_resolution.md) (proposed): MCP image tools: requested resolution
- [plans/mesh_component_selection.md](plans/mesh_component_selection.md) (proposed): Mesh component selection: outstanding work
- [plans/material_maker_asset_browser.md](plans/material_maker_asset_browser.md) (in progress): Material Maker `.ptex` files in the Asset Browser: the row and its tooltip, import as a Graph Texture with a bound Material, drag onto a mesh; rulings, units with coder models, review checkpoints
- [plans/material_maker_parity.md](plans/material_maker_parity.md) (in progress): erhe's texture graph against Material Maker node by node on one device: running the parity script, what was fixed, next files
- [plans/material_maker_import_groups.md](plans/material_maker_import_groups.md) (in progress): Material Maker inline graphs imported as group nodes: embedded group assets owned by the Graph Texture, the conversion of an inline graph's interface and parameters, the flatten fallback, Ungroup and in-place editing; library survey, rulings
- [plans/material_maker_import.md](plans/material_maker_import.md) (in progress): Material Maker material import: the missing 2D nodes and the maps of older node versions, `.ptex` file import into a Graph Texture (type map, flattening, inline shader nodes), the SDF bridge (a geometry graph function rendered by a texture graph node) for the 3D SDF nodes; measured node coverage, units, review checkpoints, open decisions; the site import deferred
- [plans/memory_budget.md](plans/memory_budget.md) (in progress): Texture / mesh memory budget for scene loads: Sponza memory analysis, oversize staging fix, dedicated large textures, load-time BC7 / ASTC encoding and downscaling to fit
- [plans/mesh_memory.md](plans/mesh_memory.md) (proposed): Mesh memory and primitive shapes: outstanding work
- [plans/bevel_round_corner.md](plans/bevel_round_corner.md) (in progress): Round corners between bevels: decisions and what is left
- [plans/mesh_modeling.md](plans/mesh_modeling.md) (in progress): Blender-style mesh modeling operations: remaining work
- [plans/mesh_normal_editing.md](plans/mesh_normal_editing.md) (in progress): Editing normals and tangent frames per vertex, corner, edge and face; curvature debug view
- [plans/meshoptimizer.md](plans/meshoptimizer.md) (proposed): Mesh optimization: outstanding work
- [plans/node_editor_native_rendering.md](plans/node_editor_native_rendering.md) (in progress): Node editor native-resolution rendering: live-interaction verification
- [plans/level_tools.md](plans/level_tools.md) (proposed): Level tools: requirements (kit-bashing shape kits, basic and parametric shapes, placement tools, walkable area reads and spatial queries over UI and MCP)
- [plans/level_tools_design.md](plans/level_tools_design.md) (in progress): Level tools: design (shape definitions, pieces as brush placements with a saved record, MCP and UI exposure, walkable area reads, spatial tools)
- [plans/level_tools_implementation.md](plans/level_tools_implementation.md) (in progress): Level tools: implementation steps (the steps after the first testable version)
- [plans/level_kit_more_shapes.md](plans/level_kit_more_shapes.md) (in progress): Level kit: more shapes (the shape list for step 62 of the level tools implementation: rock formations, tropical plants, palms, beach, common and cultural architecture modules, with parameters, slots, connectors, prerequisites and build order)
- [plans/level_kit_detail.md](plans/level_kit_detail.md) (in progress): Level kit level of detail: the shapes to convert to the shared detail parameter, then automatic LOD chains
- [plans/level_kit_extra_shapes.md](plans/level_kit_extra_shapes.md) (in progress): Level kit: extra shapes (the inventory for step 63 of the level tools implementation: traversal, props, lights, ruins, industrial and harbour shapes with parameters, slots, connectors, build order and open questions)
- [plans/level_kit_normals.md](plans/level_kit_normals.md) (in progress): Level kit normals: the curved shapes still to shade smooth, with hard edges where the design has them
- [plans/level_kit_machine_elements.md](plans/level_kit_machine_elements.md) (in progress): Level kit: machine elements (the inventory of the kit `machine`: gears, fasteners, pistons, bearings, springs, cams and followers, with build order and open questions)
- [plans/level_kit_connections.md](plans/level_kit_connections.md) (in progress): Level kit connections: requirements (connector types, a connection graph with standard properties propagating over it by priority, auto-connection of co-located connectors)
- [plans/level_kit_connections_design.md](plans/level_kit_connections_design.md) (in progress): Level kit connections: design (connector type bit sets, standard properties and supply, the polygon floor as a curve, follow and fit responses, one connection record, the flow engine in rounds, auto-connect, previews, Detach)
- [plans/level_kit_connections_implementation.md](plans/level_kit_connections_implementation.md) (in progress): Level kit connections: implementation steps (every step built; the windowed user test checklist and the points for the user to rule on)
- [plans/kit_layout_composition.md](plans/kit_layout_composition.md) (proposed): Kit layout composition: plan (GitHub issue 301: item roles on a run - joint, span, start, end, corner - span subdivision, and layout items nested in a kit layout node with sizes handed down; requirements, design sketch, build order, open questions)
- [plans/level_kit_shared_points.md](plans/level_kit_shared_points.md) (in progress): Level kit shared points: the joins not yet fixed
- [plans/level_kit_surface_attachment.md](plans/level_kit_surface_attachment.md) (in progress): Level kit surface attachments: plan (GitHub issue 304: a piece snapped onto another piece becomes its child, remembers its proportional place on it and follows its shape changes; chains, locked kit layouts; rulings, requirements, design sketch, build order)
- [plans/test_process_launches.md](plans/test_process_launches.md) (in progress): Faster tests: measurements of ctest and the verify scripts, what repeated work was removed, next the user's window state left out of automated runs and the largest costs left
- [plans/level_kit_texcoords.md](plans/level_kit_texcoords.md) (in progress): Level kit texture coordinates: set 0 authored by the shape generators through Kit_mesh_builder and tangents from it (conventions, builder mechanism, checks, the orchestration harness and its units)
- [plans/level_kit_graph_shapes.md](plans/level_kit_graph_shapes.md) (in progress): Level kit shape types as graphs: a shape defined by a geometry graph group in place of a C++ generator (instances evaluated per value set, the part pin over the building blocks, connector and handle nodes, the first five shapes to convert)
- [plans/foliage_paint_tool.md](plans/foliage_paint_tool.md) (in progress): Foliage paint tool: requirements (GitHub issue 302: a spherical brush paints kit pieces from a weighted palette directly into the scene and removes them; foliage item flag, per-item radius spacing, per-scene foliage index; rulings, requirements)
- [plans/foliage_paint_tool_design.md](plans/foliage_paint_tool_design.md) (in progress): Foliage paint tool: design (FD-numbers: the flag and the placement rays, the per-scene foliage index and the node system that feeds it, placement, palette, sampling, strokes as operation groups, removal, the tool, MCP, verification)
- [plans/foliage_paint_tool_implementation.md](plans/foliage_paint_tool_implementation.md) (in progress): Foliage paint tool: implementation steps (nine steps, one commit each, with each step's checks; the user's windowed test)
- [plans/foliage_wind.md](plans/foliage_wind.md) (in progress): Foliage wind animation (idle and wind sway of vegetation kit shapes as vertex displacement after Habel 2009: tapered beam bend, spectral branch motion, wind direction and gusts, leaf flutter; design and build steps)
- [plans/detail_blend_weight.md](plans/detail_blend_weight.md) (in progress): Detail blend weight: requirements (a per vertex weight painted into a vertex color channel gains high frequency detail from a height texture and a surface noise by height blending; material values, weight painting, grayscale debug mode)
- [plans/detail_blend_weight_design.md](plans/detail_blend_weight_design.md) (in progress): Detail blend weight: design (BD-numbers: material values and the sixth texture slot, record fields, shader variant axes, the GLSL blend and surface noise, the debug mode, the channel brush of the Paint tool, MCP tools, verification)
- [plans/detail_blend_weight_implementation.md](plans/detail_blend_weight_implementation.md) (in progress): Detail blend weight: implementation steps (five steps, one commit each, with each step's checks, and the windowed user test)
- [plans/navigation_mesh.md](plans/navigation_mesh.md) (in progress): Navigation mesh: outstanding work (triangle classification from walkable sample points, open items, unverified paths)
- [plans/navigation_walkable_paint.md](plans/navigation_walkable_paint.md) (in progress): Navigation mesh on terrain: steep ground as an area with polygons, a smooth automatic walkable border, a walkability layer painted with the Terrain tool (rulings, design, build order, user test)
- [plans/occlusion_culling.md](plans/occlusion_culling.md) (proposed): Raster occlusion culling
- [plans/quest_fragment_shader.md](plans/quest_fragment_shader.md) (proposed): Quest fragment shader: the mobile shading variant (mobile shadow lookup, fp16 chain, 16-bit material record, measured Adreno 740 costs)
- [plans/quest_performance.md](plans/quest_performance.md) (proposed): Quest 3 performance: baseline, ranking, items
- [plans/open_items.md](plans/open_items.md) (in progress): Open items across subsystems: the index, with one file per topic
- [plans/open_items/assets_io.md](plans/open_items/assets_io.md) (in progress): Open items: Assets, scene files, import and export, USD
- [plans/open_items/bfxr.md](plans/open_items/bfxr.md) (in progress): Open items: Bfxr
- [plans/open_items/editor_ui.md](plans/open_items/editor_ui.md) (in progress): Open items: Editor windows, input, physics, rigging
- [plans/open_items/geometry_graph_sdf.md](plans/open_items/geometry_graph_sdf.md) (in progress): Open items: Geometry graph, SDF, mesh editing
- [plans/open_items/graphics_backends.md](plans/open_items/graphics_backends.md) (in progress): Open items: Graphics backends, frame pacing, libraries
- [plans/open_items/power_deluxe.md](plans/open_items/power_deluxe.md) (in progress): Open items: Power Deluxe
- [plans/open_items/landing.md](plans/open_items/landing.md) (in progress): Open items: Landing on main
- [plans/open_items/level_kit.md](plans/open_items/level_kit.md) (in progress): Open items: Level kit, layouts, curves, foliage
- [plans/open_items/performance.md](plans/open_items/performance.md) (in progress): Open items: Performance and memory
- [plans/open_items/quest.md](plans/open_items/quest.md) (in progress): Open items: Quest
- [plans/open_items/releases.md](plans/open_items/releases.md) (in progress): Open items: Releases
- [plans/open_items/rendering.md](plans/open_items/rendering.md) (in progress): Open items: Rendering: shadows, materials, culling, level of detail
- [plans/open_items/terrain_navigation.md](plans/open_items/terrain_navigation.md) (in progress): Open items: Terrain, navigation mesh, bots, simple game
- [plans/open_items/texture_graph.md](plans/open_items/texture_graph.md) (in progress): Open items: Texture graph, Material Maker, block compression
- [plans/open_items/verify_scripts.md](plans/open_items/verify_scripts.md) (in progress): Open items: Tests and verify scripts
- [plans/overdraw_visualization.md](plans/overdraw_visualization.md) (in progress): Overdraw visualization
- [plans/parallel_editor_init.md](plans/parallel_editor_init.md) (proposed): Parallel editor initialization: a Taskflow graph over the init steps
- [plans/physics.md](plans/physics.md) (in progress): Physics: outstanding work
- [plans/physics_play.md](plans/physics_play.md) (proposed): Physics play proposals for animation integration, transport, exact replay and edit gate scope
- [plans/post_processing.md](plans/post_processing.md) (proposed): Post-processing follow-ups
- [plans/procedural_sky.md](plans/procedural_sky.md) (proposed): Procedural sky verification
- [plans/prepared_scene_shadow_phantom.md](plans/prepared_scene_shadow_phantom.md) (in progress): Phantom shadow caster with stored vertex streams (prepared runs): GPU-generated shadow commands; findings, reproduction, hypotheses
- [plans/pvs.md](plans/pvs.md) (mothballed): Potentially visible sets: outstanding work (headset and Quest gates, rule 3, near-plane clipped occluders, adaptive cells, page compression)
- [plans/property_system.md](plans/property_system.md) (proposed): Property system: remaining work
- [plans/radiance_cascades.md](plans/radiance_cascades.md) (in progress): Radiance cascades: design, gates and measurements, remaining work (failing gates, per-child segments, cascade 0 relocation, change-driven refit)
- [plans/raytrace.md](plans/raytrace.md) (proposed): Ray tracing follow-ups
- [plans/releases.md](plans/releases.md) (in progress): Releases: packages of the editor, power_deluxe and bfxr on GitHub for Windows, macOS and Linux; where a packaged program reads and writes, the resource set and its check, licences, the power_deluxe manual, the workflow; decisions for the user, steps, harness
- [plans/resource_barriers.md](plans/resource_barriers.md) (in progress): Resource barriers: every backend honours the application's declarations (Metal 4 done), then narrowing with the per-resource barriers
- [plans/rigging/fabrik_ik.md](plans/rigging/fabrik_ik.md) (in progress): FABRIK inverse kinematics requirements
- [plans/rigging/rigging_tools.md](plans/rigging/rigging_tools.md) (in progress): Rigging tools roadmap (IK, constraints, skinning, drivers)
- [plans/rigging/skeleton_editing.md](plans/rigging/skeleton_editing.md) (in progress): Rigging Phase 3 - skeleton editing and posing basics requirements
- [plans/shader_analysis_followups.md](plans/shader_analysis_followups.md) (proposed): Shader analysis: verification on Windows, macOS and Android, test suites, large-scene reload cost, persisted session results
- [plans/shader_cost.md](plans/shader_cost.md) (in progress): Shader cost: fragment invocations per pipeline (pipeline statistics queries) and the per-pixel shader cost overdraw mode
- [plans/shader_fp16.md](plans/shader_fp16.md) (in progress): Standard shader fp16 paths: switchable half-precision chains with boundary statements, test stations, gates and first results
- [plans/shader_variant_fast_start.md](plans/shader_variant_fast_start.md) (in progress): Shader variants fast start: requirements, built on Vulkan and Metal 4 (the editor starts on generic shaders that branch at run time; the specialized variants are built on throttled background threads and replace them; R-, S- and M-numbers)
- [plans/shader_variant_fast_start_design.md](plans/shader_variant_fast_start_design.md) (in progress): Shader variants fast start: design, built (D-numbers: the axis table and the generic key, the two forms of an axis in the shader sources, the run-time axis data path, the cache's two paths and the frame boundary step, the build queue, pipelines, hot reload, persistent caches, measurements and the decisions they make)
- [plans/shadow_robustness.md](plans/shadow_robustness.md) (proposed): Shadow robustness future work (Metal verification, forward pass cost profiling and optimization)
- [plans/shadows.md](plans/shadows.md) (proposed): Shadow follow-ups
- [plans/simple_game.md](plans/simple_game.md) (in progress): Simple game in the editor: a basic character controller shared by the player's character and the bots, a test level of height field terrain and level kit shapes, play state, bots on the navigation mesh (requirements, design, verification, the user's windowed test, build order, rulings)
- [plans/transparent_shadows.md](plans/transparent_shadows.md) (in progress): Transparent shadows, remaining work: Metal and Windows verification, point cubes in the GPU tests, debug views, the preset default
- [plans/terrain.md](plans/terrain.md) (in progress): Terrain: requirements (height map terrain with regions, level of detail through the draw list renderer, sculpting, surface materials, collision on Jolt and Box3D, storage in an asset container; rulings, increments from a minimum viable product; reference Terrain3D)
- [plans/terrain_area_preserving_uv.md](plans/terrain_area_preserving_uv.md) (in progress): Terrain: area preserving texture coordinates (an optimal transport map solved by the Monge-Ampere equation from a low resolution density toward full resolution; rulings, method, requirements, build order)
- [plans/terrain_design.md](plans/terrain_design.md) (in progress): Terrain: design of the minimum viable product (erhe::terrain data and brush arithmetic, chunk meshes with stored level of detail chains and skirts, the terrain item, the terrain tool, storage in an authoring asset container, MCP tools)
- [plans/terrain_design_2_3.md](plans/terrain_design_2_3.md) (in progress): Terrain: design and build order of increments 2 and 3 (ray query, collision per chunk, foliage and navigation on the terrain; palette, surface map, rule, layer materials mixed by vertex weights)
- [plans/terrain_edge_lines.md](plans/terrain_edge_lines.md) (in progress): Terrain: edge lines (triangle edges of the drawn level from one shared edge index list per chunk shape over the chunk's position stream; rulings, requirements, build order)
- [plans/terrain_height_blend.md](plans/terrain_height_blend.md) (in progress): Terrain: height blending at material boundaries (N-layer height blend of the palette's layer weights, heights from the layer materials' detail blend slot; rulings, requirements, build order)
- [plans/terrain_content_follow.md](plans/terrain_content_follow.md) (in progress): Terrain: content follows the sculpted height (what happens today, three mechanisms, a recommended first increment, questions for the user)
- [plans/terrain_materials.md](plans/terrain_materials.md) (in progress): Terrain: surface materials beyond the palette (tint and wetness painting, macro variation, layer normal maps, dual scaling, detiling, steep slope projection, displacement; what each needs and costs, a proposed order, questions for the user)
- [plans/terrain_resample.md](plans/terrain_resample.md) (in progress): Terrain: changing the resolution of a terrain (Upsample and Downsample operations: sample spacing and region size change by a factor of two, extent kept; choices, requirements, build order)
- [plans/terrain_implementation.md](plans/terrain_implementation.md) (in progress): Terrain: build order of the minimum viable product (six steps with their gates, the user test)
- [plans/texture_memory.md](plans/texture_memory.md) (proposed): Per-scene texture memory cost
- [plans/texture_graph_memory.md](plans/texture_graph_memory.md) (in progress): Texture graph bakes: GPU memory and the bake cache (bakes stored in the editor asset in both formats, a scene property that switches them, a cache database for prepared runs so that only the first start bakes)
- [plans/timeline_editor.md](plans/timeline_editor.md) (in progress): Animation window remaining work: dope sheet, tangent handles, interpolation editing
- [plans/worker_executors.md](plans/worker_executors.md) (in progress): Worker executors: a foreground and a lowered-priority background Taskflow executor; built on desktop, the Quest measurement remains
- [plans/usd_compatibility.md](plans/usd_compatibility.md) (proposed): USD compatibility: remaining work
- [plans/uv_editor.md](plans/uv_editor.md) (proposed): UV editor modeled on Blender's
- [plans/virtualcity_vanishing_meshes.md](plans/virtualcity_vanishing_meshes.md) (proposed): Open defect: overlapping meshes vanish on first hover
- [plans/vulkan_backend.md](plans/vulkan_backend.md) (proposed): Vulkan backend: known issues
- [plans/vulkan_texture_heap_sampler_array.md](plans/vulkan_texture_heap_sampler_array.md) (in progress): Vulkan texture heap without descriptor indexing and the other Bifrost (Mali-G52) driver gaps
- [plans/wasm_webgpu_port.md](plans/wasm_webgpu_port.md) (proposed): WebAssembly + WebGPU port of the editor
- [plans/weight_paint.md](plans/weight_paint.md) (proposed): Weight painting: outstanding work
- [plans/xr.md](plans/xr.md) (proposed): XR: outstanding work

### Reference (`reference/`)

- [reference/agfx_comparison.md](reference/agfx_comparison.md): agfx vs erhe::graphics feature comparison, features to adopt, feasibility of agfx as a backend
- [reference/aimd_comparison.md](reference/aimd_comparison.md): AIMD immediate-mode debug renderer vs erhe Debug_renderer: comparison table, strengths and weaknesses, what each could borrow
- [reference/audit_erhe_2026_06_21.md](reference/audit_erhe_2026_06_21.md): Architecture, foundations and security audit report (2026-06-21)
- [reference/audit_erhe_2026_09_30.md](reference/audit_erhe_2026_09_30.md): Architecture and API audit synthesis (2026-09-30); six slice reports next to it (editor, rendering, infra, roadmap, graphics, scene)
- [reference/esoterica_rendering.md](reference/esoterica_rendering.md): Esoterica vs erhe rendering comparison
- [reference/forge_erhe.md](reference/forge_erhe.md): SDL3 GPU concepts mapped to erhe's graphics API
- [reference/geogram_atlas_packing_feature_request.md](reference/geogram_atlas_packing_feature_request.md): Feature request to Geogram / xatlas maintainers
- [reference/geogram_thread_safety_issue.md](reference/geogram_thread_safety_issue.md): Unfiled Geogram thread-safety issue draft
- [reference/gl_spec_section_5.md](reference/gl_spec_section_5.md): Transcribed OpenGL spec chapter 5 (shared objects, multiple contexts)
- [reference/glslang_bug_report_debugglobalvariable.md](reference/glslang_bug_report_debugglobalvariable.md): glslang DebugGlobalVariable SPIR-V bug report
- [reference/gltf_2_1_item_flags_comment.md](reference/gltf_2_1_item_flags_comment.md): glTF 2.1 per-node flags survey and issue comment
- [reference/gltf_sample_renderer_comparison.md](reference/gltf_sample_renderer_comparison.md): erhe vs Khronos glTF-Sample-Renderer feature comparison
- [reference/memory_usage_2026_10.md](reference/memory_usage_2026_10.md): Memory usage after a prepared Bistro load on desktop and Quest 3 (2026-10-25): CPU per owner, GPU per category, transient load peak, ranked optimization candidates
- [reference/nova3d_comparison.md](reference/nova3d_comparison.md): Nova3D vs erhe AI creation tooling comparison
- [reference/nvidia_present_timing_driver_report.md](reference/nvidia_present_timing_driver_report.md): NVIDIA VK_EXT_present_timing driver issue report
- [reference/nvidia_texel_fetch_3d_driver_report.md](reference/nvidia_texel_fetch_3d_driver_report.md): NVIDIA OpenGL texelFetch sampler3D zeros driver report, with standalone reproduction
- [reference/property_system_wpf_comparison.md](reference/property_system_wpf_comparison.md): erhe::property vs WPF dependency properties
- [reference/quest_bench_runs.md](reference/quest_bench_runs.md): Record of Quest 3 benchmark runs (the Bistro frame): configuration in effect, results and Quest thermal / clock / usage state per run
- [reference/quest_profiling_2026_05_01.md](reference/quest_profiling_2026_05_01.md): Quest 3 GPU profiling report (2026-05-01)
- [reference/render_thread_audit_2026_10_09.md](reference/render_thread_audit_2026_10_09.md): Render phase audit at commit c06738609 (2026-10-09): what R read and wrote outside its own state before the ImGui overlap and frame pipelining; every site since resolved
- [reference/render_thread_measurements_2026_10.md](reference/render_thread_measurements_2026_10.md): Render thread frame-time measurements (2026-10): display-paced, unpaced serial and pipelined runs on an Intel iGPU, an NVIDIA dGPU and an Apple M4 Pro (Metal, MoltenVK, KosmicKrisp; CPU-bound Debug runs confirming R3), Tracy phase picture
- [reference/shadow_robustness_review_2026_09_29.md](reference/shadow_robustness_review_2026_09_29.md): Shadow robustness series change summary, correctness analysis, potential issues and improvements (2026-09-29)
- [reference/tb328xu_vulkan.md](reference/tb328xu_vulkan.md): Vulkan 1.1 report and layer profile of the Lenovo TB328XU tablet (Mali-G52), the reference device of power_deluxe on Android
- [reference/worker_executors_bench.md](reference/worker_executors_bench.md): Kit thumbnail burst frame times on the main thread (2026-11-20), the baseline of the worker executors plan: rest, burst and after-burst tick medians, 99th percentiles and maxima, burst duration and startup time
