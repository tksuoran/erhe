# Running and driving the editor as an agent

Stability: stable

How an agent session launches the editor, drives it over the in-editor MCP
server, captures screenshots, and hands off to the user. Skill:
**`erhe-headless-verify`** is the condensed run-book for the standard loop
(build -> launch headless -> drive tools -> screenshot -> clean up). Tool reference: `doc/agents/mcp_server_usage.md`;
UI driving: `doc/agents/mcp_ui_driving.md`; MCP tool design rules:
`doc/agents/mcp_api_guidelines.md`.

## Launching

Automated runs are headless and launched through `scripts/editor_build.py`,
which does everything below and prints the editor's pid, MCP port and log
once it serves calls:

```bash
python3 scripts/editor_build.py                   # --editor <path>; editor arguments after --
```

A Python script calls `editor_build.launch_editor()`. Launching by hand:

- Run the editor with the repo root as working directory: `config/`, `res/`
  and `logs/` are those of the first directory from the working directory
  upward that has `res/fonts/` and `config/editor/`
  (`doc/erhe/file.md` "Program directories"; the log's first line names it).
  `ERHE_USER_DIRECTORY` names another directory for everything it writes.
- Pass `--headless`, and set the variables of
  `editor_build.check_environment()` in the editor's environment (below).
- Kill any editor left over from a previous run before launching (a stale
  editor keeps the MCP port and silently answers every call from an old
  binary) - but only editors you started: the user may be running their own
  editor on 3743. Your editor then falls back to the next free port; read the
  bound port from `logs/log.txt` (`MCP server: listening on 127.0.0.1:<port>`)
  and set `ERHE_MCP_PORT` for the client scripts.
- Windows: the editor is a console-subsystem binary; launch it with a hidden
  console:
  `powershell Start-Process -FilePath <build>\bin\editor.exe -ArgumentList "--headless" -WorkingDirectory <repo> -WindowStyle Hidden`.
- Poll readiness, never blind-sleep: `GET /health` answers 200 once the main
  loop serves requests, or grep `logs/log.txt` for
  `Main loop: completed frame 12`.
- Scene node ids reshuffle on every launch - re-query with `get_scene_nodes`
  before every `select_items`; never reuse an id from a previous run.

### Headless runs

`editor --headless` runs without a window and without a display: the same
executable, with the full render pipeline, the MCP server and
`capture_screenshot`, rendering to an emulated swapchain
(`Window_mode::headless`, `doc/erhe/vulkan_backend.md`). Automated runs use
it, so they neither disturb the user's desktop nor depend on it. In a
headless run:

- the backbuffer has the size `config/editor/window.json` states, at scale 1;
- OpenXR is off whatever the settings say, and no configuration file is
  written;
- the system clipboard is not used (ImGui's own one is) and no native file
  dialog opens;
- presentation and frame pacing to a display do not exist;
- SIGTERM and SIGINT end the editor as closing its window does, with or without
  the MCP server. One that arrives during the startup takes effect when the
  startup is done, before the first frame.

Vulkan and Metal have the mode; OpenGL has no context without a window and
refuses it. The verify scripts (`scripts/editor_build.py`) and the
`mcp_server_tests` fixtures pass `--headless`; `ERHE_VERIFY_WINDOWED=1`
gives the scripts' editors a window.

A windowed run needs a present-capable GPU queue on the window surface: with
the display powered off, asleep or disconnected `choose_physical_device()`
finds no usable GPU and the editor aborts at startup, which the log says.
RenderDoc captures and frame pacing checks need a window and a live display.

## AI-driven editor runs (`ERHE_AI_DRIVER=1`)

With `ERHE_AI_DRIVER=1` the editor routes error artifacts to files the agent
can read instead of the clipboard (which assumed a human pastes the message
into an AI chat):

- Device / validation errors: full message + callstack appended to
  `logs/device_error.txt` (truncated at each run's first error).
- Shader compile/link errors: `logs/shader_error.txt` (error, source,
  callstack).
- No configuration file is written: `main()` sets
  `erhe::codegen::Config_persistence::read_only`, so `save_config()` (editor
  settings autosave, window visibility `windows.json`, the Settings window's
  Save buttons, graphics presets, logging levels) and the ImGui layout `.ini`
  files write nothing. Tracked config files (`config/editor/*.json`) are read
  as usual, so an agent run starts from the committed configuration and
  leaves the `config/` tree exactly as it found it; a test or script does not
  need to restore window visibility or close its scenes before exit.
- The per-user editor state file (`config/editor/user_state.json`: inventory /
  hotbar slots, per scene view scene, camera and visual style selections) is
  neither read nor written, so an agent run starts from that struct's defaults
  and leaves the user's own state alone; the same holds for the item tree row
  open state `state/item_trees.json` (doc/editor/windows.md "Row open state"). The per-user dock layout
  `config/editor/desktop_window_imgui_host_imgui.ini` is read (so a seeded
  layout, such as the creations' large headless viewports, applies) but never
  written; with `ERHE_DEFAULT_LAYOUT=1` it is not read either.
- Without `ERHE_DEFAULT_LAYOUT=1` (below), window visibility
  (`config/editor/desktop_windows.json`) and the dock
  layout come from the working copy, so an extra viewport window may be
  open and the scene's viewport may be a hidden dock tab that renders
  nothing. A script that measures or gates one viewport calls
  `isolate_viewport()` of `scripts/mcp_viewport_isolation.py` first: it
  hides the other viewport windows, focuses the target and returns once
  ImGui reports the target shown (`get_viewports` keeps reporting the
  rectangle of a hidden tab, so its size proves nothing).
- Fatal behavior is unchanged (errors still abort); the log line names the
  file to read.

`ERHE_DETERMINISTIC_CLOCK=1` runs the editor on its deterministic clock
(`doc/editor/editor.md` "Clock"): every frame advances the host clock, ImGui,
animation and the simulation by exactly 1/60 s, independent of the wall
clock. Headless tests and verify scripts run with it (`prepared_asset_verify.Editor`
and the `mcp_server_tests` launcher set it), so time-dependent behavior - an
ImGui double-click window, a tooltip delay, a physics drop - takes the same
number of frames on every run; the startup log says
`ERHE_DETERMINISTIC_CLOCK = 1`, and `advance_time` reports `host_clock`.
Leave it unset for what measures wall time (benchmarks, profiling) and for a
user's interactive session.

`ERHE_DEFAULT_LAYOUT=1` (`is_default_layout()`) runs the editor without
the window state of the user's sessions: the per-user dock layout
`config/editor/desktop_window_imgui_host_imgui.ini`, the open windows of
`config/editor/desktop_windows.json` and the `.ini` files of the hosts in the
scene are neither read nor written. The layout is the default one built from
`config/editor/default_layout.json`, and the windows
`config/editor/desktop_default_windows.json` names as open are open, so
viewport positions and sizes are the same on every machine and after any
windowed session. A new window that scripts expect closed gets an entry in
that file. Settings (`editor_settings.json`, `graphics_presets.json`) are
still the working copy's. `--headless` alone does not set it, since a run may
seed a layout of its own. `prepared_asset_verify.Editor` and the `mcp_server_tests` launcher
set it. A run that seeds its own layout through the `.ini` (the creations'
large headless viewports) leaves it unset. A script waits for the editor by reading a
reported state - an MCP reply, or a log line read again after each
`wait_frames` call - never with a time-based sleep (AGENTS.md "Waiting for
the editor: no time-based sleeps").

### Automated test mode

In automated test mode the editor ignores the user's mouse (hover included),
keyboard and controllers, so a user at the machine cannot change what a
windowed test run does. Injected input (the MCP gesture tools) works as
usual, an injected drag does not capture the user's mouse, and closing the
window or sending SIGTERM still ends the editor. The user sees the mode in
three places: the window title starts with `[AUTOMATED TEST - input
ignored]`, the status bar shows "AUTOMATED TEST MODE: user input is
ignored", and the mouse cursor over the window is the "not allowed" one.
OpenXR controllers are not covered.

- `ERHE_AUTOMATED_TEST=1` starts the editor in the mode.
  `editor_build.check_environment()` and `measurement_environment()`, the
  benchmarks and the `mcp_server_tests` launcher set it. An editor launched
  for the user to test runs without it.
- The MCP tool `set_automated_test_mode` switches it at run time, and
  `get_input_state` reports it as `automated_test_mode`. A script that
  attaches to a running editor through `editor_client()` (`--port`) switches
  it on and gives the previous state back at its end; after a script that was
  killed, `scripts/mcp_call.py set_automated_test_mode` with `enabled` false
  returns the editor to the user.

`ERHE_FORCE_DISABLE_REVERSE_DEPTH=1` (or `0`) overrides
`force_disable_reverse_depth` of `config/editor/erhe_graphics.json` for one
run, so a script launches a forward-Z editor without rewriting the config
file. The override is logged at startup
(`ERHE_FORCE_DISABLE_REVERSE_DEPTH = 1: force_disable_reverse_depth false -> true`),
and the depth convention in effect follows the graphics device creation as
`Reverse depth: on|off`.

## Logs

The editor writes its spdlog output to `logs/` relative to the working
directory: `logs/log.txt` is the main log, `logs/vulkan.txt` and
`logs/openxr.txt` capture backend-specific traces. Redirecting `stdout` of
`editor.exe` is not enough -- the file sink writes via spdlog and a redirected
stdout stays empty even when the app runs fine. Verify init-time and runtime
behavior by grepping `logs/log.txt`. On Android / Quest the same lines flow
through `adb logcat` (tag `erhe`).

The verify scripts give their editors a log of their own,
`logs/verify_log.txt` (`ERHE_LOG_FILE`, set by `scripts/editor_build.py`), so
a script run leaves the log of an editor the user runs alone. A script that
attaches to a running editor with `--port` reads that editor's log when it is
started with `ERHE_LOG_FILE=logs/log.txt`.

## In-editor MCP server

The `editor` executable embeds an MCP server
(`src/editor/mcp/mcp_server.{hpp,cpp}`), started at launch on
`http://127.0.0.1:3743/mcp` (JSON-RPC 2.0 over `POST`; methods `initialize`,
`tools/list`, `tools/call`). A packaged editor (its resource root has
`erhe_package.txt`) starts the server only with the option `--mcp` and logs
"The MCP server is off" without it; with a clone's resources the option
changes nothing. `launch_editor()` passes it to the editor of a package. `ERHE_MCP_PORT` overrides the preferred port for
the editor and for `scripts/mcp_call.py` / `scripts/erhe_mcp.py`. If the port
is taken the server falls back to the next free port within `[3743, 3763)`.
It runs on a background thread and dispatches each call to the main thread
(`process_queued_requests()` once per frame), so it is safe to drive a
running editor. Auth is off unless `~/.agents/erhe_mcp_token` exists (mode
0600); when present, every request needs `Authorization: Bearer <token>`, and a token
file that cannot be used keeps the server off. The server takes requests with a
loopback `Host` and `application/json` only (`doc/agents/mcp_server_usage.md`
"Requests").
The server can be registered as native `mcp__erhe__*` tools ("Registering as
an HTTP MCP server" in `doc/agents/mcp_server_usage.md`); registration only
helps sessions that start while an editor already runs on the registered
port, so scripted flows drive it over plain HTTP:

```bash
py -3 scripts/mcp_call.py --list                  # list tool names (optionally: --list <substring>)
py -3 scripts/mcp_call.py get_scene_lights        # call with no arguments
py -3 scripts/mcp_call.py create_shape b64:eyJzaGFwZSI6ICJib3gifQ==   # args as base64 JSON
```

The default scene's floor is locked (`lock_edit` plus locked viewport
selection and transform), so a check that edits, attaches to or moves an item
of the default scene uses the Cube.

**Drive it with `scripts/mcp_call.py`** -- it handles the JSON-RPC envelope,
the bearer token, and (via the `b64:` argument form or `-` for stdin)
sidesteps PowerShell 5.1's quote mangling of inline JSON.

Use it to set up / inspect / mutate a scene for any debugging need. Tools
fall into:
- **Queries**: `list_scenes`, `get_scene_nodes`, `get_node_details`,
  `get_scene_cameras`, `get_scene_lights`, `get_scene_materials`,
  `get_material_details`, `get_scene_textures`, `get_scene_brushes`,
  `get_brush_geometry_states`, `get_selection`, `get_undo_redo_stack`,
  `get_physics_items`, `get_shadow_fit_debug`, `get_async_status`.
- **Actions**: `create_shape`, `create_node`, `place_brush`,
  `request_brush_geometry`, `select_items`, `transform_selection`,
  `reparent_item`, `create_scope`, `edit_material`,
  `lock_items`/`unlock_items`, `add_tags`/`remove_tags`, `physics_play` / `physics_stop` +
  the `*_physics_*` family, mesh-component editing
  (`set_mesh_component_mode`, `select_mesh_components`,
  `remesh`/`decimate`/`smooth`, ...), `save_scene`,
  `export_gltf`/`import_gltf`, and `capture_screenshot`.
- **ImGui introspection**: `get_imgui_hosts`, `get_imgui_windows`,
  `get_imgui_items`, `get_imgui_item_rect`, plus
  `capture_screenshot.annotate_imgui_items`.
- **Input gestures**: `imgui_click`, `imgui_hover`, `imgui_scroll`,
  `mouse_click`, `mouse_drag`, `mouse_release`, `mouse_wheel`, `key_press`,
  `type_text`, `inject_input_events`, `get_input_state`, `set_active_tool`,
  `get_transform_handles` -- real window input events, so menus, docking,
  property rows, gizmo drags and viewport gestures are driven the way a user
  drives them (`doc/agents/mcp_ui_driving.md`).

**Augment the API when a capability is missing.** If a debugging task needs
an editor action the MCP server does not expose, add a new tool (a
`query_*`/`action_*` handler + the `req->tool_name == "..."` dispatch entry +
its `tools/list` schema in `refresh_tool_list`) rather than working around it
from outside; the MCP surface is first-class debugging infrastructure.

**Scripted startup scene**: the editor starts with one light and nothing
else in the scene. A run started
through `scripts/editor_build.py` gets the default scene instead
(`--commands config/editor/commands_default_scene.json`), unless it names
`--commands`, `--scene` or `--no-scene` itself. Such a file is a startup script
(`scene.add_cameras` / `add_lights` / `add_room` / `add_platonic_solids` / ...
with arg blocks; see `doc/editor/command_script.md` and
`src/editor/config/definitions/*.py` for arg fields). Write one to stand up a
reproducible test scene before the editor finishes init.

## Screenshots

`capture_screenshot` (default `logs/mcp_screenshot.png`) works in both builds.
Headless: `Device::capture_last_frame` reads back the emulated swapchain
synchronously. Windowed: the tool arms a one-shot swapchain capture
(`Device::request_frame_capture`), the MCP server defers the request one frame
while the swapchain render pass records a copy of the composited image, and
the retry returns the pixels. The windowed path needs the surface to grant
`TRANSFER_SRC` image usage (all desktop drivers do) and a supported 4x8-bit
swapchain format; otherwise the tool errors. The macOS Metal build has the
same windowed path, and the OpenGL build arms the same one-shot capture, read
from the default framebuffer's back buffer just before the buffer swap. It
captures the editor's own frame, so occlusion by other windows does not
matter.

For scene content alone, `render_scene_image` renders the scene offscreen
through an explicit camera at an explicit size, independent of the ImGui
layout and without editor overlays (`doc/agents/mcp_server_usage.md` "Image
Tools"); prefer it whenever the check is about what the scene looks like, and
`capture_screenshot` whenever it is about the editor UI.

`capture_screenshot` is the editor-window screenshot path in every build. Never use
`screencapture` or other system capture tools on macOS (they trigger the
endpoint security agent). OS-level window capture on Windows
(`py -3 scripts/capture_window.py`; PrintWindow by default, `--foreground`
raises the window and blits from the screen) remains only for cases the
in-editor capture cannot serve, and **needs the user's permission every
time**: the user may be using the computer for something else, the editor may
not be topmost, and the user may be live-driving the editor. A granted
permission covers only the capture(s) it was asked for.

## ImGui ini file and default layout

`config/editor/desktop_window_imgui_host_imgui.ini` (window layout state) is
gitignored and rewritten on exit by every editor run that is not AI-driven
(an `ERHE_AI_DRIVER=1` run only reads it) -- never add it (or other
erhe_imgui window/ini state files) to the repo, and never delete the user's
copy. When the ini is absent at startup, the default layout is built
procedurally from `config/editor/default_layout.json`, an ordered list of dock
placements (codegen structs; see `src/editor/editor_default_layout.cpp`). To
iterate on the default layout, edit the JSON (no rebuild needed), delete the
ini, and relaunch; a present ini always wins untouched. A run that is not
AI-driven rewrites tracked config files such as
`config/editor/desktop_windows.json`; an AI-driven run leaves them untouched.

## Config files: reset before testing

The tracked files under `config/` (`config/editor/desktop_windows.json`,
`editor_settings.json`, ...) are free for an agent to change or reset: they
are in git, and the user commits the changes they want to keep. Interactive
sessions leave state in them - extra viewport windows, changed settings,
windows shown or hidden - and a headless or AI-driven run reads them, so they
change what the run renders and what `capture_screenshot` shows (an extra
viewport window adds views, render passes and per-frame work, and can poison
screenshot comparisons).

Before any testing - a verify script, a headless run, launching the windowed
editor for the user - put the config files in a known good state, for example
`git checkout -- config/` (the latest commit). A commit includes a config
change only when that change is the point of the commit. The gitignored ImGui
ini is the user's own layout state and stays as it is (above). So are the
untracked scenes under `res/editor/scenes/` (`Default Scene.glb` and its
`.erhe_editor` store): an agent run may open them but never saves over them.

When a test gives unexpected results, look at `git diff config/` first.
Prefer `render_scene_image` for scene checks: it renders through an explicit
camera into its own target, independent of the viewport windows the config
opens.

## Interactive runs need the user

When a bug can only be reproduced by live mouse/keyboard/controller input
that the MCP gesture tools cannot drive, add `log_*` instrumentation on the
suspected path, build the windowed editor, then have the user perform the
gesture while the file sink records to `logs/log.txt`. Prompt the user to get
ready and wait for their go-ahead before launching the windowed editor; after
launch, tell them the exact gesture to perform and the log prefix you will
grep for, then read `logs/log.txt` once they confirm.

## Handing the editor to the user

A hand-off is a sequence in which each step can fail without a visible
sign: the build tree misses a new source file, the MCP port in `logs/log.txt`
belongs to an earlier editor, a tool refuses a call and leaves the scene half
built, the viewport shows another scene's tab. Check every step, and tell the
user the editor is ready only after looking at the result:

- Reset `config/` (above), configure and build the windowed tree
  (`doc/agents/macos.md` on new source files), and confirm no editor is
  running before the launch.
- Read the MCP port from the `MCP server: listening` line that names the pid
  just launched, never from the last such line in the log. The same line
  carries the build time: it is later than the commit the user is to see,
  or the editor is a build from before it (a build started before a
  cherry-pick links the older sources).
- Treat every refused MCP call as a stop: a refused placement places nothing,
  and what is created after it (a surface-snapped layout before its ground)
  is wrong.
- Bring the viewport of the prepared scene to the front
  (`set_window_visibility` with `focus` on the title `get_viewports` reports
  for that scene), then read a `capture_screenshot` of it.
- `frame_scene` looks through a scene's authored camera without moving it,
  and the "Camera" of a scene made by `create_scene` counts as authored
  (`framed: false`); the viewport's view is then whatever that camera
  shows, which can be inside the content. Check the screenshot, and let the
  user fly the viewport camera.

`scripts/level_test_session.py` does this for the level tools test level
(`--editor <build>/bin/Debug/editor`, `--build <tree>` to configure and build
first): it stops at the first failed step with the reason and prints the
editor's pid and port when the level is on screen.

## Once the user starts testing, stop headless testing yourself

For any change with a user-interaction aspect: once you consider the change
complete and the user has started testing it, stop running the headless
verify loop yourself unless the user asks for it. The useful signal is then
the user's verification in a real interactive session; headless runs in
parallel only slow the work down (and re-dirty `logs/` and the ini state).
Headless verification is valuable earlier, while you iterate: drive the
menu- and mouse-driven entry points through the UI-driving tools, the same
path the user's hands would take. The user's verdict still has the final
word, because a headless run exercises only the path you thought to script
(precedent: the #258 headless run docked the MCP-created viewport correctly,
but the menu-driven "Create Scene" viewport was still floating -- the user
found that interactively).
