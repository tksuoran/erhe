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
- In a fast build-and-test round the user tests every change himself
  right away: "skip testing, I'll test myself" (user, 2026-11-29). The
  coder then makes the editor compile, runs only fast unit tests of its
  own change, writes the verify checks without running them, and commits
  on its worktree branch; the orchestrator cherry-picks and says plainly
  what was not run. The unrun checks are listed for the final pass
  (`doc/plans/terrain_design_2_3.md` "State on 2026-11-29").
- The user may ask for a change "yourself, no additional agent" (user,
  2026-11-29, the shader debug modes and the per button tool settings):
  the orchestrator then edits the main checkout directly.
- While the user builds and runs the editor from the main clone, coders
  work in a worktree with its own build tree ("if you use worktree then
  you can code", user, 2026-11-29); the main clone's sources change only
  by a cherry-pick, which the orchestrator announces since it makes the
  user's next build incremental over new sources.
- When the Fable reviewer is not available (the usage limit, 2026-11-29)
  the orchestrator reviews the diff itself: "use opus coder, you review
  yourself" (user, 2026-11-29).
- The user answers a plan's questions in one line ("proceed with your
  suggestions"): write the plan's questions with a recommendation each.
- The orchestrator applies a review's last small fixes itself when the
  coder is out of context, reruns the step's group and says in the report
  that the change was not reviewed again.

- For a list of requested changes the orchestrator makes the small ones
  itself and gives each larger one to an Opus coder, reviewing the diff
  itself: "Use opus coder, you review" and "Small code changes you can do
  yourself" (user, 2026-11-30). Rulings the request leaves open go into
  the plan with the orchestrator's choice, for the user to review at the
  windowed test.
- For a windowed test the user asks for the Metal 4 Release editor
  (`build_xcode_metal4`, 2026-11-30).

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

- A brief for a step that adds or widens a Properties row names
  `--only-regions` among its runs: two coders in a row left it out and the
  Terrain group's rows pushed the region grid out of the pane (found at
  the review on 2026-11-29). New rows go at the end of the group, below
  the grid.
- Two coders in two worktrees edit shared files safely only while their
  edits land in different places: units that both add a Terrain tool
  operation or setting (a config version bump, a Tool Properties row, a
  `terrain_stroke` argument, a verify group) conflict in eight files
  (tint against content follow, 2026-11-30). Run one such unit at a
  time; when two were built anyway, a fresh coder rebases the later
  commit in its worktree, keeps both sides and runs both units' groups.
  The merged `main` is compiled once afterwards.
- A coder's design that reads right can rest on a wrong premise about the
  existing code (chunk texcoords restarting at 0 per region, which would
  have put a texture seam on every region border): the brief's "check the
  design against the code and report where it does not hold" is what made
  the coder find it.
- A fold in a multi-level solver came from the level scheme (an odd grid
  side coarsened to cover one cell more than the fine grid), not from the
  step control: ask for the stage that first shows the defect before
  asking for a guard.

- A worktree moved to a new head (`git checkout -B`) still holds the
  editor built at the old one: a brief for a verify or validation run
  names the rebuild as its first step (a stale binary gave a false save
  failure in the final pass of 2026-11-29).
- Two coders that both run the whole of a group fix the same wrong check
  twice (the checker tone): give a shared check to one brief only, and
  drop the second commit at the cherry-pick.
- A coder that waits only for the other worktree's editor still overlaps
  its builds, and a loaded machine times out MCP calls: the wait pattern
  covers the other worktree's build tree and sources
  (`<worktree>/(build_|src/)` with a bracketed character).

- A group appended to `scripts/terrain_verify.py` goes before the uv
  group, which stops the shared editor at its end: a group after it runs
  alone and never in a whole run.
- A coder that keeps derived data "always current" for a debug view puts
  its cost on every user of the feature: ask for the cost measured against
  the commit before, and gate the data on its use when it is above a
  tenth (the walkability overlay, 2026-11-29).
- Planner agents (read-only) write a requirements document's text with
  the options and a recommendation per question; the orchestrator checks
  the names it cites against the code and writes the file.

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
