# Terrain: edge lines

Status: in progress

The plan for edge lines on terrain chunks: a viewport style that draws edge
lines ("Content edge lines", `doc/editor/lod.md` "Edge lines and the
selection outline") draws the triangle edges of every terrain chunk, at the
level of detail the chunk is drawn at. It extends `doc/editor/terrain.md`
"Chunks", `doc/erhe/terrain.md` "Chunk meshes" and the edge-line renderer of
`doc/erhe/scene_renderer.md` (`Content_wide_line_renderer`).

This document states the rulings, the requirements (L-numbers) and the
build order.

## Rulings

User, 2026-11-29:

- R1 The lines are the triangle edges of the drawn level, diagonals and
  corner fans included ("Triangle edge").
- R2 A chunk stores no edge-line data of its own. "Isn't the mesh regular
  grid with ordered vertex buffer so we only need static index buffer per
  region size & resolution combination, reusable on regions that have
  matching config"; "Lets try to reuse the ordered position vertex buffer
  and per region resolution index buffer".

## Where the code stands

Steps 1 .. 3 of the build order are built and the user tested them
windowed on 2026-11-29 ("it looks good"); the terrain final pass is next
(`doc/plans/terrain_design_2_3.md` "State on 2026-11-29"). The depth bias
and the ribbon depth of the lines changed afterwards for every mesh
(`doc/erhe/scene_renderer.md` "Edge line depth"); the user's test of that
is open.

- `erhe::terrain` reports a chunk's `Chunk_shape` in
  `Chunk_mesh_buffers::shape` and makes the edge list of a shape,
  `make_chunk_edge_list()` (`doc/erhe/terrain.md` "Chunk meshes");
  `erhe_terrain_tests` checks it (L4.1).
- `erhe::primitive::Indexed_edge_lines` is a shared edge list in a
  `Mesh_memory` pool, set on an original variant by
  `Primitive_render_shape::set_indexed_edge_lines()` (`doc/erhe/primitive.md`
  "Indexed edge lines"); `Content_wide_line_renderer` draws it with the
  `ERHE_USE_INDEXED_EDGES` variants of `content_line_ribbon.vert`
  (`doc/erhe/scene_renderer.md` "Indexed edge lines");
  `Content_line_indexed_gpu_test` checks it (L4.2).
- `Terrain_system` keeps one list per chunk shape, held alive by the chunk
  meshes, and sets it on every chunk's original variant
  (`doc/editor/terrain.md` "Chunks"). `scripts/terrain_verify.py --only-edges`
  checks the lines in viewport screenshots (L4.3, `doc/editor/terrain.md`
  "Verification").

## Requirements

### L1 The lines

- L1.1 With edge lines on in a viewport style, every chunk draws each edge
  of its surface triangles once, at the level the view's fill draws the
  chunk (the rule of `doc/editor/lod.md`, level 0 for a view on the bucket
  path).
- L1.2 Skirt triangles draw no lines.
- L1.3 Color, width, the depth bias against the surface and the passes
  (selected, not selected, ghost, the selection outline) are those of every
  other mesh: a terrain chunk is one more record of the edge-line feed.

### L2 Shared edge lists

- L2.1 `erhe::terrain` makes the edge list of a chunk shape: per level 0 ..
  4, the unique edges of the level's surface triangles as indices into the
  chunk's vertex order. Each edge holds four vertex indices: its two
  endpoints and the third vertex of each of its two triangles (a boundary
  edge has one triangle; the second index is a sentinel). The shape is a
  value type (`x_end`, `z_end`, corner quad, the two splits) that
  `build_chunk_mesh()` reports for the chunk it built; chunks of equal
  shape have equal lists.
- L2.2 The editor keeps one GPU copy of the edge list per chunk shape in
  use (`Terrain_system`), built the first time a chunk of that shape is
  built and shared by every chunk and terrain of the scene with that
  shape. A chunk's primitive refers to its shape's list; a chunk rebuild
  writes no edge data.
- L2.3 The position stream of the chunk's original variant is the lines'
  vertex data: nothing of the chunk is copied for the lines.

### L3 The renderer

- L3.1 `erhe::primitive`: the original variant's `Buffer_mesh` can carry
  indexed edge lines in place of an edge-line vertex range: a shared edge
  list (kept alive by the meshes that use it) with one range per level.
- L3.2 `Content_wide_line_renderer`: a record with indexed edge lines
  draws through a variant of `content_line_ribbon.vert` that reads the
  four indices of edge `gl_VertexID / 6` from the list, the positions from
  the mesh's position stream (base word and stride in the view block, the
  pattern of the wind words), and computes the two face normals from the
  positions. From there the shader is the existing one. Single-view and
  multiview variants exist; skinning and wind do not combine with it.
- L3.3 Level selection is unchanged: `prepare_mesh()` fills the record's
  level edges from the list's level ranges, `add_feed()` picks the level
  the view draws.
- L3.4 The position buffer is bound as a storage buffer on Vulkan, OpenGL
  and Metal; the buffers of `Mesh_memory` carry the usage this needs.

### L4 Verification

- L4.1 `erhe_terrain_tests`: for every chunk shape and level, the edge
  list holds each edge of the surface triangles exactly once, names no
  skirt vertex, and each edge's third vertices are those of its triangles.
- L4.2 `erhe_scene_renderer_gpu_tests`: an indexed edge-line record over a
  position buffer draws the same pixels as the same edges fed as endpoint
  pairs.
- L4.3 `scripts/terrain_verify.py --only-edges`: with edge lines on, an
  image of a terrain holds line-colored pixels on the surface and none
  with edge lines off; the log has no error.

## Build order

One coder (Opus), each diff to a reviewer (Fable, medium effort). A step
runs the checks of that step alone. All three steps are built.

1. `erhe::terrain`: the chunk shape, the edge list and L4.1.
2. `erhe::primitive` and `erhe::scene_renderer`: indexed edge lines (L3),
   the shader variants and L4.2.
3. The editor: the shared lists in `Terrain_system`, chunk primitives that
   refer to them, L4.3, and the documents (`doc/erhe/terrain.md`,
   `doc/editor/terrain.md`, `doc/erhe/scene_renderer.md`,
   `doc/erhe/primitive.md`, `doc/editor/lod.md`, `CHANGELOG.md`).

The whole suites and the Vulkan validation run are part of the terrain
final pass (`doc/plans/terrain_design_2_3.md`), after the user's test.

## User test

Windowed: make a terrain, turn on edge lines in the viewport's style
(Viewport Config). The triangle grid shows on the whole terrain; moving the
camera away coarsens the grid chunk by chunk with the fill. Sculpt with
lines on: the lines follow the surface.

## Later

- The same indexed form for other meshes whose vertex order is shared
  (instanced kit pieces), in place of per-primitive endpoint pairs.
