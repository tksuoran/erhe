# Terrain: changing the resolution of a terrain

Status: in progress

The plan for two operations on an existing terrain: Upsample, which doubles
the sample resolution along both axes, and Downsample, which halves it. It
extends `doc/editor/terrain.md` "Operations" and `doc/erhe/terrain.md`.

## Rulings

User, 2026-11-29: "Add operations to change resolution for existing Terrain
node: Upsample which doubles resolution in both directions, and downsample,
which halves the resolution."

The choices below are the orchestrator's, made to start simple
(`memory-bank/topics/terrain.md`); each is the user's to overrule.

- C1 The terrain keeps its place and extent in the world: the sample
  spacing halves or doubles, the region size in samples doubles or halves,
  and the region coordinates stay as they are.
- C2 Upsample keeps the drawn surface exactly: it adds the samples that
  subdivide the existing triangles. Smoother filters are "Later".
- C3 Downsample keeps every second sample and drops the others, so
  Downsample after Upsample gives back the terrain bit for bit. A filtered
  downsample is "Later".

## Requirements

### S1 The data

- S1.1 `erhe::terrain` makes a resampled copy of a `Terrain_data`:
  the same allocated region coordinates, the sample spacing halved
  (upsample) or doubled (downsample), the region size doubled or halved.
- S1.2 Upsample: new sample (2i, 2j) is old sample (i, j). New sample
  (2i + 1, 2j) is the mean of old (i, j) and (i + 1, j), and (2i, 2j + 1)
  the mean of old (i, j) and (i, j + 1). New sample (2i + 1, 2j + 1) is
  the mean of old (i, j) and (i + 1, j + 1), the two ends of the quad's
  diagonal, so the new triangles lie in the old ones. Where an old
  neighbour is not allocated, the new sample takes the value of the old
  sample it has.
- S1.3 Downsample: new sample (i, j) is old sample (2i, 2j).
- S1.4 The surface map follows the heights: downsample keeps the surface
  sample of (2i, 2j); upsample gives new sample (2i + a, 2j + b), a and b
  in {0, 1}, the surface sample of old (i, j).
- S1.5 Refusals, by one predicate the editor and MCP share
  (`terrain/terrain_settings.hpp`): the new sample spacing and region size
  are valid (`is_valid_sample_spacing()`, `is_valid_region_size()`) and the
  terrain stays within the sample limit of `terrain_create_refusal()`.

### S2 The operation

- S2.1 `Terrain_resample_operation`: one undo step. Execute replaces the
  terrain's data with the resampled copy and keeps the replaced data; undo
  puts it back bit for bit. Neither side copies the samples a second time.
- S2.2 After either side, everything derived from the data is that of a
  terrain created with the new data: every chunk, the collision bodies,
  the height range, the region layout, what navigation and the content on
  the terrain read (`doc/editor/terrain.md` "Collision", "Content on the
  terrain", "Navigation").
- S2.3 Settings that depend on the region size stay valid: the checker
  cells per region side are clamped to the new region size by the
  operation and restored by its undo.
- S2.4 Storage: a save after a resample stores the terrain as it is, and a
  load gives it back (`doc/editor/terrain.md` "Storage"); regions stored
  before the resample are not read as the resampled terrain's.
- S2.5 Stroke operations recorded before a resample stay valid on the undo
  stack: they are undone only after the resample is.

### S3 User interface and scripting

- S3.1 Properties, Terrain group: Upsample and Downsample buttons with
  the current and the resulting sample spacing and region size; a refused
  one is disabled and shows the reason.
- S3.2 MCP `terrain_resample` (terrain, `upsample` or `downsample`),
  refusing with the reason; `terrain_get` reports the spacing and region
  size it already reports.

### S4 Verification

- S4.1 `erhe_terrain_tests`: Downsample of Upsample is the original bit
  for bit, heights and surface map; the upsampled terrain's `get_height()`
  equals the original's at positions inside every triangle, on region
  borders and beside regions that are not allocated; the refusal limits.
- S4.2 `scripts/terrain_verify.py --only-resample`: upsample and
  downsample over MCP with undo and redo (sample hash, chunk count,
  spacing and region size before and after), an image before and after an
  upsample that is equal within the level of detail's tolerance, a box
  resting on the terrain stays at rest over an upsample, save and reload
  after a resample, the refusals, and no error in the log.

## Build order

One step: S1 with S4.1, then S2, S3 and S4.2, and the documents
(`doc/erhe/terrain.md`, `doc/editor/terrain.md`, `CHANGELOG.md`). Opus
coder; the orchestrator reviews the diff.

## Later

- Smooth upsampling (bicubic or Catmull-Rom) and a filtered downsample.
- A resample of a part of a terrain, or to a ratio other than two.
