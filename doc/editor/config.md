# config/

Stability: stable

## Purpose

Editor configuration loading. Each library's config is loaded from a separate JSON file
in the `config/` directory (e.g. `config/<app_name/erhe_graphics.json`, `config/<app_name>/window.json`).

## Files

The editor reads and writes in the roots of `doc/erhe/file.md` "Program directories": in a clone both are the clone.
In a package it writes below the user root, with the relative paths of a clone:

- `config/editor/`: settings, window layout, key bindings, the user's kit shapes. A shipped file is read until the
  user root has one of the same name.
- `res/editor/scenes/` (saved scenes), `res/editor/assets/` (fetched assets, materials made external) and
  `res/editor/graphs/` (group files); `make_user_directories()` (`assets/asset_paths.hpp`) makes them at the start.
- `logs/`, `state/`, `cache/`, `spirv_cache/`, `pipeline_cache/`.

The Asset Browser shows the scenes and assets of both roots in one tree; of two files with one name it shows the user's.
A scene opened from a shipped file is saved below the user root, where its editor asset is from the start
(`doc/editor/prepared_assets.md` "Locations"). Nothing is written into the package: a save, an export or a container that names a
path in it goes to the same path below the user root.

A shipped file and the user's file of the same name are one asset. `assets/asset_paths.hpp` has one function for each side of that:

- `make_asset_path_key()` is the identity: the canonical path, that of a shipped file as if it were below the user root. The asset
  manager, the prefab library, the editor asset registry, group files and every comparison use it, and it is where the file is
  written. `Scene_root::get_source_path()` and the source path of a prefab or composition arc are keys.
- `find_asset_file()` is the file to open at this moment: that of the user, else the shipped one. Only the code that reads a file
  calls it, right at the read.

So when a save gives the user a file, the container record and the prefab stay the same ones, and the next load or prefab reload
reads the user's file. `make_stored_path()` writes the reference of a saved file to another file, as a relative path. Shipped kit shapes are edited in a clone only.

## Key Types

- **Generated config structs** (`config/generated/`) -- Individual configuration structs
  produced by `erhe_codegen` from Python definitions in `config/definitions/`. Each has
  JSON serialization/deserialization support.

- **`Editor_settings_config`** -- Aggregates runtime-editable settings (camera controls,
  grid, headset, hotbar, HUD, etc.) loaded from `editor_settings.json`.

- **`User_state_config`** -- The state the user builds up by using the editor: the
  inventory / hotbar slot contents, the per scene view scene / camera / visual style
  selections and the fold state and order of the property groups
  (`property_groups`). Loaded from `user_state.json`, alongside `editor_settings.json` and with the
  same autosave. A missing `user_state.json` leaves the struct at its defaults.
  The file is gitignored (it is per-user state, like the ImGui ini), and an AI-driven
  run (`ERHE_AI_DRIVER=1`) neither reads nor writes it.

## Public API / Integration Points

- `load_config<Graphics_config>("config/<app_name>/erhe_graphics.json")` -- per-library config loading
- Individual config structs are stored in the `Editor` class and pointers placed in `App_context`
- Individual config structs are passed to subsystem constructors

## Notes

- An AI-driven run (`ERHE_AI_DRIVER=1`) writes no config file at all
  (`erhe::codegen::Config_persistence::read_only`, see
  `doc/agents/editor_runs.md`).
- `editor_settings.json` and `user_state.json` are written by the running editor, and
  settings only materialize into them after the editor has run **with a scene open**. To exercise a stored setting
  headlessly: run once with a scene open, kill the editor, edit the JSON, run again. The
  file is user experiment state -- treat edits to it as destructive.
- A stored value always beats a changed default. Lowering a default in
  `config/definitions/` has no effect on a machine whose JSON already holds the old value;
  bump the struct's `_version` (with the codegen migration) if the new default must win.

## Dependencies

- erhe_codegen (generates the config structs)
- simdjson (JSON parsing)
