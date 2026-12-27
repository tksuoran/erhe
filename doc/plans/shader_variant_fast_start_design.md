# Shader variants fast start: design

Status: proposed

The design that meets `doc/plans/shader_variant_fast_start.md` (R-, S- and
M-numbers; its "Terms" are used here). The build order is
`doc/plans/shader_variant_fast_start_implementation.md`. It extends
`doc/erhe/shader_variants.md` and `doc/editor/prewarm.md`. This document's
sections are D-numbers.

## D0 Choices for the user's review

- D0.1 The conversion to run-time axes is incremental. The two paths, the
  queue and the switch are built first with every candidate axis still
  compile-time, so a generic shader is then the specialized source of its
  key; each axis group is converted afterwards and measured on its own
  (D2, D4, M1).
- D0.2 The run-time axis values of a draw are the bits of its own
  `Shader_key`, carried in its primitive record, and the environment's in
  the light block (D5). The material record carries none: the rules of
  `Shader_key::derive()` then exist once, in C++.
- D0.3 The switch runs on the main thread in `kick_frame()`, where no
  render phase runs, as one step per frame that does nothing when no build
  completed (D9).
- D0.4 Need is read from three cheap sources: a frame stamp written by the
  draws that still use a generic shader, the count of cached resolutions
  of a key, and the tag the need walks leave (D10). The init walk runs
  before the first frame; a scene opened after init gets a scene walk of
  its own before its first draw (D16.4, D16.6).
- D0.5 A specialized variant's pipelines are built for the pipeline states
  its generic shader has been drawn with. A state first used after the
  build (a new render target format, a changed sample count) creates its
  pipeline at the first draw, as `specialized_only` does (D12).
- D0.6 A specialized shader object replaced by a hot reload is kept,
  invalidated, until the cache is destroyed (D14).
- D0.7 The Metal 4 archive becomes a set of generation files (D17).
- D0.8 The measurement modes (`OVERDRAW`, `FLAT_DRAW_COLOR`) and the SDF
  raymarch keys keep `specialized_only` resolution on every path (D8).
- D0.9 Metal 4 stays on `specialized_only` until steps 22 - 24 measure
  it (implementation "Measurement steps").

Ruling: D0.1 - D0.9 are accepted as written (user, 2026-12-26).

## D1 Source layout

| File | Holds |
|---|---|
| `erhe_scene_renderer/shader_key.{hpp,cpp}` | the axis table (D2), `make_generic_key()` (D3), the packing of run-time axes (D5) |
| `erhe_scene_renderer/shader_variant_queue.{hpp,cpp}` | `Shader_variant_queue`: the pending list and its order (D10); no device, unit tested |
| `erhe_scene_renderer/shader_variant_cache.{hpp,cpp}` | entries, resolution, the frame boundary step, listeners (D8, D9) |
| `erhe_scene_renderer/shader_variant_build.cpp` | the build task, pipeline uses (D11, D12) |
| `erhe_graphics/render_pipeline.{hpp,cpp}`, `device.{hpp,cpp}` | the pipeline creation observer and `create_pipeline_like()` (D12), the build statistics (D21) |
| `erhe_graphics/shader_monitor.{hpp,cpp}` | change watches (D14) |
| `erhe_graphics/metal4/metal4_pipeline_compiler.cpp`, `metal4_pipeline_archive_file.{hpp,cpp}` | archive generations (D17) |
| `res/shaders/standard.{vert,frag}`, `erhe_standard_variant.glsl` and the includes | the two forms of each run-time axis (D4 - D7) |
| `src/editor/renderers/shader_variant_service.{hpp,cpp}` | `Shader_variant_service`: the editor's owner of the queue (D20) |
| `src/editor/renderers/prewarm.cpp` | the need walk (D16) |
| `scripts/shader_start_bench.py`, `scripts/shader_variant_verify.py` | measurements (D21) and tests (D22) |

## D2 Axis table

- D2.1 Each entry of `ERHE_SHADER_BOOL` is `X(NAME, CLASS)` and each entry
  of `ERHE_SHADER_INT` is `X(NAME, CLASS, VALUE_COUNT)`. `CLASS` is a
  `Shader_axis_class`: `compile_time`, `primitive` (run-time, from the
  draw's key) or `environment` (run-time, from the pass's environment
  key). `VALUE_COUNT` is the largest value of an enumerated axis plus one
  (sparse axes such as `SHADOW_FILTER` 0/2/4/6 and `SHADOW_DEPTH_BITS`
  0/16/24/32 keep their values) and 0 for a count axis (the light counts,
  `SHADER_MULTIVIEW_COUNT`, `OVERDRAW_WEIGHT`).
- D2.2 `constexpr` tables generated from the lists give, per axis, its
  class, its value count and, for a run-time axis, its word, shift and
  width in the packed words of D5. A width is `std::bit_width(VALUE_COUNT
  - 1)`; a count axis has no packed bits (D5.4).
- D2.3 An axis is run-time when its class says so and every use of it in
  the shader sources has the two forms of D4. Changing the class of a
  converted axis is the edit of its one token, which is what M1 measures
  with and what moves an axis back when R19 fails.
- D2.4 The axes R2 names are `compile_time`, and so is `OVERDRAW_WEIGHT`:
  it is the static cost of one specialized variant.

## D3 Generic key

- D3.1 `make_generic_key(key, vertex_format)` returns the generic key:
  the bool axis `GENERIC` set, every compile-time axis as in `key`, every
  run-time axis 0, `blending_mode` kept when `MATERIAL_BLENDING_MODE` is
  compile-time and otherwise reduced to its alpha-tested class
  (`alpha_test` / `screen_door` against the rest) on every key (the
  generic shader gets the compile-time define
  `ERHE_MATERIAL_ALPHA_TESTED_CLASS` 0 or 1 in place of
  `ERHE_MATERIAL_BLENDING_MODE`, and `ERHE_HAS_MATERIAL_BLENDING_MODE()`
  admits the modes of its class alone, so the two classes compile
  different sources: the `*_ALPHA_TEST` pass gates and the overdraw
  `early_fragment_tests` choice follow the class, and only the
  alpha-tested class has the color pass's discard, so the generic shaders
  of opaque and translucent keys keep the early depth test; step 15a), and
  each varying axis whose
  condition in `derive()` reads a run-time axis set by
  `apply_shader_debug_varyings()`'s rule: on where the vertex format has
  the attribute.
- D3.2 `GENERIC` is a compile-time bool axis that only `make_generic_key()`
  sets. It emits the define `ERHE_GENERIC`.
- D3.3 A key of which every axis is compile-time has a generic key that
  differs from it in `GENERIC` alone. Its generic shader and its
  specialized variant are then the same source, which is the state of
  D0.1 before the first conversion.

## D4 The two forms of an axis in the shader sources

- D4.1 `Shader_key::get_defines()` emits for every axis, beside today's
  define:
  - `ERHE_HAS_<AXIS>`: a preprocessor value, 1 when the shader contains
    the axis's code. For an enumerated axis it is the function-like macro
    `ERHE_HAS_<AXIS>(value)`.
  - `ERHE_IS_<AXIS>` (bool axis) or `ERHE_VALUE_<AXIS>` (int axis): a GLSL
    expression giving the axis's value for the fragment or vertex being
    shaded.
- D4.2 In a specialized variant both are literals of the key: `ERHE_HAS_`
  is the key's value (or `(ERHE_<AXIS> == (value))`), `ERHE_IS_` is `true`
  or `false`, `ERHE_VALUE_` is the integer.
- D4.3 In a generic shader a run-time axis has `ERHE_HAS_` 1 and an
  `ERHE_IS_` / `ERHE_VALUE_` expression over the words of D5, generated
  from the table of D2.2, reading the words as `ERHE_PRIMITIVE_AXES_<word>`
  and `ERHE_ENVIRONMENT_AXES_<word>` and a count axis as
  `ERHE_RUNTIME_<AXIS>`; the step that converts the first axis defines
  those names over the D5 data. Today's define `ERHE_<AXIS>` of a run-time axis
  is absent from a generic shader, so a use that was left unconverted
  fails to compile instead of silently dropping its code.
- D4.4 A converted use reads

  ```glsl
  #if ERHE_HAS_USE_NORMAL_TEXTURE && !defined(ERHE_VARIANT_POSITION_PASS)
      if (ERHE_IS_USE_NORMAL_TEXTURE) {
          ...
      }
  #endif
  ```

  The pass kind and the attribute conditions stay in the preprocessor
  line; they are compile-time in both forms. A specialized variant
  therefore compiles the code it compiles today, under a branch on a
  literal.
- D4.5 A derived gate of `erhe_standard_variant.glsl` whose inputs include
  a run-time axis (`ERHE_USE_TANGENT_TEXGEN`,
  `ERHE_VARIANT_ID_RENDER_ALPHA_TEST` and the like) takes the same two
  forms, defined there from the forms of its inputs.
- D4.6 A generic shader evaluates a run-time axis only where the
  specialized source of its pass kind compiles the axis's code. A pass
  whose key clears an axis that the draw's record carries (D5.1) has that
  axis gated by its pass kind in the preprocessor line.
- D4.7 A light loop bound is `ERHE_VALUE_LIGHT_COUNT_*`: the literal in a
  specialized variant, the light block's count in a generic shader, over
  the same slots in the same order.

## D5 Run-time axis data path (R5)

- D5.1 Primitive axes. The primitive record gains the fields
  `variant_axes_0` and `variant_axes_1` (uint). `Primitive_buffer` writes
  `pack_primitive_axes(primitive_key)` into them where it writes the
  record's other key-derived fields; a material edit that changes the key
  rewrites the record through the path that rewrites `material_index`.
  The key is the draw's primitive key with the pass's force masks applied:
  the bucket's key, which `bucket_primitives()` derives with the pass's
  force masks, and the draw list's `key.primitive_key` (a draw-list key
  takes no force mask).
- D5.2 A generic shader's vertex stage passes the two words to the
  fragment stage as one `flat` `uvec2` varying. The varying is declared
  under `ERHE_GENERIC`; the generic key has its own shader interface, so
  R5 holds (the buffers and their layouts are those of the specialized
  variants).
- D5.3 Environment axes. The light block gains `variant_axes_0` and
  `variant_axes_1`, the packed environment axes of the pass's environment
  key with its force masks applied (`make_environment_axis_words()`), and
  a `uvec2` of padding that keeps the block a multiple of 16 bytes.
  `Light_buffer::update()` writes them from the key
  `make_environment_key()` returns for the pass. A generic shader's
  primitive bits are the record's: the records carry the masked keys
  (D5.1), so the block carries no force words (ruling 2026-12-27,
  step 15a: the two force words were unused and are removed).
- D5.4 Count axes read the light block's existing counts
  (`directional_light_count`, `directional_shadow_count` and the spot and
  point pairs).
- D5.5 The fields follow `doc/erhe/gpu_coding_rules.md` (declared through
  the `Shader_resource` structs; every backend's layout is derived from
  them). Specialized variants declare and ignore them.
- D5.6 `unpack_primitive_axes()` and `unpack_environment_axes()` are the
  inverses used by the tests of D22.1.

## D6 Explicit gradients (R25)

- D6.1 A generic shader computes, before the first run-time branch of the
  fragment stage and in uniform control flow, the screen-space gradients
  of every texture coordinate source its key has (the texcoord sets, the
  world, node and tangent positions, the terrain UV) and of every other
  value a branch differentiates.
- D6.2 `ERHE_SAMPLE_MATERIAL_TEXTURE` and the other fetch macros expand to
  `sample_texture_grad()` with those gradients under `ERHE_GENERIC`, and
  to today's fetch in a specialized variant. `fwidth()`, `dFdx()` and
  `dFdy()` inside a run-time branch are replaced the same way.

## D7 Clip-position identity (R26)

- D7.1 `standard.vert` declares `invariant gl_Position` in every variant
  and computes the position through one function,
  `erhe_clip_position()`, whose intermediate values are `precise`.
- D7.2 A run-time primitive axis that changes the position
  (`WORLD_SPACE_VERTICES`, `USE_WIND`) selects among complete calls of
  that function's steps, each written once and used by both forms, so the
  operations on the taken path are those of the specialized variant.
- D7.3 The test of D22.3 compares depth bits. An axis for which it fails
  on an S1 backend is `compile_time`.

## D8 The cache: entries and resolution

- D8.1 `Shader_variant_path` is `specialized_only` (the default of
  `Shader_variant_cache`), `generic_then_specialized` or `generic_only`.
  Under `specialized_only` the cache behaves as it does today and none of
  D8.2 - D12 runs.
- D8.2 The cache holds two maps: generic entries by generic key, and one
  entry per full key (`Shader_variant`, never freed while the cache
  lives). An entry holds its key, its vertex format, its generic entry,
  its specialized `Reloadable_shader_stages` once built, its state, its
  source generation (D14) and its need data (D10).
- D8.3 Entry states: `unbuilt`, `queued`, `building`, `built` (ready,
  waiting for the frame boundary), `published` (its draws use the
  specialized variant), `failed`.
- D8.4 Resolution returns the shader a key draws with now: the specialized
  variant when the entry is `published`, else the generic shader, the
  entry's stand-in. A first resolution of a key creates its entry,
  builds its generic shader synchronously when that is missing (R1, R10;
  failure: D13), and under `generic_then_specialized` queues the entry
  (`unbuilt` to `queued`). An entry without a generic shader - a key a
  scene walk requested specialized (D16.6), a key of D8.5, an entry made
  under `specialized_only` - resolves as under `specialized_only`: its
  specialized variant, built synchronously when `unbuilt`; a failed build
  resolves to the entry with null stages (D13.2). Entry points:
  - `get(key, vertex_format)`: for callers that resolve every frame (the
    bucket path, the shadow and ID renderers). One map lookup under the
    cache mutex, as today; it stamps the entry's frame (D10.1) under that
    lock.
  - `acquire(key, vertex_format)` returns a `Shader_variant_resolution`
    (`stages`, `variant`, whether `stages` is a stand-in) for a caller
    that caches it, and counts a holder; `release(variant)` gives the
    holder back.
  - `request(key, vertex_format, need)`: the need walk (D16); resolves
    as `get()` and tags the entry.
- D8.5 Keys with `OVERDRAW` not off, with `FLAT_DRAW_COLOR` or with
  `VARIANT_SDF_RAYMARCH` resolve as under `specialized_only` on every
  path: the first two measure the specialized variants, and the SDF
  raymarch renderer builds its programs on its own executor.
- D8.6 `Draw_list_scene` holds a `Shader_variant_resolution` in each
  color, shadow and PVS resolution in place of the stages pointer. Every
  site that drops resolutions (`get_resolutions()` on an identity change,
  `set_color_environment()`, destruction) releases them.
- D8.7 A frame in which no entry is created allocates nothing in D8 -
  D10: `get()` is the lookup it is today, the change span (D9.3) and the
  queue (D10.5) reuse member storage, and pipeline uses (D12) and watches
  (D14) are recorded at creation events.

## D9 The frame boundary step (R9)

- D9.1 `Shader_variant_cache::frame_boundary(frame_index)` runs on
  the main thread in `Editor::kick_frame()`, beside
  `Shader_monitor::update_once_per_frame()`: the previous render phase is
  joined and the previews of this frame are recorded, so no thread reads
  a resolution. It is the hand-over point of the builds' completions,
  which arrive on worker threads. With nothing completed and nothing to
  start it takes the cache mutex once and returns; it recomputes no
  state.
- D9.2 The step, in order: applies a pending path change (D15) and the
  watches' stale marks (D14); publishes up to `switch_limit` `built`
  entries, lowest need rank first (D10.3); tells the listeners; chooses
  the start list (D10.4) and starts builds (D11).
- D9.3 A listener is an `IShader_variant_listener`, registered for its
  lifetime; `on_variants_changed(changes)` receives one
  `Shader_variant_change` (`variant`, `stages`, stand-in or not) per
  entry whose draw shader changed, in a span of a scratch vector the
  cache keeps. `Draw_list_scene` is a listener: it walks its resolutions
  and replaces `stages` where `variant` matches, which re-resolves that
  key alone and derives nothing.
- D9.4 The per-frame callers of `get()` see the published state at their
  next call.
- D9.5 `switch_limit` (default from M3) bounds the keys switched in one
  frame. A switch binds pipelines the build made (D12), so the step and
  the frame after it compile nothing.

## D10 Need and the queue order (R8)

- D10.1 Draw stamps. `get()` stamps the entry with the frame index.
  A draw-list draw whose resolution is a stand-in calls
  `note_drawn(variant, frame_index)`, a store into the entry; a
  resolution that is not a stand-in costs the test of its flag and
  nothing else. Only the render phase writes that field and only the
  frame boundary step reads it, after the join, so it needs no lock.
- D10.2 Need of an entry, evaluated in the frame boundary step:
  `visible` when a stamp is within the last 8 frames; else `scene` when
  its holder count is above 0 (a draw list of a loaded scene caches it);
  else the class the need walk tagged it with (`scene` or `library`)
  while the tag is current (D16.4); else `none`.
- D10.3 `Shader_variant_queue` holds the `queued` entries. Its order is
  need rank (`visible`, `scene`, `library`), then the order of queueing.
  An entry of need `none` leaves the queue and returns to `unbuilt`; its
  next resolution or draw stamp queues it again.
- D10.4 The start list is the first `2 * concurrency - building` entries
  of that order, chosen anew at every frame boundary. A worker that
  completes a build takes the head of the start list, so a build slot
  does not wait for a frame boundary; an entry leaves the start list only
  by being started or by the next boundary's choice.
- D10.5 The queue's containers are members that keep their capacity; the
  choice sorts in place.

## D11 The build task (R6, R7)

- D11.1 The cache is given the background executor and a concurrency by
  its owner (`set_build_executor()`); without one it queues nothing and
  every entry stays on its stand-in (the state of `generic_only`).
- D11.2 A build of an entry, on a background worker, outside the cache
  mutex:
  1. reads the entry's source generation;
  2. builds the prototype (`Program_interface::make_prototype()`,
     `compile_shaders()`, `link_program()`: SPIR-V through `Spirv_cache`,
     then the shader object) and the `Reloadable_shader_stages`;
  3. creates the pipelines of D12.3;
  4. under the mutex: when the entry's generation is still the one read,
     stores the result and sets `built`; else discards it and sets
     `queued` (R14). A failure sets `failed` (D13).
- D11.3 At most `concurrency` builds run. The frame boundary step spawns
  a task (`erhe::task::spawn()` on the background executor) per free slot
  while the start list is not empty; a task loops over the start list
  (D10.4) and ends when it is empty. The tasks go through a
  `Background_task_counter`-style count the owner reads (D20.2).
- D11.4 Pacing (R18). The workers run at the background executor's
  lowered priority, and `concurrency` and `switch_limit` are the static
  limits. M3 (D21.5) removed the rule that started no build on a frame
  over its budget, and its frame measure: every build count met R18
  without it.

## D12 Pipelines of a build (R6, R9, R12)

- D12.1 `erhe::graphics::Device` keeps a list of
  `IRender_pipeline_observer`. `Base_render_pipeline::create_variant()`
  calls `on_render_pipeline_created(base, create_info)` after it stores a
  new variant, and `~Base_render_pipeline()` calls
  `on_base_render_pipeline_destroyed(base)`. Both are creation-time
  paths; a draw that finds its variant calls nothing.
- D12.2 The cache is an observer. For a created pipeline whose
  `shader_stages` belong to one of its entries (found in a map from
  stages to entry) it records a pipeline use on that entry's generic
  entry: the `Base_render_pipeline`, the create info without the stages,
  and the blending class of the entry's key. Uses are unique by the hash
  of those. A destroyed `Base_render_pipeline` removes its uses; the
  removal waits for a build that is creating a pipeline on it.
- D12.3 A build creates, for each use of its generic entry whose blending
  class is its key's,
  `Base_render_pipeline::create_pipeline_like(create_info, stages)`:
  the variant `get_pipeline_for()` finds for those arguments with the
  specialized stages, created through the same `create_variant()` and so
  through the backend's persistent cache (R12). The first draw after the
  switch finds that object.
- D12.4 A use recorded after an entry was built is covered for that entry
  at its first draw in that state, by `get_pipeline_for()`, as under
  `specialized_only`; entries built later include it.
- D12.5 Generic shaders' own pipelines are created at their first draw,
  or during init when M4 says so (D16.3).
- D12.6 The draws of a frame create their missing pipelines in one batch
  (steps 20b, 20d): after the frame's culling classification each
  rendergraph node that draws (the viewports' composition passes, the
  shadow nodes) hands over what its draws bind, through the selection and
  argument functions its draws use, and one parallel batch on the
  foreground executor creates the missing ones before any node executes
  (`doc/erhe/draw_list_renderer.md` "One pipeline batch per frame"). A
  draw that still misses one (a pass no node handed over) creates the
  pipelines it misses together (step 20b). A frame that changes nothing
  hands over nothing: the requests walk the lists only when the selection,
  the published lists or the resolutions changed. The need walk creates
  none: at the init walk and at a scene walk no draw has named its base
  pipeline, render pass format, multiview count or debug mode yet, and the
  walk would restate them (the guessed warmup of step 14b made 18 unused
  pipelines).

## D13 Failure (R11, R27)

- D13.1 A generic entry whose build fails is kept, marked failed: its
  resolutions return null stages, the callers draw the error shader as
  they do today, and one error line names the generic key. Its
  specialized entries are queued as usual and replace it at their
  publish.
- D13.2 A specialized entry whose build fails becomes `failed`, keeps its
  stand-in, and logs one warning with `Shader_key::describe()`. Only a
  stale mark (D14) queues it again. An entry without a stand-in (D8.4)
  draws the error shader; its resolutions return the entry with null
  stages, so a holder holds it, and the frame boundary that applies its
  stale mark sends a `dropped` change, after which the holder resolves it
  again and builds the fixed source (step 15a).
- D13.3 The cache builds every entry, generic and specialized, under an
  `erhe::graphics::Shader_error_capture`, so the editor's shader error
  callback (which ends the editor) does not run for them; the captured
  compile log goes into the D13.1 / D13.2 line. Programs outside the cache
  keep the callback (user ruling 2026-12-26: R11 and R27 require the
  editor to keep running).

## D14 Hot reload (R14)

- D14.1 Generic entries register with `Shader_monitor` as entries do
  today: a saved edit reloads them in `update_once_per_frame()`, in
  place.
- D14.2 `Shader_monitor::add_watch(dependency_paths, callback)` registers
  a change watch: `update_once_per_frame()` calls the callback once when
  one of the files changed, and rebuilds nothing for it. The cache
  registers one watch per distinct dependency path set of its
  specialized entries. The callback raises the source generation of the
  entries of that set and marks them stale.
- D14.3 The next frame boundary step, which `kick_frame()` runs after the
  monitor's update, turns every stale `built` or `published` entry back
  to its stand-in (listeners told, D9.3), sets it `queued`, and keeps
  `failed` entries of the set `queued` too. A build in flight ends by
  D11.2 step 4.
- D14.4 A rebuilt entry gets a new `Reloadable_shader_stages`. The
  replaced object is invalidated and moved to a retired list that the
  cache frees in its destructor: its address is part of the key of the
  `Render_pipeline` variants made from it, so the address stays unused.

## D15 Path setting (R15)

- D15.1 `Shader_variant_cache::set_path(path)` stores a pending path; the
  next frame boundary step applies it:
  - to `generic_only`: empties the queue (`queued` to `unbuilt`), lets
    running builds end into `built`, and turns every `published` entry
    back to its stand-in. The specialized objects are kept.
  - to `generic_then_specialized`: publishes every `built` and every
    kept current entry (subject to `switch_limit` per frame) and queues
    the `unbuilt` entries that have need.
  - to `specialized_only`: empties the queue, waits for the running
    builds, publishes every `built` entry, and tells the listeners to
    drop the resolutions of the remaining stand-ins; their next
    resolution builds synchronously, which builds the keys in use.
- D15.2 The editor setting is `shader_variant_path` of the graphics
  settings (`Graphics_settings`), default `specialized_only` on every
  backend: M3 (D21.5) measured `generic_then_specialized` slower to start
  on Vulkan, and Metal 4 keeps `specialized_only` until it is measured. The settings UI and MCP `set_graphics_settings` (which returns
  the settings in effect) write it by calling
  `Shader_variant_service::set_path()` at the edit.
- D15.3 `threading.shader_variant_build_count` (default 0: one per
  background worker, the M3 default; at most the background executor's
  width) and `threading.shader_variant_switch_limit` (default 64, the M3
  default; 0 or less is no limit) are read at startup.

## D16 Startup (R1, R13, R23)

- D16.1 `prewarm_all()` becomes the need walk under the generic paths: it
  walks what it walks today and calls `request()` in place of `get()`,
  in two passes. The collect pass gathers the distinct generic keys
  (`Shader_variant_collect_mode::generic_keys`, D16.6; and, under D16.5,
  the cached specialized keys) into a list; the build pass
  builds them with `erhe::task::for_each_index()` on the foreground
  executor; then the requests run and find every generic shader built.
  Under `specialized_only` it is today's prewarm.
- D16.2 The walk tags entries of the scene roots `scene` and entries of
  the content library materials and the previews `library`. On
  `specialized_only` the latter, which the first frame does not draw, are
  collected after the init walk and built in the background instead
  (step 20d, `doc/editor/prewarm.md` "Library walk").
- D16.3 When M4 adopts init-time pipelines, the build pass also creates
  each generic shader's pipelines for the walk's warmup targets through
  `get_pipeline_for()` with the target's `Render_pass_format`, in the
  same parallel loop.
- D16.4 The init walk runs before the first frame. A scene opened after
  init gets a scene walk before its first draw (`prewarm_scene()`,
  `doc/editor/prewarm.md` "Scene walk"): the collect pass over the scene's
  enabled passes and filtered meshes with
  `Shader_variant_collect_mode::specialized_keys`, and the parallel build;
  no resolve pass and no pipeline warmup (step 14b). The tags stay current
  until `reset_walk_needs()`, which the service calls where the walk's
  inputs change: a graphics preset edit that enters
  `Color_pass_environment`, and a closed scene (`Editor::on_close_scene()`).
  Keys needed after that are queued by their draws (R10).
- D16.5 Warm start (R13). `Shader_variant_cache::is_cached(key,
  vertex_format)` is true when `Spirv_cache` holds both stages of the
  specialized variant and the device loaded a persistent pipeline cache
  at init (`Device::has_persistent_pipeline_data()`). Under the strategy
  `cached_first` the build pass builds the cached keys' specialized
  variants and publishes them before the first frame; a key that is not
  cached starts on its generic shader. Under `generic_first` every key
  starts on its generic shader. The strategy is the developer setting
  `shader_variants.warm_start`, whose default per backend M2 sets
  (D21.4).

- D16.6 Collect modes (`Shader_variant_collect_mode`, given to
  `begin_collect()`), on `generic_then_specialized`: `generic_keys`
  records each generic key once as a `generic` request (the init walk);
  `specialized_keys` records every key as a `specialized` request (the
  scene walk), which `build_request()` builds as `specialized_only` does:
  the entry has no generic shader, is published at the build and is never
  queued (D8.4). In both modes a key under a generic shader that is
  already built is not recorded: it resolves on that shader. A scene's
  batch is short while each generic stand-in costs its own pipelines at
  the first draw (Bistro: 5 generic shaders added about 1.4 s of pipeline
  builds), so the scene walk's keys get no stand-in, failure included
  (R11). On `generic_only` every key is a `generic` request. The init walk
  converts no key: requesting a generic key that covers one specialized
  key specialized (step 14a) gained nothing measurable and was removed in
  step 15a.

## D17 Persistent caches (R12, R28)

- D17.1 Vulkan: every pipeline of D12 and D16 is created against the
  device's one `VkPipelineCache`, whose file gathers every run. No
  change.
- D17.2 Metal 4: the archive is a set of generation files,
  `metal4_<gpu>_<os>.<generation>.mtl4archive`, each with its manifest.
  Device creation opens every valid generation and passes them all as
  `lookupArchives`. At destruction the device writes the run's capture
  as the next generation when the run compiled a pipeline that no
  archive held, and writes nothing otherwise. Above 8 generations the
  oldest is removed after a successful write.
- D17.3 A run therefore removes no earlier run's pipelines except by the
  cap of D17.2, whatever its path and however it ends.
- D17.4 The step that builds D17.2 first confirms on the device that a
  pipeline is served from any of several lookup archives and measures
  the device creation time against the generation count. When either
  fails, the archive stays one file and is written only by a run whose
  path is not `generic_only` and whose queue drained; every other run
  leaves the file as it found it.

## D18 Shutdown (R7)

`Shader_variant_cache::stop_builds()` empties the queue and the start
list and waits for the running tasks. `Editor` calls it with the other
owners of pending background work, before it waits for the executors.

## D19 Observation (R16, R17)

- D19.1 `get_counts()` returns `queued`, `building`, `built`,
  `published`, `failed`, the generic shader count and the count of
  entries drawing a stand-in.
- D19.2 `for_each_variant()` reports per entry: the key hash, the generic
  key hash, the state, the path its draws use, the need and the build
  time; and per generic entry its pipeline uses (D12.2). MCP `get_shader_variants` returns the counts, the entries
  (filtered by state, limited by `limit`) with `describe` text on
  request, and `axes`: every axis with its class and value count (D2).
- D19.3 The cache logs, on `log_startup`:
  `Shader_variant_cache miss: compiling new generic variant (...)` or
  `... new specialized variant (...)` at every build, and
  `Shader variants: queue drained, <n> built, <f> failed, <t> ms since
  the queue was last empty` at the frame boundary where the queue and
  the `building` and `built` counts reach 0 after being non-zero.
- D19.4 The Shader Variants window gains the columns Path and State and
  the counts line.
- D19.5 `get_async_status` carries the owner `shader_variants` (D20.2);
  its `background_idle` is the drain automated runs wait for.

## D20 Editor wiring

- D20.1 `Shader_variant_service` (constructed by `Editor` after the
  `Shader_variant_cache`, published in `App_context`) gives the cache the
  background executor, the concurrency and the switch limit, applies the
  path setting, calls `frame_boundary()` from `kick_frame()` and
  `stop_builds()` at shutdown, and calls `reset_walk_needs()` (D16.4).
- D20.2 It owns a `Background_work_owner` named `shader_variants` whose
  counts are `queued`, `building` and `built` of D19.1.
- D20.3 No frame measure: M3 removed the pace rule of D11.4 (D21.5).
- D20.4 The example programs construct a `Shader_variant_cache` and give
  it no executor and no path: they stay `specialized_only` (S5).

## D21 Measurements and the decisions they make

- D21.1 Harness. `scripts/shader_start_bench.py` runs the editor from a
  scratch working directory (its own `config/`, `logs/`, `spirv_cache/`
  and `pipeline_cache/`), wall clock, with `ERHE_AUTOMATED_TEST=1` and
  the default layout, per backend tree given with `--editor`:
  - cases: `cold` or `warm` (R21 terms; `cold` removes the two cache
    directories and sets the driver cache switch, `warm` follows a run it
    waited to drain), path of R15, scene (`default`, or `--scene <file>`
    for Bistro);
  - start time: `end_s` of tick 12 of `get_frame_ticks`;
  - drain time: the first `get_async_status` reply with
    `background_idle`, as process time;
  - breakdown (R22): the line of D21.2;
  - frame times (R18, R19): `get_frame_ticks` gains the columns
    `main_ms` and `render_ms` (the frame's M1 + M2 + M3 and R terms of
    "Phase timing"); the script reports the median and the largest of
    each over the windows R18 names and, with `--edit`, over the frames
    after a material edit, a preset change and a shader file touch it
    performs over MCP;
  - GPU frame time (R19, M1): MCP `get_gpu_timers`, median over 300
    frames at rest;
  - output: one JSON per run under `logs/shader_start_bench/` and one
    table line naming machine, driver and driver cache switch.
- D21.2 `erhe::graphics::Device::get_build_statistics()` returns, summed
  over all threads since device creation: SPIR-V compiles and their
  time, SPIR-V cache hits and their time, shader objects created and
  their time, render pipelines created and their time. The editor logs
  them at frame 12 with the wall time of `prewarm_all()`:
  `Startup builds: ...`. The Metal 4 startup summary line stays.
- D21.3 M1, in two parts.
  - Source check and counts, before any conversion:
    `get_shader_variants` of a `specialized_only` run of each scene gives
    the keys in use; the bench script computes, for each candidate axis
    and for each conversion group of the implementation plan, the number
    of generic keys that remain when the group is run-time. Each candidate is read against
    the interface rule of R2 in the sources. The result is the
    classification table recorded in the requirements, and the order of
    the conversion groups (largest reduction first).
  - Per converted group: cold start time and generic shader count of
    both scenes, GPU frame time of `generic_only` against
    `specialized_only`, and the largest per-channel difference of the
    D22.2 images.

  | Outcome for a group | The design does |
  |---|---|
  | start time falls, R19 and R4 hold | the group stays run-time |
  | R19 fails | the costliest axes of the group return to `compile_time` (D2.3) until it holds |
  | R4 fails | the difference is traced to its expression and fixed; a difference that is inherent (a different but valid filter footprint) goes to the user with the measured numbers (R4) |
  | start time does not fall and no key edit of R10 changes the axis | the group is left unconverted |
  | one generic shader's own build exceeds the specialized builds it replaces | the axis that splits it best becomes `compile_time` |

- D21.4 M2. Warm start time of `generic_first` and `cached_first` per
  backend, both scenes, and the time `is_cached()` takes over the walk's
  keys. The faster strategy becomes the backend's default of
  `shader_variants.warm_start`; within 5 % of each other the default is
  `generic_first`, which builds less before the first frame.
- D21.5 M3. A sweep of `shader_variant_build_count` (1 to the background
  width) and `shader_variant_switch_limit` (1, 2, 4, 8, 16, 64) on the
  cold start and the `--edit` cases of both scenes, with the pace rule
  of D11.4 off and on. The defaults are the largest values that meet R18
  with the rule off. When no count of at least 2 meets R18 with the rule
  off and one does with it on, the rule stays and the default is that
  count; otherwise the rule and `pace` are removed.

  Result (implementation step 19, requirements "Concurrency and default
  path"): with the rule off every build count of 1 to 4 and every switch
  limit of 1 to 64 meets R18 on the cold start (the longest tick from the
  start to the drain 2.2 - 3.1 ms against a 1.4 ms rest median), so the
  rule, `Shader_variant_pace`, `Shader_variant_pace_rule` and
  `set_pace_rule()` are removed and the measure of D20.3 is not built.
  The defaults are the largest values swept: a build count of one per
  background worker and a switch limit of 64; a switch limit of 1 starts
  0.3 s later (its first-draw frame takes 0.4 s) and no other value
  changes the start or the drain beyond the spread. The `--edit` frames
  do not depend on either value. The drain stops falling above two
  builds: the two `shader_session_programs` statistics jobs
  (`shader_analytics.max_jobs`) hold two of the four background workers;
  eight background workers drain in 3.0 s against 5.2 s but start the
  default scene 0.05 s later on both paths, so the executor keeps four.
  `generic_then_specialized` starts later than `specialized_only`
  measured interleaved (cold: default 1.78 against 1.67 s, Bistro 3.62
  against 3.44 s; warm equal) and its edit frames are longer (a material edit 329
  against 48 ms), so the default path stays `specialized_only` on Vulkan
  (D15.2).
- D21.6 M4. Each technique of D23 is measured with the bench script,
  cold and warm, both scenes, on the path `generic_then_specialized`,
  against the commit before it. One that lowers the start time by more
  than the run-to-run spread of five runs, with D22.2 and R18 passing,
  is adopted behind its flag; another is reverted and its numbers are
  recorded in the requirements.
- D21.7 Every result is recorded in the requirements document's
  "Measured" section, which the first measurement step adds: the R22
  breakdown per backend, the step 3 baseline (R30), the M1 table, M2, M3, M4 and
  the final R21 table.

## D22 Tests

- D22.1 `erhe_scene_renderer_tests` (no device): `Shader_axis.*` -
  generated tables match the lists, `make_generic_key()` keeps every
  compile-time axis and clears every run-time one for keys drawn from
  each list, pack and unpack round trip; `Shader_variant_queue.*` - the
  order of D10.3, leaving and re-queueing, the start list.
- D22.2 `scripts/shader_variant_verify.py`, one editor per group:
  - `--only-images` (R20): builds the test scenes over MCP, renders each
    with `generic_only` and with `specialized_only` through
    `render_scene_image` (8-bit) and compares under R4; reads `axes` of
    `get_shader_variants` and the keys each render drew, and fails for a
    run-time axis value no scene drew (of a count axis: 0, 1 and more
    than 1) and for a `Shader_debug` mode not rendered. It reports the
    largest difference per scene.
  - `--only-switch` (R9, R15, R17): cold caches, waits for the drain
    through `get_async_status`, checks every entry `published`, then
    sets each path over MCP and checks the counts and one image per
    path.
  - `--only-edit` (R29): edits a material so that its key changes and
    checks the log between the edit and the next frame for no
    `new specialized variant` line, then the entry `published` after the
    drain.
  - `--only-reload` (R14): touches `standard.frag`, checks the generic
    shaders reloaded and the specialized entries queued, then the drain.
  - `--only-failure` (R11, R27): a scratch copy of the shaders with an
    error under one specialized axis value, then under `ERHE_GENERIC`.
- D22.3 `erhe_scene_renderer_gpu_tests`: `Shader_variant_paths.*` - a
  cache with an executor resolves a key to its stand-in, builds, and
  after `frame_boundary()` to the specialized variant with its pipeline
  present for the recorded use; a stale mark discards a build in flight;
  `Clip_position_identity.*` - each vertex format and each run-time
  primitive axis value drawn depth-only with both paths into two depth
  targets whose bits are equal.
- D22.4 `mcp_server_tests`: `get_shader_variants`, the
  `shader_variant_path` field of `set_graphics_settings`, the
  `shader_variants` owner of `get_async_status`.

## D23 Pipeline bringup techniques (R24, M4)

Each is measured by D21.6 and is independent of the others unless it
says so. D23.2 - D23.4 and D23.6 are each behind a `Device_info` flag set
at device init from the extension or feature the technique needs.

- D23.1 Init-time pipelines of the generic shaders (D16.3), flag-free:
  an editor decision recorded as the default of
  `shader_variants.init_pipelines`.
- D23.2 Extended dynamic state (`use_extended_dynamic_state`): cull mode,
  front face, depth test, write and compare, stencil and (level 3) blend
  state leave the pipeline key of `Render_pipeline` on Vulkan and are set
  by the encoder at bind. Fewer uses per generic entry (D12.2) is the
  effect to measure.
- D23.3 Graphics pipeline libraries (`use_graphics_pipeline_library`),
  measured and reverted (step 20e; requirements "Graphics pipeline
  libraries (implementation step 20e)"). As measured: a pipeline made for
  a draw was probed in the pipeline caches with
  `FAIL_ON_PIPELINE_COMPILE_REQUIRED` (taken optimized on a hit), else
  linked from four shared per-stage libraries without link-time
  optimization, and its monolithic optimized pipeline built on one
  background thread and was installed at the next `acquire_frame_slot()`;
  the builds of D12.3 stayed optimized. On NVIDIA the fragment shader
  library costs what the whole optimized pipeline costs and the link costs
  nothing, so neither the first-draw batch nor an edit frame got shorter.
- D23.4 Shader objects (`use_shader_object`): the generic shaders bind
  as `VkShaderEXT` with full dynamic state and have no pipeline; depends
  on D23.2's encoder state path.
- D23.5 Fewer render pass formats: a survey, by the pipeline uses of a
  default-scene session (D19.2 lists them per generic entry), of the
  formats and sample counts the standard shader is drawn with, and the
  removal of those that differ without need.
- D23.6 Metal 4: asynchronous pipeline creation on the compiler for the
  builds of D12.3 and D16.3, and function descriptors shared by the
  pipelines of one stage.
