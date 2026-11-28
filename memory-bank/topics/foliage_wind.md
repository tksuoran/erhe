# Foliage wind work

Working notes for `doc/plans/foliage_wind.md`.

## User preferences (2026-11-27)

- Vegetation with wind animation is dynamic content everywhere a bake
  exists: PVS, lightmap, world-space bake. A new bake asks
  `erhe::scene::is_static_shape()`.
- Leaf flutter ranks below the other parts: a flutter problem is deferred
  to the plan's "Later", it does not hold a step.
- Vertex stream data is packed: unorm components with a per-primitive scale
  in the record, bits chosen per value, with the error stated and tested.
- The user looks at each visual step in a windowed build and reports what
  the verify scripts do not see (an edit of a setting, focus changes).

## Traps

- `set_scene_settings` reads a nested config object by its `_version`: the
  top level needs `"_version"` of the current `Scene_settings` and the wind
  object `"_version": 2`, or the newer fields are dropped without an error.
- A validation-layer run flips `vulkan_validation_layers` in
  `config/editor/erhe_graphics.json` and restores the file with
  `git checkout`: an uncommitted edit of that file is lost. Commit a wanted
  change to it before a coder runs.
- A verify script's editor runs in the repository root and truncates
  `logs/log.txt`; a windowed editor the user runs from there loses its log.
  Read the user's running editor over MCP on its own port instead
  (`get_frame_pacing_status`, `get_frame_pacing_frames`).
- `render_scene_image` draws without frustum culling, so a pixel check does
  not prove bounds or culling; read `get_draw_lists` entry bounds.
- The C++ mirrors of `res/shaders/erhe_wind.glsl` in
  `src/erhe/scene/test/test_wind_response.cpp` are written by hand: a
  shader change updates the mirror in the same commit, and a bound's proof
  is checked by derivation, since a test box that is wide hides a bound
  that fails for a thin plant.
- A generator change that adds wind data keeps positions: the pin constants
  of the shape tests are measured on the generator before the edit.
- A coder's wait loop on `pgrep -f <command>` matches its own shell and
  never ends; the pattern needs a bracketed character
  (`doc/agents/orchestration_harness.md` "Parallel coders").
- A verify group that opens or loads a scene leaves that scene's viewport
  in front; the next group's new scene is then a hidden dock tab and draws
  nothing (no shadow face draw counts). A group closes the scene it opened
  and calls `isolate_viewport` before it reads what a view draws.
