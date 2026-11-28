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
steps 2 to 4, the terrain item with its chunks, its regions, its UI and
the terrain tool (`doc/editor/terrain.md`).

### 5 Storage

D9: `Open_mode::authoring_read_write`, the item kinds, the terrain store
in `src/editor/terrain/terrain_store.{hpp,cpp}`, the save and open hooks,
the dirty region set.

- Gate: `erhe_asset_store_tests` cases of the new mode (creates when
  absent; a file of another format version or a non-container file fails
  to open and keeps its bytes); `scripts/terrain_verify.py --only-save`:
  save, close and reopen a scene with a sculpted terrain gives the same
  hash and settings; the glTF file names no terrain and no chunk mesh; a
  second save after one stroke rewrites only the regions the stroke
  touched (read from the container's item list); removing a region and a
  terrain and saving removes their items; save to a second path writes a
  complete container there; a scene without terrain makes no container.
- `CHANGELOG.md` and `doc/erhe/asset_store.md` carry the new mode and
  kinds.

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

Written at the final pass: the steps the user walks through windowed, and
the points of the design the user rules on after seeing them (the ramp of D5, the tool's feel of D8, Q3 and Q4 of the
requirements).
