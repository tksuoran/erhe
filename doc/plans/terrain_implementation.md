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

### 1 The terrain library

`erhe::terrain` of D1: `Terrain_data` and `Region` (D2), the fills (D3),
the dab operations and `Stroke_record` (D4), `get_height()` and
`get_normal()` at a local position (bilinear over the quad, "outside"
where no quad exists), `build_chunk_mesh()` and the dirty chunk rule (D5),
the region byte form with its reader and writer (D9), an XXH3 hash of all
heights (D10 `terrain_get`).

- New: `src/erhe/terrain/` with its `CMakeLists.txt`, logging category and
  `test/`; its document (D1); its lines in `doc/README.md` (index and
  dependency graph) and `CHANGELOG.md`.
- Gate: `erhe_terrain_tests` passes. Cases: region lookup with negative
  coordinates; quad existence at region borders; flat and noise fill, the
  noise continuous across a region border; each operation's effect and
  returned rectangle, a dab over a region border and over unallocated
  samples; stroke record before / after round trip bit for bit; height and
  normal on a plane; chunk build of a sloped plane (vertex and index
  counts per level, normals, zero errors raised to the increasing floor),
  of a chunk with missing quads, level errors of a known bump, skirt
  triangles present per level; dirty chunk rule at chunk corners; region
  byte form round trip bit for bit and rejection of a truncated or
  mismatched payload.

### 2 The terrain item and its chunks

D6 and D7 without the UI: `editor::Terrain`, `Terrain_system`, the chunk
nodes and meshes with the stored level of detail chain, the shared
material, `update_chunks()`, `Terrain_create_operation`, the click on a
chunk selecting the item, and the MCP tools `terrain_create`,
`terrain_get` and `terrain_get_height` (D10).

- New: `src/editor/terrain/`, `src/editor/mcp/mcp_server_terrain.cpp`,
  `scripts/terrain_verify.py`, the editor feature's document (D1).
- Gate: `scripts/terrain_verify.py --only-create --only-render
  --only-pick`.
  - create: a 2 x 2 region noise terrain reports its settings, 512 x 512
    samples, a chunk count of 64 and a hash that is the same on a second
    run; undo removes it and redo restores the same hash; the terrain is
    listed in the scene's items and its chunks are not.
  - render: `render_scene_image` from a camera above the terrain shows
    terrain colors over most of the image; the draw list statistics or a
    scene query show chunks near the camera at level 0 and far chunks at a
    higher level.
  - pick: MCP `raycast` straight down at three positions hits the terrain
    at the height `terrain_get_height` reports, within 1 mm.

### 3 Regions and the terrain's UI

`Terrain_region_operation`, the MCP tools `terrain_add_region` and
`terrain_remove_region`, creation from the UI (the entry beside the other
scene content creation, with a dialog or defaults for sample spacing,
region size, region count and fill), and the terrain's section of the
Properties window: the settings, the snow height, and a grid of the
region coordinates around the allocated ones where a click adds or
removes a region with the fill chosen there.

- Gate: `scripts/terrain_verify.py --only-regions`: adding a region beside
  a noise terrain raises the sample and chunk counts, the heights along
  the shared border are continuous, removing it restores the earlier
  hash, undo and redo of both restore the hashes; a
  `capture_screenshot` of the Properties window with a terrain selected
  shows the section.

### 4 The terrain tool

D8 and `terrain_stroke` of D10: `Terrain_tool`, `Terrain_tool_config`,
`Terrain_stroke_operation`, the brush drawing, `set_active_tool` with
`terrain`.

- Gate: `scripts/terrain_verify.py --only-sculpt --only-undo`.
  - sculpt: on a flat terrain, a raise stroke of one dab raises the centre
    by strength times the time step and leaves a sample outside the
    radius unchanged; lower mirrors it; smooth lowers the peak of a raised
    bump; flatten brings a noise area to the reference height; `raycast`
    after a stroke hits the new surface; a stroke across a chunk border
    leaves the heights of both chunks' shared samples equal in
    `terrain_get_height` and in `raycast`.
  - undo: one undo after a stroke of many dabs restores the hash from
    before the stroke, redo restores the hash after it, and the undo
    stack shows one entry per stroke.
  - the tool itself: with the tool active, a scripted pointer press, drag
    and release over the terrain (the input path the level tools verify
    script uses) changes the heights under the pointer and records one
    undo entry; a `capture_screenshot` shows the brush circle.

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
  noise terrain at rest and during a stroke of 20 m radius, written into
  the editor feature's document.
- The other targets of `AGENTS.md` "Building" still build.
- "User test" below is brought up to date.

## User test

Written at the final pass: the steps the user walks through windowed, and
the points of the design the user rules on after seeing them (level
switches of D7, the ramp of D5, the tool's feel of D8, Q3 and Q4 of the
requirements).
