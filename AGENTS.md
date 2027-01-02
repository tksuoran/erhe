# AGENTS.md

This file provides guidance to AI coding agents working with this repository.
It holds the rules every session needs; everything specific to one platform or
one topic lives in the documents listed under "Topic documents" - read the
ones that match your session before starting work.

## Project Overview

**erhe** is a C++ graphics library and editor for Vulkan, OpenGL and Metal (Vulkan is the default backend). It features a render graph system, full 3D scene graph, physics (Jolt or Box3D), geometry manipulation (Catmull-Clark, Conway operators via Geogram), and an ImGui-based editor application. Each library `src/erhe/<name>/` (CMake target `erhe_<name>`) has its document `doc/erhe/<name>.md`; the editor (`src/editor/`) is described under `doc/editor/`, starting at `doc/editor/editor.md`. Check the subsystem's document first when working on it; `doc/README.md` indexes all of them.

## Topic documents

| Session works on / runs on | Read first |
|---|---|
| Windows (build trees, edit-build loop, clangd, shell hygiene) | `doc/agents/windows.md` |
| macOS (Xcode builds and diagnostics) | `doc/agents/macos.md` |
| Linux (builds, memory growth diagnostics) | `doc/agents/linux.md` |
| Launching, driving or verifying the editor (MCP server, screenshots, `ERHE_AI_DRIVER`, user hand-off) | `doc/agents/editor_runs.md` |
| Crashes, hangs, GPU "renders wrong" bugs, missing debug tools | `doc/agents/debugging.md` |
| Unit tests, `mcp_server_tests`, CI | `doc/testing.md` |
| `CMakeLists.txt`, dependencies, forks, code generation | `doc/cmake_conventions.md` |
| Code under `src/editor/` (part construction, scene-hosted references, editor logging, config JSON) | `doc/editor/coding_rules.md` |
| Vulkan / graphics backend code, shaders, UBO/SSBO layout | `doc/erhe/gpu_coding_rules.md` |
| Quest / Android device work | `doc/agents/quest.md` |
| Writing or moving documentation under `doc/` | `doc/README.md` |
| Landing the branches of other sessions on `main` | `doc/agents/landing.md` |
| Coordinating a release | `doc/agents/releasing.md` |
| Writing a plan with steps, or delegating to sub-agents | `doc/agents/orchestration_harness.md` |

Project skills live in `.claude/skills/<name>/SKILL.md`; Claude Code discovers
skills only there (`.gitignore` keeps `.claude/*` out except `.claude/skills/`).

## Session handoff: `doc/plans/open_items.md`

A plan that divides its work into steps or phases names the coding model of each unit and its review points in a "Harness" section (`doc/agents/orchestration_harness.md`), so the session that picks it up does not invent the assignment.

Outstanding work handed from one session to the next lives in `doc/plans/open_items.md`, a short index, and one file per topic under `doc/plans/open_items/`; both are committed and shared by every machine. At the start of a session that continues earlier work read the index and then ONE topic file, and work that topic: each topic needs its own documents, and reading several spends the context. A topic file names what to read first and groups its items by who can close them; a task takes at most three lines, naming its ordering constraints and its dedicated document; an item without a plan of its own is stated in full. Each task's details (state, decisions, verification recipes, gotchas) live in that task's own document under `doc/`, never in the list; when a task is done, remove its line in the commit that finishes it. The list holds outstanding work only: notes about work done belong in the commit messages, and durable statements of how the code behaves belong in the subsystem's document.

`prompt_queue.txt` (an untracked per-machine handoff file) is retired: when one exists in the repo root, move each of its outstanding items into `doc/plans/open_items.md` (the pointer into its topic file, any detail into the task's document), commit, and delete the file.

## Documentation

`doc/README.md` states the documentation layout, the header-line convention and the writing rules (documents describe the present, specify positively, state each fact once), and indexes every document; read it before adding, rewriting or moving a document. `py -3 scripts/check_doc_links.py` verifies that every `doc/...md` reference in the repository resolves and that every document carries its header line; run it after any documentation change and keep it clean. Moving a document is a `git mv` plus a rewrite of every reference to it (sources, scripts, workflows, this file, the memory bank), in the same commit.

A commit that changes the public API of an `erhe::*` library adds its line to `CHANGELOG.md` in the same commit (`doc/README.md` "Changelog").

## Building

Configure and build through the `scripts/` wrappers on every platform; they encode the project's configure flow (CPM caching, MSVC environment init, the options they pass). The per-platform build trees and the day-to-day loop are in the platform's topic document; `doc/building.md` lists every wrapper and CMake option. Building and launching the editor to verify a change is self-serve.

A change to shared infrastructure (e.g. `erhe::scene_renderer`) keeps these targets building and consistent: the `editor` executable, `src/example`, `src/hello_swap`, `src/power_deluxe`, `src/bfxr` and the `erhe::*` libraries.

## Stopping processes

Stop only processes the agent launched itself, and only by the process ID
captured at launch (e.g. `$!` after starting it in the background, or the
`pid` the editor logs with "listening on 127.0.0.1:3743 (pid <pid>"). Never
kill by name or pattern (`pkill`, `killall`, `taskkill /IM`): that also hits
the user's own instances. When a process the user started has to stop, ask
the user to stop it - it may be attached to a debugger, where a signal does
not end it and a kill can disrupt the user's debugging session.

## Automated editor runs are headless

An agent, script or test that runs the editor for a check runs it with
`--headless`, launched through `scripts/editor_build.py` (`launch_editor()`
from Python, the program itself from a shell). A window is for what only a
window shows (frame pacing and presentation, RenderDoc captures, input from
the window system) and for a run the user looks at. A windowed automated run
sets `ERHE_AUTOMATED_TEST=1`, which `editor_build.py` does: the editor then
ignores the user's mouse and keyboard and says so in its title and status bar
(`doc/agents/editor_runs.md` "Headless runs", "Automated test mode").

## Tests do not depend on timing

No test result depends on how fast the machine is (user, 2026-12-28: "tests
should not be affected by timings, and all 'wait for X time' in tests is
banned"). A test waits for a reported condition, or holds the other thread
with a gate; a timeout is a guard against a hang, minutes long. UI and drag
tests run on the deterministic clock. A test that fails under load and passes
alone has a bug, or the program has: keep the log and find it
(`doc/testing.md` "No timing in tests").

## Waiting for the editor: no time-based sleeps

Code that drives the editor (verify scripts, tests, agent shell loops) never
waits for it with a time-based sleep (`time.sleep`, `sleep`,
`std::this_thread::sleep_for`). It waits for the editor to report the state
it needs: a reply from the MCP server (`/health`, `get_async_status`, the
tool that reads the awaited state) or a line in `logs/log.txt`. A wait is a
loop on that reported condition with a timeout, never a guess at how long
the editor takes.

A script or test that launches the editor for a check sets
`ERHE_DETERMINISTIC_CLOCK=1` (every frame advances all editor time by
1/60 s), so everything that depends on time - ImGui double-click windows,
tooltips, physics, animation - behaves the same on every run and every
machine. It also sets `ERHE_DEFAULT_LAYOUT=1`, so the window layout is the
default one and not the dock layout a windowed session left in the per-user
`.ini`. Wall-clock runs are for what measures wall time (benchmarks,
profiling) or for a user's interactive session. `doc/testing.md` "Verify
scripts" describes the waits.

## When to run the slow test suites

The whole-suite runs are too slow to repeat for every change: a full unit
test executable (`editor_level_tests` and the like), a full verify script
(`scripts/level_tools_verify.py`, `scripts/curve_verify.py`, ...) and
`ctest`. Run them only:

- when the user explicitly asks for it;
- at the final completion verification of a plan (its last step, or the
  one pass that closes a series of commits);
- before a push, when they have not already been run on the commits being
  pushed.

Every other change is checked with the checks of that change alone: the
test cases it adds or touches (the test binary with
`--gtest_filter=<suite>.<case>`), the verify
script group it belongs to (`--only-<group>`), one MCP query. A plan's
per-step gate list names what its final pass runs, not what every commit
runs. A brief for a coding agent states this, since agents otherwise run
everything.

`ctest -j <n>` with half the machine's hardware threads runs the whole set:
the deviceless suites side by side, the `gpu` and `editor` tests one at a
time. `ctest -j <n> -LE "gpu|editor"` is the deviceless set alone, about a
minute (`doc/testing.md` "Running").

## No Band-Aid Fixes

Every proposed solution must be evaluated with the question: "is this just a band-aid?" If the answer is yes, the solution must be rejected. A band-aid is any change that masks, works around, or tolerates the symptom of a bug without addressing the root cause - for example, a defensive null check that lets shutdown proceed when an object should not have been null in the first place, a try/catch that swallows an unexpected error, or a "tolerant" code path that accommodates state the system was not supposed to enter. Find and fix the actual cause; do not paper over it.

## Driver workarounds are gated on the driver

A workaround for a graphics driver bug is enabled only on the driver that has
the bug - for example the AMD OpenGL driver on Windows - and never for all
drivers. Assume every other driver is correct and keep the normal path there.
Detect the driver at device init, store a named `Device_info::workaround_*`
flag and branch on that flag (`doc/erhe/shader_workarounds.md`).

## Never offer "pause" as an option

Never prompt the user with a choice where one of the options is to pause, stop, or wrap up the current investigation/task (e.g. "continue digging, or pause here?"). When the work is mid-flight and the path forward is clear, just continue it. Only ask the user a question when there is a genuine decision *between substantive alternatives* that changes what gets done - and "stop working" is not one of those alternatives. If a natural checkpoint is reached, report progress and proceed with the obvious next step rather than asking for permission to keep going.

## No "update each frame" patterns

Do not keep derived state in sync by recomputing or re-pushing it every frame.
Per-frame polling burns time in the steady state proportional to the scene
rather than to the number of actual changes, and it hides the real dependency:
nothing in the code says *what* the derived state depends on, so the next reader
cannot tell why the poll exists or when it may be dropped.

Drive the update from the change instead:

- Subscribe to the relevant `App_message_bus` message and update on it
  (precedent: `Editor::on_close_scene()`, the hover / selection messages).
- Or, simpler and often better, have the code that performs the change call the
  owner of the derived state directly. **The immediate-mode UI is the change
  site**: an ImGui widget knows exactly when its value was edited
  (`ImGui::ColorEdit4(...)` returns true, `ImGui::IsItemDeactivatedAfterEdit()`),
  so it can call into the owner right there. No message, no poll - the update
  happens once, at the edit, on the frame it happened.
- A "changed?" comparison against a cached copy every frame is the same
  anti-pattern wearing a cheaper hat. It is acceptable only where no change
  notification is reachable at all; say so in a comment when you use it.

The bug this prevents: derived state that silently goes stale (a setting edited
in the UI that does not take effect until restart), or a poll added "to be safe"
that then has to run forever because nobody can prove what it was for.

## Run-time Memory Allocation Discipline

Be mindful about memory allocations: actively avoid heap allocations in run-time (per-frame / hot path) code whenever possible. Steady-state frames should perform no allocations.

- Do not create `std::vector` or other allocating containers as locals in per-frame code. Move them into persistent scratch/cache objects that are cleared (capacity kept) at point of use, so capacity reaches a high-water mark and allocation traffic stops. Example pattern: `erhe::scene::Shadow_fit_scratch` / `Shadow_fit_receiver_cache`, owned by `Light_projections` and passed via `Light_projection_parameters`.
- Hot functions must not return containers by value; provide out-parameter variants that clear-and-fill caller-owned buffers (a by-value convenience wrapper may remain for cold callers, e.g. debug visualization).
- For provably bounded sets, prefer fixed capacity (`std::array` + count, exposed via a `std::span` accessor) over heap vectors (e.g. `erhe::math::Shadow_volume_planes`).
- Internal temporaries of leaf functions may use function-local `static thread_local` buffers (precedent: the persistent QuickHull instance and the clip scratch in `math_util.cpp`); never let such a buffer stay live across a nested call that could reuse it, and never pass a function's own thread_local as its out buffer.
- Reset persistent containers with `clear()`, never by assigning a fresh default-constructed object (which deallocates).
- Debug-only paths (e.g. behind `collect_debug`) may allocate.

## Logging

**Always use erhe logging -- never `printf` / `fprintf` / `std::cout` / `std::cerr`, not even for temporary debug tracing.** Library (`erhe::*`) code uses that library's own `erhe::log::make_logger(...)` category; editor categories are described in `doc/editor/coding_rules.md`. Only erhe logging reaches `logs/log.txt` (relative to the working directory) and the Android logcat `erhe` tag, honors per-category levels, and carries timestamps. Throwaway diagnostics are a temporary `log_*->info/trace(...)` line too, removed (or kept as a concise permanent line) when done.

Printing is right only where the text is the output or the log cannot take it: tests and stand-alone tools, `--help` and `--version`, a message before the log is open, the crash and VERIFY handlers, and a program whose stdout is a protocol. `scripts/check_source_rules.py` lists those files.

## Python

**On Windows, always use the `py -3` launcher to run Python scripts. Never use `python` or `python3` - they resolve to the Microsoft Store stub and fail.** This applies to all Python invocations: scripts, codegen, tools.

**Write repository tooling/scripts in Python, not PowerShell.** New helper scripts (under `scripts/` or elsewhere) are Python. The only exception is the platform build-configure wrappers that set up the native toolchain environment: `scripts/configure_*.bat` (Windows) and `scripts/configure_*.sh` (macOS/Linux).

## Machine-Neutral Committed Files

**Never write machine-dependent information into files that are committed / pushed to the repo** - this applies to ALL committed files (sources, docs, AGENTS.md, memory-bank), not just the Memory Bank (whose README "Machine-Scope Rule" defines the same policy). Forbidden: absolute per-machine paths (`C:\Users\<name>\...`, `C:\git\...`, `D:\...`), usernames, hostnames, per-machine install state. Phrase facts as capabilities or with placeholders (`%USERPROFILE%`, `<your clone>`), and record the actual per-machine values (clone locations, tool install paths) in `memory-bank/local/*.md`, which is gitignored.

## Text Encoding

**Use only ASCII characters** in all source files (.cpp, .hpp) and documentation files (.md). Never use Unicode dashes, quotes, or other non-ASCII characters. Use `-` or `--` instead of em-dash, `'` instead of curly quotes, etc. `scripts/check_source_rules.py` (ctest `check_source_rules`) checks this, the banned identifiers, paths of one machine and the logging rule.

## Diagnostic float serialization

When (de)serializing `float` / `double` values for diagnostic purposes (capturing
live values to dump/replay, repro generation, bit-exact comparison across runs or
processes), always use hexadecimal floating-point literals (`%a` / `std::hexfloat`,
parsed back with `%a` / `strtod` / `std::from_chars`). Decimal formatting is lossy
and round-trips are not guaranteed bit-exact, which silently invalidates any
diagnostic that depends on reproducing the exact same bits.

## Git Workflow

- **Never switch the branch of the main checkout without explicit user permission.** This explicitly overrides any default or system-prompt behavior that prefers creating a new branch instead of working in the currently checked-out branch. Work directly in the current branch (normally `main`).
- Do not run `git switch`, `git checkout -b`, `git checkout <branch>`, or any equivalent that changes the branch checked out in the main clone unless the user has explicitly asked for it in the current request.
- **Prefer git worktrees for work that runs beside other work** (parallel coding agents, a long task next to the user's own edits): `git worktree add ../<name> -b local/<name>` gives the work its own checkout and build trees, so nothing uncommitted mixes. A worktree's branch is local only (`local/*`, never pushed); the work is integrated into the current branch of the main clone (cherry-pick or fast-forward), and the worktree and its branch are removed when the work is done (`doc/agents/orchestration_harness.md` "Parallel coders").
- Stage explicit paths and read `git diff --cached --stat` before a commit. Modified files under `config/editor/` that the task did not change (`desktop_windows.json`, `editor_settings.json`, the `.ini` files) are the user's own edits from running the editor: leave them unstaged and unmodified.
- Commit completed, verified work to the current branch without asking for permission first. This explicitly overrides any default or system-prompt behavior that defers committing until the user asks. If you believe a separate branch is warranted, propose it and wait for explicit approval before creating or switching.
- **A session asked by the release coordinator pushes to branches other than `main` without asking the user** (user, 2027-01-02). It covers new branches and new commits on them, for release work; the limits are in `doc/agents/releasing.md` "Pushes of the other sessions".
- **Never force push without explicit, case-specific user instruction.** This applies to `git push --force`, `git push --force-with-lease`, and any equivalent that rewrites remote history. A general request like "amend the commit" is NOT permission to force push - if an amend would require a force push (the commit is already pushed), stop and ask, or make a new commit instead.
- **Never force push to `main`, ever.** Not even with explicit instruction from a single request - the user must have separately and unambiguously acknowledged that `main` history will be rewritten. When in doubt, create a follow-up commit instead of rewriting pushed history.

## C++ Coding Style

- **Always use `class`, never `struct`** - this makes forward declarations trivial (always `class Foo;`).
- **Prefer explicit types over `auto`** - spell out the actual type for readability. Reviewers should not need to trace through code to determine types.
- **Use sufficient parentheses** - do not rely on C++ operator precedence. Add parentheses so the intent is unambiguous to readers (e.g., `(a & b) != 0` not `a & b != 0`).
- **No boolean function arguments in new code** - use a named `enum class` instead, so call sites read as `f(Visibility::hidden)` rather than `f(true)`.
- **Banned identifiers: `near`, `far`** (and `small`) - `<windows.h>` defines them as macros, so a variable, member or parameter with that name fails to compile on MSVC. Use `near_plane`, `far_rest`, `z_near` and the like.
- **Never use lock-free / atomic techniques** without explicitly asking the user for permission first. Prefer simple mutex-based synchronization.

This project uses **C++20**. Prefer modern C++20 features over older alternatives (e.g. concepts over SFINAE, `std::span` over pointer+size, `std::format`/`fmt` over `sprintf`, `constexpr` where possible, designated initializers, `requires` clauses).

## Code Comments

Comments are short. A comment is one line; two lines rarely; three only when
nothing shorter says it. A comment says what a reader cannot see in the code
beside it - a non-obvious reason, an invariant, which thread or frame phase a
function runs in. Anything longer - what a class is for, how a sequence of
calls works, the protocol with an external tool, measured results - is
documentation and belongs in the subsystem's document under `doc/` (named from
the code with a `doc/...md` reference when the reader needs it), never in a
comment block above a class or function. A comment never repeats a name
(`// the mutex` above `m_mutex`), never restates the signature, and never
tells the history of the code (that is the commit message).

## C++ Naming Conventions

| Element | Convention | Examples |
|---------|-----------|----------|
| **Class names** | `Snake_case` (capital first letter, underscores between words) | `Rendergraph_node`, `Buffer_create_info`, `Geometry_operation` |
| **Member variables** | `m_` prefix + `snake_case` | `m_projection`, `m_line_color`, `m_dst_vertex_sources` |
| **Methods/functions** | `snake_case` | `get_exposure()`, `make_edge_midpoints()`, `post_processing()` |
| **Local variables** | `snake_case` | `src_vertex`, `corner_count`, `new_dst_facet` |
| **Enum class names** | `Snake_case` (same as classes) | `Light_type`, `Buffer_target`, `Primitive_type` |
| **Enum values** | `snake_case` | `directional`, `point`, `triangle_strip` |
| **Namespaces** | `lowercase` (no underscores between words) | `erhe::geometry`, `erhe::scene` |
| **Files** | `snake_case.hpp` / `snake_case.cpp` | `geometry_operation.hpp`, `imgui_host.cpp` |
| **Constants** | `snake_case` for `constexpr`; `c_` prefix for `const char*` arrays | `shadow_cast`, `c_type_strings[]` |
| **Template params** | Single uppercase letter or descriptive name | `T`, `Base`, `Self` |
| **Interface classes** | `I` prefix + `Snake_case` | `ICollision_shape`, `IMotion_state` |
| **Getters/setters** | `get_`/`set_` prefix | `get_mesh()`, `set_exposure()` |
| **Boolean getters** | `is_`/`has_` prefix | `is_enabled()`, `has_cursor()` |

## Memory Bank

The Memory Bank (`memory-bank/`) holds only what no document under `doc/` has a place for: working notes about a subject (the user's preferences for that kind of work, debugging and agent-workflow traps, measurement baselines) and per-machine facts. These files are loaded automatically each session:

@memory-bank/README.md
@memory-bank/local/context.md

Everything else lives in the documents, and is never repeated in the memory bank: the tasks and their order in `doc/plans/open_items.md` "Work order", the state of a task in its own document under `doc/` ("Session handoff" above), how the code behaves in the subsystem's document, rules in this file and `doc/agents/`.

Working notes live in `memory-bank/topics/<topic>.md`; per-machine per-topic facts live in `memory-bank/local/<topic>.md`, indexed from `local/context.md`. Neither is loaded automatically: read the topic file that matches the session's work before starting it. Before adding a note, look for the document that owns the fact and put it there; a note goes into a topic file only when no document does (`memory-bank/README.md` "Writing an entry").

| Topic file | Holds |
|---|---|
| `foliage_wind` | Foliage wind work: the user's rules for dynamic content and packing, verify-script and MCP traps, shader mirror traps |
| `level_tools` | Level kit work: shape-work verification preferences, UI and verify-script debugging traps, coder and review workflow traps |
| `performance` | How the user wants optimization sessions run (one measured improvement at a time; skip work rather than add machinery) |
| `shadows` | Shadow work: verify-script and GPU-test traps |
| `terrain` | Terrain work: how the user wants it run (rulings, Opus coder and Fable reviewer, manual test before the final pass), review workflow and verify-script traps |
| `usd` | USD work: verify-script and GPU-test traps, the DrawModes import frame-time baseline |

- **User triggers**: `mb`, `update memory bank`, or `check memory bank` - read `memory-bank/README.md` and follow its instructions.
