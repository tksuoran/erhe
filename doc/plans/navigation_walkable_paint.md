# Navigation mesh: steep ground as an area, a clean terrain border, painted walkability

Status: proposed

The plan for three changes to the navigation mesh over a terrain: polygons
on ground that is too steep to walk, an automatic walkable border that
follows the slope limit smoothly, and a walkability layer the user paints
with the Terrain tool to correct the border. It extends
[../editor/navigation.md](../editor/navigation.md),
[../editor/terrain.md](../editor/terrain.md) "Navigation" and
[../erhe/terrain.md](../erhe/terrain.md).

## What the build does without this plan

`build_navigation_mesh()` gives every input triangle no area and lets
Recast's slope test mark the triangles under `agent_max_slope` walkable. A
triangle without an area makes no spans, so steep ground has no polygons.
On a height field the border of the walkable area is rough for three
reasons: the two triangles of a terrain cell have different normals, so
near the slope limit they are walkable or not cell by cell; the ledge
filter removes spans whose neighbour is more than `agent_max_climb` away,
which follows the voxel columns; the border is eroded by the agent radius
and traced along the voxel staircase.

## Rulings

User, 2026-11-29: "Nav meshes generated from height fields have rough /
irregular borders. Nav meshes do not currently extend to unwalkable areas -
can we extend nav meshes to unwalkable areas - at least where slope is too
steep. We want ability to let user fine tune / cleanup the the walkable
area borders." The questions W1 - W7 were answered with "proceed with your
suggestions" (user, 2026-11-29), so each ruling is the orchestrator's
suggestion, accepted.

- W1: the steep polygons are for display and for editing the border. The
  reachable area, the islands, the queries and the sample points of the
  triangle classification read walkable polygons only.
- W2: ground that is too steep gets polygons. A ledge, a span under a low
  ceiling and the agent radius margin at a wall stay without polygons.
- W3: ground painted Walkable is walkable also where it is steep; the slope
  test and the ledge filter do not remove it.
- W4: the walkable area keeps its agent radius margin against walls and
  against ground painted Blocked, and has none against steep ground: there
  the border is the slope limit.
- W5: terrain only. Other meshes keep the per triangle slope test and get
  no steep polygons (a wall is steep too, and its spans are not ground);
  volumes that mark an area on meshes are later work.
- W6: a paint stroke makes the navigation mesh stale and shows at once in
  an overlay on the terrain; the navigation mesh changes at the next
  build.
- W7: the automatic border on a terrain comes from a slope smoothed over a
  radius that defaults to the agent radius.

## Design

### A1 Areas

- `Navigation_area` (`navigation_build_settings.hpp`): `walkable` (Recast
  area 63, `RC_WALKABLE_AREA`), `forced_walkable` (62) and `steep` (1);
  `RC_NULL_AREA` (0) is "no polygons". `forced_walkable` exists between
  the span fill and the region build only; a polygon is `walkable` or
  `steep`.
- Recast gives two spans of one voxel column that merge (their tops within
  `agent_max_climb`) the larger area id, so a walkable mesh floor lying on
  steep terrain is walkable there. The ids are chosen for that order.
- A polygon carries its area. The Detour polygon flag is 1 for `walkable`
  and 2 for `steep`. `Navigation_mesh`'s query filter includes flag 1 only,
  so `mark_reachable()`, `find_reachable()`, the island fill and the seed's
  nearest polygon search see walkable polygons only (W1). A steep polygon
  has no island and is never reachable.
- The byte form becomes version 3 (the polygon area array); a version 2
  item is refused as any other version is and the scene opens without a
  navigation mesh.

### A2 Terrain spans in the input

- A terrain keeps world axes and unit scale (`doc/editor/terrain.md`: its
  rotation and scale channels are locked), so its samples lie on a grid
  whose up axis is the build's. The tile build therefore writes a
  terrain's spans straight into Recast's height field with `rcAddSpan`,
  one span per voxel column and each with its area, and rasterizes no
  terrain triangle.
- `Navigation_input` holds, beside the meshes, the terrains: per terrain a
  `Navigation_terrain_field` (A4) and its transform to the input's space.
  The meshes are classified by `rcMarkWalkableTriangles` as now, their
  steep triangles without an area (W5).
- A terrain whose up axis in the input's space is not the Y axis (a
  rotated parent node) is left out of the build, counted and named in the
  log and the status as a skipped mesh is.

### A3 Filters and erosion

- `rcFilterLowHangingWalkableObstacles` and
  `rcFilterWalkableLowHeightSpans` run as now.
- `rcFilterLedgeSpans` removes a span beside a drop. A steep span is by
  its nature beside one, so the tile build keeps the area of every span
  that was `steep` or `forced_walkable` before the filter (the areas are
  read before and written back after for those spans) (W2, W3).
- Before the erosion `forced_walkable` becomes `walkable` in the compact
  height field. `rcErodeWalkableArea` measures the distance to spans
  without an area, so it erodes at walls and at Blocked ground and not at
  the walkable to steep border (W4).
- Recast's region builders split regions by area, so the contour between
  walkable and steep ground is a polygon border.
- Limit: two neighbouring voxel columns connect only when their heights
  differ by at most `agent_max_climb`. With the default cell size 0.15 m
  and climb 0.4 m that is a slope of 69 degrees; steeper ground, steep or
  painted Walkable, makes spans without neighbours, which the minimum
  region size drops. The status counts the dropped area so the user sees
  it.

### A4 The walkability of a terrain

All in `erhe::terrain`, a function of the height grid, the walkability
layer (A5) and three numbers (the slope limit, the smoothing radius, the
sample spacing):

- Slope per sample: the gradient by central differences of the heights
  smoothed with a kernel of the smoothing radius; a radius under one sample
  spacing leaves the heights as they are. One value per sample removes the
  two triangles per cell difference.
- Score per sample, `g`: +1 where the layer says Walkable, -1 where it says
  Blocked, else `clamp((tan(limit) - slope) / tan(limit), -1, 1)`.
- `Navigation_terrain_field` is the snapshot a build reads on its
  workers: the height grid, the score per sample and the painted value per
  sample. `sample_navigation_terrain()` returns, for a rectangle of the
  terrain's plane (one voxel column), the lowest and highest height of the
  terrain's level 0 surface over it and the area at its centre from `g`
  interpolated linearly over the surface triangle there: `g > 0`
  `forced_walkable` when the nearest sample is painted Walkable, else
  `walkable`; otherwise no area when the nearest sample is painted
  Blocked, else `steep`. A column over a removed region, or outside the
  terrain, has no span.
- So the automatic border and a painted border are both the zero line of a
  per sample field, read at the voxel cell size: no staircase at the
  sample grid.
- The snapshot and the query allocate nothing per column and are a
  function of their input alone.

### A5 The walkability layer

- One byte per sample beside the heights and the surface map:
  `Walkability::automatic` (0), `walkable` (1), `blocked` (2). A region
  that was never painted holds none.
- It follows the surface map everywhere the surface map goes: region add
  and remove, Upsample (the nearest source sample) and Downsample (every
  second sample), the region byte form (a "Walkability byte form" of its
  own, absent when the region has no painted sample), the container's
  save and open, and the undo of each of those.
- A dab (`Walkability_dab`: centre, radius, shape, the value to write)
  writes the value to every sample the brush shape covers. It has no
  strength and no falloff: the value is one of three.

### A6 The navigation input of a terrain

- The job's main-thread start takes each terrain's
  `Navigation_terrain_field` once (A4) instead of listing its chunks'
  soups; the tile tasks read it. Skirts are not part of the surface, as
  now.
- Navigation settings (the `navigation` struct, a new version):
  `terrain_slope_radius`, meters, default 0.3 (the default
  `agent_radius`); 0 gives the slope of the unsmoothed heights. It is a
  build setting: an edit makes the navigation mesh stale ("settings
  changed").
- Staleness: a walkability stroke's end, its undo and redo call the
  navigation state of the terrain's scene directly ("geometry changed"),
  as a sculpt stroke's end does.

### A7 Painting

- The Terrain tool gets the layer `Terrain_layer::walkability` and three
  operations, each available to either mouse button: Mark Walkable, Mark
  Blocked and Clear Walkability (back to automatic). They read the brush
  radius and shape; the strengths and the palette entry are not shown for
  them.
- One stroke is one undo entry; Escape during a drag takes the stroke off.
  A walkability stroke changes neither the chunk geometry nor the
  collision, so bodies on the terrain stay asleep.
- MCP `terrain_stroke` and `terrain_set_tool_settings` take the three
  operations; `terrain_get_walkability {terrain, position}` returns the
  layer's value and the score `g` at a sample.

### A8 Seeing it

- Navigation mesh visualization: a third mesh "Navigation Mesh Steep"
  (orange fill, dark orange borders) in the navigation layer with its two
  composition passes, drawn when the view's setting is `all`.
- Terrain overlay: the shader debug mode "Terrain Walkability" draws the
  terrain green where `g > 0`, orange where the ground is steep and red
  where it is Blocked, with painted samples at full strength and automatic
  ones dimmed, so a stroke shows on the frame after its dab (W6). The
  first coder of step 4 picks how the per sample values reach the fragment
  shader (a per vertex byte in the chunk's layer weight stream, or a
  texture per terrain) from the chunk vertex format and reports the
  choice.
- `get_navigation_status` and the Properties "Navigation Mesh" row report
  the steep polygon count and area, and the area dropped by A3's limit.

## Build order

One step is one commit and one coder brief
(`doc/agents/orchestration_harness.md`); each diff is reviewed before the
commit. A step runs its own test cases and verify group only.

1. Areas in the navigation build (A1 - A3): spans with areas written by
   `rcAddSpan` from a span source `Navigation_input` holds (a test source
   here, the terrain's in step 4), the steep and forced areas through the
   tile build, the flags and the walkable-only filter, byte form 3. Tests in
   `editor_navigation_tests`: a ramp over the slope limit between two
   floors gives steep polygons that join neither floor's island; a
   forced-walkable ramp of 60 degrees joins them; a blocked patch in a
   floor has the agent radius margin and a steep patch has none; a wall
   gives no steep polygon; the byte form round trip keeps the areas.
2. The steep mesh of the visualization and the status counts (A8, first
   and third bullet). `scripts/navigation_verify.py`, a group of its own.
3. `erhe::terrain`: the walkability layer and its dab, the byte form, the
   resample and region rules (A5), the slope, the score,
   `Navigation_terrain_field` and `sample_navigation_terrain()` (A4).
   Tests in `erhe_terrain_tests`: on a cone of a constant slope ring the
   columns change from walkable to steep within a tenth of a sample
   spacing of the analytic circle; the height range of a column bounds
   the surface over it; a painted disc is Blocked inside and automatic
   outside; a removed region gives no span; the layer round trips and
   resamples.
4. The editor's terrain: the layer in the store and in undo, the
   navigation input from A4 (and the skip of a tilted terrain, A2),
   `terrain_slope_radius`, staleness (A6), the
   three tool operations, MCP (A7) and the overlay (A8, second bullet).
   `scripts/terrain_verify.py --only-navigation`: the walkable border of a
   built navigation mesh over the cone lies within one and a half cells of
   the analytic circle (the same measure at the commit before this plan
   is recorded beside it); the plateau wall has steep polygons; a Blocked
   stroke across a flat field cuts the reachable area in two after a
   build and its undo joins it again; a Walkable stroke up a 50 degree
   slope joins the plateau top to the ground; a stroke makes the mesh
   stale; save, close and open keeps the layer.
5. The user's windowed test, then the final pass (the whole suites and a
   Vulkan validation run with the overlay on).

## User test

Windowed, on a terrain with a sculpted plateau and a seed on the ground:

- Build Navigation Mesh, Navigation Mesh `all`: the plateau wall is
  orange, the ground green, the plateau top magenta; the green border
  along the foot of the wall is a smooth line.
- Terrain tool, Mark Walkable up the wall to the top, build: the top turns
  green. Mark Blocked across the ground, build: the ground beyond the line
  turns magenta, with a gap of the agent radius on each side of the line.
  Clear Walkability over both, build: the first picture is back.
- The Terrain Walkability debug mode shows each stroke as it is painted;
  undo and redo take it off and put it back; the status row says the
  navigation mesh is stale after a stroke.
- Sculpt under painted ground: the paint stays on the samples. Save Scene,
  close and open: the paint is there.

## Later

- Volumes that mark an area on meshes other than terrains.
- A soft painted value in place of the three states, for a border the
  brush falloff shapes.
- More area types (stairs, water) with a traversal cost.
