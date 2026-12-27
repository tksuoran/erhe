# Editor settings, codegen, and scene serialization reference

Stability: stable

Reference map for three subsystems that are easy to lose track of: the editor
settings model, the `erhe_codegen` struct generator, and scene save / load. It
names files and fields rather than repeating their contents, so check that a
named file or field still exists before relying on it.

---

## 1. Editor settings

All editor settings are one generated struct, `Editor_settings_config`, defined in
`src/editor/config/definitions/editor_settings_config.py`. It is loaded from and
saved to `config/editor/editor_settings.json`.

### Load / save path

- Owner: `Editor_settings_store` (`src/editor/editor_settings_store.{hpp,cpp}`).
  Wrapped by `App_settings` (`src/editor/app_settings.{hpp,cpp}`).
- Load: `erhe::codegen::load_config<Editor_settings_config>(path, &needs_save)` at
  startup; codegen handles version migration. Each file that an older version
  wrote, or that is damaged, is saved at once
  ([codegen.md](../erhe/codegen.md) "Damaged configuration files").
- Save: per-frame `Editor_settings_store::update(allow_save)` runs registered
  "collect" callbacks (each subsystem writes its live state back into the struct),
  serializes, diffs against the last saved string, and writes only on change
  (so mouse-drags do not thrash the file). Subsystems register via
  `register_collect_callback([](Editor_settings_config&){ ... })`.
- Runtime access: `context.editor_settings->...` (an `Editor_settings_config*` on
  `App_context`, `src/editor/app_context.hpp`; assigned in `editor.cpp` after part
  construction - do NOT read it from a part constructor).

### Top-level fields

"Scene" marks a group every scene has of its own: the editor settings hold the
default a new scene starts with (section 4). "Global" is one value for the
editor.

| Field | Config struct | Purpose | Scope |
|-------|---------------|---------|------|
| `camera_controls` | Camera_controls_config | sensitivity, invert X/Y, move/turn speed, damping | Scene |
| `debug_visualizations_style` | Debug_visualizations_style | editor-global colors/widths for debug vis (~50 fields) | Global |
| `render_style_appearance` | Render_style_appearance | default (non-selected) mesh edge/point colors, widths, color sources | Global |
| `selected_render_style_appearance` | Render_style_appearance | same, for selected meshes | Global |
| `selection_outline` | Selection_outline_style | selection highlight outline color/width/frequency | Global |
| `mesh_component_style` | Mesh_component_style | vertex/edge/face component selection colors and sizes | Global |
| `gizmo_scale` | float | transform gizmo handle scale | Global |
| `clear_color` | vec4 | viewport background clear color | Scene |
| `content_edge_lines` | Content_edge_lines_config | wide-line / tent method + bias tuning | Global |
| `scene_views` | vector<Scene_view_settings> | per-viewport settings (already per-view) | (per-view) |
| `developer` | Developer_config | developer mode enable | Global |
| `grid` | Grid_config | grid snap/visible, cell size/div/count, per-level colors/widths, labels | Scene |
| `headset` | Headset_config (erhe_xr) | OpenXR / Quest config (foveation, passthrough, quad layers, perf levels) | Global |
| `hotbar` | Hotbar_config | VR hotbar UI | Global |
| `hud` | Hud_config | VR HUD panel | Global |
| `id_renderer` | Id_renderer_config | ID-buffer picking renderer | Global |
| `inventory` | Inventory_config | VR inventory grid | Global |
| `network` | Network_config | up/downstream address+port, TLS certificate files | Global |
| `physics` | Physics_config | debug draw, the wind on rigid bodies | Scene |
| `scene` | Scene_config | defaults for CREATING new scenes (physics world, instance count/gap, brush sets) | Global |
| `shadow_frustum_fit` | Shadow_frustum_fit_config | shadow frustum fit toggles + quantize step | Scene |
| `sky` | Sky_config | gradient/atmosphere sky, horizon/zenith colors, sun params | Scene |
| `thumbnails` | Thumbnails_config | thumbnail render cache capacity + size | Global |
| `transform_tool` | Transform_tool_config | gizmo show translate/rotate | Global |
| `viewport` | Viewport_config_data | polygon fill, edge lines, corner points, centroids, bbox/sphere toggles | Scene |
| `wind` | Wind_config | wind of the foliage animation (see "Wind") | Scene |
| `graphics_preset_name` | string | active graphics quality preset name | Global |
| `imgui` | Imgui_settings_config | UI font paths + sizes | Global |
| `icons` | Icon_settings_config | UI icon sizes | Global |
| `threading` | Threading_config | async worker thread count; render thread mode (`render_thread`: `inline_main_thread` / `dedicated_thread`); `imgui_overlap`; `frame_pipelining` (`doc/editor/editor.md` "Frame phases and the render thread"); `shader_variant_build_count`, `shader_variant_switch_limit` (`doc/erhe/shader_variants.md` "Editor wiring") | Global |
| `post_processing` | bool | enable post-processing | Scene |
| `shader_variant_path` | Shader_variant_path_setting (enum) | how the standard shader's keys resolve: `specialized_only`, `generic_then_specialized`, `generic_only`, `backend_default` (default: generic first on Vulkan and Metal 4, specialized only on OpenGL and Metal; `doc/erhe/shader_variants.md` "Resolution paths") | Global |
| `geometry_edit_mode` | Geometry_edit_mode (enum) | edit shared geometry vs fork-on-edit | Global |
| `transform_mode` | Mesh_transform_mode (enum) | what the gizmo does in Point, Edge and Face mode | Global |
| `corner_transform_mode` | Mesh_transform_mode (enum) | what it does in Corner mode: `rotate_normals` or `rotate_frames` | Global |
| `quit_after_frames` | int | developer: exit after N frames (0=off) | Global |

Per-scene set (8): `sky`, `clear_color`, `grid`, `physics`, `shadow_frustum_fit`,
`post_processing`, `viewport`, `camera_controls`.

Note: `scene_views` already carries per-view state (per-view debug-vis toggles,
viewport render-style visibility toggles, scene+camera selection). The editor-global
appearance (colors/widths) lives in the `*_appearance` / `*_style` structs above;
new views fall back to struct defaults.

---

## 2. erhe_codegen (C++ struct generator)

`src/erhe/codegen/` - Python generator producing C++ structs with versioned JSON
(simdjson) serialize/deserialize + reflection. Docs: `doc/erhe/codegen.md`.

### Definition API (in a `<name>.py` file)

```python
from erhe_codegen import *

struct("My_config", version=2, short_desc="...", long_desc="...",
    fields=[
        field("name", String, added_in=1, default='""'),
        field("count", Int, added_in=1, default="10", ui_min="0", ui_max="100"),
        field("mode", EnumRef("My_mode"), added_in=2, default="My_mode::a"),
        field("nested", StructRef("Other_config"), added_in=1),
        field("maybe", Optional(StructRef("Other_config")), added_in=2),
        field("dead", Float, added_in=1, removed_in=2, default="1.0f"),
    ])

enum("My_mode", value("a", 0), value("b", 1), underlying_type=UInt)
```

Field knobs: `added_in` (required), `removed_in`, `default` (C++ initializer string),
`default_history=[(changed_in, prev_default), ...]` (reconstruct the default that was
current at an older doc version), `short_desc`/`long_desc`, `visible`, `developer`,
`ui_min`/`ui_max`, `hard_min`/`hard_max`, `path` (UI grouping).

Types: `Bool`, `Int`/`UInt`(+sized), `Float`, `Double`, `String`, `Vec2/3/4`,
`IVec2/3`, `Mat4`, `Vector(T)`, `Array(T,N)`, `Optional(T)`, `Map(K,V)`,
`StructRef("Name")`, `EnumRef("Name")`.

### Generated output (per struct: 3 files; per enum: 2 files)

- `foo.hpp` - plain struct, no simdjson dependency (`static constexpr uint32_t
  current_version`; all fields ever declared are present, deprecated included).
- `foo_serialization.hpp` - `serialize()`, `deserialize()`, `is_default()`,
  `get_fields()`, `get_struct_info()` declarations.
- `foo.cpp` - implementations + static reflection tables.

The hpp/serialization split matters: libraries can use the struct without pulling in
simdjson (which picks different impl namespaces under different arch flags, e.g. Jolt
compatibility).

### Optional and "is_default" (the #239 mechanism)

`Optional(T)` -> `std::optional<T>`. Serializes engaged as the value/object,
disengaged as JSON `null`; deserialize maps `null` -> `std::nullopt`. Works with
`Optional(StructRef(...))` (verified in `emit_cpp.py`
`_serialize_value_code`/`_deserialize_value_code`).

The generator emits `is_default(const T&)`; for an `Optional` field "at default"
means `!has_value()`. So "field unset = use the editor default" needs no new
primitive - a disengaged optional IS the default.

### Versioning / migration

JSON root carries `"_version": N`. `deserialize` reads it first, then version-guards
each field by `added_in`/`removed_in`. Missing fields keep member-initializer
defaults (or the `default_history` value for the doc's version). After load, if the
doc version differs, `erhe::codegen::run_migrations(out, old, new)` runs any callback
registered with `erhe::codegen::register_migration<T>(cb)`.

### Build wiring (two editor codegen units)

`src/editor/CMakeLists.txt` calls `erhe_codegen_generate()` twice:

- Scene unit (~line 473): `DEFINITIONS_DIR src/editor/scene/definitions` ->
  `.../scene/generated`. Holds `scene_file.py` and its data structs.
- Config unit (~line 596): `DEFINITIONS_DIR src/editor/config/definitions` ->
  `.../config/generated`. Holds `editor_settings_config.py` and every config struct
  (sky, grid, physics, ...). Uses
  `EXTRA_DEFINITIONS_DIRS "<dir>:<include-prefix>"` to REFERENCE (parse-only, not
  emit) structs from other libraries (graphics/renderer/scene_renderer/xr).

To reference a struct across units, add its definitions dir to the consumer unit's
`EXTRA_DEFINITIONS_DIRS` with the include prefix under which its generated headers
resolve, and list the new `.py` in `DEFINITIONS` plus its 3 generated files in the
unit's `_sources` list. No `file(GLOB)` - everything is explicit.

Command (also run at configure time by the CMake function):
`py -3 src/erhe/codegen/generate.py <defs_dir> <out_dir> [<extra_dir>:<prefix> ...]`

Gotcha: after changing a definition, the regenerated `.cpp` may not recompile in the
same build pass. Build twice, or the binary is stale.

---

## 3. Scene structure and serialization

- `erhe::scene::Scene` (`src/erhe/scene/erhe_scene/scene.hpp`) is graphics-agnostic
  data: root node, flat node vector, mesh/light layers, cameras, skins, host. No
  settings/metadata slot. Do NOT add editor concepts here.
- The editor wrapper is `Scene_root` (`src/editor/scene/scene_root.hpp`): owns the
  `Scene`, layers, Jolt physics world, raytrace scene, content library, node
  physics/joints. This is the runtime home for per-scene state.
- Scenes are registered in `App_scenes` (`src/editor/app_scenes.hpp`);
  `get_single_scene_root()` / `get_scene_roots()`.
- Active-scene access from a frame consumer:
  `Scene_view::get_scene_root()->get_scene()` (`src/editor/scene/scene_view.hpp`);
  `Viewport_scene_view` and `Headset_view` are the concrete Scene_views.

### Save / load

- Scenes persist as a single erhe-authored glTF file (`<name>.glb`); the full
  process reference is `doc/editor/scene_serialization.md`.
- The scene codegen unit is `src/editor/scene/definitions/`.
- `Scene_settings` is stored on `Scene_root` and serialized inside the
  `ERHE_scene` glTF extension on the scene object, together with
  `ambient_light` and `enable_physics`
  (`doc/gltf_extensions/ERHE_scene.md`). That extension is where a new
  scene-level field goes.

---

## 4. Scene settings and their defaults

`Scene_settings` (`src/editor/scene/definitions/scene_settings.py`), stored on
`Scene_root`, is always complete: what a scene uses is there and nowhere else.
The groups sky, wind, grid, physics, shadow frustum fit, camera controls and
clear color have a counterpart in the editor settings, which is a default only
(user, 2026-12-15). It is copied into a scene

- when the scene is made: a new scene, a foreign file opened as one, a file
  that states no settings (`reset_scene_settings_groups()`,
  `src/editor/scene/scene_settings_defaults.hpp`);
- when the user resets the group: the "Reset to Default" button of the group in
  the scene's Properties, or a null group in MCP `set_scene_settings`
  (`reset_scene_settings_group()`), one undo entry.

An edit of the editor settings (Settings window, the sections marked "(new
scenes)") changes no open scene. A save always writes the settings. Every
consumer reads `Scene_root::get_scene_settings()`; the editor settings serve
where there is no scene: a view without one and the previews
(`Scene_root::snapshot_preview_render_settings()`). The render phase reads
`Scene_root::get_render_settings(frame_index)`, the copy (sky, wind, shadow
frustum fit, clear color; one per frame in flight) that
`Scene_root::snapshot_render_settings` makes in M2 (`doc/editor/editor.md`
"Frame phases and the render thread"), beside the editor-global
`Render_settings` copy of `App_context::render_settings`.

The Physics window edits the physics group of the last used viewport's scene. No
setting makes a scene simulate: it does while it plays (`doc/editor/physics.md`
"Play"). Whether a scene has a physics world is fixed when it is made, from the
editor's `scene.enable_physics` or the scene file's `enable_physics`.
On OpenXR the editor's default has the sky off, so new scenes show the camera
passthrough; a loaded scene shows the sky when its own settings have it on.

### Wind

`Wind_config` (`src/editor/config/definitions/wind_config.py`) is the wind
of the foliage animation: `enabled` (default on), `direction_deg` (degrees
in the xz plane, the heading the wind blows toward: 0 is +X, 90 is +Z),
`speed` (mean wind speed in m/s, default 2, 0 - 30), `turbulence` (0 - 4, a factor on
the turbulent amplitude, default 1), `gust_strength` (0 - 1, default 0.5, the share
by which gusts raise and lower the wind strength; 0 is a steady wind) and
`gust_size` (metres, default 20, 1 - 200, the wavelength of the main gust
wave, so the size of the gust patches; `Wind_config` version 2 adds the two).
An edit of `speed`, `direction_deg`, `turbulence` or `gust_strength` keeps
the gust and leaf patterns in place and changes the motion in proportion to
the edit; an edit of `gust_size` rescales the gust pattern about the world
origin (`doc/erhe/scene_renderer.md` "Gusts"). The wind of a scene
is `Scene_settings::wind` (Properties window of the Scene, MCP
`get_scene_settings` / `set_scene_settings` `settings.wind`).

`Scene_root::update_wind()` derives the time-independent part of the camera
block `Wind_parameters` (`doc/erhe/scene_renderer.md` "Wind") from the
scene's wind: velocity `speed * (cos d, 0, sin d)`, the
turbulence and the gust waves (`set_wind_gusts()`), all zero when disabled, the
speed, turbulence and gust strength clamped to the config's ranges
(`erhe::scene::c_wind_bound_speed`, `c_wind_bound_turbulence`,
`c_wind_bound_gust_strength`). At the same change it sets the scene's
`Wind_bound` and refreshes the render bounds of the swaying meshes, which
follow the configured wind (`doc/erhe/scene_renderer.md` "Wind
response"). It runs where the wind changes:
`App_scenes::register_scene_root()` (a new or loaded scene), an edit in the
scene's Properties and `Scene_settings_operation`. A preview root is never registered and keeps zero
wind. `capture_render_settings()` (M2) copies it into the frame's
`Scene_render_settings::wind_parameters` with the wind time and the gust and
leaf phases that `Scene_root::advance_wind()` advanced to it
(`doc/erhe/scene_renderer.md` "Advection"), which every
pass reads: the forward and depth passes (`Composition_pass::render`), the
shadow passes (`Shadow_render_node`) and the ID passes
(`App_rendering::render_id`, `Scene_id_capture`, the headset pick); the PVS
bake writes none. The wind time is `Time::get_smooth_simulation_time_ns()`,
the simulation time plus the fixed-step accumulator remainder, so it
advances by each frame's simulation advance rather than in whole 1/240 s
steps; paused and manual time freeze it, MCP `advance_time` steps it, and
under `ERHE_DETERMINISTIC_CLOCK` it is an exact multiple of the frame step.
