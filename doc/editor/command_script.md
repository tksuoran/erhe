# Editor command scripts

Stability: stable

The editor reads `config/editor/commands.json` at startup and invokes a list
of named `erhe::commands::Command` instances once, in order, before the main
loop begins. The same `Command` objects also back the corresponding UI
buttons and menu items, so the script and the UI go through the same code
path.

Two files come with the editor:

- `commands.json`, the startup script, makes a scene with cameras, a viewport
  and one white directional light, which a negative layout radius puts on the
  camera's side. Only the grid is seen (when the settings show it), and what is
  added is lit.
- `commands_default_scene.json` builds the default scene: lights, a floor and
  the platonic solids. "Add Default Scene" at the top of the Operations window
  (`scene.add_default_scene`) runs it on the active scene, which keeps its
  cameras and viewports and, when it has any, its lights: `scene.create`,
  `scene.add_cameras` and then `scene.add_lights` are left out. With no scene
  open it makes an empty one first. Each command of the file is one undo step.
  `--commands config/editor/commands_default_scene.json` starts with it, which
  is what `scripts/editor_build.py` does. With OpenXR
  `openxr_commands_default_scene.json`, a smaller room, takes its place.

## Config file

`config/editor/commands.json` is loaded by `Editor::run_startup_script()`
directly via simdjson. The top-level shape is a single `commands` array
whose elements are either bare strings (no args) or
`{"name": "...", "args": {...}}` objects. Per-command args structs are
codegen-generated; the polymorphic top-level array is hand-rolled
because codegen does not express a string-or-object union.

Two command names are handled directly by `run_startup_script()` rather than
through the command registry, because they are editor-level scene lifecycle
rather than scene-building steps:

- `scene.create` builds the scene that the later commands fill: a
  `Scene_root` with the given `args.name` (default "Default Scene"),
  registered and given its content-library and browser windows, and handed to
  `Scene_builder` so the `scene.add_*` commands can populate it. Put it FIRST
  in the script, before the `add_*` steps. Omitting it (e.g. a load-only
  script) leaves no default scene. The `scene.add_*` commands are guarded: if
  no scene exists yet they are skipped with a warning ("needs a scene; run
  scene.create first").
- `scene.load_scene` loads a saved scene file (`args.path`) instead of
  building one procedurally. It queues the same `Load_scene_file_message`
  path as File > Open Scene; the message is delivered once the main loop
  starts pumping the message bus.

`commands_default_scene.json`:

```json
{
    "commands": [
        {
            "name": "scene.create",
            "args": {
                "name": "Default Scene"
            }
        },
        {
            "name": "scene.add_cameras",
            "args": {
                "camera_exposure": 1,
                "shadow_range": 30,
                "camera_distance": 4,
                "camera_elevation": 1.3
            }
        },
        {
            "name": "scene.add_lights",
            "args": {
                "_version": 2,
                "directional_light_intensity": 4,
                "directional_light_radius": 4.5,
                "directional_light_height": 10,
                "directional_light_shadow_count": 7,
                "directional_light_no_shadow_count": 0,
                "spot_light_intensity": 500,
                "spot_light_radius": 10,
                "spot_light_height": 5,
                "spot_light_shadow_count": 0,
                "spot_light_no_shadow_count": 0,
                "point_light_intensity": 150,
                "point_light_radius": 15,
                "point_light_height": 8,
                "point_light_shadow_count": 0,
                "point_light_no_shadow_count": 0
            }
        },
        {
            "name": "scene.add_room",
            "args": {
                "floor": true,
                "floor_size": 32,
                "floor_height": 1
            }
        },
        {
            "name": "scene.add_platonic_solids",
            "args": {
                "instance_count": 1,
                "instance_gap": 0.5,
                "object_scale": 0.25,
                "detail": 4,
                "mass_scale": 0
            }
        }
    ]
}
```

`scene.add_*` mesh commands all take the same `Make_mesh_args` shape today
(instance_count, instance_gap, object_scale, detail, mass_scale). `detail`
and `mass_scale` only have effect on the FIRST mesh-command invocation --
that call drives the lazy `Scene_builder::ensure_brushes(...)` which builds
the brush set used by every subsequent mesh command. Re-running a mesh
command later with different `detail` / `mass_scale` does NOT rebuild
brushes; the cached set wins. (`instance_count`, `instance_gap`,
`object_scale` are honored per-invocation since they apply at instance
placement, not at brush construction.)

Notes:

- A missing `commands.json`, missing `commands` array, or empty array is
  a valid no-op.
- Each entry's args (if any) belong to that one invocation. Repeating
  the same command twice with different args is fine; each invocation
  uses its own args block.
- An entry that is a bare string is equivalent to the same name with no
  `args` block: the command is invoked with default-constructed args
  (e.g. `Make_mesh_args{}` for the mesh commands).
- An `args` block on a command that does not take args produces a
  `log_startup` warning and is otherwise ignored.
- The `Make_mesh_config::material` field is not in `Make_mesh_args`.
  Script-driven invocations always run with `material = nullptr`, which
  is safe across the five mesh commands (`make_mesh_nodes` ignores
  `config.material`; `add_torus_chain` falls back to the next library
  material when null). The Operations window button path goes through
  `set_make_mesh_config(...)` instead, populating material from the
  current selection.

## Available commands

All names live in the `scene.*` namespace. `Command::try_call()` itself is
zero-argument; per-invocation args are pushed into the command beforehand via
`apply_args(...)` (see "Execution model").

| Name                          | Effect                                                                  | Undoable |
|-------------------------------|-------------------------------------------------------------------------|----------|
| `scene.create`                | Handled directly by `run_startup_script()` (not a registered command): creates and registers the default scene. Must run before the `scene.add_*` steps. | no       |
| `scene.create_new_scene`      | Create > Scene: an empty scene with one camera and its viewport, made when the main loop starts. | no       |
| `scene.add_default_scene`     | Runs `commands_default_scene.json` on the active scene (see above). | yes, one step per command |
| `scene.load_scene`            | Handled directly by `run_startup_script()`: queues loading the scene file at `args.path` (same path as File > Open Scene). | no       |
| `scene.set_property`          | Handled directly by `run_startup_script()`: sets one registered erhe::property property of the item named `args.item` in the default scene (prims, content-library materials) to `args.value`, given in the property's string form (`erhe_property/property_string.hpp`: `true`/`false`, numbers, space-separated vector components, quaternions as `x y z w`, enumeration labels); omitting `value` resets to the default. `args.expression` instead of `value` drives the property by a formula (`doc/erhe/property_system.md` D22, e.g. `"{Driver/translation.y} * 2"`). Needs a scene (`scene.create` first). | yes (Property_set_operation) |
| `scene.add_cameras`           | Builds default camera(s) from its `Add_cameras_args` (camera_distance, camera_elevation, camera_exposure, shadow_range) and -- on desktop builds with `imgui_window_scene_view` enabled -- the default `Viewport_scene_view` + `Viewport_window` bound to "Camera A". | partial (camera node insertion is undoable; the viewport / rendergraph plumbing is not) |
| `scene.add_room`              | Builds a floor brush from its `Add_room_args` and queues an undoable insert of one floor instance (locked from viewport edit). `args.floor: false` makes it a no-op. | yes      |
| `scene.add_lights`            | Adds the directional/spot/point lights described by its `Add_lights_args` (each light type split into shadow-casting and non-shadow-casting counts) and sets the light layer's ambient color. | yes (single undo restores ambient + removes all lights) |
| `scene.add_platonic_solids`   | Adds one instance per platonic-solid brush, packed in a 2D layout.      | yes      |
| `scene.add_johnson_solids`    | Adds one instance per Johnson-solid brush.                              | yes      |
| `scene.add_curved_shapes`     | Adds sphere / two cylinder variants / cone / torus instances; the sphere's texture coordinate 0 is tiled 4 x 2 (the Operations window's Sphere UV Scale; one sphere brush per scale used). | yes      |
| `scene.add_chain`             | Adds a chain of interlocking toruses (alternating-axis pairs).          | yes      |
| `scene.add_toruses`           | Adds a row of separate toruses.                                         | yes      |
| `scene.create_new_camera`     | Adds a single new camera node. (Pre-existing.)                          | yes      |
| `scene.create_new_xform` | Adds a single Xform prim. (Pre-existing.)                               | yes      |
| `scene.create_new_light`      | Adds a single generic light. (Pre-existing.)                            | yes      |
| `scene.create_new_rendertarget`| Adds a rendertarget mesh + viewport bound to the selected camera.      | partial (the queued node insert is undoable; the viewport / imgui-host wiring is not) |

The `scene.add_*` mesh commands also share their `Make_mesh_config` with
the Operations window buttons via `Scene_commands::get_add_*_command()`:
when a button fires, it pushes the window's UI config into the command
before calling `try_call()`. Both code paths produce the same undoable
`Compound_operation`.

## Execution model

1. The `Editor` constructor builds all subsystems (including
   `Scene_builder`, `Scene_commands`, `Operation_stack`) via the parallel
   taskflow, then `fill_app_context()` wires the raw pointers into
   `App_context`.
2. The constructor body calls `run_startup_script()` near the end --
   after every subsystem is wired into `App_context`, but BEFORE the
   init-time command buffer is closed (`m_app_context.current_command_buffer->end()`).
   This ordering matters: several scripted commands record GPU work
   during their `try_call()` (`scene.add_cameras` builds the default
   `Viewport_scene_view` and its `Shadow_render_node`; `scene.add_*`
   meshes invoke `Brush::make_instance`), and they need a valid
   `current_command_buffer` to do so.
3. `run_startup_script()` hands the script to `run_commands_script()`,
   which reads and parses it directly with simdjson ondemand (there is no codegen config struct
   for the polymorphic string-or-object array). For each entry it
   resolves the name and optional `args` object, special-cases
   `scene.create` / `scene.load_scene` (see "Config file"), skips
   scene-requiring commands when no scene exists, and otherwise looks up
   `Commands::find_command(name)`. Unknown names produce a `log_startup`
   warning and are skipped.
4. For commands that take args, the `args` sub-object is deserialized
   into the codegen args struct (`Make_mesh_args` for the five mesh
   commands, `Add_cameras_args`, `Add_lights_args`, `Add_room_args`) and
   pushed into the command via `apply_args(...)` -- per invocation, not
   globally -- before `try_call()`. An `args` block on a command that
   takes none logs a warning and is ignored.
5. Each `try_call()` queues a `Compound_operation` on
   `m_app_context.operation_stack`. The actual scene-graph mutations
   (`Item_insert_remove_operation::execute` and
   `Property_set_operation::execute`) run later when
   `Operation_stack::update()` drains the queue on the first tick. By
   then the per-frame command buffer is open, but the operation
   `execute` paths only touch CPU-side scene state, so they do not need
   one.

The init-cb / first-tick handoff is why the editor does not flash an
empty scene: GPU resources required by the viewport (shadow textures,
bindless uploads done inside `make_instance`) are recorded on the init
cb, and the deferred `set_parent` calls land before any rendering
begins.

## Undo semantics

Every `scene.add_*` command queues exactly one `Compound_operation`. A
single Undo therefore reverses one whole batch (the entire torus chain,
all five Platonic solids, every default light + ambient, etc.). Mesh
commands wrap one `Item_insert_remove_operation` per node;
`scene.add_lights` additionally prepends a `Property_set_operation` of
the scene item's `ambient_light` property
(`src/editor/operations/property_set_operation.{hpp,cpp}`) so the
ambient color change rides on the same compound and is restored on
undo, re-applied on redo.

`Compound_operation::undo` walks the contained operations in reverse,
which is why ambient is queued first (executed first, undone last).

## Adding a new command

Mirror the existing `scene.add_room` end-to-end:

1. Add a new `Command` subclass to `src/editor/scene/scene_commands.hpp`
   (or wherever the natural owner lives). Constructor takes
   `(erhe::commands::Commands&, App_context&)`, passes the stable
   string name to the `Command` base, stores `App_context&`. Add a
   getter on `Scene_commands` if other subsystems need to set state on
   it (mesh commands do this for `Make_mesh_config`).
2. Implement `try_call()` to either mutate directly (only valid for
   non-undoable side effects) or build a `Compound_operation` of one or
   more `Operation` subclasses and queue it via
   `m_context.operation_stack->queue(...)`. Any node insertion belongs
   in `Item_insert_remove_operation` with `Mode::insert`. State-bag
   mutations get a dedicated `Operation` subclass; an authored value of
   an item is a `Property_set_operation`
   (`src/editor/operations/property_set_operation.{hpp,cpp}`) instead.
3. Construct, register, and expose the command in `Scene_commands`:
   member-init, `commands.register_command(&m_my_command);`, and a
   `get_my_command()` accessor if needed.
4. If a UI button should also drive it, replace the button body with
   `m_context.scene_commands->get_my_command().try_call();` (push
   per-button state in via a setter first if applicable).
5. The new name is automatically reachable as a bare string entry in
   `commands.json` -- no further wiring needed for an args-less command.

If the new command takes per-invocation args:

6. Add a codegen def for the args struct under
   `src/editor/config/definitions/<my>_args.py` (or extend an existing
   one if the args are identical to an established struct -- the five
   `scene.add_*` mesh commands all share `Make_mesh_args` for this
   reason). List the new `.py` in the `DEFINITIONS` block of
   `src/editor/CMakeLists.txt` and add the three generated source
   filenames to `_config_sources`.
7. Add `void apply_args(const My_args&);` on the command class that
   copies the deserialized args into whatever runtime state
   `try_call()` consumes.
8. Add a dispatch arm to `Editor::run_startup_script()`: deserialize
   the `args` sub-object into `My_args` via the codegen-generated
   `deserialize(...)` and call `command.apply_args(...)` before
   `command->try_call()`. Keep the bare-string path working by
   default-constructing the args struct when no `args` block is given.

## Limitations

- **`scene.add_cameras` undoes the cameras but not the viewport.** The
  desktop default `Viewport_scene_view` plus `Viewport_window` are
  rendergraph and imgui plumbing tied to "Camera A"; they are not scene
  nodes and do not fit `Item_insert_remove_operation`, so they are
  created as a non-undoable side effect of `scene.add_cameras` after the
  camera-node compound op is queued. Undoing the command removes the
  camera nodes and leaves the viewport, and re-running the command would
  create a second viewport on top of the first. Run it once per session.
- **`Scene_builder::add_cubes` is not undoable**, and its only call site
  is behind an `#if 0` in `operations_window.cpp`. Reviving the button
  means converting the builder to an operation first.
- **`Scene_builder::animate_lights` mutates transforms every frame** and
  is intentionally not undoable: per-frame transform animation does not
  belong on the undo stack.
- **The startup script runs exactly once**, and `commands.json` is
  global rather than per scene. Loading a saved scene does not re-run
  it; the script is an initial-scene authoring tool.

## Future work

- [plans/command_script.md](../plans/command_script.md) - re-running a script
  and holding several named scripts.
