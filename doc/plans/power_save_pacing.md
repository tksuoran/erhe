# Power save as an input of the frame pacer

Status: in progress

The editor's power save renders at a reduced frame rate while its window is
unfocused. This plan makes that frame rate cap an input of the frame pacer,
documents power save for the user, and turns frame pacing enforcement back
on. It covers the open item "Frame pacing on Linux stays at 2 vsyncs per
frame after the window was unfocused" of
[open_items.md](open_items.md).

The orchestrator implements every unit itself, one commit per unit
(`doc/agents/orchestration_harness.md` "Review" applies to its own diffs).
One Fable review at medium effort runs after unit 6; the final pass closes
the series.

## The defect

`Editor::run()` (`src/editor/editor.cpp`) classifies each loop iteration as
`Frame_activity::active`, `unfocused` or `hidden` and implements both
reduced rates as a timeout of `m_window->poll_events(wait_time)`:
`1 / unfocused_fps` or `1 / hidden_fps`. `start_frame()` runs before that
poll, so the wait lies inside the frame's CPU slot, and
`Frame_time_record::cpu_service_time()` does not know it: it subtracts the
fence, acquire, present, holdback, pacer, present-wait and join waits only.

Consequences, in the order they happen:

1. The pacer receives 33 ms of "CPU service time" per unfocused frame and
   chooses its cadence for that load.
2. `is_frame_pacing_enforced()` excludes `hidden` only, so the pacer's
   schedule is enforced on top of the event wait while unfocused.
3. After focus returns the pacer sits at a cadence the load never asked
   for, and has to leave it through the upshift test. That test judges the
   shorter cadence by frames measured at the longer one. Where the
   processors clock down at a long cadence and the host reports no clock
   ratio (Vulkan on Linux and Windows), those frames are no evidence of the
   shorter cadence's cost (`doc/frame_pacing/algorithm.md` deviations 15
   and 19), and the pacer stays at the longer cadence.
4. Hidden frames have the same unstamped wait (100 ms). They are not
   rendered, so only `on_cpu_done()` sees them: the whole-history CPU window
   (the `W` statistic and the latency seed of a cadence change) holds them.
5. The event wait ends at any event, so mouse motion over the unfocused
   window renders at the full rate: the cap is not a cap.

Enforcement was turned off for this (`frame_pacing_enforce` false in
`config/editor/erhe_graphics.json`). On tier W the swapchain presents with
`VK_PRESENT_MODE_FIFO_LATEST_READY_KHR`, which drops superseded images
instead of blocking, so with enforcement off nothing throttles the editor:
it renders several hundred frames per second on a 60 Hz display.

## What exists

- `Frame_pacer` (`src/erhe/frame_pacing/erhe_frame_pacing/frame_pacer.hpp`)
  has the application floor `N_min` (`set_min_vsyncs()`,
  `doc/frame_pacing/behavior.md` scenario 9). Raising it is an immediate
  commanded downshift; lowering it leaves the cadence to the upshift test.
  `Frame_pacer_tunables::max_vsyncs` is 8.
- `Frame_pacing_observer::request_min_vsyncs()` clamps to [1, 8], is
  applied at the next `tick()` and applied again to a recreated pacer. The
  MCP tool `set_frame_pacing_min_vsyncs` calls it.
- Tiers (`doc/frame_pacing/capability_tiers.md`): `Frame_pacing_tier::full`
  (W on Vulkan, M on Metal) enforces the pacer's schedule; `slop_servo` (S)
  paces from plain FIFO backpressure and has no cadence; `off` (OpenGL, the
  null device, `force_disable_vsync`, `frame_pacing_tier` "off") does
  nothing. The actuators are idle while
  `Device::is_display_refresh_calibrating()`.
- `erhe::window`: the SDL window answers `is_focused()`, `is_visible()` and
  `is_session_locked()` from window state; the null window (headless
  builds) answers focused, visible, not locked, always. The MCP input tools
  inject `window_focus` events into the ImGui host; they do not change
  `is_focused()`, so they do not change `Frame_activity`.
- `window_config.power_save`, `unfocused_fps`, `hidden_fps`
  (`src/editor/config/definitions/window_config.py`; defaults true, 30,
  10) are copied into `App_context` once, when the window is created.
- Tests: `erhe_frame_pacing_tests` (`src/erhe/frame_pacing/test/`): the
  claims C1 and up against the plant of `frame_pacing_plant.hpp`, which
  models a GPU that clocks down at a long cadence (`gpu_duration_at_cadence`,
  the `dvfs` governor) with or without clock reporting; and
  `test_frame_time_recorder.cpp`.
- `scripts/frame_pacing_live_gate.py` launches a windowed editor and reads
  `get_frame_pacing_status` and `get_frame_pacing_frames`.

## Design

Each decision is the planner's and stands unless the user rules otherwise;
the ones that need the user are under "Open decisions".

### D1 A frame rate cap is a pacer input of its own

`Frame_pacer` gets `set_frame_rate_cap(double frames_per_second)`, 0 for
none. The cap in vsyncs is

    N_cap = clamp(ceil(refresh_hz / frames_per_second - 0.01), 1, max_vsyncs)

from the nominal refresh period of the tunables (the tracked period differs
from it by parts per million, which must not turn 4 into 5). The floor the
cadence loop uses is `max(N_min, N_cap)` everywhere `m_min_vsyncs` is read
today (the clamp of the required cadence, `change_cadence()`, the gate of
the upshift branch).

The cap is separate from `N_min` for two reasons: the two commands compose
(a floor set through MCP and a power save cap are both honored, and
releasing one keeps the other), and they release differently (D2).

### D2 Releasing the cap returns to the cadence the load chose

A cadence under a cap is commanded, not chosen for the load. Frames
measured there do not tell what the shorter cadence costs, so the upshift
test is the wrong way back; the last cadence the load chose is the one in
effect when the cap was applied.

- Applying a cap above the current cadence stores that cadence as the
  restore cadence and changes to the capped floor (a commanded downshift,
  as scenario 9). A cap at or below the current cadence stores nothing.
- The downshift paths stay live under the cap: a load that needs more than
  `N_cap` vsyncs gets them.
- Releasing the cap (or lowering it) while the cadence still equals the
  capped floor changes directly to `max(restore cadence, new floor)`:
  `change_cadence(..., true)` (cleared cadence windows, seeded latency,
  the margin boost of an upshift), with no probe bookkeeping
  (`m_has_upshift_time` stays false, `m_dwell_required` is unchanged), since
  the return is no probe. When the load moved the cadence above the capped
  floor meanwhile, the release only lowers the floor and the upshift test
  works as it does today.
- A load that grew while the cap held is caught at the restore cadence by
  the reactive and predictive downshifts, within the bounds of scenario 2.
- The first frames after the return can run on processors that still clock
  low. Unit 2 writes the plant test for that first (the `dvfs` governor at
  the capped cadence, clock reporting off as on Vulkan). Only when that
  test shows a downshift caused by those frames does the unit add a settle
  rule: frames whose GPU end lies within `clock_settle_time` (the tunable
  the clock records already use) of the return do not count as miss streak
  or pressure evidence. The unit records in this plan which of the two it
  built.

This replaces both alternatives of the brief. Excluding the power save
frames from the measurement is not needed once the cap is a cadence (their
service times are real) and D4 covers the waits that remain. Resetting the
upshift state on focus would leave the pacer at the commanded cadence and
only make the next probe cheaper.

### D3 Caps below `refresh / max_vsyncs`

`N_cap` is clamped to `max_vsyncs` (8): the lowest paced rate is 7.5 fps at
60 Hz, 15 fps at 120 Hz and 30 fps at 240 Hz. The pacer's per-cadence
windows are sized by `max_vsyncs`, and adding the event wait on top of a
paced cadence would bring back the defect. The observer logs the clamped
cap once when it applies it. The default `unfocused_fps` of 30 is reachable
up to 240 Hz.

### D4 The event wait remains where the pacer does not drive the rate

`poll_events(wait_time)` keeps its timeout:

- for `hidden`, always (nothing is presented, enforcement is off);
- for `unfocused`, when the pacer's schedule is not enforced for the frame:
  tier S, tier OFF (OpenGL, the null device), `frame_pacing_enforce` false,
  and while the display refresh calibration runs.

For `unfocused` with tier `full` enforced the wait time is 0 and the cap is
the pacer's cadence, so input events no longer raise the rate.

Every remaining event wait is stamped in the frame's record as an
involuntary wait: `Frame_time_record::event_wait_begin` / `event_wait_end`,
subtracted in `cpu_service_time()` (the part overlapping the slot) and in
`release_wait_time()`. The pacer then never reads an event wait as load, on
any tier and for hidden frames too.

Where the event wait is the cap, an input event still ends it early; the
user document says so (the cap there limits the idle rate). On tier S the
wait leaves the FIFO queue empty, the measured slop reads 0 and the servo's
sleep unwinds; it converges again after focus returns
(`doc/frame_pacing/capability_tiers.md` section 2).

### D5 The editor commands the cap at the activity transition

`Frame_activity` stays classified once per loop iteration in `run()`: it is
that iteration's own control decision, and the session lock state it reads
has no event (the comment there says so). The pacer command is not
recomputed per frame: `run()` keeps the previous activity and, where it
differs from the new one, calls one function that requests the cap
(`unfocused_fps` when the new activity is `unfocused`, 0 otherwise) through
`Frame_pacing_observer::request_frame_rate_cap()`.

The observer holds the request in frames per second and converts it with
the refresh period it already has, so a display or mode change and a
recreated pacer apply it again with no call from the editor (the pattern of
`m_min_vsyncs_applied`). The request is main-thread state: a plain member,
no atomic.

The cap is requested whether or not the schedule is enforced; an observer
only pacer then shows the cadence it would use.

### D6 A test hook for the activity

Headless builds never lose focus and windowed runs cannot be defocused
from a script, so the MCP server gets `set_frame_activity_override`
(`activity`: `auto`, `active`, `unfocused`, `hidden`). `run()` uses the
override in place of the window state when it is not `auto`.
`get_frame_pacing_status` reports `frame_activity`, and under `pacer`
`rate_cap_fps`, `rate_cap_vsyncs` and `rate_cap_paced` (whether the wait
time is 0 because the pacer drives the cap).

### D7 The present mode stays tied to the tier

`FIFO_LATEST_READY` is not made conditional on `frame_pacing_enforce`:

- `frame_pacing_enforce` is read per frame and is toggled in a running
  editor for A/B measurements (`doc/frame_pacing/user_interface.md`); the
  present mode is fixed when the swapchain is created.
- Tier W enables present timing, and with present timing the swapchain in
  plain FIFO overflows the driver's timing queue within about 32 presents
  (`doc/frame_pacing/capability_tiers.md` section 5, measured on NVIDIA).

`frame_pacing_enforce` false stays the observer mode of tier W, and its
description says that frames are not throttled there. The setting for an
editor that is vsync throttled without the pacer is `frame_pacing_tier`
"s" (plain FIFO, slop servo). See open decision O2.

## Open decisions

The user rules on these before the unit named starts; the answer is
recorded here as a ruling.

- O1 `power_save` default and the committed `config/editor/window.json`
  value (unit 8). Recommendation: the default stays true and the committed
  value becomes true, since power save while unfocused is the intended
  design and the committed value false hides it.
- O2 Present mode with enforcement off (D7, no unit). Recommendation: keep
  D7. The alternative, resolving the tier to S whenever
  `frame_pacing_enforce` is false at device init, removes the observer mode
  that the A/B measurements use.
- O3 Scripted runs (unit 5). A windowed editor that a script launches in
  the background is unfocused, so with O1 it runs at `unfocused_fps`.
  Recommendation: an editor started with `ERHE_DETERMINISTIC_CLOCK=1` does
  not apply power save (its time does not follow the wall clock, and a wait
  on the wall clock only slows the check), and the wall-clock benchmark
  scripts pass `window.json:power_save=false` through their config
  overrides. The alternative is the override in every script that launches
  a windowed editor.
- O4 Caps below `refresh / 8` (D3, unit 2). Recommendation: D3 as written.
  The alternative raises `max_vsyncs`, which enlarges every per-cadence
  window and the runaway backstop.

## Rulings

- O1 (user, 2026-12-07): `power_save` stays default true and the committed
  `config/editor/window.json` value becomes true.
- O2 (orchestrator, 2026-12-07): D7 as written.
- O3 (user, 2026-12-07): a dedicated environment variable,
  `ERHE_DISABLE_POWER_SAVE=1`, turns power save off; each script that
  launches an editor decides whether it sets it. `ERHE_DETERMINISTIC_CLOCK`
  does not imply it.
- O4 (orchestrator, 2026-12-07): D3 as written.

## Units

Each unit is one commit. Its checks are the ones listed, not the suites
(`AGENTS.md` "When to run the slow test suites"). Build through the
platform's wrappers (`doc/agents/linux.md`, `doc/agents/windows.md`), one
build at a time. A unit that changes the public API of `erhe::frame_pacing`
adds its `CHANGELOG.md` line in the same commit.

### Unit 1: the event wait in the frame time record

- Scope: `frame_time_recorder.hpp` / `.cpp` (`Frame_time_record`:
  `event_wait_begin`, `event_wait_end`; `cpu_service_time()`,
  `release_wait_time()`); `test/test_frame_time_recorder.cpp`;
  `get_frame_pacing_frames` in `src/editor/mcp/mcp_server_scene_query.cpp`
  (the two fields beside `pacer_wait_begin`); `doc/frame_pacing/inputs.md`
  section 3.2; `CHANGELOG.md`.
- Not in this unit: stamping the wait (unit 4).
- Checks: build `erhe_frame_pacing_tests`; run
  `--gtest_filter=Frame_time_recorder*` with new cases: a wait inside the
  slot is subtracted, a wait partly outside counts only its overlap, a
  wait after the release is in `release_wait_time()`.

### Unit 2: the frame rate cap in `Frame_pacer`

- Scope: `frame_pacer.hpp` / `.cpp` (`set_frame_rate_cap()`, a getter for
  the cap in vsyncs, the effective floor, the restore cadence of D2);
  `test/frame_pacing_plant.hpp` (a scenario command: cap `f` from frame
  `a`, released at frame `b`); `test/test_frame_pacer_claims.cpp`;
  `scripts/frame_pacing_sim.py` (the Python reference gets the same cap and
  the same claim: `doc/frame_pacing/requirements.md` asks for both suites);
  `doc/frame_pacing/algorithm.md` (section 6 beside `set_min_vsyncs`, the
  tunables table, a row in section 8 and a deviation entry under the next
  free claim number); `doc/frame_pacing/behavior.md` (a scenario
  "Application-commanded frame rate cap" after scenario 9, and the
  invariant `N >= max(N_min, N_cap)`); `CHANGELOG.md`.
- Order inside the unit: the plant command and the tests first, then the
  pacer; the settle rule of D2 only when the test names it.
- Test cases (names start with the new claim number):
  1. steady load at N = 1, 120 Hz, cap 30 fps for 3 s: the cadence is 4
     within the frames in flight, the display interval is 4 periods, no
     misses; after the release the cadence is 1 at the next scheduled
     frame and no cadence change follows for 5 s;
  2. the same with the GPU of C23 (slower at N >= 2) and with the `dvfs`
     governor, clock reporting off: the same outcome. Control: the same
     plant driven through `set_min_vsyncs(4)` then `(1)` shows the cadence
     the upshift test reaches, recorded in the test as the difference the
     cap exists for;
  3. the load rises during the cap to one that needs N = 2: after the
     release the cadence settles at 2 within the scenario 2 bound;
  4. the load needs N = 5 during a cap of 4: the cadence is 5, and the
     release leaves it to the upshift test;
  5. cap 30 fps with `N_min` 2, then the cap released: the cadence returns
     to 2; `N_min` lowered while capped does not change the cadence;
  6. the cap value: 60 Hz and 30 fps is 2, 144 Hz and 30 fps is 5, 240 Hz
     and 10 fps is 8, and 120.001 Hz and 30 fps is 4.
- Checks: `erhe_frame_pacing_tests --gtest_filter=<the new cases>` and
  `--gtest_filter=Frame_pacer_claims.c2_*:Frame_pacer_claims.c3_*:Frame_pacer_claims.c23*:Frame_pacer_claims.c25*`
  (the downshift and upshift claims the change touches); the new claim in
  `scripts/frame_pacing_sim.py`. The whole executable and the whole Python
  reference run at the review checkpoint.
- Record in this plan: whether the settle rule was built, with the test
  output that decided it.

### Unit 3: the cap request in `Frame_pacing_observer`

- Scope: `frame_pacing_observer.hpp` / `.cpp`
  (`request_frame_rate_cap(double)`, getters for the requested rate and
  the applied vsyncs, application in `tick()` beside the `N_min` request,
  again after a pacer recreation, one log line per change with the clamp
  of D3 named); a new `test/test_frame_pacing_observer.cpp` and its line
  in `test/CMakeLists.txt`; `doc/erhe/frame_pacing.md` "Key types";
  `CHANGELOG.md`.
- Test cases: a request before the refresh period is known is applied by
  the first `tick()` that creates the pacer; a refresh period change
  (120 Hz to 60 Hz) recreates the pacer and the cap becomes 2; request 0
  releases; the cap and `request_min_vsyncs()` compose.
- Checks: configure again (new source file), build
  `erhe_frame_pacing_tests`, run `--gtest_filter=Frame_pacing_observer*`.

### Unit 4: the editor stamps the event wait and reports the activity

- Scope: `src/editor/editor.cpp` `run()` (stamp `event_wait_begin` / `end`
  on the started frame's record around `poll_events()` when the wait time
  is above 0; the activity override of D6 read in the classification);
  `App_context` (the override, written by MCP on the main thread or
  through the server's main-thread queue - follow how
  `set_frame_pacing_workload` reaches editor state); `src/editor/mcp/`
  (`set_frame_activity_override`, `frame_activity` in
  `get_frame_pacing_status`); the MCP tool list document that names
  `get_frame_pacing_status`; `doc/editor/editor.md` "`run()`".
- `Frame_activity` moves out of the `Editor` class body to a header the
  MCP server can include, if the override needs the type.
- Checks: build the headless editor; launch it with `ERHE_AI_DRIVER=1`
  (wall clock: this check reads wall time), wait for the MCP server
  (`erhe-headless-verify` skill); `set_frame_activity_override` `hidden`,
  then loop on `get_frame_pacing_status` until `frame_activity` is
  `hidden`; `get_frame_pacing_frames` for the newest frames shows an event
  wait near `1 / hidden_fps` and a CPU service time that excludes it;
  override `auto`, status reports `active`. Stop the editor by its pid.
- When the headless device opens no frame records, run the same check on
  the windowed build and say so in the commit message.

### Unit 5: the pacer drives the unfocused cap

- Needs rulings O3 and O4.
- Scope: `src/editor/editor.cpp`: `run()` (the transition call of D5, wait
  time 0 for `unfocused` when the pacer drives the cap), one predicate
  beside `is_frame_pacing_enforced()` for "the pacer drives the cap"
  (tier `full` enforced and not calibrating), the
  `ERHE_DETERMINISTIC_CLOCK` rule of O3 where `power_save` is copied into
  `App_context`; `rate_cap_*` in `get_frame_pacing_status`; the long
  descriptions of `power_save`, `unfocused_fps`, `hidden_fps`
  (`src/editor/config/definitions/window_config.py`) and of
  `frame_pacing_enforce` (`src/erhe/graphics/definitions/graphics_config.py`,
  D7); the benchmark scripts' override of O3
  (`scripts/bistro_frame_bench.py`, `scripts/render_thread_bench.py`,
  `scripts/frame_pacing_live_gate.py`, and any other script that measures
  wall time on a windowed editor - grep for the config override option);
  `doc/editor/editor.md` "`run()`"; `doc/testing.md` "Verify scripts" for
  the O3 rule.
- `is_frame_pacing_enforced()` keeps excluding `hidden` only.
- Checks: build the windowed Vulkan editor and the headless editor.
  Headless (tier without a display refresh, so the event wait is the cap):
  override `unfocused`; status reports `rate_cap_fps` 30, `rate_cap_paced`
  false, and the frames show the stamped wait. Windowed, on a tier W or M
  machine with the display unlocked, wall clock, `power_save` true and
  `frame_pacing_enforce` true through config overrides in a scratch run
  directory: read `vsyncs_per_frame` (call it N0); override `unfocused`;
  loop on the status until `vsyncs_per_frame` equals `rate_cap_vsyncs`;
  capture 200 frames and check the median achieved present interval is
  `rate_cap_vsyncs` periods and no frame has an event wait; override
  `auto`; loop until `vsyncs_per_frame` equals N0; capture 600 frames and
  check the cadence stays. With a locked display the windowed part moves
  to unit 6's gate at the final pass.

### Unit 6: the live gate

- Scope: `scripts/frame_pacing_live_gate.py`: an option
  `--power-save-cycle` that runs the windowed sequence of unit 5 and
  prints, per phase, the cadence, the median and p95 present interval, the
  miss count and the frames with an event wait; exit status non-zero when
  a phase fails. Every wait is a loop on an MCP reply with a timeout
  (`AGENTS.md` "Waiting for the editor"). `doc/testing.md` names the gate.
- Checks: `python3 scripts/frame_pacing_live_gate.py --editor <windowed
  editor> --power-save-cycle` passes on this machine's tier W display, and
  fails when run with `frame_pacing_enforce` false (the event wait is then
  the cap and the cadence does not change) - the gate reports that as
  "not paced", which proves it tests the pacer path.

### Review checkpoint (Fable, medium effort)

After unit 6, on the diff of units 1 - 6. The brief gives the reviewer
this plan and the commit range, not the orchestrator's conclusions, and
asks for:

- D2 in `frame_pacer.cpp`: every read of the floor uses the effective
  floor; the restore cadence cannot go stale (cap applied twice, cap
  lowered, `N_min` changed while capped, swapchain recreation, a variable
  refresh display); the return leaves the backoff state as D2 states;
- the settle rule, when built: that it cannot hide a real overload;
- the editor: no per-frame recompute of the cap, the override cannot
  enable the wait under OpenXR, the record stamped is the started frame's;
- the tests: that case 2 fails without D2 (the control shows it).

Before the review the orchestrator runs the whole
`erhe_frame_pacing_tests` executable and `scripts/frame_pacing_sim.py`,
and builds the OpenGL tree's editor
(tier OFF path of D4). Findings the reviewer explains without running the
code are hypotheses until reproduced.

### Unit 7: documents

- Scope: `doc/editor/editor.md`: a section "Power save" (what the user
  sees: the three activities, the three settings and where they are, the
  rate reached per refresh rate and the limit of D3, where the cap is the
  pacer's cadence and where it is the event wait and what an input event
  does there, OpenXR, scripted runs per O3, that the settings are read at
  startup); `doc/frame_pacing/capability_tiers.md` section 3 (a row "Frame
  rate cap" per tier); `doc/frame_pacing/requirements.md` FR1 (the cap as
  an application command); `doc/frame_pacing/user_interface.md` (the new
  status fields, when the verification window shows them);
  `doc/editor/editor.md` "Clock" when the pause of the simulation while
  hidden is described there.
- The scenario and algorithm text is written in unit 2; this unit checks
  that each fact is stated once and the other documents refer to it.
- Checks: `python3 scripts/check_doc_links.py`; a grep for non-ASCII
  characters in the changed documents.

### Unit 8: enforcement on

- Needs ruling O1 and a passing unit 6 gate.
- Scope: `config/editor/erhe_graphics.json` (`frame_pacing_enforce` true);
  `config/editor/window.json` (`power_save` per O1);
  `doc/plans/open_items.md` (the open item removed; the Work order line
  reduced to the user test below); this plan's status and "State".
- `config/editor/erhe_graphics.json` carries the user's own uncommitted
  edits in the working tree: stage the one line with a patch
  (`git apply --cached`), and leave the file in the working tree as it is.
- Checks: `git diff --cached` shows the one line per config file; a
  windowed start logs the tier and `get_frame_pacing_status` reports
  `frame_pacing_enforce` true.

## Final pass

Run once, after unit 8, on the commits of the series:

1. `erhe_frame_pacing_tests`, whole executable, and
   `scripts/frame_pacing_sim.py`.
2. The editor, `src/example`, `src/hello_swap` and `src/power_deluxe` build in
   the Vulkan tree; the editor builds in the OpenGL tree and the headless
   tree.
3. `scripts/frame_pacing_live_gate.py --power-save-cycle` on the windowed
   Vulkan editor, display unlocked; on macOS the same on the Metal build
   when a session runs there.
4. The frame pacing gate the plans already name for a pacer change:
   `scripts/frame_pacing_live_gate.py` without the new option (steady
   cadence, no regressions against the last recorded run).
5. `ctest` in the tests tree and the MCP server tests
   (`doc/testing.md`), before the push.
6. `python3 scripts/check_doc_links.py`.

## User test

On the machine of the report (120 Hz display, Radeon 890M, Linux), with
the committed configuration:

1. Focused, an open scene: `get_frame_pacing_status` reports 1 vsync per
   frame.
2. Click another window: the editor renders at 30 fps (4 vsyncs); moving
   the mouse over it does not raise the rate.
3. Click the editor: 1 vsync per frame at once, and still after a minute.
4. Minimize and restore; lock and unlock the session.

The report also named frames of over 200 ms for a time after focus
returned, cause not found. When step 3 shows it, capture
`get_frame_pacing_frames` across the focus change
(`scripts/frame_pacing_summary.py --save`) and add the finding to
[frame_pacing.md](frame_pacing.md); it is a separate defect from the
cadence.

When step 3 ends at 2 vsyncs with D2 built, the capture shows which
downshift path fired after the return; that result decides between the
settle rule of D2 and a finding about the load at N = 1 on that GPU.

## Not settled by the planner

- Whether the headless device opens frame time records (unit 4 names the
  fallback).
- Whether the reported machine holds N = 1 after the return: it reports no
  clock ratio, and the probes of the report failed for a reason this plan
  explains only in part (the commanded cadence); the user test decides.
- How the reported session reached the unfocused cap while the committed
  `power_save` is false (a local `window.json`, presumably); it does not
  change the plan.

## State

Rulings O1 - O4 are made ("Rulings"). Units 1 - 6 are built and reviewed (Fable, medium, 2026-12-07). Fixed from
the review: the restore cadence survives a load visit above the cap (a
hitch while unfocused no longer loses the direct return); no restore
cadence survives a release; the miss streak is cleared at the return and
the settle frames stay out of the VRR backlog (new VRR claim, which fails
without it); the event wait is stamped on the frame id read before the
poll; the release wait bound grows with the cadence's period (8 vsyncs at
60 Hz paced at 133 ms with no "release gate capped"); the live gate counts
a missing MCP server, an unsettled focused cadence and a return slower than
8 frames as failures. The status reply names the cap `rate_cap {fps,
vsyncs, paced}` at the top level, not under `pacer` as D6 wrote. Not
changed: an upshift shortly before a cap counts as survived while capped
(the review's low finding 8; the backoff only prices the next probe).
Units 7 and 8 are built: `frame_pacing_enforce` and `power_save` are true in the committed configuration. Final pass (2026-12-07, Linux, windowed Vulkan Debug, Dell at 60 Hz):
`erhe_frame_pacing_tests` 48/48, `scripts/frame_pacing_sim.py` 146/146;
the editor, `example`, `hello_swap` and `power_deluxe` build in the Vulkan
tree, the editor in the OpenGL and headless trees; `--power-save-cycle`
PASS; the plain gate shows N=1 with a short N=2 visit about every 1.8 s
after 2 misses (Debug, while the gate itself fetches 120 frame records
over MCP every 1.2 s; not compared with a build before the series);
`check_doc_links.py` clean. `ctest` and `mcp_server_tests` run before the
push. The user test remains. Editor checks run on the windowed Vulkan editor (user, 2026-12-07: frame pacing does not apply to the headless editor).

Unit 2 built the settle rule of D2: without it
`Frame_pacer_claims.c33_rate_cap_return_on_a_slow_governor` (the C26
governor, clock not reported) fell back to N = 2 after the return
(N values `{1, 2}`); with it the cadence stays at 1. The Python reference
has the same claim (`c33_frame_rate_cap`, 143 of 143 checks).
