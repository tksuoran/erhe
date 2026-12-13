# Terrain: build order of the minimum viable product

Status: in progress
Harness: none stated; the session that resumes this plan assigns the coding model of each unit (`doc/agents/orchestration_harness.md`).

The steps that build increment 1 of `doc/plans/terrain.md` by the design
`doc/plans/terrain_design.md` (D-numbers). One step is one commit and one
coder brief (`doc/agents/orchestration_harness.md`); each diff is reviewed
by a review agent before the commit. A done step is removed from "Steps"
and what it built is described in the library's and the editor feature's documents (D1).

## Steps

All steps are built: step 1, the `erhe::terrain` library
(`doc/erhe/terrain.md`), steps 2 to 5, the terrain item with its chunks, its
regions, its UI, the terrain tool and the storage, and step 6, the final
pass with the measured working size of T1.4 (`doc/editor/terrain.md`).
What stays open is the user's rulings below.

## User test

The user tests the built steps windowed. To look at:

- Create window, Terrain form: a terrain of a few regions, flat and from
  noise.
- The terrain item: select by a click on the terrain, move, hide, rename,
  delete and undo.
- The look: with the viewport's Shader Debug None the terrain is lit by
  the scene's lights in the colors of its height and slope ramp and
  receives shadows; Shader Debug Terrain Checker shows the region UV
  checker.
- Properties, Terrain group: the region grid (add with a click, remove
  with two), the snow height, the checker cells (seen in the Terrain
  Checker view).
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

Open notes of the reviews:

- The rollback of a hot journal at the open applies to a foreign scene's
  container too (an open for writing is what rolls it back).
- A USD-backed scene refuses terrain creation; the refusal is not covered
  by the verify script (the Linux headless tree has no USD library).
- No check drives two Properties surface edits queued before either runs
  (it needs a save hold between two releases); `Terrain_surface_operation`
  carries only the changed field, which is what keeps both.
