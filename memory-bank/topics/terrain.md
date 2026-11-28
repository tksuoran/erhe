# Terrain

Working notes for terrain work. The requirements, design, build order and
user test are `doc/plans/terrain.md`, `doc/plans/terrain_design.md` and
`doc/plans/terrain_implementation.md`; the code's behavior is
`doc/erhe/terrain.md` and `doc/editor/terrain.md`.

## How the user wants the work run

- Requirements first, iterated with the user as rulings (G-numbers with the
  user's words and date); design and build order only after that. The user
  answers by question number, briefly.
- Start very simple and improve only when the user asks (user, 2026-11-28,
  on the surface material model; applied to the whole increment).
- Coding goes to an Opus coder agent and each diff to a Fable reviewer
  agent at medium effort (user, 2026-11-28). An agent is reused for the
  next unit only below 50% context; fix rounds of a unit go back to its
  coder.
- The user tests windowed by hand before a plan's final pass and gives
  feedback in a fresh session.
- For screenshots of docked panes, make the window bigger in
  `config/editor/window.json` rather than scrolling (user, 2026-11-28).
- Heavy verification (whole suites, the Vulkan validation run,
  measurements) runs once, after everything of a round is built and the
  user has tested it; a step runs its own group only. The user may ask
  for a feature built with no editor-driven check at all and test it
  first (user, 2026-11-29, height blending): the review is then a read
  plus unit tests, and a GPU unit test that compiles the shader variant
  stands in for the editor run.
- A design choice a review forces mid-build is made, written into the plan
  and told to the user with the alternatives, not parked as a question
  (the height share rule of height blending, 2026-11-29).
- The orchestrator applies a review's last small fixes itself when the
  coder is out of context, reruns the step's group and says in the report
  that the change was not reviewed again.

## Review workflow traps

- A reviewer that probes the built editor over MCP finds what a diff read
  does not: every step of the first increment needed two or three review
  rounds, and each round's must-fix items were reproduced live (a crash on
  cut and paste, chunks editable by id, stored data lost by a save).
  Brief the reviewer to probe, and name the data-safety or regression
  question of the step.
- A rework can introduce its own defects (the first fast raytrace path
  made chunks targets of the viewport full-build request; a skirt
  tolerance rejected hits far from the origin). Send every rework to
  review, also a small one.
- Ask a coder for a measurement with the cause located before asking for
  an optimization: stack sampling showed 83% of a chunk rebuild was the
  Geogram conversion feeding the BVH, and the fix was one library entry.
- Verify checks pass vacuously more often than expected (`all()` over an
  empty list, a color test that accepts black, a refusal check that
  accepts "nothing to store"). Ask the reviewer whether each check can
  fail.
- Scene content made of child nodes is reachable by every tool that takes
  an item id. Sealing parts and one shared refusal predicate
  (`read_only_part_refusal()`) closed it; a new by-id MCP tool has to ask
  that predicate.

- A reviewer given the coder's own claim that something cannot be tested
  ("no MCP tool makes a texture") checks the claim: it was false, and the
  textured layer path had no check.
- A coder copies the nearest pattern also where its reason does not hold
  (sliders applying on release, copied from a row that rebuilds). Ask the
  reviewer what the copied pattern was for.
- `Imgui_windows::flush_queue()` runs its queue last in, first out: two
  callbacks queued in one frame run in reverse.
- A step that adds Properties rows runs `--only-regions` (the region grid
  is clicked by position) besides its own group.

## Verify script traps

- `scripts/terrain_verify.py` groups: create, render, pick, query, collision, regions,
  sculpt, undo, save, place, navigation, surface (palette, rule and painting). The shared `Editor` launcher turns LOD selection
  off; the render group turns it back on.
- The first hover of a scene's viewport starts the Level Kit thumbnails,
  which log an unrelated "Background apply" warning; the script settles
  that work before a log scan.
- Save timings measured under `/tmp` are tmpfs timings on Linux; measure
  on a disk directory.
- After `set_active_tool` the Hotbar's rendertarget nodes outlive a scene
  close (`doc/plans/open_items.md`): a group that drives a tool and closes
  scenes filters those `scene-close leak` lines in its log check.
- The Linux headless tree has no USD library, so the USD refusal of
  terrain creation has no check.
