# Terrain: design of the minimum viable product

Status: in progress

The design of increment 1 of `doc/plans/terrain.md` (T-numbers, rulings
G1 - G12, open point Q4). The build order is
`doc/plans/terrain_implementation.md`. Where a requirement's open point is
not ruled, the design follows the proposal stated there.

D-labels are cited from the code and the briefs and keep their meaning.

## D1 Two layers

- `erhe::terrain` (`src/erhe/terrain/`, its document is `terrain.md` under `doc/erhe/`) is
  the terrain itself as data and arithmetic: the sample grid and its
  regions (D2), fills (D3), brush operations and the stroke record (D4),
  height and normal queries (interpolated over the two triangles the chunk
  mesh draws a quad with, so a query and a ray hit agree), the chunk mesh
  builder (D5), the byte form of a region (D9). It links `glm`,
  `erhe::hash`, `erhe::log` and `erhe::verify` only, runs
  on any thread that owns the data, and is covered by `erhe_terrain_tests`.
- `src/editor/terrain/` (its document is `terrain.md` under `doc/editor/`) puts a terrain
  into a scene: the `Terrain` item (D6), the chunk meshes (D7), the
  `Terrain_tool` (D8), the operations, the store (D9), the MCP tools (D10).

## D2 Data

- A terrain has a sample spacing in metres (0.25 to 16, default 1) and a
  region size in samples (64, 128, 256, 512 or 1024; default 256); both
  are fixed when the terrain is created.
- A sample has integer coordinates (i, j) on an unbounded grid; its local
  position is (i * spacing, height, j * spacing). The region of a sample
  is (floor(i / region size), floor(j / region size)).
- `Terrain_data` owns a sparse map from region coordinate to `Region`; a
  `Region` owns region size squared `float` heights in metres, row major
  with j as the row.
- A quad (i, j) spans the samples (i, j), (i + 1, j), (i, j + 1) and
  (i + 1, j + 1) and exists when all four are allocated. Two neighbour
  regions therefore join without a seam, and a lone region of N samples
  per side draws N - 1 quads per side.
- Every operation on `Terrain_data` takes sample coordinates or local
  positions in metres; the editor layer converts world positions with the
  terrain item's transform (T1.3).

## D3 Fills

A new region is filled flat at a given height, or from fractal noise:
octaves of `glm::simplex` over the sample's local position, with an
amplitude in metres, a feature size in metres (the wavelength of the
first octave), an octave count (default 6, each octave half the amplitude
and half the wavelength) and a seed. The noise is a function of the local
position, so regions filled with the same parameters join continuously.

## D4 Brush operations and the stroke record

- A dab is one application of a brush at a local position: centre (x, z),
  radius in metres, strength, falloff in 0..1 (the share of the radius
  over which the weight falls from 1 to 0 by smoothstep; 0 is a hard
  edge).
- The operations: `raise` and `lower` add or subtract `strength * weight *
  dt` metres (strength in metres per second); `smooth` moves a sample
  toward the mean of its 3 x 3 neighbourhood by `weight * min(1, strength
  * dt)`; `flatten` moves it toward the stroke's reference height by the
  same share. The reference height is the height under the first dab.
- A dab touches allocated samples only and returns the rectangle of
  samples it changed.
- `Stroke_record` holds the heights before and after a stroke, per tile of
  32 x 32 samples: a dab copies a tile's heights into the record the first
  time the stroke touches the tile; `finish()` copies the same tiles'
  heights after the stroke. `apply_before()` and `apply_after()` write one
  side back and return the changed rectangles. This is the undo payload
  (T4.5), sized by the area a stroke touched.

## D5 Chunk meshes

- A terrain is drawn as chunks of 64 x 64 quads aligned to the sample grid
  (chunk (cx, cz) covers quads 64 * cx .. 64 * cx + 63). A chunk exists
  while at least one of its quads exists; quads that do not exist are left
  out of its index lists.
- `build_chunk_mesh()` fills caller-owned buffers: one vertex per sample
  of the chunk (65 x 65) with position, normal, color and region UV, and one
  triangle index list per level of detail.
- Normals come from central differences of the heights, reading across
  chunk and region borders, so shading is continuous over them (T3.4).
  At the edge of the allocated area the difference is one sided.
- Color is the fixed ramp of increment 1: a slope term (flat to steep:
  grass green to rock grey, between 25 and 45 degrees) and a height term
  (snow white above a height the terrain item holds, default 120 m,
  blended over 10 m). The surface draws a gray checkerboard of a set number
  of cells per region side (default 16) in region UV, shaded by V.N without scene lights, with the
  ramp as a slight tint (the terrain checker shading model,
  `doc/editor/terrain.md` "The terrain item").
- Levels of detail: level k draws the chunk with a sample stride of 2^k,
  k = 0 .. 4 (64, 32, 16, 8 and 4 quads per side). All levels index the
  same vertices. The error of level k is the largest vertical distance
  between level k's surface and the level 0 samples, in metres, raised
  where needed to keep the errors positive and strictly increasing (the
  rule of `erhe::primitive::validate_stored_lod_chain`).
- Cracks between neighbour chunks at different levels are covered by
  skirts: a second ring of vertices under the chunk's border samples,
  lowered by twice the chunk's largest level error plus one sample spacing, and
  per level a strip of triangles from the border to the ring at the
  level's stride.
- A changed sample rectangle dirties every chunk that holds one of its
  samples or one of its neighbours (the normals of the neighbours change).

## D6 The terrain item

- `editor::Terrain` is a typed prim of the editor (the template is
  `editor::Joint`, `src/editor/scene/joint.hpp`) that is a transform node:
  it has a type bit, a label and an icon of its own, is listed in the item
  tree, and is selected, renamed, hidden, moved and deleted with the
  editor's item operations (T1.1). It owns its `Terrain_data`, the snow
  height of D5 and its dirty region set (D9).
- A terrain keeps world axes: its node's rotation is identity and its
  scale is one; the transform tools and the Properties window edit its
  translation only (Q4). A scene holds any number of terrains.
- The item carries `Item_flags::session_only`, so the glTF and USD
  exporters leave it and its chunks out (G3); the terrain store (D9)
  persists it.
- A per-scene `Terrain_system`, owned by the `Scene_root` beside
  `Joint_system`, lists the scene's terrains (registered and unregistered
  through `Scene_root::register_node` / `unregister_node`, on the main
  thread) and answers
  "which terrain owns this mesh".
- A terrain and its parts are one unit: every descendant of the terrain
  item (the `chunks` node, the chunk nodes and meshes, the material prim)
  is a part, sealed when made, that resolves to the terrain on selection
  and refuses every edit, removal, move and copy of its own
  (`read_only_part_refusal()`, `prefabs/instance_structure.hpp`). A click
  on a chunk selects the terrain item.

## D7 Chunks in the scene

- A chunk is a node under the terrain item's `chunks` child node (so the
  terrain item itself has no mesh child) with one `erhe::scene::Mesh`
  of one primitive, built from the buffers of D5 as an
  `erhe::primitive::Triangle_soup` with a stored level of detail chain
  (`doc/erhe/meshoptimizer_integration.md` "Stored chains") and a raytrace
  shape. The mesh is in the scene's content layer with the flags
  `content | id | shadow_cast | session_only` and without `show_in_ui`.
- The draw list renderer draws the chunks in the color and shadow passes
  and selects each chunk's level per pass (T3.1, T3.2, G4); the raytrace
  shape makes the terrain hoverable and a surface of the placement tools
  (T7.1).
- All chunks of a terrain share one material the terrain item owns: white
  base color, roughness 0.9, non-metal. The vertex color carries the ramp.
- `Terrain::update_chunks(rectangles)` rebuilds the chunks the rectangles
  dirty (D5): a new primitive per chunk, its raytrace shape built straight from the
  soup (`make_soup_raytrace()`), swapped in with
  `swap_mesh_primitives()` (`operations/mesh_primitive_swap.hpp`). It is
  called by whoever changed the heights, on the frame of the change: the
  tool's dab, an operation's execute or undo, a region add or remove.
  Chunks that gain their first quad are created, chunks that lose their
  last one are removed.
- The scratch buffers of the chunk build are members of the terrain
  system, cleared and reused.
- Level switches are discrete, and at the editor's LOD threshold the
  coarser levels show facets at mid distance (G11).

## D8 The terrain tool

- `Terrain_tool` is a toolbox tool built after `Foliage_paint_tool`
  (`src/editor/level/foliage_paint_tool.cpp`): priority update handling,
  commands bound while it has priority, settings in a codegen config
  (`Terrain_tool_config`: operation, radius, strength, falloff) shown in
  Tool Properties.
- The brush centre is the content hover hit when the hit mesh belongs to a
  terrain and the hit's (x, z) has a quad, at the terrain's own height
  there, updated on the hover messages. The brush is drawn in
  `tool_render()` as a circle of 64 segments laid on the terrain surface
  (each point at the terrain's height) and an inner circle at the falloff
  start.
- Shift and the wheel scale the radius by 1.1 per step, within 0.5 m to
  200 m (T4.3).
- Left press over a terrain starts a stroke; while the button is held, one
  dab is applied per update of the tool's update command with the frame's
  time step (at most 50 ms) at the current brush centre, and the dirtied chunks are
  rebuilt on that frame (T4.4). The hover follows the new surface because
  the swap rebuilds the chunk's raytrace shape.
- A stroke is a live edit of the operation stack
  (`doc/editor/operations.md` "Live edits") whose owner writes the heights.
  Release ends it: the `Stroke_record` is finished and recorded as one
  `Terrain_stroke_operation` whose redo applies the after side and whose
  undo applies the before side, each followed by `update_chunks()` (T4.5). Escape during a stroke applies the before
  side and records nothing. A stroke that changed no sample records
  nothing.
- The other operations: `Terrain_create_operation` (insert and remove the
  item) and `Terrain_region_operation` (add or remove one region, holding
  the removed region's heights).

## D9 Storage

`doc/editor/terrain.md` "Storage" states the storage as built: the items,
the records, the save's three phases, the open, the refusals. The
decisions behind it:

- A scene's terrains are stored in a container of their own,
  `<scene file name>.erhe_terrain` beside the scene file (G12): an
  `erhe::asset_store` container opened for writing with
  `Open_mode::authoring_read_write` (rollback journal, synchronous FULL,
  one file at rest), which creates an absent file and refuses, untouched,
  a file it does not read (T9.4). Naming it after the whole file name
  keeps two scene files of one stem apart.
- The container records the scene's id, and is loaded and written only by
  the scene of that id.
- The load is read-only and lists the terrain items the container holds.
  A container that does not read in full is unreadable for the session:
  what reads is loaded, what does not is reported per terrain, and every
  save to that path is refused, so nothing unread is ever removed.
- A save removes only the items of terrains and regions this scene loaded
  or stored there and no longer holds.
- A save writes the regions changed since the scene's last store when the
  container still carries the token of that store, and every region
  otherwise, so a container replaced or written by another scene in
  between is never left a mix.
- A journal left beside the container by a save that died is rolled back
  at the next open or save.
- The result of the terrain store is part of the scene save's result.
- Terrains are created only in scenes whose save stores them.
- All regions are loaded at open (G1), and a never-saved scene keeps its
  terrains in memory until its first save.

## D10 MCP tools and the verify script

Handlers in `src/editor/mcp/mcp_server_terrain.cpp`, schemas in
`config/editor/mcp_tools.json`. Positions are world positions.

- `terrain_create`: scene, name, position, sample spacing, region size,
  the region rectangle to allocate, and the fill of D3. Runs the
  operation at once; returns the terrain's name and id.
- `terrain_get`: the terrain's settings, region list, chunk count, sample
  count, lowest and highest height, and an XXH3 hash of all heights in
  region order. This is the read back of every check.
- `terrain_get_height`: the height and the normal at world (x, z), or
  "outside" where no quad exists.
- `terrain_add_region`, `terrain_remove_region`: one region coordinate,
  with the fill for an add.
- `terrain_stroke`: operation, radius, strength, falloff, a list of world
  (x, z) points and the time step per dab; applies one dab per point and
  records the stroke as one undo step, through the code path of the
  tool's stroke.
- `set_active_tool` gains `terrain`.

`scripts/terrain_verify.py` (helpers of `scripts/prepared_asset_verify.py`)
has the groups `--only-create`, `--only-render`, `--only-pick`,
`--only-sculpt`, `--only-undo`, `--only-regions`, `--only-save`.
