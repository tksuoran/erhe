# Terrain: build order of the minimum viable product

Status: in progress

The steps that build increment 1 of `doc/plans/terrain.md` by the design
`doc/plans/terrain_design.md` (D-numbers). One step is one commit and one
coder brief (`doc/agents/orchestration_harness.md`); each diff is reviewed
by a review agent before the commit. A done step is removed from "Steps"
and what it built is described in the library's and the editor feature's documents (D1).

Each step is checked with its own test cases and verify groups; step 6
runs the whole suites (`AGENTS.md` "When to run the slow test suites").
Builds and runs use the Linux headless Vulkan tree
(`doc/agents/linux.md`).

## Steps

Step 1, the `erhe::terrain` library, is built (`doc/erhe/terrain.md`), and
steps 2 to 5, the terrain item with its chunks, its regions, its UI, the
terrain tool and the storage (`doc/editor/terrain.md`).

Step 6 starts after the user's manual test of what is built ("User test").

### 6 Final pass

- The whole of `scripts/terrain_verify.py`, `erhe_terrain_tests`,
  `erhe_asset_store_tests`, the editor unit tests and the verify scripts
  that exercise what the steps touched (`level_tools_verify.py` for
  placement on surfaces, `navigation_verify.py` for the save hooks),
  `ctest`.
- A run of the editor under Vulkan validation with a terrain created and
  sculpted (`memory-bank/local/context.md` gives the environment).
- The working size of T1.4 measured: frame time with a 1024 x 1024 sample
  noise terrain at rest and during a stroke of 20 m radius (on a 512 x 512
  sample terrain the Release headless build measures 5 ms at rest and a
  13 ms median during the stroke, about 7 ms per rebuilt chunk), written into
  the editor feature's document.
- The other targets of `AGENTS.md` "Building" still build.
- "User test" below is brought up to date.

## User test

The user tests the built steps windowed before the final pass. To look at:

- Create window, Terrain form: a terrain of a few regions, flat and from
  noise.
- The terrain item: select by a click on the terrain, move, hide, rename,
  delete and undo.
- Properties, Terrain group: the region grid (add with a click, remove
  with two), the snow height, the checker cells.
- The Terrain tool in the hotbar: a left drag applies the operation
  (raise, lower, smooth, flatten), a right drag the opposite of raise or
  lower while Alt + right drag still orbits the camera, Shift and the wheel
  for the radius, Escape during a stroke, undo and redo of strokes.
- Save Scene, close, open: the terrain comes back as sculpted;
  `<scene file name>.erhe_terrain` is beside the scene file.
- Kit pieces placed on the terrain: a shape dragged from the Level Kit
  window previews and lands on the surface under the pointer, flat or
  sculpted (`scripts/terrain_verify.py --only-place`). Foliage placed on
  the terrain is not verified by a script yet; increment 2 owns it.

For the user to rule on after the test:

- Q4 of the requirements (any number of terrains, translation only).
- The Terrain Checker debug view of D5 (`doc/erhe/shader_variants.md`
  "Terrain checker": the Checker Cells setting, default 16 per region side, the
  V.N ramp from 0.3, the 25 % tint)
  and the tool's feel of D8 (defaults: radius 20 m, strength 5 m/s, falloff
  0.5).
- The largest brush radius: at 200 m a dab rebuilds up to 49 chunks at
  about 7 ms each.
- Opening a scene builds every chunk on the main thread: 1.6 s for 1024 x
  1024 samples.
- A refused or failed terrain store is shown as an error line in the log,
  as a failed scene save is.
- A scene file renamed without its container opens without terrains and
  without a message; a marker in the scene file would report it, and G3
  rules out an extension for terrain.
- The default window size is 2304 x 1440 (`config/editor/window.json`).

Open notes of the reviews, for the final pass:

- The journal warning of the terrain store names every `-journal` file as
  an unfinished save, also one that is not hot; the rollback at open
  applies to a foreign scene's container too.
- A `Terrain_surface_operation` holds the whole surface (snow height and
  checker cells) captured when it is queued: two Properties commits queued
  before either runs (behind a save hold) make the second write the first
  one's field back. Building the after side in `execute()` from the one
  changed field closes it.
- `scripts/terrain_verify.py --only-render` renders with shader debug 39
  since the checker became a debug mode; the group has not been run since
  (its tone thresholds were set through the lit path's exposure) and it
  has no check of the lit terrain (lights and shadows received).
- No check proves that a checker cells edit rebuilds no chunk; the reply
  of `terrain_set_surface` needs a rebuilt chunk count for it.
- The compressed region layout is rebuilt in quadratic time when every
  region is isolated.
- A USD-backed scene refuses terrain creation; the refusal is not covered
  by the verify script (the Linux headless tree has no USD library).
