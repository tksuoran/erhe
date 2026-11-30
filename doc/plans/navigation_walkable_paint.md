# Navigation mesh: steep ground as an area, a clean terrain border, painted walkability

Status: in progress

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
  the rasterization and the region build only; a polygon is `walkable` or
  `steep`.
- Recast's rasterization gives two spans of one voxel column that merge
  the largest area id when their tops are within `agent_max_climb`, and
  the upper span's area otherwise. So where a walkable and a steep
  triangle meet in one column within the climb the column is walkable. The
  ids are chosen for that order.
- A polygon carries its area. The Detour polygon flag is 1 for `walkable`
  and 2 for `steep`. `Navigation_mesh`'s query filter includes flag 1 only,
  so `mark_reachable()`, `find_reachable()`, the island fill and the seed's
  nearest polygon search see walkable polygons only (W1). A steep polygon
  has no island and is never reachable.
- The byte form becomes version 3 (the polygon area array); a version 2
  item is refused as any other version is and the scene opens without a
  navigation mesh.

### A2 Per triangle areas in the input

- `Navigation_input` holds, per input mesh, an optional array of one
  `Navigation_triangle_area` per triangle: `walkable`, `forced_walkable`,
  `steep` or `blocked`. A mesh without the array is classified by
  `rcMarkWalkableTriangles` as now, its steep triangles without an area
  (W5).
- A mesh with the array skips Recast's slope test: the areas are the array's,
  `blocked` as `RC_NULL_AREA`.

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
- The erosion measures the distance to a span without an area or without
  a connection, so steep ground is eroded at its own outer border, and
  walkable ground has a margin where the steep ground beside it is too
  steep to connect (next bullet).
- Limit: two neighbouring voxel columns connect only when their heights
  differ by at most `agent_max_climb`. With the default cell size 0.15 m
  and climb 0.4 m the bound is 69.4 degrees; with the span tops rounded to
  cell heights a forced-walkable ramp connects up to 68 degrees
  (measured). Steeper ground still connects along its level lines, so it
  leaves strips one cell wide or nothing. The minimum region size adds up
  touching regions of every area, so a small steep patch beside a large
  walkable region is kept.

### A4 and A5 The walkability of a terrain and its layer

Built: `doc/erhe/terrain.md` "Walkability layer", "Navigation triangles"
and "Border accuracy". What the editor steps build on:

- `make_navigation_triangles()` writes welded positions in the terrain's
  local frame, indices and one `Walkability_area` per triangle (blocked,
  steep, forced_walkable, walkable), which the editor maps one to one to
  `Navigation_triangle_area`.
- The slope is of heights smoothed by a Gaussian of the smoothing radius
  as its standard deviation; a radius under one sample spacing smooths
  nothing.
- The zero line lies within 0.05 sample spacings of the true border on a
  quad's x and z edges and within 0.15 on its diagonal (a ring of constant
  slope, no smoothing); smoothing moves the line inward on a curved
  border (0.11 spacings at a radius of 1 m, 0.24 at 2 m).
- Ground painted Blocked beside automatic steep ground has no zero line
  between them, so the Blocked area reaches up to one cell into the steep
  ground.
- An Upsample moves a painted border a quarter of the old sample spacing
  toward +x and +z, as it moves the surface map's.
- `Walkability_field` gives the slope and the score per sample, for the
  MCP query and the overlay.

### A6 The navigation input of a terrain

- The job's main-thread start asks each terrain for its navigation
  triangles once (A4) instead of listing its chunks' soups; the worker
  transforms them as any mesh's. Skirts are not part of them, as now.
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

Steps 1 to 3 are built: the areas in the navigation build (A1 - A3,
`doc/editor/navigation.md` "Areas"), the terrain library's layer and
navigation triangles (A4, A5), and the editor's terrain as navigation
input with the layer in the store and undo, the steep mesh, the steep
status and MCP strokes (`doc/editor/terrain.md` "Walkability" and
"Navigation", `doc/editor/navigation.md` "Input" and "Staleness").
Measured on a bell of at most 60 degrees: the walkable border lies
within 1.6 cells of the slope-limit circle (rms 0.9), against 6.2 (rms
3.2) from the chunk triangles. Not built: the count of the area A3's
limit drops (Recast does not report it).

Step 4 is built too: the Terrain tool's three operations and the
Terrain Walkability overlay, shader debug mode 43 (`doc/editor/terrain.md`
"Terrain tool" and "Walkability", `doc/erhe/shader_variants.md`), and a
terrain's staleness as its navigation content hash, so the undo of a
sculpt, walkability or region change ends it and a stored navigation mesh
over a terrain opens current (`doc/editor/navigation.md` "Staleness").

The overlay's class is built only while a view of the scene shows mode 43
(a per scene view count in `Terrain_system`, kept at the views' debug mode
and scene change sites; a mode 43 capture counts for its lifetime).
Measured on 1024 x 1024 samples without a palette: GPU vertex memory
161.8 MB off and 189.4 MB on, turning it on 1.74 s, an `agent_max_slope`
edit with it off 4 ms and no rebuild. Not exercised: the headset view's
path. A hidden viewport window in mode 43 keeps the class built.

The whole suites ran after step 4 (2026-11-29, the headless Vulkan
Release tree): the build of every target clean; `ctest` without the gpu
and editor labels 3248 of 3248, `-L editor` 108 of 108, `-L gpu` 4 of 5
(the known RADV failure); `scripts/terrain_verify.py` whole 610 of 610
(after the Hotbar's quad is given back at a scene close); navigation 76 of
76, level_tools 2461 of 2461 and the other verify scripts as in the
terrain final pass. A Vulkan validation run with the overlay on showed no
error.

Step 5 is built too: polygon painting ("Polygon painting", P1 - P8), the
Navigation Paint tool, the `blocked` polygon area, MCP `navigation_paint`
and the Terrain tool without walkability operations
(`doc/editor/navigation.md` "Painting", `doc/editor/terrain.md` "Terrain
tool"). The byte form stays version 3: a painted area and its flag are in
the tile data and the polygon arrays it already holds.

Step 6 is built too: the span tops ("Span tops"), the setting
`keep_span_tops` and the "Navigation Span Tops" visualization
(`doc/editor/navigation.md` "Span tops" and "Visualization").

7. The user's windowed test ("User test"); a fix it leads to runs its own
   group, and the whole suites run again only when such a fix touches
   shared code.

## State on 2026-11-30

Built and committed on the branch `terrain`, unpushed: the brush radius
down to 0, the visualization's depth bias, polygon painting, the span
tops, and the mouse wheel direction setting with the macOS Shift + wheel
step (`doc/editor/input_bindings.md` "Mouse wheel direction"; the user
tested the wheel windowed: "works ok").

Run per unit on the headless Metal Debug tree only: `editor_navigation_tests`,
`scripts/navigation_verify.py` (108 of 108 after the span tops), the
`--only-navigation` and `--only-walkability-tool` groups of
`scripts/terrain_verify.py` (with a longer MCP request timeout,
`doc/plans/open_items.md` "Verify scripts").

For the final pass, not run yet: the whole of `scripts/terrain_verify.py`
(its radius refusal check sends -0.2 since the radius limit is 0), `ctest`,
the GPU unit tests (`erhe_scene_renderer_gpu_tests` compiles with the
depth pull, never run), the Vulkan and OpenGL builds, the windowed Debug
tree, a headset view of the depth pull.

Open with the user: the windowed test of the Navigation Paint tool, the
depth bias and the span tops ("User test"); whether the terrain's
walkability layer is removed ("Polygon painting", open point); whether a
Clear during an open paint stroke is refused (it makes the stroke's undo a
logged no-op).

## User test

Windowed, on a terrain with a sculpted plateau and a seed on the ground:

- Build Navigation Mesh, Navigation Mesh `all`: the plateau wall is
  orange, the ground green, the plateau top magenta; the green border
  along the foot of the wall is a smooth line.
- Navigation Paint tool (hotbar), Navigation Mesh `all`: a left drag
  (Mark Walkable) up the orange wall turns its polygons green at once and
  the plateau top with them; a right drag (Mark Blocked) across the ground
  turns the polygons under the brush red and the ground beyond the line
  magenta at once. Mark Steep on a button paints orange. The status row
  counts the blocked polygons and does not say stale.
- Shift + wheel sets the brush radius down to 0, where a click paints the
  polygon under the pointer; Escape during a drag takes the stroke off;
  undo and redo take a stroke off and put it back, one entry per drag.
- Save Scene, close and open: the paint is there. Build Navigation Mesh
  after a geometry change: a new mesh without the paint.
- The Terrain tool's operation combos list no walkability operation.
- Properties > Navigation > Keep Span Tops on: the status row says stale
  (settings changed); Build Navigation Mesh: the row names the span tops
  kept. Debug Visualization > Navigation Span Tops: level quads over the
  terrain, blue on walkable ground, yellow on the steep wall, grey at the
  terrain's edge, every other cell height darker; from a low view they sit
  as a staircase just above the surface, under the translucent polygons. A
  paint changes the polygons and leaves the span tops as they are. Keep
  Span Tops off and a build: the span tops are gone.

## Polygon painting

User, 2026-11-30: "Navigation paint tool should not paint to height map,
it should operate on the navmesh polygons produced by Recast - user should
be able to a) paint polygons as walkable, not walkable etc. - the user do
not need to survive nav mesh rebuild for now, that is future work." The
rulings P1 - P8 are the orchestrator's, made on that request; the user
reviews them at the windowed test.

- P1: a tool of its own, Navigation Paint, changes the area of polygons of
  the scene's installed navigation mesh. Each mouse button has one of three
  operations: Mark Walkable, Mark Blocked and Mark Steep.
- P2: the Terrain tool has no walkability operations (A7's three are taken
  off the tool, its settings and `terrain_set_tool_settings`; the A7 and
  A8 text above describes the step 4 build). The
  terrain's walkability layer, its storage, the overlay and the MCP
  `terrain_stroke` operations stay as they are until the user rules on
  them (open point below).
- P3: the brush is a radius around the pointer's position on the scene
  content: every polygon with a point within the radius is painted; with a
  radius of 0, the polygon under the pointer.
- P4: a paint shows at once: the polygons' areas and Detour flags, the
  islands, the flood from the installed seeds, the totals, the status text
  and the visualization follow at each dab that changes a polygon. A paint
  does not make the mesh stale. A build makes a new mesh without the
  paint; a flood alone keeps it.
- P5: a third polygon area, `blocked`: no island, never reachable, found
  by no query; drawn red when the view's setting is `all`.
- P6: one stroke is one undo entry. Its undo and redo apply while the mesh
  they were painted on is installed and do nothing (one log line) after a
  build replaced it.
- P7: Save Scene stores the installed mesh with its painted areas, as it
  stores any installed mesh, so a reopened scene shows them.
- P8: MCP `navigation_paint` paints as a stroke of the tool does;
  `get_navigation_mesh`, `get_navigation_status` and
  `get_navigation_summary` report the blocked polygons.

Open point for the user: whether the terrain's walkability layer (A4, A5,
A7's MCP strokes, A8's overlay) is removed, or kept as the way a paint
survives a build later.

## Span tops

User, 2026-11-30, asked whether Recast's voxelization can be visualized "to
see how it matches with the height field", then ruled: "Make the 'Keep span
tops' a navigation setting, and add debug visualization for the span top".
Two choices were accepted ("Choices ok as is"): the setting defaults to off,
since keeping the spans of every tile is heavy on a large terrain; toggling
it makes the navigation mesh stale ("settings changed") like the other build
settings, so the span tops appear at the next build.

Built as `doc/editor/navigation.md` "Span tops" describes: the spans after
the span filters, every area including none, a 16-bit word a span; the
visualization merges them into rectangles per tile. Not built: the compact
height field, the contours, a rebuild of one tile on demand, saving the span
tops.

## Later

- Terrain spans written straight into Recast's height field (`rcAddSpan`,
  one span per voxel column from a snapshot of the terrain) in place of
  splitting and rasterizing the terrain's triangles. A terrain keeps world
  axes and unit scale, so only one tilted by a parent node would need the
  triangle path (user, 2026-11-29: "keep the direct to recast height
  field as future work for now").
- Volumes that mark an area on meshes other than terrains.
- A soft painted value in place of the three states, for a border the
  brush falloff shapes.
- More area types (stairs, water) with a traversal cost.
