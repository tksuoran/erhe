# Debugging

Stability: stable

How an agent session diagnoses crashes, hangs and GPU bugs. Skills:
**`erhe-cpp-debugging`** for any C++ crash / abort / `VERIFY` / `ERHE_FATAL` /
thrown exception / hang (Windows Visual Studio MCP plus the macOS/Linux lldb
run-book); **`erhe-renderdoc-gpu-debug`** for "renders wrong" GPU bugs.

## Live callstack first

Reproduce a crash **live under a debugger** and read the real callstack plus
the locals at the fault site. The minidump (`logs/editor_crash_*.dmp`) and
`logs/log.txt` are a starting hypothesis, not the diagnosis. After any crashed
or aborted AI-driven run, grep `logs/log.txt` and read `logs/device_error.txt`
/ `logs/shader_error.txt` (`doc/agents/editor_runs.md`) before theorizing.

Multithreading: when diagnosing deadlocks or contention, get the callstacks of
all threads - not just the stuck thread. The root cause is usually on another
thread.

## Crash reporting

- `ERHE_FATAL` and a failing `ERHE_VERIFY` call `erhe_report_fatal()`
  (`doc/erhe/verify.md`): the `file:line` message and the callstack go to
  stdout / stderr and, once `erhe::log` is initialized, to `logs/log.txt`
  (flushed before the abort). On Android they go to logcat tag `erhe`.
- `editor::install_crash_handler()` (`src/editor/crash_handler.cpp`) runs
  first in the editor's `main()`. On Windows without a debugger it disables
  the Windows Error Reporting and CRT dialogs (debug CRT reports go to
  stderr), handles unhandled SEH exceptions by printing
  `[crash] unhandled exception (code=...)` plus the symbolized callstack to
  stderr, and handles `abort()` (`SIGABRT`) by printing `[crash] abort() called`;
  both then write `logs/editor_crash_<pid>_<tick>.dmp` (thread stacks and
  data segments) and terminate with a nonzero exit code. With a debugger
  attached it only makes `abort()` and debug CRT reports break into the
  debugger without a modal dialog. On other platforms it does nothing; a
  fault ends the process with the default signal disposition.
- The editor logs `Main loop: completed frame <n>` for main-loop frames up to
  12 (`log_startup`), the positive "reached steady state" line that run
  scripts wait for (`doc/agents/editor_runs.md`).

## Windows: Visual Studio MCP server

Use the **`visualstudio` MCP server**
([CodingWithCalvin/VS-MCPServer](https://github.com/CodingWithCalvin/VS-MCPServer))
for interactive debugging and build/diagnostic queries. It drives a *live*
Visual Studio instance: set breakpoints, launch under the debugger, step, and
inspect program state.

**Prerequisites (one-time, done by the user):**
- Visual Studio 2022 or 2026 with the "MCP Server" extension installed
  (Extensions > Manage Extensions, search "MCP Server"; requires the .NET 10
  SDK).
- The server started inside VS: Tools > MCP Server > Start Server (listens on
  `http://localhost:5050`; can be set to auto-start in Tools > Options > MCP
  Server).
- The erhe solution open in that VS instance (e.g.
  `build_vs2026_vulkan/erhe.slnx`). The tools act on whatever solution is
  currently loaded -- always call `mcp__visualstudio__solution_info` first to
  confirm which one.
- Permission: configure the active AI client to allow the `mcp__visualstudio`
  server without per-call prompts.

**Tool groups** (all prefixed `mcp__visualstudio__`):
- Solution/project: `solution_info`, `solution_open/close`, `project_list`,
  `project_info`, `startup_project_get/set`.
- Build: `build_solution`, `build_project`, `build_status` (poll until
  `State == "Done"`, check `FailedProjects`), `build_cancel`, `clean_solution`.
- Diagnostics: `errors_list` (severity / code / file / line), `output_read`,
  `output_list_panes`.
- Debugger: `debugger_add_breakpoint` / `list_breakpoints` /
  `remove_breakpoint`, `debugger_launch` (with debugging) /
  `launch_without_debugging`, `debugger_status` (`Mode` is `Design` when not
  running), `debugger_break` / `continue` / `stop`,
  `debugger_step_into/over/out`, `debugger_get_callstack`,
  `debugger_get_locals`, `debugger_evaluate`, `debugger_set_variable`.
- Documents/editor/navigation: `document_open/read/write/save`,
  `editor_find/replace`, `editor_goto_line`, `goto_definition`,
  `find_references`, `selection_get/set`.

**Crash repro flow:**
1. `solution_info` to see which solution is loaded. The crash is almost always
   in shared `editor` / `erhe::*` code, so it reproduces on **any** build's
   `editor` target -- prefer the solution already open. To debug the
   **headless** build specifically (e.g. a crash only seen while driving the
   in-editor MCP), `solution_open` `build_vs2026_vulkan_headless/erhe.slnx`;
   for windowed use `build_vs2026_vulkan/erhe.slnx` (needs a live display) or
   `build_vs2026_opengl/erhe.slnx`.
2. If the loaded `editor` binary predates your change, `build_project` the
   `editor.vcxproj` and poll `build_status` until `State=="Done"` /
   `FailedProjects==0`.
3. `debugger_add_breakpoint` at the suspected throw site(s) if you have a
   hypothesis; otherwise `debugger_launch` and let the debugger break on the
   unhandled exception (the editor's crash handler runs at second chance, so
   the user-stack throw frame is still visible).
4. Drive the repro (e.g. the in-editor MCP `tools/call` over HTTP, or the
   input that triggers it), poll `debugger_status` until `Mode != "Design"`,
   then `debugger_get_callstack` + `debugger_get_locals` /
   `debugger_evaluate` to read the faulting state. `debugger_stop` when done.

**Notes / gotchas:**
- `symbol_workspace` does not index this C++ solution's symbols (it is
  C#-oriented). For C++ symbol navigation use `goto_definition` /
  `find_references` from an open document, or Grep over `src/`.
- `debugger_get_callstack` reads the current thread only; for a multi-thread
  hang ask the user to switch threads in the Threads window between reads.
- There is no attach tool (`debugger_launch` only). For a hung process that
  was started outside VS, ask the user to attach manually (Debug > Attach),
  then `debugger_break` / `debugger_get_callstack`. A non-invasive
  alternative for an all-thread snapshot is `cdbX64 -p <pid> -pv -c "~*k"`
  when the WinDbg package is installed.
- The startup project is `editor`; `build_status` reports
  `NoBuildPerformed` until a build is triggered through VS or the MCP build
  tools.
- **Modal dialogs in VS block the MCP server.** A CMake configure while the
  solution is open can pop a modal dialog the server cannot dismiss; tool
  calls hang until a human clears it. Tell the user beforehand.
- If the `mcp__visualstudio__*` tools are not registered in the session, the
  server is still reachable over plain HTTP on `http://localhost:5050`
  (JSON-RPC 2.0) -- probe it before concluding it is unavailable.

## macOS / Linux: lldb

The **`erhe-cpp-debugging`** skill is the complete lldb run-book. There is no
Visual Studio MCP equivalent on macOS, and the Xcode MCP server has no
debugger control.

## Missing tooling: ask, don't settle

When a debugging or analysis task would be materially easier with software
that is not installed (a post-mortem debugger such as WinDbg/cdb, a profiler,
a dump or trace analyzer), tell the user what is missing, what it would buy
for the task at hand, and how to install it (command or link), and ask them to
install it or for permission to install it yourself. Record newly installed
per-machine tool locations in `memory-bank/local/`. Check this document first:
the capability may already exist through an MCP server (Visual Studio MCP for
live debugging, the RenderDoc fork for GPU captures). Precedent: a minidump
was "analyzed" with a hand-rolled dbghelp stack walker that produced a single
usable frame, when the Visual Studio MCP flow (or WinDbg,
`winget install Microsoft.WinDbg`) would have given the full callstack and
locals.

## Shading checks through the debug modes

Before RenderDoc, a "renders wrong" mesh is checked headless with
`render_scene_image` and its `shader_debug` argument (the
`erhe::scene_renderer::Shader_debug` values in `shader_key.hpp`: 1 vertex
normal, 2 fragment normal, 4 tangent, 15 N dot L, 24 metallic, 25
roughness, 37 base color). Render the scene once per mode and sample a few
pixels per face: the mode that is off names the input at fault (a mesh that
rendered black had correct normals and N dot L but metallic 1.0, the
library material its fallback took).

## GPU frame debugging (RenderDoc fork)

For windowed Vulkan GPU debugging -- pipeline state, render targets, texture
statistics, pixel history, constant-buffer contents, post-VS geometry -- use
the RenderDoc fork MCP server through the **`erhe-renderdoc-gpu-debug`**
skill. It needs a live display and a windowed Vulkan build (not Metal, not
OpenGL, not the headless emulated swapchain). Setup (the stdio proxy
`scripts/renderdoc_mcp_proxy.py`, `scripts/setup_renderdoc_mcp.py`, the tool
schema `scripts/renderdoc_tools.json`) and the worked examples are in
`doc/agents/renderdoc_fork.md`. For just seeing the final frame, the
in-editor MCP `capture_screenshot` is enough.

## GPU faults (`VK_ERROR_DEVICE_LOST`)

A device loss is a GPU-side fault; the CPU callstack only says which submit
noticed it. The run-book, in order:

1. `logs/device_error.txt` / `logs/log.txt` carry the `VK_EXT_device_fault`
   report (fault address, write / read, page range).
2. Run with the validation layers (`vulkan_validation_layers`) to rule out an
   API misuse; `vulkan_gpu_assisted_validation` adds shader-side bounds checks
   (slow, and it can hang the GPU instead of reporting).
3. Run with the LunarG Crash Diagnostic Layer, installed with the Vulkan SDK.
   It is an explicit layer, so enable it through the loader:
   `VK_LOADER_LAYERS_ENABLE=VK_LAYER_LUNARG_crash_diagnostic`, with a
   `VK_LAYER_SETTINGS_PATH` file holding
   `lunarg_crash_diagnostic.instrument_all_commands = true`,
   `lunarg_crash_diagnostic.sync_after_commands = true` and
   `lunarg_crash_diagnostic.dump_commands = all`. On the fault it writes
   `%USERPROFILE%\cdl\<timestamp>\cdl_dump.yaml`: the fault address with
   the objects bound around it, every command of the faulting command buffer
   with its completion state, and the last started command. With
   `sync_after_commands` the fault is attributed to the command that performed
   the write (a render pass counts as one command).
4. Raise `erhe.graphics.texture`, `erhe.graphics.buffer`,
   `erhe.graphics.render_pass` and `erhe.graphics.debug` to `debug` in
   `config/editor/logging.json` (`doc/erhe/vulkan_backend.md` "Logging and
   debugging") so the same `logs/log.txt` names the object that owned the
   fault address, the pass's attachments, and the bind / unbind history of
   the address.
5. Change one thing per run against the shortest repro you can build (a
   single MCP `load_scene` is often enough) until the fault moves or stops.
   `scripts/device_loss_repro.py` launches, loads one scene and waits;
   `scripts/gpu_fault_report.py` joins the newest dump with the traces.
   A short repro that survives is evidence, not proof: confirm against the
   full scenario before calling a change a fix.

On macOS, first check whether the loss came from another process: a
MoltenVK loss naming `kIOGPUCommandBufferCallbackErrorInnocentVictim`
follows a whole-GPU restart, which
`log show --last 10m --predicate 'eventMessage CONTAINS "GPURestartBegin"'`
shows with the process blamed for the hang. Another editor or a GPU-heavy
script running beside the run is then the cause; re-run with the GPU to
itself before starting the run-book.

Precedent: the point-light cube shadow fault of 2026-10-04
(`doc/erhe/shadows.md` "Point-light cube-map shadows").

## Main-loop stall watchdog

The editor starts the watchdog thread when init completes ("entering main
loop") and stops it first thing in `~Editor`. It wakes once per second and
acts only while `frame()` runs (`m_in_tick`, from M1 start to the kick;
`doc/editor/editor.md` "Frame phases and the render thread"). It takes the
newest breadcrumb (`erhe::log::set_breadcrumb`, `doc/erhe/geogram.md`
"Breadcrumbs") of the main thread and of the render thread (one thread in
inline mode), ignoring worker threads, and reports a stall when the newer of
the two is more than 5 s old, again every 5 s while it lasts, on
`editor.watchdog`:

```
Main loop STALLED: frame has not progressed for N.N s. Frame phase: main <phase>, render <phase>.
  main thread 0x...: stuck in phase '<breadcrumb>' (N.N s ago)
  render thread 0x...: stuck in phase '<breadcrumb>' (N.N s ago)
  breadcrumb t=...s thread=0x...: <breadcrumb>
  ... (the recent ring, oldest -> newest)
```

Reading a stall (dedicated mode):

- main `m1_overlap`, render `r_render`: the main thread is in M1 or blocked
  in the join while R of the previous frame runs. The render thread's
  breadcrumb (a `tick:` R step or a rendergraph node name) and its age say
  whether R is stuck; when R's breadcrumb is fresh, M1 is (`tick:
  wait_for_frame_start`, `tick: xr wait_frame`, `tick: fixed_step
  (physics)`).
- main `m1_overlap`, render `none`: M1 itself is stuck.
- main `m2_prepare`, render `none`: M2 is stuck at the main thread's
  breadcrumb.
- A render-thread stall is reported once the next `frame()` has started,
  because `m_in_tick` is clear while `run()` polls events; the poll waits at
  most the window activity's frame interval.

In inline mode both phases and both breadcrumbs belong to the main thread.
`ERHE_RENDER_THREAD=0` runs R inline on the main thread with the same phase
order; a hang, crash or wrong frame that disappears inline points at state
shared between M1 and R of the previous frame, the one window where the two
threads run concurrently.

## Frame phase asserts

`erhe::utility::Thread_roles` (`doc/erhe/utility.md`) aborts through
`ERHE_FATAL` / `ERHE_VERIFY` when code runs in a frame phase or on a thread
that does not own it (the list of asserting functions is in
`doc/editor/editor.md` "Frame phases and the render thread"):

- `main frame phase is <X>, expected r_render`: a render-side function
  (rendergraph, draw list draws, `render_draw_data`, the OpenXR frame
  functions) was called from M1 or M2 in inline mode. In dedicated mode the
  same call from the main thread fails the `assert_render_thread`
  `ERHE_VERIFY` (thread id) first.
- `render frame phase is <X>, expected r_render`: the render thread called a
  render-side function outside `frame_render_phase()`.
- `main thread in frame phase <X>, expected <Y> or none`: a main-side
  function ran in the wrong main phase - `Draw_list_scene::flush_pending`,
  `Imgui_windows::begin_frame`, `Operation_stack::update`,
  `App_message_bus::update` or the physics write-back outside M2, or
  `Xr_session::wait_frame` outside M1.
- `main thread obtains a command buffer during m1_overlap`: M1 code records
  GPU work; record it in M2 (the upload command buffer) or in R.
- A failing `ERHE_VERIFY` in `thread_roles.cpp` (a thread id comparison):
  the calling thread does not hold the role the function requires (a main-side
  function on the render thread or a worker, or a render-side function on
  the main thread in dedicated mode).

## Profiling

Startup and frame profiling with Tracy (`ERHE_TRACY_ON_DEMAND`,
`scripts/tracy_startup_profile.py`) is described in `doc/building.md`.
`tracy-csvexport -u` exports every zone event (timeline, gaps, self times)
rather than the per-zone summary. Locate time with `ERHE_PROFILE` scopes;
a debugger stack sample is only for time spent inside a dependency.

Compare timings only within one session: the same commit measured in a
later session differed by more than the change under test (machine drift),
so a before / after pair is measured back to back, baseline included.

## Future work

- `doc/plans/crash_signal.md`: a per-run marker file (`startup_complete`,
  `shutdown_clean`, `crashed at:`), a `std::terminate` handler, POSIX signal
  handlers, and the `scripts/smoke_test.py` wrapper.
