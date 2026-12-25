---
name: erhe-headless-verify
description: Verify editor behavior end-to-end without a display -- build the editor, launch it with --headless, wait for its embedded MCP server, drive it with scripts/mcp_call.py (scene queries and mutations, geometry graph tools, undo/redo, render_scene_image for scene content, capture_screenshot for the UI), read the PNG to SEE the result, then clean up. Use this whenever a change needs runtime verification and no interactive UI is required or no live display is available -- "does the mesh render", "does save/load round-trip", "does undo restore state", "what does the viewport look like now". This is the standard verification loop for editor changes on every platform; automated runs are always headless unless only a window can show the result.
---

# erhe headless verification (editor --headless + in-editor MCP)

The condensed run-book for the loop used to verify editor changes headlessly.
Full reference: `doc/agents/editor_runs.md`.

`python3` below is `py -3` on Windows.

## Step 1 -- build

Build the platform's editor tree (`doc/agents/windows.md`, `macos.md`,
`linux.md`; `editor` target). There is no separate headless tree: the editor
the user runs takes `--headless`. `scripts/editor_build.py` picks the first
tree of the platform that has an editor; `--editor` or `ERHE_EDITOR` names
another.

## Step 2 -- launch

```bash
python3 scripts/editor_build.py        # {"pid": 12345, "port": 3743, "log": ".../logs/verify_log.txt"}
```

It launches `--headless` from the repository root with the environment of an
automated run (deterministic clock, default window layout, automated test
mode, no config writes) and returns once the editor serves calls, so no wait
follows it. Keep `pid` for cleanup, and pass `port` to every call: it is not
3743 when another editor, possibly the user's, holds that port. Leave editors
you did not launch alone; never stop one by name.

An editor of yours from before a rebuild answers with the old code: stop it
first. `get_server_info` reports `pid` and `build` when in doubt.

A check worth keeping is a Python script: `prepared_asset_verify.Editor` or
`editor_client()` launches, waits and stops (`doc/testing.md` "Verify
scripts").

## Step 3 -- drive it with scripts/mcp_call.py

```bash
python3 scripts/mcp_call.py --port <port> --list                          # discover tools (--list <substring> filters)
python3 scripts/mcp_call.py --port <port> list_scenes
python3 scripts/mcp_call.py --port <port> render_scene_image b64:<base64-of-{"camera":{"eye":[0,2,5],"target":[0,0,0]}}>  # -> logs/render_scene_image.png
python3 scripts/mcp_call.py --port <port> capture_screenshot              # -> logs/mcp_screenshot.png
python3 scripts/mcp_call.py --port <port> get_scene_nodes b64:<base64-of-{"scene_name":"Default Scene"}>
```

- Pass tool arguments as `b64:<base64 of the JSON object>` (or `-` + stdin).
  Do NOT inline JSON with spaces on a PowerShell command line -- PowerShell 5.1
  mangles the quotes. In PowerShell:
  `$b64 = "b64:" + [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($json))`.
- Mutations (create_shape, geometry_graph_*, transform_selection, ...) take
  effect synchronously -- query tools immediately reflect them, and the
  geometry graph tools are undoable (drive `undo` / `redo` as tools, inspect
  with `get_undo_redo_stack`).
- Long evaluations: a mutation that triggers heavy main-thread work makes the
  server reply "Request timed out" (-32000) -- but the queued request STILL
  EXECUTES when the main thread gets to it ("Server busy: request queue full"
  requests are dropped instead). Retry queries freely; NEVER blindly re-issue
  a timed-out mutation (it double-executes and corrupts undo/redo counts) --
  poll a cheap query until the server drains. Reference implementation:
  `call()` / `mutate()` in `scripts/geometry_nodes_smoke_test.py`.
- Geometry nodes regression sweep: `python3 scripts/geometry_nodes_smoke_test.py`
  (exit 0 = pass; it launches its own editor). Clean up `res/editor/graphs/smoke_*.json` after.
- Pick the image tool by what is verified. Scene content (rendering, lighting,
  GI, materials, A/B comparisons): `render_scene_image` renders the scene
  offscreen through an explicit camera (`camera` {eye, target, fov_y_degrees,
  ...} or `camera_node`) at an explicit `width` x `height`; no ImGui window,
  viewport size or overlay (grid, gizmo, selection outline) affects it, and
  `output: "linear"` gives HDR floats (`.pfm`) plus luminance stats. Editor UI
  (windows, widgets, gizmos, hover / selection feedback): `capture_screenshot`
  of the whole editor window. Details: `doc/agents/mcp_server_usage.md`
  "Image Tools". Neither can run inside `batch`.
- After `render_scene_image` / `capture_screenshot`, `Read` the PNG to actually
  see the frame. A useful trick to identify an object visually: select it and
  `transform_selection` it, then re-screenshot and diff by eye.
- Missing capability? Add a new MCP tool (handler + dispatch entry in
  `src/editor/mcp/mcp_server*.{hpp,cpp}`, schema in
  `config/editor/mcp_tools.json`) rather than working around it --
  `doc/agents/editor_runs.md` calls this out as first-class debugging infrastructure.

## Step 4 -- clean up (always)

Stop the editor by the pid of Step 2 (`kill <pid>`; PowerShell
`Stop-Process -Id <pid>`), then check `git status --short`: an automated run
writes no tracked file.

## Gotchas

- `capture_screenshot` works headless and windowed. For textures and pixel
  debugging use erhe-renderdoc-gpu-debug, which needs a window.
- `editor_build.py` starts the editor with the default scene of
  `config/editor/commands_default_scene.json` (by itself it starts with a light alone); a run
  that needs another one passes `-- --commands <file>` to `editor_build.py`.
- Wait on what the editor reports (`get_async_status`, `wait_frames`, a log
  line), never on a sleep.
