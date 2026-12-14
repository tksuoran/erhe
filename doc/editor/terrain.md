# Terrain

Stability: experimental

The editor puts a height map terrain into a scene: the `Terrain` item, its
chunk meshes, its regions, its user interface, the Terrain tool that sculpts
it and the MCP tools that create, read and edit it. The terrain's data
and arithmetic (sample grid, regions, fills, queries, the chunk mesh
builder) are `erhe::terrain` (`doc/erhe/terrain.md`); this document is layer
two of `doc/plans/terrain_design.md` D1. The code lives in
`src/editor/terrain/` and `src/editor/mcp/mcp_server_terrain.cpp`. Save
Scene stores a scene's terrains in a container beside the scene file, and
opening the file loads them ("Storage").

## The terrain item

- `editor::Terrain` (`terrain/terrain.hpp`) is a transform prim
  (`erhe::scene::Xformable`) with the type bit `Editor_item_types::terrain`,
  the label `Terrain` and the grid icon in an earth color. It owns its
  `erhe::terrain::Terrain_data`, the snow height of the color ramp (120 m),
  the checker cells per region side (16), the collision level (0), the palette and the rule ("Surface materials"),
  its shared material, the map from chunk coordinate to chunk (`Terrain_chunk`:
  the mesh and the lowest and highest height its surface draws), the height
  range and the region layout of the Properties grid.
- The height range is kept, never recomputed from the samples: every
  allocated sample lies on a drawn quad, so the terrain's extremes are the
  extremes of its chunks' surfaces. A chunk build stores its
  `surface_min_height` / `surface_max_height`, and `update_chunks()` reduces
  over the chunk map after the rebuild; a call costs the dirty chunks plus
  one pass over the chunks, never a pass over the samples.
- Regions are added and removed through `Terrain::add_region()`,
  `insert_region()` and `remove_region()`, which keep the region layout:
  per axis the sorted allocated coordinates and their neighbours, a skipped
  run of coordinates stored as one gap entry. The layout is rebuilt by a
  sort and one pass per axis, in O(n log n) for n regions however they lie.
  The caller then calls `update_chunks()`.
- `make_terrain()` makes the item with the flags `content`, `show_in_ui` and
  `session_only` and the channel locks `lock_rotation_mask` and
  `lock_scale_mask`: a terrain keeps world axes and unit scale, and the
  transform tools move it only (D6, Q4). `session_only` keeps the glTF and USD
  exporters off the item and everything below it; the item tree, the
  selection, rename, hide (the inherited `visible` hides the chunks with it),
  delete and undo treat it as any other node.
- The shared material is a child prim of the item: white base color,
  roughness 0.9, non-metal, `session_only` and without `show_in_ui`, so the
  content library does not list it. The chunks' vertex colors carry the
  ramp times the painted tint ("Color layer") and the material's base color
  multiplies them; the terrain is lit
  and shadowed like any content mesh.
- The viewport's Shader Debug mode Terrain Checker
  (`Shader_debug::terrain_checker`, `doc/erhe/shader_variants.md` "Terrain
  checker") is the terrain's debug view: a chunk draws a sharp two-tone gray
  checkerboard of n x n cells per region, in terrain UV (texcoord 0), shaded
  by V.N alone, the same whatever lights the scene has. The pattern is continuous over region
  borders, its edges are antialiased, and far away it fades to its mean tone.
  The chunks' vertex colors (the height and slope ramp with the snow height)
  times the material's base color give a 25% tint, mixed toward a warm rock
  hue on steep slopes.
- n is the checker cells per region side, a power of two from 2 to the
  region size in samples (one cell per sample quad), default 16. Powers of
  two keep n even, so the pattern is continuous over region borders, and
  keep cell edges on sample lines and chunk borders. `set_checker_cells()`
  writes n as the scale of the material's base color texture transform,
  which the checker reads (one cell per transformed texcoord unit): an
  edit changes the material record only and rebuilds no chunk. The
  material is a sealed part, so the terrain unseals it for that write.
  The optimized vertex format stores texcoord 0 as unorm16 over the
  chunk's own UV range (the bounds of its vertices' coordinates, any
  values: `Texcoord_range` of `erhe::primitive`), which moves a coordinate
  by at most 1/131070 of that range: with the planar terrain UV the range is one
  chunk, under 0.001 of a quad at any n. Generated coordinates ("Texture
  coordinates") widen a chunk's range by the spread of its displacements;
  the bound stays under 0.002 of a quad while that spread is under one
  chunk.
- Three more Shader Debug modes show the surface materials' inputs
  (`doc/erhe/shader_variants.md` "Terrain layer debug modes"): Terrain
  Height Map draws the terrain's height map as the blend samples it (the
  Texture Source and the height map's transform applied; black while Height
  Blend is off or no height map is set); Terrain Layer Weights draws one
  color per palette entry (entries 0 .. 7: red, green, blue, yellow,
  magenta, cyan, orange, white) mixed by the weights of the surface map and
  the rule, before the height map acts; Terrain Layer Blend Weights draws
  the same colors mixed by the weights after the height blend, those the
  materials are mixed with.
- World positions reach the data through the item's transform:
  `get_local_position()` maps world (x, z) into the terrain's local (x, z),
  and `get_world_height()` / `get_world_normal()` answer the height and the
  normal of `Terrain_data::get_height()` / `get_normal()` in world space,
  empty where no quad exists. `intersect_world_ray()` is
  `erhe::terrain::intersect_ray()` of a world ray: the origin and the
  direction go into the local frame, the hit's position and normal come
  back to world space, and its distance is in world metres since the
  terrain keeps unit scale.

## Chunks

- The chunk meshes are children of the item's chunk root, an `Xform` child
  named `chunks` (`session_only`, without `show_in_ui`). The item itself has
  no mesh child, so node to mesh resolution (`erhe::scene::get_mesh()`, which
  looks at direct children) finds no mesh for a selected terrain: mesh, geometry
  and material operations on the selection skip it.
- A chunk is an `erhe::scene::Mesh`, named
  `chunk <cx> <cz>`, at the local position of its first sample. Its flags are
  `content | id | session_only` and `Mesh.shadow_cast` true, without
  `show_in_ui`; it is in the content layer. The material prim is named
  `Terrain material`. Neither name holds the terrain's name, so a rename of
  the terrain leaves them current.
- Its one primitive is a triangle soup of the `build_chunk_mesh()` vertices
  (position, normal, color and texcoord 0, the terrain UV plus the
  generated displacement, as 32-bit floats; then, with a palette or while
  a view shows the walkability overlay, the two layer weight attributes of
  "Surface materials", zero without a palette, and the walkability class
  of "Walkability", zero while no view shows it, unorm8 x 4 each) whose index list is level 0, the
  surface and then the skirt triangles. The original variant is the soup
  build of level 0; the optimized variant is the soup built into the
  optimized vertex format with levels 1 .. 4 as a stored level of detail
  chain in the same index allocation
  (`Primitive_render_shape::make_buffer_mesh()` with `Lod_chain_indices`,
  `doc/erhe/meshoptimizer_integration.md` "Stored chains"), after
  `validate_stored_lod_chain()` passed. Both variants are needed: the draw
  list renderer reads a chain from the optimized variant only and draws it,
  selecting each chunk's level per view (`doc/editor/lod.md` "Automatic
  selection"), while the ID pass, the raytrace and the GPU edit paths use the
  original. With mesh optimization off there is no optimized variant and the
  chunks draw level 0. The errors are the library's level errors in metres,
  the mesh's local units. `Primitive::lod_settings` stays unset: the chain is
  not one a request made, and the LOD window's generation does not apply to
  it. Neither build has an edge-line stream; the edge lines are the next
  item. Both variants are marked vertex colored.
- Edge lines (`doc/plans/terrain_edge_lines.md`): a chunk draws the
  triangle edges of its surface at the level the view's fill draws it, and
  none of its skirt, through the indexed form of the edge-line renderer
  (`doc/erhe/scene_renderer.md` "Indexed edge lines"). `Terrain_system`
  keeps one `erhe::primitive::Indexed_edge_lines` per chunk shape
  (`Chunk_mesh_buffers::shape`, `make_chunk_edge_list()`), all five levels in
  one list, and `make_chunk_primitive()` sets it on the original variant
  after its build (`Primitive_render_shape::set_indexed_edge_lines()`). The
  list indexes the original variant's own positions, so nothing of the chunk
  is copied for the lines. The system holds each list by a weak reference and
  the chunk meshes hold it alive: every chunk of a shape, in every terrain of
  the scene, shares one list (a terrain of one region uses 4 of the 13
  shapes, 4 lists for its 16 chunks); a shape no chunk uses frees its list,
  and its next chunk builds it again. A rebuild of a chunk whose shape is in
  use finds the list by a scan of the few entries and writes and allocates
  nothing for the lines. The first chunk of a shape builds the list (about
  0.27 MB, 16 600 edges, for the full shape) through the chunk's own `Buffer_info`, so its
  upload follows the frame order of the chunk's buffers. The list's
  `erhe::terrain::Chunk_edge` entries are copied field by field into
  `erhe::primitive::Indexed_edge` there; the two share the boundary
  sentinel (a static assert in `terrain_system.cpp`).
- Per chunk the GPU holds two vertex copies of 4486 vertices (the editor's
  vertex format and the optimized one), level 0's indices twice (24 576
  surface and 1 536 skirt indices) and levels 1 .. 4 once (about a third of
  level 0 more), all 16-bit. Both vertex formats always hold texcoord 0
  (32-bit floats, and unorm16 over the chunk's own UV range in the optimized
  one), so the terrain UV adds no GPU memory. The CPU keeps the soup (4486
  vertices of 60 bytes and the level 0 indices) and the raytrace's BVH. A rebuild of one chunk
  runs `build_chunk_mesh()`, fills a new soup and a new stored chain
  (reserved to size; the build takes the chain by move and frees it, so it is
  not reused), uploads two vertex and two index ranges, and builds the BVH of
  the raytrace. `update_chunks()` makes the buffer meshes one after the other
  on the main thread, then the BVHs of all of them on the main thread and
  the foreground executor's workers (`erhe::task::for_each_index()`), then
  puts the chunks into the scene.
- The chunk's raytrace is built straight from the soup
  (`Primitive::make_soup_raytrace()`, triangle t of the BVH being soup
  triangle t), so a rebuild makes no Geometry; the shape keeps the default
  full build policy, so a viewport style's full-build request (edge lines,
  corner points) leaves the chunks alone: their edge lines need no Geometry. The
  raytrace is level 0 with its skirt triangles: the terrain is hovered, hit
  by `raycast`
  and a surface of the placement rays like any mesh, and the skirt walls on
  the outer edge of the allocated area are such surfaces too (a raytrace of
  the surface triangles alone would need a second soup). What is placed on
  the terrain through these hits is "Content on the terrain".

## Surface materials

- A terrain has a palette of 8 entries (`Terrain_palette`, the
  `erhe::primitive::Layer_materials` array), each a material of the scene's
  material library or empty, and the rule's flat, steep and snow entries
  (`erhe::terrain::Surface_rule`, each unset or a palette entry; unset draws
  as entry 0). `Terrain::set_palette()` writes both, empty for an entry whose
  material is not in the library (`palette_material_refusal()`, logged at
  info), and sets the palette as the terrain material's layer materials
  (`doc/erhe/primitive.md` "Layer materials"; the material is a sealed part,
  so the terrain unseals it for the write).
- A chunk with a palette entry set or with the walkability class
  ("Walkability") is built with `make_layer_weights_primitive_buffer_info()`,
  any other with `make_primitive_buffer_info()`, the plain format without
  the 12 bytes per vertex of the layer weight stream. An empty
  palette draws the vertex color ramp: the chunk build writes no weights and
  the stream's weights, when it has the stream, are zero. With an entry set, the chunk build runs
  with `Chunk_surface_weights::emit` and the rule: the stream carries the
  weights, the vertex color is white times the painted tint ("Color layer"), and
  the terrain material draws with `ERHE_USE_LAYER_MATERIALS`
  (`doc/erhe/shader_variants.md` "Layer materials"): each palette material's
  base color factor times its base color texture at the terrain's texture
  source in its own UV transform, roughness and metallic, mixed by the
  weights. The build
  passes the entries that hold a material (`Terrain::get_set_entries()`,
  `Chunk_build_settings::set_entries`): the painted share of an entry that
  holds none takes the rule's weights (`doc/erhe/terrain.md` "Surface map"),
  so the samples painted with an entry removed from the palette draw by the
  rule. A rule entry that names an empty entry contributes the terrain
  material's own factors: white, roughness 0.9, non-metal.
- Height blending: where palette entries meet, the boundary follows one
  height map of the terrain in place of the linear cross-fade
  (`doc/plans/terrain_height_blend.md` R6 - R8). The palette order is the
  order of the blend: an entry lies over the entries before it and shows
  first where the height map is low, filling the low parts as its weight
  grows, so swapping two entries inverts which of them fills the low parts.
  The terrain's surface settings Height Blend (on or off), Blend Width
  (0 .. 1, default 0.2) and Height Influence (0 .. 1, default 1)
  (`Terrain::set_height_blend()`) are written to the terrain material as its
  `layer_height_blend` switch and its detail blend transition width and
  height influence; the Height Map (`Terrain_height_map`: a texture of the
  scene's library or none, its Height Channel, and its own rotation, scale,
  default 0.1, and offset; `Terrain::set_height_map()`) is written to the
  terrain material's own Detail Blend texture slot, its height channel and
  the slot's UV transform (`doc/erhe/primitive.md` "Layer materials"; the
  shading is `doc/erhe/shader_variants.md` "Layer materials"). The height
  map is sampled at the Texture Source below, through its own transform.
  The terrain never turns its material's Detail Blend switch on: on a
  layered material the slot is the layers' height map. The palette
  materials' own Detail Blend slots are not read by the terrain; they keep
  working on an ordinary mesh. Without a height map, with Height Blend off
  or at a Height Influence of 0 the entries blend linearly; a Blend Width
  near 0 gives a hard boundary, 1 a soft one. The settings act only with a
  palette entry set (the variant needs the layer materials); with an empty
  palette they are kept on the material and act once an entry is set. A new
  terrain has Height Blend on and no height map; an edit of any of them
  rebuilds no chunk and no body.
- Texture source: the texture coordinate the palette materials sample at,
  a texgen mode (`erhe::primitive::Texgen_mode`, `doc/erhe/primitive.md`
  "Texgen modes") that `Terrain::set_texture_source()` writes as the terrain
  material's base color slot texgen mode, which the layer mix reads. World
  XZ (`default_texture_source`, a new terrain's) is the world position in
  metres; Terrain UV is texcoord 0 in metres: the terrain writes its region
  size in metres as the material's terrain UV scale (`make_terrain()` and
  `swap_data()`; a resample keeps it), so without generated coordinates it
  is the terrain-local (x, z), the World XZ coordinate less the terrain's
  translation, and with them the area preserving map ("Texture
  coordinates"), continuous over chunk and region borders. A change rebuilds
  no chunk and no body. The other modes are offered as for any material
  slot (UV 1 and UV 2 read the constant (0.5, 0.5) on a chunk, the node
  modes the chunk's own position).
- What a change rebuilds: a palette turning empty or non-empty rebuilds every
  chunk (the vertex color and the weights change) and no body; a change of an entry's
  material rebuilds none (the material record only); a rule change under a
  palette, and an entry gaining or losing its material while a sample is
  painted, rebuild every chunk mesh (the weights are vertex data) and no
  body.
- `Terrain_palette_operation` (`terrain/terrain_region_operation.hpp`) is the
  one undoable edit of both: `Terrain_palette_change` holds the entries and
  the rule one edit changes (an empty field keeps the terrain's value);
  execute keeps the replaced values, undo writes them back, so two queued
  edits of different entries keep both. `get_rebuilt_chunks()` holds the
  chunks of the last execute or undo.
- The palette is scene content like a mesh primitive's material: it holds its
  materials strongly and keeps an entry across a delete of its material from
  the library, which leaves the terrain's look as it is (the material set's
  layer reference keeps the record and its textures resident). The undo of
  the delete lists the material in the library again. A palette material
  deleted from the library is still written with the scene file
  ("Storage"), so after Save Scene and open it is in the library again. The
  edit sites check only a newly set entry against the library
  (`palette_material_refusal()`: the Properties rows, `terrain_set_palette`,
  which also keeps an unchanged entry named by its deleted material's name);
  `Terrain::set_palette()`, undo, redo and rule changes never drop an entry.
  A scene close destroys the terrains with their palettes.

## Collision

- Every chunk is one static body of the scene's physics world, through
  the chunk node's `Node_physics_system` entry: a triangle mesh shape
  (`ICollision_shape::create_mesh_shape_shared()`, the backend-neutral API
  Jolt, Box3D and the null backend implement) over the chunk soup's
  positions and the surface indices of the terrain's collision level
  (`Chunk_level::indices` up to `surface_index_count`, so no skirt
  triangle collides), and `Node_physics.motion_mode` static on the chunk
  node, written by the terrain itself (the chunk is a sealed part, which
  it unseals for that write). The shape is set before the motion mode, so
  the body is made from it. The body is in node space and follows the
  terrain's translation through the node's transform, like any static
  body.
- The collision level is a per terrain setting, 0 (the sample grid,
  default) to 4. `Terrain_chunk` keeps the chunk's soup (positions, and at
  level 0 the surface indices) and, above level 0, a copy of that level's
  surface indices, taken at each chunk build; a level change runs the
  chunk builder once per chunk for the indices, rebuilds every body and no
  chunk mesh.
- When the bodies follow the heights: `update_chunks()` marks a chunk
  rebuilt for a height change collision dirty (a new chunk starts dirty;
  a look change such as the snow height marks nothing), and
  `Terrain::update_collision()` builds the shapes of the dirty chunks, on
  the main thread and the foreground executor's workers, and then sets them
  on the bodies. The
  change sites call it directly: a stroke's end (`Terrain_stroke::end()`,
  the Terrain tool's release and MCP `terrain_stroke` alike), the execute
  and undo of a stroke and of a region add or remove, the first execute of
  a create, a collision level change, the execute and undo of a resample and
  the open of a scene from its container. During a stroke no body is rebuilt, so bodies rest on the
  surface of the stroke's start; a cancel or an abandon writes the heights
  of the start back and drops the dirty marks without a build
  (`discard_collision_changes()`), and a stroke's begin asserts that no
  chunk is dirty.
- A chunk keeps the samples whose triangles changed since its body was
  built (`collision_changed`: each changed sample rectangle grown by one
  sample, within the chunk; a collision level change marks the whole
  chunk). The build swaps the live body's shape in place with
  `Node_physics_system::set_static_collision_shape()`, which wakes only
  the bodies over those samples' columns, at every height; a removed chunk
  wakes what rested on it as any static body leaving does
  (`doc/editor/physics.md` "Static bodies wake what they leave").
- The surface is one-sided and hollow: ground raised past a resting body
  would leave it below the surface, where it falls. Each chunk keeps the
  surface its body was built from (`body_surface`: the soup and the level's
  surface indices) beside the current one (`surface`); they share their
  data while the chunk is clean, so the cost is the previous soup (about
  215 KB) and index list (up to 98 KB) of each chunk rebuilt since its last
  collision build, held until that build. After the shapes are built, a
  dynamic body whose bounds' centre lies over a rebuilt chunk, above the
  chunk's previous collision surface at its (x, z), and whose bounds'
  underside is more than the resting contact depth (0.02 m, Jolt's
  penetration slop; Box3D's linear slop is 0.005 m) below the new surface
  there, rises by as much as the surface rose there (the collision level's
  triangles, so a coarser level that lies higher counts too), with its
  velocities zeroed and woken. A body below the previous surface, one where
  the surface did not rise, one whose underside is clear of the new surface
  (on a platform above the terrain) or within the resting contact depth of
  it, and any body over a chunk's first build stay as they are; a body
  stacked on a lifted body rises with it while the surface rose past its
  own underside. The lift keeps the body's contact depth, so a lifted body
  rests on the new surface as it rested on the previous one. Undo and redo
  build the collision as the stroke's end does and lift nothing on their
  own: undo of a raise leaves the lifted bodies on the raised position for
  the simulation, and a redo that raises the surface back under them finds
  them resting on it (within the contact depth) and leaves them there; a
  body the simulation brought down to the lower surface meanwhile is lifted
  again by the whole rise. Lifting by the penetration of the underside
  instead would end a stacked body inside the body below it, which rises by
  the whole rise. The bodies over the changed samples, grown by one
  cell of the collision level, are woken at every height. Each
  build logs at info the chunk count, its time and the lifted body count.
  After a resample every chunk is new, so the previous surface under a body
  is that of the detached chunk of the previous grid, at the previous
  spacing (`update_swapped_collision()`): an upsample keeps the surface and
  lifts nothing, a downsample lifts what its surface buried as a stroke
  would; the bodies the removed chunks held up wake as the chunks leave.
- A terrain item carries no rigid body: `physics_body_refusal()`
  (`prefabs/instance_structure.hpp`, `read_only_part_refusal()` plus the
  terrain rule) refuses MCP `create_physics_body`, `edit_physics_body` and
  `create_joint` on it, `attached_property_refusal()` refuses a
  `Node_physics` value through `set_item_property`, and the Properties
  window's Add Property does not offer the group for it.
- Threads: the build runs on the main thread at those change sites. It
  takes the scene's item host mutex and then the physics step mutex (the
  order of `Scene_root::apply_pending_shape_scales()`) around the body
  change, and the physics step mutex around the lift.
- A scene without a physics world builds nothing and drops the dirty
  marks: no body, no error. With the null backend the shapes and bodies
  are the null backend's.
- Removed chunks (a region removed) take their bodies with them, since a
  body lives while its node is in the scene. Deleting the terrain or
  undoing its create takes the chunk nodes out of the scene and their
  bodies out of the world; undo or redo puts them back and the bodies are
  made again from the shapes the entries keep. Hiding the terrain keeps
  its bodies: hiding is not deactivation. Closing the scene destroys the
  world with every body; no item is held past the close.
- Chunk nodes stay `session_only` sealed parts: neither exporter writes
  them or their `Node_physics` values, and the body tools refuse them
  (`read_only_part_refusal()`).
- Measured in the Release headless build (Jolt): a body takes about
  1.8 ms per chunk at level 0 (the Jolt mesh shape build); a stroke's end
  that rebuilt 4 chunks 7.6 ms; 256 chunks (1024 x 1024 samples) 0.46 s
  at the create and at the open, whose whole open then takes 2.2 s (1.7 s
  of it the chunk build).
- Game characters walk the chunk bodies like any static body
  (`doc/editor/character_controller.md`; the stations of
  `doc/editor/character_test_level.md`).

## Content on the terrain

- Kit pieces: a Level Kit shape dragged over the terrain, or placed by the
  Brush tool's kit mode, takes its pose from the placement ray hit alone
  (`doc/editor/level_tools.md` "Placing in the viewport"): it previews and
  lands on the surface under the pointer, module snap and the surface
  options applied as on any mesh, whether the surface is sculpted or lies
  in the editor grid's plane.
- Brush shapes outside kit mode: a chunk's raytrace has no Geometry, so the
  hover has no facet, and the Brush tool aligns the brush with the frame of
  the hit point and the triangle's normal (`doc/editor/brushes.md`
  "Placement frame"): the shape previews and lands on the surface under the
  pointer, turned onto the normal, with the brush face of the selected
  corner count and the tool's scale (no facet to snap to, match or scale
  to). The new node goes under the scene root; Parent to Hovered does not
  put it under a chunk, which takes no child.
- Foliage: the Foliage Paint tool and MCP `level_foliage_paint` paint on the
  terrain as on any mesh, but a chunk is `session_only`, so the foliage
  sampler gives an item painted on it no support and the item goes under the
  scene root, in world space (`doc/editor/level_tools.md` "Foliage paint"):
  scene content of the scene's own file, never a child of a terrain part. A
  chunk rebuild leaves it where it is, the erase stroke and the foliage index
  find it like any foliage item at the root, and undo, redo, save and open
  treat it as any other node. A height stroke moves it with the ground as
  any standing content ("Following a height stroke" below); a moved terrain
  leaves it where it was, and deleting the terrain leaves it in the scene.

### Following a height stroke

The end of a height stroke (raise, lower, smooth, flatten, smudge; the
Terrain tool's release and MCP `terrain_stroke` alike, `Terrain_stroke::end()`
with `Terrain_content_follow::move`) moves the content standing on the
terrain by the rise under it (`doc/plans/terrain_content_follow.md` option B,
rulings F1 - F10). Surface and walkability strokes, a cancelled or abandoned
stroke, region operations, a resample and a moved terrain move no content.

- The walk (`find_terrain_content_moves()`, `terrain/terrain_content_follow.hpp`)
  runs once, before the stroke's record moves into its operation, over the
  stroke's scene from the root's children down. It does not enter a
  `session_only`, render proxy or draw mode proxy node, a terrain, a kit
  layout node (its generated elements stay, F10 a), a surface attached
  piece (it rides its support) or a node with a dynamic body (the lift rule
  of "Collision" and the simulation move it). Every other node is tested,
  and the walk descends only below a node that does not follow: a node that
  follows carries its subtree along the scene graph.
- A node follows when it is a content mesh (`Item_flags::content`) without
  `lock_translation_y` or `lock_edit` (F8 a; the Properties window's
  Channel Locks group, MCP `set_item_flags` and `lock_items`), its world
  origin lies over a quad touching the record's tiles, the height there
  changed, and the surface under the origin before the stroke lies within
  the mesh's world bounds in height grown by 0.1 m (F3 a): content resting
  on the ground or sunk into it follows, content clear above it stays.
  Empties, lights and cameras do not follow. A lock holds the node alone,
  as the edit lock does elsewhere (a bone pose write skips the locked bone):
  the walk descends below a locked node and tests its children.
- A prefab instance (a prim carrying a composition arc,
  `is_instance_carrier()`) is one unit: the standing test reads the world
  bounds of every mesh of its subtree and the carrier's origin, the carrier
  alone moves, and the walk never enters it, so no sealed part moves.
- Pieces joined by connector records (`Kit_piece.attachment`, every record
  of the scene, joined transitively) are one unit, moved rigidly (F9 a): its
  root is the piece no join places (of several, or in a closed cycle, the
  one of the lowest item id); the root's own standing test and the rise
  under its origin decide, and every member not below another member moves
  by that rise, so no join is fitted or detached. A unit stays when a record
  does not resolve (its target missing or ambiguous) or a member is locked,
  sealed, below a kit layout node or a terrain, or has a dynamic body. Raised
  under a middle wall alone, a row stays with its joins, the ground buried
  under that wall.
- The before height is `erhe::terrain::get_before_height()` of the record
  and the after height `Terrain_data::get_height()`, both over the level 0
  triangles the chunk mesh draws. A follower's translation moves along the
  terrain's up axis by the world difference of the two surface points,
  turned into its parent's space; rotation, scale and skew are kept (F4 a).
- The moves are `Node_transform_operation`s in one `Compound_operation`,
  ended by the level kit's attachment follow-up of the moved nodes
  (`Level_kits::append_attachment_follow_ups()`): a piece joined to a moved
  piece joins again, as after every node move. The compound runs in the
  stroke's live edit after the `Terrain_stroke_operation`, so the stroke
  and the moves are one undo entry: undo puts the poses back, then the
  heights with their bodies; redo writes the heights and their bodies, then
  the poses. A refused compound (a refused follow-up) moves nothing and the
  stroke is recorded alone. A static or kinematic body is teleported with
  its node by the transform operation; the foliage index follows through
  its transform observers.
- Each walk logs at info `Terrain stroke content follow on '<terrain>'`
  with the nodes walked, the candidates (content meshes over the record),
  the moved count and the times of the walk and of the moves. Measured in
  the Release headless build: 2156 nodes (2025 boxes on a 128 x 128 m
  terrain, no connection records), 529 candidates, 42 moved: walk 1.4 -
  2.1 ms, moves 1.2 - 1.9 ms over several runs.

## Navigation

The navigation mesh build takes the chunk meshes of a visible terrain as
input although they are `session_only`
(`is_navigation_input_despite_session_only()`, `doc/editor/navigation.md`
"Input"): a mesh whose parent is a terrain's chunk root
(`find_chunk_terrain()`, which reads the mesh's parent and that one's
parent). The staleness hooks run on the main thread, and `register_mesh`
also on executor workers for the meshes an async load registers;
`is_navigation_input_admitted()` tests the flags first, so only a
`session_only` content mesh that is no render proxy reaches that read
(the chunks, parented under `item_host_mutex`, and draw-mode cards), and
an async load registers none of those.

The terrain is the input's entry, its chunks are not. The job's main-thread
start lists the terrain of the admitted chunks once, and the worker makes
its navigation triangles from the terrain's data
(`erhe::terrain::make_navigation_triangles()` with the slope limit
`agent_max_slope` and the smoothing radius `terrain_slope_radius`): the
level 0 surface without skirts, split along the slope limit, the ground too
steep to walk given the area steep. The staleness compares the terrain's
navigation content hash (heights with the allocated regions, walkability
layer, sample spacing, region size; `doc/editor/navigation.md` "Input",
"Staleness"), which the change sites hand to the scene's navigation through
`Terrain_system::on_navigation_content_changed()`: a height or walkability
stroke's end, its undo and redo, a region operation and its undo, a
resample and its undo. So a stroke makes the mesh stale at its end and its
undo current again, and a chunk rebuild that changes no navigation content
(the overlay's class after a slope setting edit, a surface stroke, a
palette, the snow height) leaves it current. Moving, hiding or deleting the
terrain is "geometry changed" that its undo ends. The saved navigation item
names the terrain by its storage id with its transform and content hash, so
a stored navigation mesh over a terrain opens current when the opened
terrain matches.

## Structure

A terrain is one unit with its parts: every descendant of the item (the
material prim, the chunk root and the chunks). `find_part_terrain(item)`
(`terrain/terrain.hpp`) names the terrain whose part an item is. The rule
covers exactly these paths:

- Sealing: `seal_terrain_part()` gives each part, when it is made,
  `lock_edit` and the transform channel locks (`lock_channel_mask`), the way a
  prefab instance interior is sealed. Property writes to a sealed item are
  refused (`Dependency_object::is_write_sealed()`, the Properties window and
  MCP `set_item_property`), and the channel locks stop the transform tools.
  The terrain's own work on its parts (parenting, the local transform at
  creation, primitive swaps, removal) is not a property write and is not
  affected; hiding the terrain hides its parts through the inherited
  `visible`.
- Selection: `get_selectable()` (`tools/selection_tool.hpp`) resolves a part
  to its terrain and applies its other rules to the terrain, so
  `Selection::set_selection()`, `add_to_selection()`, `set_active_item()`,
  MCP `select_items` and a viewport click select the terrain (or the locked
  kit layout node above it).
- Structure: `instance_structure_refusal()` / `is_instance_structure_protected()`
  and `instance_child_refusal()` / `refuses_instance_child()`
  (`prefabs/instance_structure.hpp`) refuse a part as a delete or move target
  (`terrain_part_refusal()`) and any child under a terrain or a part
  (`terrain_child_refusal()`): the item tree's drag and drop and context
  menu, MCP `delete_nodes`, `reparent_item`, `create_node` and the other
  creators that ask them. The clipboard paste refuses a terrain target.
- Direct edits: `read_only_part_refusal()` (`prefabs/instance_structure.hpp`,
  a terrain part or an item below a locked kit layout node) is the predicate
  the value, flag, transform, material, geometry, physics, LOD and tag edits
  ask: MCP `set_item_property`, `set_item_style`, `clear_item_style`,
  `set_item_flags`, `lock_items`, `unlock_items`, `add_tags`, `remove_tags`,
  `set_node_transform`, `assign_mesh_material`, `merge_static_subtree`,
  `generate_lods` (one node), the mesh component tools, the physics body and
  joint tools, `navigation_set_seed`, the Operations window, and the
  material assignment of the Material Paint tool and of a material dropped
  onto a mesh in the viewport (`make_mesh_material_assign_operation()`).
  `merge_static_subtree` also refuses a subtree holding a terrain, and LOD
  generation (`request_lod_generation()`, the LOD window and `generate_lods`
  over the scene) leaves terrain chunks out.
- Delete: `Selection::make_delete_operation()` does not descend into a terrain
  and removes it with `Item_insert_remove_operation` in
  `Item_remove_children::keep` mode: the item leaves with its subtree intact,
  and undo brings it back with its parts, the inverse of
  `Terrain_create_operation`.
- Copy: `copy_refusal()` (`tools/selection_tool.hpp`) refuses a part, every
  class without a clone (a terrain is `not_clonable`) and an item whose
  subtree holds one (a clone would leave it out), for Copy, Cut, Duplicate
  and MCP `clipboard_copy_nodes`, which replies with the reason; a refused Cut
  deletes nothing and leaves the clipboard as it was, and the paste asserts
  that every clipboard item clones.

## Settings and limits

`terrain/terrain_settings.hpp` holds the one definition of what a terrain
input may be, used by MCP, the Create window and the Properties window
before the library sees a value (the library aborts on invalid input):

- `Terrain_create_settings`: name (default `Terrain`), position, sample
  spacing, region size, first region and region count, fill; the defaults
  are those of `terrain_create`.
- `terrain_create_refusal()`: a non-empty name, a finite position,
  `is_valid_sample_spacing()`, `is_valid_region_size()`, 1 .. 64 regions,
  region coordinates within +-2^20 and at most 4096 x 4096 samples, and the
  fill. `terrain_name_refusal()`: the name is unique among the scene root's
  children. `region_fill_refusal()`: a finite fill height within +-1e5 m
  and, for noise, `is_valid_noise_parameters()`.
- `terrain_region_add_refusal()`: the region is not allocated, its
  coordinate is within +-2^20, the terrain stays within 4096 x 4096
  samples, and the fill is valid. `terrain_region_remove_refusal()`: the
  region is allocated and is not the terrain's last one; a terrain without
  regions has nothing to select or sculpt, so the last region goes with the
  terrain.
- `terrain_resample_refusal()`: the new sample spacing and region size are
  valid (`erhe::terrain::get_resample_problem()`) and the terrain stays
  within 4096 x 4096 samples; `write_terrain_resample_refusal()` writes the
  same reason into a caller's buffer without allocating (the Properties
  row formats it every frame).
- `texture_map_parameters_refusal(method, ...)`: the method's tolerance
  finite in 0.001 .. 10 (area transport: the largest area error a level aims
  for) or 1e-12 .. 0.01 (isotropic: the relative predicted decrease that ends
  a level), and the iteration limit per level 1 .. 1000;
  `isotropic_map_parameters_refusal()`: the isotropy weight in 0 ..
  `max_isotropy_weight` (2), the curvature smoothing radius in 0 .. 100 m,
  the turning radius in 0.1 .. 10000 m and the flatness floor in 0 .. 1;
  `terrain_texture_coordinates_apply_refusal()` and
  `terrain_texture_coordinates_clear_refusal()` ("Operations");
  `terrain_texture_coordinates_generate_refusal(terrain, method)`: no job of
  the terrain runs, and the solve's estimate, the method's bytes per cell
  (`transport_map_solve_bytes_per_cell`, 160: the 20 doubles per cell of
  `doc/erhe/terrain.md` "Area transport"; `isotropic_map_solve_bytes_per_cell`,
  560: the 70 doubles per sample of "Isotropic map") times the cells of the
  regions' bounding rectangle, is at most `max_texture_map_solve_bytes`
  (2 GiB: about 3660 x 3660 cells for the transport map, a terrain of 4096 x
  4096 samples refused; about 1960 x 1960 for the isotropic map, a terrain of
  2048 x 2048 samples refused); the reason names the method.
  `write_terrain_texture_coordinates_generate_refusal()` writes the reason
  into a caller's buffer without allocating.
- `snow_height_refusal()`: finite, within +-1e5 m.
- `checker_cells_refusal()`: a power of two from `min_checker_cells` (2)
  to the terrain's region size.
- `collision_level_refusal()`: 0 .. `max_collision_level` (4).
- `blend_width_refusal()` and `height_influence_refusal()`: finite, 0 .. 1.
  The defaults are `default_height_blend` (on), `default_blend_width` (0.2)
  and `default_height_influence` (1).
- `height_map_refusal()`: a channel r, g, b or a; a finite rotation up to
  1000 radians; a scale of magnitude 1e-6 .. `max_height_map_scale` (1e4)
  and an offset within `max_height_map_offset` (1e6) on each axis. A new
  height map has no texture, channel r, rotation 0, offset 0 and scale
  `default_height_map_scale` (0.1, one repeat per 10 m).
  `get_height_channel_identifier()` / `parse_height_channel()` spell the
  channel "r" .. "a" for MCP and the container. Every texgen mode is a valid texture
  source; `default_texture_source` is World XZ.
- `make_filled_terrain()` makes the item from valid settings: the regions
  filled and the world translation set.

## Operations

- `Terrain_create_operation` (`terrain/terrain_create_operation.hpp`)
  inserts a terrain item under a parent through an
  `Item_insert_remove_operation` and removes it on undo. Its first execute
  builds every chunk once the item is in the scene; the chunks stay below
  the item, so undo and redo move them with it and rebuild nothing.
- `Terrain_region_operation` (`terrain/terrain_region_operation.hpp`) adds
  or removes one region. An add fills the region on its first execute; the
  operation keeps the region's heights while the region is out of the
  terrain (after a remove, or after the undo of an add) and inserts them
  back bit for bit. Each side calls `update_chunks()` with the region's
  sample rectangle, which dirties the region's chunks and the neighbour
  chunks across its borders (their quads and normals change): chunks that
  gain their first quad are made and sealed, chunks that lose their last
  quad leave the chunk root and the chunk map. The first execute checks
  the refusals again and refuses when the terrain left its scene, since an
  operation the Properties window queues runs on a later frame.
- `Terrain_surface_operation` sets the fields of the surface look
  (`Terrain_surface`: snow height, checker cells, collision level, height
  blend, blend width, height influence, texture source and height map) that one edit changes
  (`Terrain_surface_change`). Execute reads the terrain's surface, keeps the
  changed fields' values it replaces and writes the change over the rest;
  undo writes those values back and leaves the other fields as they are, so two
  edits queued before either runs keep both changes. A snow height change
  rebuilds every chunk, since the ramp's colors are vertex data; a checker
  cells change, a change of the three height blend fields, of the height map
  and of the texture source rebuild none
  (the material record only); a collision level change rebuilds every body
  and no chunk; `get_rebuild()` holds the chunk and body counts of the last
  execute or undo. The Properties window records one per committed edit of
  a row, so a snow height change rebuilds every chunk once.
- `Terrain_stroke_operation` (`terrain/terrain_stroke_operation.hpp`) holds
  one stroke's `Stroke_record` (heights), `Surface_stroke_record` (surface
  map) or `Walkability_stroke_record` (walkability layer): execute writes its
  after side, undo its before side, each followed by
  `update_layer_chunks()` with the record's tiles and, for heights, by
  `update_collision()`; for the heights and the walkability layer every
  execute (the stroke's end among them) and undo then calls
  `Terrain_system::on_navigation_content_changed()` ("Navigation").
  Made by a stroke whose dabs already wrote the after side
  (`Terrain_stroke_application::applied_live`), its first execute changes
  nothing and rebuilds nothing; redo writes the after side. A later
  execute refuses when the terrain left its scene.
- `Terrain_resample_operation` (`terrain/terrain_region_operation.hpp`)
  upsamples or downsamples the terrain (`erhe::terrain::Resample_direction`,
  `doc/erhe/terrain.md` "Resampling"); it keeps its place, extent and region
  coordinates. Its first execute checks `terrain_resample_refusal()` again
  and makes the resampled data once; each side then swaps the data the
  operation keeps with the terrain's (`Terrain::swap_data()`), so undo puts
  the previous data back bit for bit and nothing is copied a second time.
  The chunk grid follows the sample spacing, so a swap detaches every chunk
  (`Terrain_system::detach_chunks()`: the meshes leave the scene and their
  bodies the world) and builds the chunks of the new data as a new terrain's
  (`update_all_chunks()`), then every body (`update_swapped_collision()`,
  "Collision"); the height range and the region layout follow, navigation
  sees the chunks leave and enter its input, and the content on the terrain
  stays where it is, as over a height stroke. Execute clamps the checker
  cells to the new region size and its undo restores them. A stroke open
  when the operation is queued holds it back as it holds any operation
  ("Strokes"), and the stroke and region operations recorded before it are
  undone after its undo, on the data they were made on. `get_rebuild()`
  holds the chunks and bodies built. A swap logs at info its time: in the
  Release headless build about 10 ms per chunk with its body (the verify
  script's 5 regions of 128 samples: 80 chunks in 0.8 s for the upsample,
  20 in 0.2 s for its undo).
- `Terrain_texture_coordinates_operation` (`terrain/terrain_region_operation.hpp`)
  applies an already computed `erhe::terrain::Texture_displacements` (or an
  empty one, which clears) as one undo step: each side swaps the kept
  displacements with the terrain's (`Terrain::swap_texture_displacements()`)
  and rebuilds every chunk, so undo puts the previous coordinates (or none)
  back bit for bit. Its first execute refuses when the terrain left its
  scene, when a generated result's regions are no longer the terrain's
  (`terrain_texture_coordinates_apply_refusal()`) and when a clear finds no
  coordinates (`terrain_texture_coordinates_clear_refusal()`). Made by a
  job ("Texture coordinates"), the first execute also refuses a job with a
  cancel request and a terrain whose height serial is no longer the job's,
  and sets the job's outcome (applied, or the refusal's).
  `get_rebuilt_chunks()` holds the chunks the last side built.
- A `Terrain_region_operation` execute, undo or redo sends
  `Terrain_regions_changed_message` (the terrain's id) on the
  `App_message_bus`.

## Texture coordinates

A terrain may hold generated texture coordinates
(`doc/plans/terrain_area_preserving_uv.md`): a displacement per sample that
texcoord 0 of every chunk adds to the terrain UV (`doc/erhe/terrain.md`
"Texture displacements"), with the record of their freshness, the method
that made them and their area and anisotropy figures against the planar
map's. The record lives in the terrain's `Terrain_data`, so it travels with
the data a resample swaps.

- Two methods make them, chosen per generate (R12):
  `Texture_map_method::isotropic` (`solve_isotropic_map()`,
  `doc/erhe/terrain.md` "Isotropic map": near area preserving, isotropic
  where the surface is flat, a free texture domain) and `area_transport`
  (`solve_area_transport()`, "Area transport": exactly area preserving on
  the terrain's rectangle, stretched along slopes). The default,
  `default_texture_map_method` of `terrain/terrain_texture_map_job.hpp`, is
  the isotropic map: the orchestrator chose it after the user saw the
  transport map's anisotropy, and the user may overrule it. A generate takes
  a `Texture_map_job_parameters`: the method and each solver's parameters.

- Generate is a background job (R6 of
  `doc/plans/terrain_area_preserving_uv.md`), `Texture_map_job` of
  `terrain/terrain_texture_map_job.hpp`, started by
  `Terrain_texture_map_jobs::start()` (an editor part,
  `App_context::terrain_texture_map_jobs`) after
  `terrain_texture_coordinates_generate_refusal()`. It follows the pattern
  of `Kit_thumbnails`: a job object shared by the main thread and one task
  on the background executor, its shared members behind a mutex, and a
  `Background_work_owner` (`terrain_texture_coordinates`, `doc/editor/editor.md`
  "Worker executors"). A clear applies an empty `Texture_displacements` at once.
- Snapshot: on the main thread at the start, `make_height_grid()` of the
  current heights (a pass over the bounding rectangle) moves into the job
  with the terrain's height serial, a weak reference to the terrain and its
  scene (compared, never dereferenced); both methods start from it. The
  worker reads the snapshot and writes the job only.
- Worker, one code path with a solve step per method: the transport method
  makes the density of the grid (`make_terrain_density(grid, out)`) and runs
  `solve_area_transport()`; the isotropic method runs `solve_isotropic_map()`
  on the grid. Each solver gets the same cancel query, which writes the
  progress (level, level count, iteration) under the job's mutex and returns
  whether a cancel was requested. Both solvers halve a level per coarser
  one, so the progress fraction is monotone for both: level k of n weighs
  4^k of (4^n - 1) / 3, and within a level iteration i counts i / (i + 4)
  of its weight (the job keeps the largest fraction written); a finished
  solve reads 1. After a transport solve the worker computes the curvature
  of the grid (`compute_curvature()` with the isotropic parameters'
  curvature) and measures the map and the planar map with
  `measure_texture_map()`; the isotropic result carries both measures. So
  both methods' figures are of one metric against the true triangle shapes;
  the transport solver's own density based `Area_error` stays in the job's
  report only. The result (`Texture_map_job_result`: the displacements, the
  two measures, the method's report without its grids, `cancelled`,
  `converged`) is written under the mutex. Then the worker queues a commit on
  `Scene_commit_queue`, which `Editor::tick()` runs on the main thread.
- Commit (`on_solved()`): a cancel request, a terrain that is gone or out of
  its scene give `cancelled` (the solver's map never folds a triangle and
  its errors are finite: `doc/erhe/terrain.md` "Relaxation"); a height
  serial other than the snapshot's `discarded` ("the heights or the regions
  of terrain '<name>' changed while the solve ran"). Otherwise the record of
  `make_texture_map_record()` (the method, the measured figures and the
  planar ones) and `make_texture_displacements()` of the result are queued
  as one
  `Terrain_texture_coordinates_operation` (state `applying`): it waits behind
  a live edit or a save hold, and its first execute checks the serial again,
  so a stroke open at the commit discards the result at its end.
- `Terrain::get_height_serial()` counts the changes of the heights and of
  the region set: `update_chunks()` (every dab, stroke execute, undo and
  cancel), `add_region()`, `insert_region()`, `remove_region()` and
  `swap_data()` (a resample). No data is compared.
- One job per terrain: a generate while one runs is refused with the
  reason. The terrain keeps its running or last job
  (`Terrain::get_texture_map_job()`), which MCP and the Properties window
  read. A clear while a job runs is applied; the job's result applies after
  it.
- Cancel: the Properties window's Cancel, MCP
  `terrain_cancel_texture_coordinates`, `Terrain_system::unregister_terrain()`
  (a delete, the undo of a create: "the terrain left its scene"), a
  `Close_scene_message` for the job's scene ("the scene closed") and
  `Terrain_texture_map_jobs::stop()` at the shutdown before the executors
  drain ("the editor exits"). The solver returns at its next iteration; the
  shutdown drops the commit with the queue.
- Hold (a test hook, MCP `hold`): the worker waits on a condition variable
  at the solver's first iteration until the release or a cancel, so a check
  finds the job running at any later point.
- The transport solve of 256 x 256 samples of smooth noise takes about 0.1 s
  on the worker; the height grid pass on the main thread is one pass over
  the samples.
- Out of date: the change sites of the heights call
  `Terrain::mark_texture_map_out_of_date()`, which sets the record's
  freshness and returns the one it replaced, empty for a terrain without
  coordinates: `Terrain_stroke_operation` of the heights at each execute
  (the first one of a tool stroke included) and `Terrain_region_operation`
  at each execute. Their undo hands the replaced value to
  `Terrain::restore_texture_map_freshness()`, so the undo of the change
  that made the coordinates out of date makes them current again; the stack
  undoes in order, so the terrain has coordinates at the undo exactly when
  it had them at the execute (`ERHE_VERIFY`). A resample makes the new data
  out of date (`doc/erhe/terrain.md` "Resampling") and its undo swaps the
  previous data back with its record. A surface stroke leaves the state.
- The coordinates stay as they are after a change of the heights: a stroke
  changes heights only, a region removed and inserted back keeps its
  displacements bit for bit, and a region added to a terrain with
  coordinates gets zero displacements.
- A change of the displacements rebuilds every chunk (`update_all_chunks()`:
  the look, no body) and marks every region in the texture coordinate
  dirty set of "Storage".

## Creating a terrain

The Create window's Nodes section has a Terrain button that opens the
terrain form: Name, Sample Spacing, Region Size, Region Count (x and z),
Fill (Flat or Noise) with Height and, for noise, Amplitude, Feature Size,
Octaves and Seed; the widgets are bounded by the limits above. Create
Terrain makes the terrain under the root of the window's target scene (the
scene of the selection, else the last viewport's): a refused value is
logged at info and shown under the button, and otherwise the make and the
`Terrain_create_operation` run at the start of the next frame, outside the
ImGui iteration (the chunk build uploads buffers).

## Properties

A single selected terrain shows the Terrain group in the Properties window
(`windows/properties_terrain.cpp`):

- Sample Spacing, Region Size, Counts (regions, samples, chunks) and Height
  Range, read-only; the range is the item's kept height range.
- Resolution: an Upsample and a Downsample button, each followed by the
  current and the resulting sample spacing and region size; a click queues
  one `Terrain_resample_operation`. A button the terrain refuses
  (`write_terrain_resample_refusal()`) is disabled with the reason under
  it. MCP addresses them as `Resolution.upsample` and
  `Resolution.downsample` (item roles).
- Snow Height: the drag edits a copy, and its release queues one
  `Terrain_surface_operation`, so the chunks are rebuilt once per
  committed edit.
- Checker Cells: a slider over the exponent of the allowed counts, showing
  the count and the cell size in metres; it edits a copy, and its release
  queues one `Terrain_surface_operation`.
- Collision Level: a slider 0 .. 4 that edits a copy; its release queues
  one `Terrain_surface_operation`.
- New Region Fill: the fill widgets of the Create form, for the regions the
  grid adds (default flat at 0 m).
- Regions: a grid of the region layout's columns (i, to the right) and rows
  (j, downward) in a scrolling child region; a gap entry is a column or row
  of `..`, so regions far apart sit a few cells from each other. Only the
  cells inside the child's visible rectangle are submitted, so a frame
  costs the same however far apart the regions lie. An allocated region is
  a green cell, an unallocated region next to one (8-neighbourhood) a `+`
  cell. A click on `+` queues a `Terrain_region_operation` add with the New
  Region Fill; a click on a green cell arms it (drawn red with an `x`), and
  a second click on the armed cell queues the remove. A selection change, a
  new pinned target and a `Terrain_regions_changed_message` of that terrain
  disarm it. A refusal (the last region, the sample limit) is logged at
  info and shown under the grid of that terrain until the selection
  changes. The cells are recorded for MCP as `region <i> <j>`.
- Palette: eight rows 0 .. 7, each an `item_reference_imgui()` field of
  materials (drop a material, pick one of the library, clear); a change of a
  row queues one `Terrain_palette_operation` of that entry; a newly set
  material not in the scene's library is refused and logged at info.
- Surface Rule: Flat, Steep and Snow combos listing "(unset: entry 0)" and the
  eight entries by material name; a pick queues one `Terrain_palette_operation`
  of the rule.
- Height Blend: a checkbox; a click queues one `Terrain_surface_operation`.
  Its tooltip states the order rule and that without a height map the
  entries blend linearly.
- Blend Width and Height Influence: sliders 0 .. 1 whose drag writes the
  terrain material only (`Terrain::preview_height_blend()`, deferred to the
  next frame's start; the values rebuild nothing), so the look follows it
  while the terrain's settings, which a save stores, keep the committed
  value. The release queues one `Terrain_surface_operation`, so undo returns
  to the pre-drag value. A drag that ends without a release (its row not
  drawn in a frame, a selection or target change, the window hidden), without
  a change or with a refused value writes the committed settings back to the
  material and records nothing.
- Height Map: an `item_reference_imgui()` field of the library's textures
  (drop a texture, pick one, clear); a change queues one
  `Terrain_surface_operation` of the height map, and a texture not in the
  scene's library is refused and logged at info. Height Channel: a combo of
  r, g, b and a; a pick queues one operation. Height Map Rotation (degrees),
  Height Map Scale and Height Map Offset (two components each): drags that
  preview on the terrain material as Blend Width does
  (`Terrain::preview_height_map()`) and record one operation at the release.
  The rows follow Height Influence, below the region grid.
- Texture Source: a combo of the texgen modes ("World XZ", "Terrain UV",
  ...), below the region grid; a pick queues one
  `Terrain_surface_operation`.
- Texture Coordinates, last in the group so the rows above the region grid
  keep it in the pane: the stored state (none, or current or out of date
  with the method; then the area error, the anisotropy and the flatness
  weighted anisotropy, each largest / rms against the planar map's, or
  "anisotropy unknown" for a record stored before the figures), a Method
  combo (Isotropic, Area Transport) and, for Isotropic, the Isotropy slider,
  a Generate button that starts a job with that method and, for Isotropic,
  that isotropy weight (the solvers' other defaults), and a Clear button
  that queues one clear. The slider spans 0 .. 2 and starts at the
  `Isotropic_map_parameters` default 0.3. For small errors both terms of the
  energy are a squared log, so 1 weighs a stretch ratio as much as the same
  area ratio; the tooltip says 0 weighs area only (the planar stretch stays
  on slopes) and 2 keeps texels nearly square on flat ground and walls at a
  clearly larger area error; beyond 2 the area term hardly counts. The
  method and the weight are members of the Properties window
  (`m_terrain_texture_method`, `m_terrain_isotropy_weight`), as the Create
  window keeps its terrain form: editor state of the session, shared by
  every terrain, not stored. The Generate click is their change site.
  Generate is disabled with the reason of
  `write_terrain_texture_coordinates_generate_refusal()` for the chosen
  method under it, Clear with "no generated texture coordinates". MCP
  addresses them as `Texture Coordinates.method`,
  `Texture Coordinates.isotropy`, `Texture Coordinates.generate` and
  `Texture Coordinates.clear`. The texts are formatted into stack buffers.
- Texture Job, once the terrain has a job: while it solves a progress bar
  (queued, held, or the level and iteration) with a Cancel button
  (`Texture Job.cancel`); "solved; applying as one undo entry" while its
  operation is queued; then the last outcome, with the rebuilt chunk count
  when applied and the reason otherwise. The bar reads the job's progress
  under its mutex, which the worker holds only for a progress write.
- Wet Roughness and Wet Darkening ("Color layer"), last in the group: sliders
  0 .. 1 that preview on the terrain material while dragged
  (`Terrain::preview_wetness()`) and record one `Terrain_surface_operation`
  at the release, as Blend Width does.
- Macro Variation ("Macro variation"), after them: a checkbox (one
  operation per click), Macro Color 1 and 2 (`ColorEdit3` of the linear
  values without the picker popup, in a group so the three fields are one
  edit), Macro Scale 1 and 2 (drags in metres) and Macro Strength (a slider
  0 .. 1); each previews on the terrain material while edited
  (`Terrain::preview_macro_variation()`) and records one
  `Terrain_surface_operation` at the release.

## Strokes

`Terrain_stroke` (`terrain/terrain_stroke.hpp`) is the one code path of a
stroke, used by the Terrain tool and MCP `terrain_stroke`. Its operation
(`Terrain_operation`) names the layer it edits (`Terrain_layer`): raise,
lower, smooth, flatten and smudge the heights, paint, spray, unpaint,
material smooth and material smudge the surface map, mark walkable, mark
blocked and clear walkability the walkability layer ("Walkability"), tint,
wet and dry the color layer ("Color layer"); a
stroke edits one layer from its begin to its end, and rebuilds as its layer
does (a smudge as a height stroke, the material operations as a surface
stroke, the walkability operations the chunk meshes of their samples and no
body, tint, wet and dry as a surface stroke). A stroke
is a live edit of the operation stack (`doc/editor/operations.md` "Live
edits") from its begin to its end, so undo, redo, saves and other parties'
operations wait for it and the history's order stays the order of the
changes. The live edit is the precedent chosen over a queue at the release:
the heights change at every dab, before the operation exists, and the live
edit keeps every other change of the stack out until the stroke is recorded.

- `begin()` takes the terrain and a `Terrain_brush_settings` that passed
  `terrain_brush_refusal()` (for every surface operation but unpaint a
  non-empty palette, `uses_palette()`, and for paint and spray a palette
  entry that holds a material: `get_surface_paint_problem()` names an empty
  palette or an empty entry), sets the flatten reference height from
  `get_height()` under the first point (a flatten, smudge or material
  smudge stroke whose first point has no quad is refused), clears the
  stroke's smudge patches (`Height_smudge_patch`, `Surface_smudge_patch`,
  capacity kept), starts a fresh `Stroke_record` and opens the live
  edit; a block reason of the stack (a save, another live edit) refuses it.
  The patches are the stroke's own: each stroke picks its patch up anew at
  its first dab, a change of the settings during the stroke keeps it, and a
  radius change that changes the patch's reach picks it up again at the
  next dab (`doc/erhe/terrain.md` "Smudge").
- `dab()` of a smudge runs `apply_smudge_dab()`, of a material smudge
  `apply_surface_smudge_dab()`, with the stroke's patch, Strength (material
  smudge: Spray Strength) as the pickup rate and the settings' patch
  anchor; a stroke over several MCP points carries its patch from point to
  point. Each dab takes the settings' brush
  shape and, as its centre height, `get_height()` under the centre (the
  local height of the given world position where no quad is under it), so a
  sphere's centre is on the terrain as the earlier dabs left it. `dab()`
  then checks the dab with
  `is_valid_brush_dab()` and runs `apply_dab()`
  with the record and the stroke's `Dab_scratch`; a surface dab is checked
  with `is_valid_surface_dab()` and runs `apply_surface_dab()` with the
  terrain's rule, snow height and set entries, the
  `Surface_stroke_record` and the
  `Surface_dab_scratch`, its `sequence` the stroke's dab count. When the chunks are
  rebuilt is the begin's `Terrain_chunk_rebuild`: `per_dab` (the tool) calls
  `update_chunks()` with the dab's rectangle on the same call, so the drawn
  terrain, its raytrace and its kept height range follow on the frame of the
  dab (T4.4); `at_end` (MCP, whose dabs run in one call with nothing drawn
  between them) keeps the changed rectangles in a buffer of the stroke and
  calls `update_chunks()` once with all of them before `end()`.
  `update_chunks()` rebuilds each dirty chunk once however many rectangles
  dirty it, and returns how many it built. A dab allocates nothing beyond
  the record's first capture of a tile and what `update_chunks()` does per
  rebuilt chunk ("Chunks"). A surface stroke rebuilds through
  `update_surface_chunks()`: the chunk meshes of
  `get_surface_dirty_chunk_rectangle()`, which marks no chunk collision dirty,
  so its end builds no body and lifts or wakes nothing.
- `end(content_follow)` builds the collision of a height stroke (`get_rebuilt_body_count()`)
  and finishes the record. An empty record (no sample changed) ends the
  live edit with nothing recorded. Otherwise, for a height stroke with
  `Terrain_content_follow::move`, the walk of "Following a height stroke"
  reads the record; the record then moves into a
  `Terrain_stroke_operation` (`applied_live`) that runs in the live edit,
  followed by the content moves (`get_moved_content_count()`), and they are
  recorded as one undo entry (T4.5). The stack does not refuse the stroke's
  operation: the stroke's token names the open edit (an abandon closes the
  stroke) and its first execute changes nothing, which `end()` verifies.
- `cancel()` writes the before side of the stroke's layer back, rebuilds the
  chunks and records nothing. When the stack abandons the live edit (a scene close, the
  shutdown) the stroke does the same, then tells its owner.
- The stroke reports its dab count and the most chunks one rebuild built.

Brush limits (`terrain/terrain_settings.hpp`, one definition for the tool,
its Tool Properties widgets and MCP): radius 0 .. 200 m (a brush of
radius 0 changes only a sample exactly under its centre) and at most
`get_max_dab_radius()` of the terrain's spacing (`get_max_brush_radius()`:
256 sample spacings, 64 m at 0.25 m), sculpt strength 0.01 .. 100 (for
smudge the pickup rate per second of the patch's cells), spray strength 0.01 ..
10 per second, read by spray (full blends per second; default 1: a full
blend in one second at brush weight 1), material smooth (the share per
second, as smooth's) and material smudge (the pickup rate of the patch's cells;
`uses_spray_strength()`), paint, unpaint and the walkability operations taking no strength. The push of
smudge and material smudge is `smudge_push_rate` (10 per second) times the
brush weight (`doc/erhe/terrain.md` "Smudge"): fixed, so Strength alone
sets how fast the patch picks up the ground it passes and how far a drag
carries the terrain's shape. Falloff
0 .. 1, a palette entry 0 .. 7, an MCP time step in (0, 1] s and at most 4096
points per MCP stroke.

## Walkability

The walkability layer of `erhe::terrain` (`doc/erhe/terrain.md`
"Walkability layer") is the painted part of a terrain's navigation input
(`doc/plans/navigation_walkable_paint.md` A5 - A7).

- `mark_walkable`, `mark_blocked` and `clear_walkability`
  (`Terrain_operation`, layer `Terrain_layer::walkability`) write
  `walkable`, `blocked` and `automatic` (`to_walkability_value()`). A dab is
  an `erhe::terrain::Walkability_dab` of the stroke's radius and shape, its
  centre height `get_height()` under the centre as for the other layers,
  run by `apply_walkability_dab()` with the stroke's
  `Walkability_stroke_record`; strength, falloff, time step, entry and patch
  anchor are not read. `terrain_brush_refusal()` checks the radius.
- No collision body depends on the layer: `update_layer_chunks()` of the
  layer is `Terrain::update_walkability()`, which marks the changed regions
  in the walkability dirty set ("Storage") and, while the chunks carry the
  walkability class (below), rebuilds the chunk meshes holding the changed
  samples (`Terrain_chunk_change::walkability`, the surface map's narrow
  rule, no collision), so a stroke, its cancel, undo and redo wake no body
  and, with no view of the overlay, rebuild no chunk.
- The overlay (`doc/plans/navigation_walkable_paint.md` A8): while at least
  one view of the scene shows it, every chunk vertex carries the walkability
  class of its sample in the layer weight stream
  (`erhe::terrain::Chunk_walkability::emit`, `doc/erhe/terrain.md`
  "Chunk meshes"), which the viewport's Shader Debug mode Terrain
  Walkability draws (`doc/erhe/shader_variants.md` "Terrain walkability"):
  green where the score is above 0, orange where the ground is steep, red
  where it is painted Blocked, painted samples at full strength and
  automatic ones dimmed. The class is that of the scene's navigation
  settings, `agent_max_slope` and `terrain_slope_radius` of its export
  settings (45 degrees and 0.3 m without them;
  `Terrain_system::get_walkability_parameters()`), and parameters outside a
  terrain's limits (`is_valid_walkability_parameters()`) give a zero class,
  drawn black.
- The views showing the mode are a per scene count,
  `Terrain_system::add_walkability_view()` and `remove_walkability_view()`
  (`get_walkability_view_count()`, `is_walkability_class_built()`), kept by
  `Scene_view::update_terrain_walkability_view()`: a view is counted in the
  scene it shows while its shader debug mode is Terrain Walkability, and
  the function runs at each change of either. Its callers are the view's
  `set_shader_debug()` (the viewport toolbar combo, MCP `push_shader_debug`
  and `pop_shader_debug`, the Paint tool's debug view toggle), the
  viewport's constructor after the restored settings, `set_scene_root()`
  (a scene resolved at startup, the Scene and Camera dialog, MCP, a
  repurposed empty viewport, the unbinding of a closing or undone scene)
  and the headset's scene attach. `Scene_views::destroy_viewport_scene_view()`
  calls `close_terrain_walkability_view()`, which takes the view out for
  good. A `render_scene_image` capture is a view of its request's mode
  (`Scene_image_view::get_shader_debug()`) from its request until its
  chain is destroyed (`~Scene_image_capture()`): a capture in the mode of
  a scene no other view shows it in builds the class for itself, rebuilding
  every chunk before and after.
- The first view rebuilds every chunk mesh of the scene's terrains with the
  class, taking the walkability parameters then; the last one leaving
  rebuilds them without it, so a terrain without a palette returns to the
  plain vertex format and its memory. A scene closing (its close requested)
  rebuilds nothing. These rebuilds are look changes: no body is rebuilt or
  woken. Each logs a `Terrain walkability overlay on` or `off` line with
  the chunks rebuilt. While the class is built, each change of it is a
  chunk rebuild at its change site; without it none of these rebuilds runs:
  - a walkability stroke's dab (per dab in the tool, once at the end in
    MCP), cancel, undo and redo: the chunks of the changed samples;
  - a height change (strokes, region operations, resample, undo): the
    height rule's chunks of the changed samples grown by the smoothing
    reach (`get_walkability_reach()`); the chunks rebuilt for the reach
    alone keep their bodies;
  - an edit of the export settings (the Properties navigation rows, Add
    and Remove Export Settings, MCP `set_scene_settings`) calls
    `Terrain_system::on_export_settings_changed()`, which rebuilds every
    chunk mesh of the scene's terrains, no body, when the slope limit or
    the radius differ from those the chunks were built with; the system
    also takes them when its first terrain enters (a scene opens with its
    settings applied before its terrains).
- A walkability stroke's end, its undo and redo call
  `Terrain_system::on_navigation_content_changed(terrain)` (main thread),
  as the height change sites do ("Navigation"); it calls
  `Scene_root::on_terrain_content_changed()`, which passes the change to
  the scene's `Scene_navigation` (`doc/editor/navigation.md` "Staleness").
- The layer is part of each `erhe::terrain::Region`, so a region the region
  operation keeps while it is out of the terrain keeps its layer, and a
  resample carries it by the library's rule (an Upsample makes each sample a
  2 x 2 block, a Downsample keeps the even samples).
- MCP `terrain_stroke` takes the three operations; the Terrain tool and
  `terrain_set_tool_settings` do not ("Terrain tool"). Painting the
  navigation polygons is the Navigation Paint tool's
  (`doc/editor/navigation.md` "Painting").

## Color layer

The color layer of `erhe::terrain` (`doc/erhe/terrain.md` "Color layer") is a
painted tint and wetness per sample (`doc/plans/terrain_materials.md` D1 -
D4, D6). The tint is drawn with and without a palette; the wetness is drawn
under a palette, and without one it is stored and carried but not drawn.

- `tint` (`Terrain_operation`, layer `Terrain_layer::color`) is an
  `erhe::terrain::Color_dab` of `Color_operation::tint`
  (`to_color_operation()`) with the stroke's radius, shape, falloff and
  strength (the spray strength, full ranges per second), its centre height
  `get_height()` under the centre as for the other layers, its `sequence`
  the stroke's dab count (as spray's) and its color
  `Terrain_brush_settings::tint_color`, run by `apply_color_dab()` with the
  stroke's `Color_stroke_record`. Painting white takes a tint off.
- `wet` and `dry` are `Color_dab`s of `Color_operation::wet` and `dry`
  with the same radius, shape, falloff, spray strength, centre height and
  sequence as tint, and no color: they raise and lower the wetness byte by
  the dab's units, saturating at 255 and 0 (`doc/erhe/terrain.md` "Color
  layer"), and leave the tint. Their stroke records, undoes, stores and
  rebuilds as a tint stroke.
- Drawing the wetness: under a palette the chunk build writes wetness / 255
  as the vertex color alpha (`doc/erhe/terrain.md` "Chunk meshes"); without
  one the alpha is 1. The terrain material's layer wetness
  (`erhe::primitive::Layer_wetness`, source `vertex_alpha`, set by the
  terrain at creation) selects `ERHE_USE_LAYER_WETNESS` under the layer mix
  (`doc/erhe/shader_variants.md` "Layer materials"), which reads the alpha as
  the wetness w, not as opacity: the layer mix's roughness r becomes
  `mix(r, min(r, wet_roughness), w)` and its base color is multiplied by
  `1 - w * wet_darkening`, so a dry fragment keeps both exactly and the
  wet roughness never makes a layer rougher. The terrain material stays
  opaque in every pass: its blending mode is opaque, the color pass writes
  alpha 1, and the depth, shadow and ID passes read no alpha.
- Wet Roughness (default 0.15) and Wet Darkening (default 0.4, the share of
  the base color full wetness removes) are surface settings of the terrain
  (`Terrain_wetness`, `Terrain::set_wetness()`, each 0 .. 1 by
  `wetness_refusal()`), written to the terrain material's layer wetness and
  from there to its material record (`wet_roughness`, `wet_darkening`); an
  edit rebuilds no chunk and no body. `Terrain_surface_operation` edits them
  (`wet_roughness`, `wet_darkening` of `Terrain_surface_change`), the store
  keeps them in the terrain record (a record without them opens with the
  defaults), the Properties rows "Wet Roughness" and "Wet Darkening" and
  `terrain_set_surface` set them, and `terrain_get` reports them.
- The Tint Color is a linear factor per channel, 0 .. 1, as every color edit
  of the editor (a material's base color, the Paint tool's vertex color);
  `to_tint_bytes()` rounds it to the unorm8 tint the dab moves toward, and no
  sRGB conversion is made anywhere on the path: the chunk build multiplies
  the vertex color by tint / 255. The height and slope ramp colors it
  multiplies are linear values too (`get_terrain_color()`: grass 0.20,
  0.40, 0.10).
- `update_layer_chunks()` of the layer is `Terrain::update_color_chunks()`,
  which marks the changed regions in the color dirty set ("Storage") and
  rebuilds the chunk meshes holding the changed samples
  (`Terrain_chunk_change::color`, the surface map's narrow rule), and no
  collision body, so a stroke, its cancel, undo and redo wake no body. The
  vertex color multiplies the base color with a palette (the layer mix) and
  without one (the ramp), `doc/erhe/terrain.md` "Chunk meshes".
- The layer is no navigation input: a stroke leaves a built navigation mesh
  current, and its end, undo and redo notify nothing.
- The layer is part of each `erhe::terrain::Region`, so a region the region
  operation keeps while it is out of the terrain keeps its layer, and a
  resample carries it by the library's rule (an Upsample makes each sample a
  2 x 2 block, a Downsample keeps the even samples).
- The Terrain tool takes Tint, Wet and Dry on either button ("Terrain
  tool"); MCP `terrain_stroke` and `terrain_set_tool_settings` take them.

## Macro variation

Large soft color patches over the ground that break the repetition of a
tiled texture seen from far away (`doc/plans/terrain_materials.md` D5).

- The settings (`Terrain_macro_variation`, `Terrain::set_macro_variation()`,
  checked by `macro_variation_refusal()`): Macro Variation (off by default),
  Macro Color 1 and 2 (linear 0 .. 1 per channel, defaults (0.80, 0.75,
  0.65) and (0.75, 0.85, 0.75)), Macro Scale 1 and 2 (the noise cell sizes
  in metres, 0.1 .. 10000, defaults 20 and 120) and Macro Strength (0 .. 1,
  default 1). They are written to the terrain material's macro variation
  (`erhe::primitive::Macro_variation`, `doc/erhe/primitive.md`) and from there
  to its material record; an edit rebuilds no chunk and no body.
- The base color, after the layer mix (or the vertex color ramp without a
  palette), the vertex color and the wetness, is multiplied by
  `erhe_macro_variation()` of `standard.frag` at the fragment's world
  position p:

  ```
  n1 = erhe_surface_noise(p / scale_1)
  n2 = erhe_surface_noise(p / scale_2)
  m  = mix(color_1, 1, n1) * mix(color_2, 1, n2)
  factor = mix(1, m, strength)
  ```

  `erhe_surface_noise()` (`erhe_detail_blend.glsl`) is 3D value noise in
  [0, 1): eight integer hashes of the cell corners blended by smoothstep, no
  texture fetch. Each color shows where the noise at its own scale is low,
  so the two scales give patches of two sizes; strength 0 gives exactly 1.
  Color and scale 1 and 2 are `macro_color_0` / `macro_scale_0` and
  `macro_color_1` / `macro_scale_1` of MCP and the store.
  The cost is two noise evaluations (16 hashes) per fragment while the
  switch is on, and nothing while it is off (`ERHE_USE_MACRO_VARIATION`,
  `doc/erhe/shader_variants.md` "Macro variation").
- It acts with and without a palette: the multiply is one line on the base
  color either way, so the unlayered terrain takes it at the same cost.
- The pattern is tied to the world position, not to the terrain: a terrain
  keeps the world axes and moves only by translation, and World XZ, the
  default texture source, also samples the world, so moving a terrain
  leaves the patches where they lie in the world (as its World XZ textures
  do) and two terrains side by side show one continuous pattern.
- `Terrain_surface_operation` edits the settings as one field
  (`macro_variation` of `Terrain_surface_change`), the store keeps them in
  the terrain record's `macro_variation` object (a record without it opens
  with the switch off), the Properties rows set them and
  `terrain_set_surface` / `terrain_get` carry them ("MCP").

## Terrain tool

`Terrain_tool` (`terrain/terrain_tool.hpp`) is a toolbox tool built after
the Foliage Paint tool (D8). Its values are `Terrain_tool_config` (version
8), the `terrain_tool` section of the editor settings: the left button's
operation (raise, lower, smooth, flatten, paint, spray, unpaint, smudge,
material smooth, material smudge, tint, wet, dry, in this order of
`Terrain_brush_operation`, whose values 10 - 12 are unused, so saved values
keep their meaning and a saved walkability operation reads as the default;
default raise) and the right button's
(`right_operation`, default lower), radius
(default 20 m), strength (default 5), falloff (default 0.5), the palette
entry of each button's paint and spray (`entry`, default 0, and
`right_entry`, default 1), spray strength (default 1), the brush shape
(`shape`, `Terrain_brush_shape` sphere or circle, default sphere) and the
smudge patch anchor (`patch_anchor`, `Terrain_smudge_patch_anchor`
sample_grid or brush_center, default sample_grid), whether a height
stroke's end moves the standing content (`move_content`, default on;
"Following a height stroke") and the Tint Color (`tint_color`, linear RGB
0 .. 1, default white). The two
buttons share the radius, the strengths, the falloff and the shape. The
sphere weighs a sample by its 3D distance from the brush centre on the
terrain, so a cliff more than a radius above or below the centre is left
out; the circle by its horizontal distance (`doc/erhe/terrain.md` "Brush
dabs"). Smudge and material smudge carry a brush-sized patch of samples
along the drag (`doc/erhe/terrain.md` "Smudge"): anchored to the sample
grid the patch moves in whole samples, nothing is resampled and a still
brush changes nothing; anchored to the brush centre it follows motion below
a sample by bilinear reads and writes, and a still brush off the sample grid
blurs slightly. A settings file without
the section, or without the fields of a later version, reads the defaults.

- The brush is the content hover hit of the hovered viewport when its mesh is
  a part of a terrain (`find_part_terrain()`), updated on the hover messages:
  the hit's (x, z) at the terrain's own height there; a hit whose (x, z) has
  no quad gives none. A hit on an outer skirt wall therefore gives the brush
  on the terrain's edge when its (x, z) falls on a quad and none when it falls
  outside. No height comparison is made, so a terrain far from the origin
  gives a brush wherever its surface is hovered. During a stroke only the
  stroke's terrain gives a brush.
  The brush radius is the configured radius within the hovered terrain's
  `get_max_brush_radius()`, read at each brush update and each stroke's
  begin, so a resample's new spacing applies from the next hover and the
  next stroke.
- `tool_render()` draws two outlines of 64 segments laid on the terrain
  surface, each point at the terrain's height (a segment whose end has no
  quad under it is left out), for the radius and the falloff start, radius
  * (1 - falloff), and a short vertical line at the centre. For the circle
  the outlines are circles about the centre. For the sphere each outline
  shows where the sphere of its radius about the centre on the terrain cuts
  the terrain: per outline direction, in terrain local space, a walk of 16
  steps along the draped radial finds the first step whose 3D distance from
  the centre reaches the radius and 12 bisection steps refine it (bounded
  work, no allocation, computed where the brush updates, not per frame); on
  flat ground it is the circle. The sphere also draws the brush sphere
  itself with `Primitive_renderer::add_sphere()` (great circles and the
  view silhouette, hidden arcs at half alpha) in the terrain's frame. The
  falloff start outline is drawn when the open stroke's operation, or
  without a stroke either button's, reads the falloff (`uses_falloff()`). The colors are
  `terrain_brush_color` and, during a stroke, `terrain_stroke_color` of the
  Debug Visualizations style (Terrain Brush row).
- A plain left press with a brush begins a stroke of the left button's
  operation (`Terrain_stroke`) and a plain right press one of the right
  button's, each with its own palette entry; a press the terrain refuses
  (paint or spray with an entry that holds no material, a surface operation
  but unpaint with an empty palette) begins none and shows why under Last
  Stroke (and logs it at info). With a brush
  the plain right press is the tool's whether or not its stroke begins, so a plain right drag
  does not turn the camera, while Alt + right drag tumbles it as without
  the tool (both drag bindings match their modifiers exactly). Without a
  brush a right press reaches the camera and the viewport context menu.
  The two commands are `Terrain_tool.stroke` and
  `Terrain_tool.right_stroke`.
- The press makes its command the active mouse command at once, with or
  without a stroke: while that button is held, no mouse command accepts
  the other button's press (it begins nothing, and the camera does not see
  it), and the tool's keys come first (Escape cancels also before the
  first pointer motion). A stroke ends at the release of its own button.
- While the button is held the tool's update command applies one dab per
  update at the brush centre with the frame's time step
  (`Time::get_frame_advance_ns()`; 1/60 s on the deterministic clock), at
  most `max_tool_dab_time_step` (50 ms): below 20 frames per second a
  stroke slows down instead of growing its dabs. The stroke rebuilds the
  chunks per dab; after a height dab the tool sets the brush centre and
  circles to the new heights. The release of the stroke's button ends the stroke (one
  undo entry, or none when nothing changed). Escape cancels it. Losing the
  tool's priority ends an open stroke as a release does.
- Shift and the wheel scale the radius by 1.1 per step within 0 .. 200 m
  (T4.3): a step down from under 0.01 m gives 0, a step up from there starts
  at 0.01 m. A change of a value, by the wheel or a Tool Properties widget,
  applies to the open stroke's next dab and to the brush at once; a stroke
  follows its own button's operation and entry and keeps its layer (an
  operation of the other layer applies from the next stroke), and a newly
  selected entry that holds no material leaves the open stroke on its entry.
- The walkability operations are not the tool's
  (`is_terrain_tool_operation()`; the Navigation Paint tool paints the
  navigation polygons, `doc/editor/navigation.md` "Painting"):
  `set_operation()` and `set_values()` take none of them, and MCP
  `terrain_set_tool_settings` refuses them for either button.
- `set_operation()` and `set_entry()` (each takes the button),
  `set_radius()`, `set_strength()`, `set_falloff()`,
  `set_spray_strength()`, `set_shape()`, `set_patch_anchor()`,
  `set_content_follow()` and `set_tint_color()` are the one change site of the
  values, used by the widgets, the wheel and MCP `terrain_set_tool_settings`.
- Tool Properties: Left Operation and Right Operation (labels Raise, Lower,
  Smooth, Flatten, Paint, Spray, Unpaint, Smudge, Material Smooth, Material
  Smudge, Tint, Wet, Dry),
  Radius, Strength (when either button sculpts), Spray Strength (when either
  button sprays, material smooths, material smudges, tints, wets or dries),
  Falloff, Brush Shape (Sphere, Circle), the checkbox Anchor Smudge Patch
  to Samples (when either button smudges or material smudges: checked is
  sample_grid); for each button that paints or sprays a Left or Right Palette
  Entry combo listing
  the eight entries of the terrain the brush was last on by index and
  material name (formatted into a stack buffer, no allocation per frame);
  for each button whose operation reads the palette, when that terrain's
  palette is empty or the entry holds no material, a line saying so; Tint
  Color (a `ColorEdit3` of the linear values, when either button tints);
  for each button that wets or dries, when the terrain the brush was last on
  has an empty palette, a line saying its wetness is not drawn; the
  checkbox Move Content (when either button sculpts the heights); the radius the hovered terrain allows when it is below the
  configured one, one line naming the bindings, and what the last stroke did
  (dabs, the most chunks one dab rebuilt, the content nodes moved).
- The begin (with its button and operation), the release, the cancel and an
  abandoned stroke log at info.
- Working size (T1.4), measured in the Release headless build on an
  integrated GPU with the default look and LOD selection on, the camera
  150 m above a 1024 x 1024 sample noise terrain (256 chunks, 1 m
  spacing) and a 1611 x 1360 viewport: a 4.0 ms median frame at rest (p90
  4.3 ms), and a 14.9 ms median frame (p90 17.6 ms, max 27.6 ms) during a
  held stroke of 20 m radius, 100 frames with one dab and its chunk
  rebuilds per frame. The frame times are the loop periods of
  `get_frame_ticks`, read after the release for the frames of the stroke.

## Storage

A scene's terrains are stored in `<scene file name>.erhe_terrain` beside
the scene file (`get_terrain_container_path()`: `level.glb` has
`level.glb.erhe_terrain`, so two scene files never share one), an
`erhe::asset_store` container (`doc/erhe/asset_store.md`). It is authoring
data: it is not the editor asset `<stem>.erhe_editor`, which holds derived
data only, and no editor action that drops or rebuilds derived data touches
it. The code is `terrain/terrain_store.{hpp,cpp}`.

- Items, keyed by the kind and the terrain's storage id (a 64-bit value
  `make_terrain()` makes at random and the store keeps), a region's also by
  its coordinate:
  - one `Item_kind::terrain` item per terrain; its `meta` is JSON with
    `format_version` (`terrain_store_format_version`, 1), `storage_id` (16
    hex digits), `name`, `translation`, `visible`, `sample_spacing`,
    `region_size`, `snow_height`, `checker_cells`, `collision_level`,
    `height_blend` (a boolean), `blend_width`, `height_influence`,
    `texture_source` (a texgen mode identifier, `get_identifier()`),
    `height_map` (`texture`: a texture name or null, `channel` "r" .. "a",
    `rotation` in radians, `scale` and `offset` as [x, y]),
    `palette` (8 material names or null), `surface_rule` (`flat`, `steep`,
    `snow`: a palette entry or null), `texture_coordinates` (null, or the
    record of "Texture coordinates": `out_of_date`, `method`
    (`area_transport` or `isotropic`), `max_abs_log`, `rms_log`,
    `anisotropy` (`max_log`, `rms_log`, `flat_max_log`, `flat_rms_log`, or
    null when unknown) and `planar` (`max_abs_log`, `rms_log`, `anisotropy`,
    or null when unknown)) and `regions` (the coordinate list). A record
    without `method`, `anisotropy` and `planar`, written before them, reads
    as the transport method with unknown figures (empty optionals in the
    record; JSON has no NaN, so unknown is a missing or null field), and its
    area error is the transport solver's own.
    `checker_cells`, `collision_level`, `height_blend`, `blend_width`,
    `height_influence`, `texture_source`, `height_map` (and each of its
    fields), `wet_roughness`, `wet_darkening`, `macro_variation` (an object
    of `on`, `color_0`, `color_1`, `scale_0`, `scale_1`, `strength`, each
    optional), `palette`, `surface_rule` and
    `texture_coordinates` are optional: a meta without them reads as 16, 0,
    height blend off, 0.2, 1, World XZ, no height map, wet roughness 0.15,
    wet darkening 0.4, the macro variation's defaults (off), an empty palette, an unset rule and no texture
    coordinates, so a
    container written before the fields opens, and a build
    that does not know them ignores them, which is why the format version
    stays 1. A palette material is named by its material name, the identity a
    material keeps across Save Scene and open (its glTF material name, as the
    graph assets name their output materials); the scene file's save writes
    every library material, used or not (`doc/editor/scene_serialization.md`),
    and every palette material, also one deleted from the library, which the
    palette keeps (`Gltf_export_arguments::extra_materials`). At the open the
    scene file's materials are in the library before the terrain items apply; a name found
    there takes the first material of that name, a name not found is logged
    as a warning and its entry left empty. A palette that does not read (not
    an array of at most 8 names or nulls) or a rule entry outside 0 .. 7
    makes the terrain item unreadable. The height map's texture is named by
    its texture name in the same way: the save writes every library
    texture, used or not, and the height map also when it is not in the
    library (`extra_textures`), and the open loads every image (`doc/erhe/gltf.md`),
    a name not found at the open is logged as a warning and the terrain has
    no height map, and a height map that does not read or fails
    `height_map_refusal()` makes the terrain item unreadable;
  - one `Item_kind::terrain_region` item per region, its payload the region
    byte form of `erhe::terrain` (`doc/erhe/terrain.md`), its `meta` the
    format version, the storage id, the coordinate and `payload_hash` (the
    XXH3-128 of the payload, `erhe::hash::Xxh3_128_hasher`, 32 hex digits);
  - one `Item_kind::terrain_surface` item per region whose surface map is
    painted, keyed as its region item, its payload the surface byte form
    (`doc/erhe/terrain.md` "Surface byte form"), its `meta` that of a region
    item. A region without one is all unpainted, so a container written
    before the surface map opens unpainted. A build without the `terrain_surface`
    kind skips those rows when it lists the items (`Asset_store::for_each_item()`
    logs each as a malformed row): it opens the terrain unpainted, and its
    saves neither list nor remove the surface items, so they stay in the
    container. When such a build removed a painted region, this build finds
    that region's surface item claimed by no terrain at the open and marks the
    container unreadable, so its saves are refused.
  - one `Item_kind::terrain_walkability` item per region whose walkability
    layer holds a painted sample (`Region::is_walkability_automatic()` is
    false), keyed as its region item, its payload the walkability byte form
    (`doc/erhe/terrain.md` "Walkability byte form"), its `meta` that of a
    region item. A region without one is all automatic, so a container
    written before the layer opens automatic. A build without the kind
    treats its items as one without `terrain_surface` treats surface items:
    it opens the terrain automatic and its saves keep the items, and a region
    such a build removed leaves an item no terrain claims, which marks the
    container unreadable at the next open of this build.
  - one `Item_kind::terrain_color` item per region whose color layer holds
    a sample that is not neutral (`Region::is_color_neutral()` is false),
    keyed as its region item, its payload the color byte form
    (`doc/erhe/terrain.md` "Color byte form"), its `meta` that of a region
    item. A region without one is neutral (white, dry), so a container
    written before the layer opens untinted; a build without the kind treats
    its items as one without `terrain_walkability` treats walkability items.
  - one `Item_kind::terrain_texcoord` item per region of a terrain with
    texture coordinates, keyed as its region item, its payload the
    displacement byte form (`doc/erhe/terrain.md` "Displacement byte form"),
    its `meta` that of a region item. When the terrain meta has the record,
    a region without its item, or whose item does not read, is an unread
    region. When it has none, the region's item is not read: a build without
    the kind rewrote the meta without the record and kept the items, so the
    open logs one warning per terrain, the terrain opens without coordinates
    and the next save removes the items.
  Each item's `info` is `{"save": n}`, n the container's save serial (the
  record `terrain.save_serial`), so the items one save wrote are those of
  its serial. The record `terrain.scene_id` is the scene id of the scene
  whose terrains the container holds (`Scene_settings::scene_id`, which the
  scene file's `ERHE_scene` carries; Save Scene of a scene with terrains
  makes it with `Scene_root::get_scene_id()` before it writes the settings).
  The record `terrain.items` lists the keys of the terrain items; the open
  checks it against the items. The record `terrain.save_token` is 128
  random bits (32 hex digits) that each store writes anew, so it tells
  apart two states of the container that have the same save serial.
- The dirty state is on the terrain item. `Terrain::update_chunks()` (the
  height change site of strokes, their undo and redo, and region add and
  remove), `add_region()` and `insert_region()` mark the regions whose
  heights changed with a change serial (`get_dirty_regions()`).
  The surface map has its own set (`get_dirty_surface_regions()`), marked by
  `update_surface_chunks()` (surface strokes, their undo and redo) and by
  `add_region()` and `insert_region()`: a height stroke leaves it, a surface
  stroke leaves the heights' set. The texture displacements have a third set
  (`get_dirty_texcoord_regions()`), marked for every region by
  `swap_texture_displacements()` (a generate, a clear and their undo) and by
  `add_region()` and `insert_region()`. The walkability layer has a fourth
  (`get_dirty_walkability_regions()`), marked by `update_walkability()`
  (walkability strokes, their cancel, undo and redo) and by `add_region()`
  and `insert_region()`. The color layer has a fifth
  (`get_dirty_color_regions()`), marked by `update_color_chunks()` (tint
  strokes, their cancel, undo and redo) and by `add_region()` and
  `insert_region()`. `remove_region()` drops the five marks.
  `swap_data()` (a resample and its undo) marks every region in the five
  sets, since the container holds them at the other resolution: the next
  save rewrites every region, surface map, displacement map, walkability
  layer and color layer and removes the surface, walkability and color items
  of unpainted regions,
  and a save, an undo and a save rewrite them again. A save of a terrain without coordinates removes
  the texcoord items the container holds for it. `update_all_chunks()` (a new
  terrain, the snow height) rebuilds without marking. The terrain item
  itself (name, translation, visibility, the surface settings, palette,
  rule, region list) is
  rewritten at every save. The terrain also keeps the container it was last
  stored to or loaded from (`get_stored_container()`); leaving its scene
  (delete, and the undo of its create) clears it, since a save meanwhile
  removes its items.
- The scene's `Terrain_system` keeps, per container, the storage ids of the
  terrains it loaded from or stored to it (`add_known_storage_id()`), the
  save token it last wrote there or loaded from there
  (`set_container_token()`), and the containers it does not write, with
  the reason (`set_unreadable_container()`).
- Save Scene runs the store in the three phases of the scene file's save
  (`Gltf_scene_save`, `doc/editor/scene_serialization.md` "Saving in the
  background"), for a scene file only (a Scene item of an Export has no
  terrain):
  - `begin_terrain_store()`, on the main thread where the save starts:
    nothing to store when the scene has no terrain and knows no storage id
    of the container (such a save neither creates nor changes it); refused
    when the container is marked unreadable (one error line carrying the
    reason). Otherwise it copies every terrain's item meta, its region list,
    its three dirty sets, the heights of every region, the surface byte form
    of every painted region (an all-unpainted map has no copy) and the
    displacement byte form of every region of a terrain with coordinates, the walkability byte
    form of every region with a painted walkability sample and the color byte
    form of every region whose color layer is not neutral, since which regions the
    write needs is known only inside its transaction. A background save
    starts only when the scene is quiescent (no operation queued, no live
    edit such as an open stroke), and the write reads only this copy, so a
    stroke started while the save runs cannot reach what is written. The
    copy holds 4 bytes per sample, 4 more per sample of a painted region,
    1 more per sample of a region with a painted walkability sample and 4
    more per sample of a tinted region, for the
    save's duration: 4 MiB for 1024 x 1024 unpainted samples (64 MiB
    at the 4096 x 4096 sample limit); it takes under 1 ms for 1024 x 1024
    samples.
  - `write_terrain_store()`, in the write phase after the scene file is
    written (the save worker of `Scene_save_service`, or the main thread for
    a synchronous save). A `-journal` beside the container is first rolled
    back as at the open (below). An existing, non-empty container is checked
    on a `prepared_read_only` open before it is opened for writing, so a
    refused store leaves the file as it is (`Open_mode::authoring_read_write`
    switches a WAL-mode file to the rollback journal at its open,
    `doc/erhe/asset_store.md`): it is refused when its `terrain.scene_id` is
    another scene's, when it holds terrain items and no scene id, or when it
    holds an item whose storage id is neither a terrain of the scene nor a
    known one; the container is then marked unreadable for the session. So
    a Save Scene As onto a path whose container is an older one of the same
    scene holding other terrains is refused. Otherwise it opens the
    container with `authoring_read_write` and takes the writer turn
    (`Write_transaction`); with the turn held no other writer changes the
    file until the commit, and the checks run again. Inside the transaction
    the container's `terrain.save_token` decides what is written: when it is
    the token this scene last wrote or loaded, the container is unchanged
    since, and a terrain last stored to it gets the region items of its dirty
    regions, the surface items of its surface-dirty regions, the texcoord
    items of its texcoord-dirty regions, the walkability items of its
    walkability-dirty regions and the color items of its color-dirty
    regions only; when
    it differs (another scene or editor stored to the file, or the file was
    replaced, a backup restored or a `git checkout`) or the container is
    new, every region of every terrain is written. A terrain not last
    stored to this container (a Save As went elsewhere meanwhile, or the
    terrain left and re-entered the scene) is written whole too. The
    transaction writes every terrain item, those regions and surface maps,
    the removal of the items of known storage ids the scene no longer holds
    (removed terrains, removed regions, the surface item of a region that is
    now all unpainted, the walkability item of a region that is now all
    automatic, the color item of a region that is now neutral, the texcoord
    items of a terrain without coordinates)
    and the four records, and the container is closed. A
    clean region, or the clean surface map or walkability layer of a painted
    region, the container lacks (the file was changed outside the editor) fails the
    store. Measured in a Release build on a
    1024 x 1024 sample terrain (16 regions of 256, 4 MB) on an NVMe ext4
    file system: the write takes 4.9 ms with every region and 1.8 ms with
    one region, on the worker; the whole Save Scene of that scene takes
    51 ms and 34 ms.
  - `finish_terrain_store()`, on the main thread as the save finishes:
    after a stored write a terrain's regions whose change serial is still
    the copied one are clean, the container is its stored container, its
    storage id is known there and the written token is the scene's token of
    the container; after a failed or refused write the scene forgets its
    token of the container and every terrain of the copy is written whole
    at the next save.
  The outcome (`Terrain_store_result`: `nothing_to_store`, `stored`,
  `refused`, `failed`, the reason, the counts of terrains and regions
  written and items removed, and the terrains stored without regions that
  did not read; `written_surface_count` the surface items,
  `written_texcoord_count` the texcoord items, `written_walkability_count`
  the walkability items, `written_color_count` the color items) is in
`Gltf_scene_save_report::terrain_store` and the
  `terrain_store` object of the `save_scene` job (`get_save_status`). A
  refused or failed store leaves the scene file saved (`saved: true`) and
  logs one error line, "Terrain store of scene '<scene>' <outcome>:
  <reason>; the terrains are not stored", in `logs/log.txt` and the Log
  window (an open the asset store refuses adds its own line). The editor
  keeps no "unsaved changes" state for a scene (closing a scene discards
  its edits without a prompt), so a terrain edit marks nothing beyond its
  dirty set either.
- Save Scene to another path (Save As) writes a complete container there
  carrying the scene's id: a save does not change the scene id, so both
  scene files and both containers carry the same one, and each container
  is found by its own file's name.
- Opening a scene file (`finish_open_scene_gltf()`, on the main thread with
  the frame's command buffer, after the file's nodes are in the scene)
  calls `load_terrain_store()`. A `-journal` file beside the container
  that is non-empty and whose 8-byte header is not zeroed is the hot
  journal of a save that died inside its transaction (the editor or the
  machine stopped), which a read-only open cannot roll back: the open logs
  a warning naming the container file, opens it once with
  `authoring_read_write` (SQLite rolls it back to the last commit and
  removes the journal) and closes it. An empty or zeroed journal (a
  finished transaction of a truncating or persisting journal mode) is left
  alone without a warning. An absent or 0-byte container means
  no terrains, and so does a container with the asset tables and no scene
  id and no terrain item (what a first save leaves when it dies before
  its commit, since `authoring_read_write` makes the tables before the
  first transaction). Otherwise it opens the container read-only
  (`Open_mode::prepared_read_only`, which never creates or writes the file;
  a WAL-mode file is read with its bytes unchanged), lists the `terrain`,
  `terrain_region`, `terrain_surface`, `terrain_texcoord`,
  `terrain_walkability` and `terrain_color` items by kind, refuses the container when its
  `terrain.scene_id` is missing or is not the scene's, takes its
  `terrain.save_token` as the scene's token of the container, checks every
  terrain item's meta against the limits of "Settings and limits" (format
  version, storage id,
  a name `terrain_name_refusal()` accepts, a translation finite in float, an
  allowed sample spacing and region size, the snow height rule, the
  checker cells, blend width and height influence rules when the field is
  present, a boolean height blend, region
  coordinates within the limit and listed once; integers are range-checked
  as 64-bit values before any narrowing), every region item's meta against
  its key and its terrain (format version, storage id, coordinate) and
  every region payload (`read_region_bytes()`: size, magic, version, finite
  heights; then its XXH3-128 against the meta's `payload_hash`) and the
  region's surface item when it has one (its meta as a region item's,
  `read_surface_bytes()` into the same region, then its hash) and its
  walkability item and its color item when it has them (the same, with
  `read_walkability_bytes()` and `read_color_bytes()`), so the surface
  maps, the walkability layers and the color layers are in the regions
  before the chunks are built; makes the
  terrain items under the scene root and builds their chunks, and closes
  the container. All regions load (G1). An item that does not read is
  logged as an error with its key and skipped; a region item no loaded
  terrain claims and a `terrain.items` record that does not list exactly
  the terrain items are errors too, and so is a surface, walkability or color
  item no loaded terrain claims. A region whose heights, surface map,
  walkability layer or color layer does not read is skipped: a terrain keeps the regions that did
  not read (`get_unread_regions()`): `terrain_get` lists them and the
  Properties window's Terrain group shows an Unread Regions line; a terrain
  left without a region is skipped. Opening the 1024 x 1024 terrain takes
  1.6 s, all of it the chunk build (256 chunks).
- A container that does not open, holds another scene's terrains, or has
  any problem above is reported at the open, and the scene opens without
  the terrains it could not read. The container is marked unreadable, and
  every later Save Scene to it refuses the terrain store and leaves the
  file byte for byte; a save to another path stores the terrains that
  loaded there, and its result names the terrains stored without regions.
- The container is open only inside a save's write phase and inside the
  open: no scene holds it, so nothing keeps it locked after a save, an open
  or a scene close, and the file can be copied whenever no save runs.
- `terrain_scene_refusal()` refuses a terrain in a scene whose Save Scene
  stores none: a USD-backed scene (its Save writes a USDA layer and no
  terrain container, and its open loads none) and a prepared run (Save and
  Export refuse it). `terrain_create` and the Create window's form apply
  it.
- An Export writes no terrain: the Scene item leaves `session_only` items
  out, and a prepared run opens no terrain container.

## MCP

Handlers in `src/editor/mcp/mcp_server_terrain.cpp`, schemas in
`config/editor/mcp_tools.json`. Positions are world positions. A tool that
addresses a terrain takes `terrain_id` (a non-negative integer) or
`terrain_name`, or none when the scene has exactly one terrain. Every
argument is checked for its type and range and refused with an MCP error.
The editing tools (`terrain_create`, `terrain_add_region`,
`terrain_remove_region`, `terrain_set_surface`, `terrain_set_palette`, `terrain_resample`,
`terrain_clear_texture_coordinates`) run their operation through
`Operation_stack::execute_now()`: during a live edit (a drag held open) the
operation is refused and the reply is the reason; behind a scene save hold
it is queued and the reply is the scene name, the terrain's id and `queued:
true` (the MCP server refuses these tools while a save runs, so the hold is
not met in practice).

- `terrain_create`: scene, name (refused when the scene root has a child of
  that name), position, `sample_spacing` (0.25 .. 16 m), `region_size` (64,
  128, 256, 512 or 1024), `region_min` and `region_count` (at most 64 regions
  and 4096 x 4096 samples) and `fill` (`flat` with a height, or `noise` with
  height, amplitude, feature size, octave count and seed). Every argument is
  checked with the library's validity rules (`is_valid_sample_spacing()`,
  `is_valid_region_size()`, `is_valid_noise_parameters()`) and refused with
  an MCP error, since the library aborts on invalid input; the position
  must be finite in float. Executes a `Terrain_create_operation` at once and
  replies with the `terrain_get` fields.
- `terrain_set_palette`: `entries` (at most 8 items, each a material name of
  the scene's library, a material id or null; the list replaces the whole
  palette, shorter lists leave the rest empty and `[]` clears it; an
  unchanged entry keeps its material, also one deleted from the library) and `rule` (an object of
  optional `flat`, `steep`, `snow`: a palette entry 0 .. 7 or null for unset;
  a key left out keeps its value; an entry may name an empty palette entry,
  which draws in the terrain material's white), both optional and every value checked
  before anything changes (an unknown material, a material of another scene,
  more than 8 entries, a rule entry of 8, an unknown key and a wrong type are
  refused with an MCP error). Executes one `Terrain_palette_operation` of the
  fields that change and replies with the `terrain_get` fields plus
  `recorded` and `rebuilt_chunks`.
- `terrain_get`: name, id, `storage_id` and `storage` (the container it was
  last stored to, by file name, the reason the scene's container is not
  written, the dirty region, dirty surface region, dirty texcoord region,
  dirty walkability region and dirty color region counts and the unread regions; "Storage"), `texture_coordinates` (null,
  or `out_of_date`, `method`, `max_abs_log`, `rms_log`, `anisotropy`
  (`max_log`, `rms_log`, `flat_max_log`, `flat_rms_log`; null when unknown),
  `planar` (`max_abs_log`, `rms_log`, `anisotropy`; null when unknown) and
  `hash`, the `hash_texture_displacements()` as 32 hex digits; "Texture
  coordinates"), `texture_coordinates_job` (null before the first job, else
  `method`, `state`
  `solving`, `applying` or `finished`, `outcome` (null while it runs, then
  `applied`, `cancelled`, `discarded` or `refused`), `reason`,
  `cancel_requested`, `rebuilt_chunks`, `progress` (`started`, `held`,
  `level_index`, `level_count`, `iteration`, `fraction`), `converged` (null
  until solved and for a cancelled solve; the transport tolerance reached,
  or the isotropic solve converged on every level) and, once solved,
  `solver`: for the transport method `cancelled`, `planar_error` and
  `error` (the solver's own density metric, each `max_abs_log`, `rms_log`
  and `folded_triangle_count`), `tolerance`, `tolerance_reached`, `levels`
  coarsest first with `cells`, `iterations`, `tolerance_reached` and
  `end_error`, and `seconds`; for the isotropic method `cancelled`,
  `isotropy_weight`, `curvature_smoothing_radius`,
  `curvature_turning_radius`, `curvature_floor`, `tolerance`, `converged`,
  `pinning_rotation`, `pinning_residual`, `levels` coarsest first with
  `cells`, `iterations`, `linear_iterations`, `converged`, `stalled`,
  `repair_scale`, `start_energy` and `end_energy`, and `seconds`; for both
  `quality` and `planar_quality` (`measure_texture_map()`: `max_abs_log`,
  `rms_log`, `anisotropy` with the four figures, `folded_triangle_count`;
  null when cancelled)),
  `visible`, position, sample spacing, region size, snow
  height, `checker_cells` and `checker_cell_size` (metres), `collision_level`,
  `height_blend` (boolean), `blend_width`, `height_influence`,
  `texture_source` (the texgen mode identifier), `height_map` (`texture`
  name or null, `channel`, `rotation`, `scale`, `offset`),
  `wet_roughness`, `wet_darkening`, `macro_variation`, `macro_color_0`,
  `macro_color_1`, `macro_scale_0`, `macro_scale_1`, `macro_strength`,
  `surface_hash` (`Terrain_data::hash_surface()`), `painted_sample_count` (a
  pass over the surface maps), `walkability_hash`
  (`Terrain_data::hash_walkability()`), `walkable_sample_count` and
  `blocked_sample_count` (a pass over the walkability layers), `color_hash`
  (`Terrain_data::hash_color()`), `color_painted_sample_count` (the samples
  that are not neutral, a pass over the color layers),
  `collision_body_count` (chunks with a body) and `collision_dirty_count`
  (chunks whose heights changed since their body was built), region count and coordinates, sample count, sample bounds, lowest
  and highest height (a pass over the samples), `kept_height_range` (the
  item's kept range, which equals them), `hash`
  (`Terrain_data::hash_heights()` as 32 hex digits), `palette` (per entry
  `entry`, `material_name`, `material_id`; null for an empty one),
  `surface_rule` (`flat`, `steep`, `snow`), chunk count, `chunk_vertex_format`
  (`layer_weights_chunk_count`, the chunks on the layer weight format, and
  `vertex_bytes`, the vertex bytes of the chunks' soups),
  `walkability_overlay_view_count` (the scene's views in Terrain
  Walkability, "Walkability") and the chunks
  (coordinate, node id, name), `chunks_with_edge_lines` (chunks whose
  original variant holds an edge list), `edge_list_count` (the distinct
  lists among them) and `scene_edge_list_count` (the distinct lists of every
  terrain of the scene, "Chunks").
- `terrain_get_height`: the world height, position and normal at world
  (x, z) and `surface_weights`, the 8 palette entry weights there
  (`erhe::terrain::get_surface_weights_at()` with the terrain's rule, snow
  height and set entries, summing to 1), and `color`, the color layer of the
  sample nearest the position (`sample` [i, j], `tint` [r, g, b] and
  `wetness` as their stored bytes; null where that sample is not
  allocated), or `outside` where no quad exists.
- `terrain_raycast`: world `origin` and `direction` (arrays of 3 finite
  numbers, the direction non-zero) and an optional `max_distance` (metres,
  not negative; no limit without it); replies `terrain_id` and `hit` false,
  or `terrain_id`, `hit` true, `distance`, the world `position`, the world `normal` of the triangle
  hit and `face` (`front` or `back`), from `intersect_world_ray()`.
- `terrain_add_region`: `region` [i, j] and `fill` (that of
  `terrain_create`); refused with an MCP error by
  `terrain_region_add_refusal()`. Executes a `Terrain_region_operation` at
  once and replies with the `terrain_get` fields.
- `terrain_remove_region`: `region` [i, j]; refused by
  `terrain_region_remove_refusal()` (not allocated, or the last region).
  Executes at once and replies with the `terrain_get` fields.
- `terrain_set_surface`: `snow_height`, `checker_cells`,
  `collision_level`, `height_blend` (boolean), `blend_width`,
  `height_influence`, `texture_source` (a texgen mode identifier,
  `parse_texgen_mode()`), `height_map` (a texture name of the scene's
  library, null or "" for none), `height_channel` ("r" .. "a"),
  `height_map_rotation` (radians), `height_map_scale` and
  `height_map_offset` ([x, y]), `wet_roughness`, `wet_darkening`,
  `macro_variation` (boolean), `macro_color_0`, `macro_color_1` ([r, g, b]
  in 0 .. 1), `macro_scale_0`, `macro_scale_1` and `macro_strength`, each
  optional, type-checked and checked by `snow_height_refusal()`,
  `checker_cells_refusal()`, `collision_level_refusal()`,
  `blend_width_refusal()`, `height_influence_refusal()`,
  `height_map_refusal()`, `wetness_refusal()` and
  `macro_variation_refusal()` (an unknown
  `texture_source` is refused with the list of names, a texture name the
  library lacks with that name) before anything changes; executes one
  `Terrain_surface_operation` of the values that change and replies with
  the `terrain_get` fields plus `recorded`, `rebuilt_chunks` (every chunk
  for a snow height change, none otherwise) and `rebuilt_bodies` (every
  chunk's body for a collision level change, none otherwise).
- `terrain_resample`: `direction` (`upsample` or `downsample`); refused by
  `terrain_resample_refusal()` with the reason, and a missing or other
  direction, an unknown argument, or a `terrain_id` that names no terrain (a
  chunk's id among them) is refused with an MCP error. Executes one
  `Terrain_resample_operation` and replies with the `terrain_get` fields
  plus `rebuilt_chunks` and `rebuilt_bodies`.
- `terrain_generate_texture_coordinates`: optional `method` (`isotropic`,
  the default, or `area_transport`; another value is refused), `tolerance`
  and `max_iterations_per_level` of the chosen method (defaults 0.1 and 50
  for the transport map, 1e-6 and 100 for the isotropic map), checked by
  `texture_map_parameters_refusal()`; for the isotropic method
  `isotropy_weight` (default 0.3) and the curvature parameters of R13,
  `curvature_smoothing_radius` (3 m), `curvature_turning_radius` (16 m) and
  `curvature_floor` (0.05), checked by `isotropic_map_parameters_refusal()`
  and refused with `area_transport` ("applies to the isotropic method
  only"); and `hold` (boolean, the test hook of "Texture coordinates"); a
  missing terrain (a chunk's id among them), an unknown argument and
  `terrain_texture_coordinates_generate_refusal()` of the method are
  refused with an MCP error. Starts a job and replies at once with the
  `terrain_get` fields, the job `solving`. A caller waits by reading
  `terrain_get` until `texture_coordinates_job.state` is `finished`; there
  is no synchronous form.
- `terrain_cancel_texture_coordinates`: requests the cancel of the
  terrain's running job ("cancelled over MCP"); refused with an MCP error
  when none runs. Served during a live edit.
  `terrain_release_texture_coordinates_hold`: releases a held job; refused
  when none runs. Both reply with the `terrain_get` fields.
- `terrain_clear_texture_coordinates`: refused by
  `terrain_texture_coordinates_clear_refusal()` and for a missing terrain;
  executes one `Terrain_texture_coordinates_operation` that clears and
  replies with the `terrain_get` fields plus `rebuilt_chunks`.
- `terrain_stroke`: `operation` (raise, lower, smooth, flatten, smudge,
  paint, spray, unpaint, material_smooth, material_smudge, mark_walkable,
  mark_blocked, clear_walkability, tint, wet, dry), `radius`,
  `strength` (default 5, the operations of the spray strength 1), `falloff`,
  `points` (world [x, z], 1 .. 4096), `time_step` (default 1/60 s),
  `shape` (sphere, the default, or circle), `patch_anchor` (sample_grid,
  the default, or brush_center), `move_content` (a boolean, default true:
  a height stroke's end moves the standing content) and, for
  paint and spray, `entry` (0 .. 7), each type-checked and checked against
  the brush limits and `terrain_brush_refusal()` (a surface operation but
  unpaint with an empty palette, and paint and spray with an entry that
  holds no material, are refused with the reason), and every dab with `is_valid_brush_dab()` or
  `is_valid_surface_dab()`, before the first dab: a refused call changes
  nothing. Runs one `Terrain_stroke` (`at_end`) with one dab per point and
  replies with the `terrain_get` fields plus `dab_count`, `recorded`,
  `rebuilt_chunks`, `rebuilt_bodies` (0 for a surface stroke) and
  `moved_content` (the content nodes its end moved). A
  walkability operation takes `radius`, `shape` and `points` only:
  `strength`, `falloff`, `time_step`, `entry` and `patch_anchor` are refused
  with an MCP error, and each dab is checked with `is_valid_walkability_dab()`
  ("Walkability"). `tint` takes `color` ([r, g, b], linear factors in 0 ..
  1; required for tint and refused for every other operation) and its
  strength is the spray strength (default 1); `entry` and `patch_anchor`
  are refused, and each dab is checked with `is_valid_color_dab()` ("Color
  layer"). `wet` and `dry` take no `color`, and otherwise as tint. Refused
  while a live edit is open (a stroke of the tool).
- `terrain_get_walkability`: world `position` [x, z], optional
  `slope_limit_degrees` (in (0, 90), default 45) and `smoothing_radius`
  (metres, 0 .. 64 sample spacings, default 0.3), the defaults of the
  navigation build's agent; at the sample nearest the position the layer's
  `value` (`automatic`, `walkable`, `blocked`), `slope` (the gradient
  length of the smoothed heights), `slope_degrees` and `score` (g) of
  `compute_walkability_field()` over the whole terrain, with `sample` [i, j]
  and the world `sample_position`; `outside` true where that sample is not
  allocated.
- `terrain_get_tool_settings`: the tool's values, whether it is active, its
  brush (terrain id, centre, radius on that terrain, and `circle_radius`:
  the horizontal distance of the outer outline's first point from the
  centre), the brush `shape`, `patch_anchor` and `move_content`, whether a stroke is open, the open stroke's button
  (`stroke_button`: left, right) and operation (`stroke_operation`), null
  without one, and the brush colors of the style.
  `terrain_set_tool_settings` sets `operation` and `entry` (the left
  button's), `right_operation` and `right_entry`, radius, strength, falloff
  `spray_strength`, `shape`, `patch_anchor`, `move_content` and `tint_color`
  ([r, g, b] in 0 .. 1) as the widgets do, each argument type-checked and
  range-checked before any changes (an operation of the walkability layer
  is refused for either button); both replies carry the twelve values.
- `terrain_get`, `terrain_get_height`, `terrain_get_walkability`,
  `terrain_raycast`, `terrain_cancel_texture_coordinates` and
  `terrain_get_tool_settings` are the terrain tools the MCP server serves
  while a live edit is open, so a check reads the heights during a held
  stroke.
- `set_active_tool` and `get_input_state` name the tool `terrain`.
- `get_scene_nodes` reports `show_in_ui` per prim, which tells the listed
  terrain item from its unlisted chunks.

## Verification

`scripts/terrain_verify.py` (helpers of `scripts/prepared_asset_verify.py`)
has the groups `--only-create` (settings, 512 x 512 samples, 64 chunks, the
same hash for the same arguments, undo and redo, listing, argument
refusals, the rules of "Structure" on a chunk, the material and the chunk
root, Cut and Paste, a group holding the terrain, delete, undo and redo of
the terrain, the scene close of a second terrain releasing every item, no
warning or error in the log), `--only-render`
(in linear renders, `render_scene_image` output `linear`, whose pixels are
the shader's values, with Shader Debug Terrain Checker: coverage against
the empty scene in near-gray checker tones with a green and a warm tint
both present, each tint threshold halfway between gray and the tint the
shader's constants give, level 0 under the camera and a higher level far
away from `lod_nodes`, a hidden terrain leaves the image; on a flat terrain
seen straight down, two adjacent cells across a region border and every
cell of a 6 x 4 block around the corner of four regions have the tone of
their terrain UV parity, each tone (luminance over the V.N shade) within a
quarter of the tone gap of the shader's 0.75 and 0.45, the tone changes
across the region border as inside a region; at 64 checker cells two
points of one 16-cell cell show the two tones as one undo entry that
rebuilds no chunk and undo gives the 16-cell image back, a snow height
change rebuilds every chunk once as one undo entry and its undo keeps the
checker cells, a call with the current values records and rebuilds
nothing, the 6 x 4 and 4 x 4 blocks keep their parity tones at 256 and at
2 cells, `terrain_set_surface` refuses 512 and 48; the image is the same
with the sun off and with a bright red sun, the steep side of a sculpted
plateau is darker than its flat top, and a far band of higher level chunks
seen at a grazing angle has a small pixel deviation; with Shader Debug None
the flat terrain covers the view, its resolved base color (Shader Debug 37)
is the ramp's grass and it is lit in that color, it differs from the
checker image, the sun turned off halves its brightness and a red sun
reddens it, and a box above it darkens terrain pixels, at least as many as
the box covers, while the rest keeps its color)
and `--only-pick`
(`raycast` straight down meets `terrain_get_height` within 1 mm, a viewport
click on a chunk selects the terrain) and `--only-query` (`terrain_raycast`
on a flat terrain hits straight down and obliquely at the known world
positions and distances, from below on the back face; a ray beside the
terrain, beyond its far edge, pointing away, from below pointing down and
beyond `max_distance` misses while a control ray beside each hits; 40 rays
at points of a noise terrain of short features on a 0.5 m grid, 10 of them
from below, hit at the `terrain_get_height` height within 1 mm with the
expected face, and those from above at the distance of `raycast` on the
chunk meshes within 1 mm; a removed region takes its quads out of the ray
and undo brings them back; a terrain moved by `set_node_transform` is hit
at its new place and not at a point it left; the argument refusals; no
warning or error in the log) and `--only-collision` (a new terrain has one
static body per chunk and the body tools refuse a chunk; `create_physics_body`,
`edit_physics_body` and `set_item_property` of `Node_physics.motion_mode`
on the terrain item are refused and it has no body; a dynamic box
dropped on the flat terrain rests at the surface plus its half size and
sleeps, one beside the terrain falls; a box on a raised plateau rests on
it; a stroke lowering the ground under the sleeping box wakes it onto the
lowered surface at the stroke's end, and the stroke's undo pushes it back
up onto the old surface; a resting box sits within the resting contact
depth of the surface, and a box and a stack of two rest on a 2 m raise
within that depth after the stroke's end, after its undo and redo with no
simulation between, and after 3 s of simulation, and the lifted box keeps
its exact position and sleeps through a stroke elsewhere in its chunk (on
Box3D it sleeps again within 120 frames and within 1 mm of its position);
a box asleep on a static slab 12 m under the
terrain and a box asleep on a slope keep their exact positions and sleep
through strokes elsewhere in their chunks, except that on Box3D, which
wakes every body touching a changed static shape (`doc/erhe/physics.md`),
the slope box wakes, sleeps again within 120 frames and stays within
1 mm of its position (the backend is the `physics_library` of
`get_physics_state`); a static box created touching
a sleeping box leaves it asleep; a 3 m rise under a resting box lifts it
onto the raised surface with the box stacked on it; a sleeping long box centred over a neighbour chunk wakes
when a stroke rebuilds only the chunk under its end; collision levels 1
and 4 rebuild every body and no chunk while the boxes keep resting, a
0.2 m box where level 4 lies 0.56 m above the sample grid is lifted onto
it, and undo restores the level;
removing a region drops the box resting on it while the box on the region
beside keeps resting; a terrain moved up by 10 m holds a box at its new
surface and its sleeping box follows it down 5 m; a box resting on a
static slab falls when the slab is deleted; deleting the terrain drops its
box and after the undo a dropped box rests on it with a body per chunk;
the glTF file holds no chunk and the box is its only node with a body; the opened terrain has its collision level and a body per chunk and
holds a dropped box; closing the scene releases its items; no warning or
error in the log besides the box generator's normal fallback) and
`--only-regions` (a noise region
added beside the terrain raises the counts and draws the quads across the
border in `raycast` and `terrain_get_height`; its heights equal those of a
reference terrain made at once over the same region set with the same fill,
hash included; a flat region changes the hash and the kept height range,
which equals a pass over the samples after every change; the corner quad
of four regions appears and disappears with the diagonal region; its
removal restores the hash and removes the border quads from the ray; undo
and redo of both restore the hashes and the quads; the argument refusals,
types included; the Create window's form; the Properties group in a
`capture_screenshot` whose allocated cells are checked for their color, the
grid's cell count with a region 3000 regions away, a region added and
removed through the grid, the arm dropped by a selection change and by an
MCP add, a Snow Height drag and a Checker Cells drag as one undo entry each; no warning or error in the
log), `--only-sculpt` (on a flat terrain one raise dab raises the centre by
strength times the time step and leaves a sample outside the radius, lower
mirrors it, smooth lowers the peak of a bump, a sphere raise beside a 6 m
plateau leaves the plateau's rim sample inside the horizontal radius
unchanged while the circle raise changes it, flatten brings a noise area to
the height under the first point, a smudge drag from a 5 m plateau into flat
ground carries height beyond the plateau and leaves the end nearer its own
height than the start's, as one undo entry of the heights only that undo
restores, a smudge drag of six samples with a full push carries a 4 m
bump's shape six samples (peak and flank heights), a move of 0.4 samples
records nothing with `patch_anchor` sample_grid and carries the bump with
brush_center, `raycast` meets the new surface, a stroke
across a chunk border leaves the shared sample at one height in
`terrain_get_height` and in rays on both chunks, a stroke beside the terrain
records nothing, the argument refusals with types and the 64 m limit at
0.25 m spacing; the Terrain tool through the input drivers, its values set
by `terrain_set_tool_settings`: the brush at the pointer at the terrain's
height with its circle at the radius, Shift + wheel scaling the radius by
1.1 with the circle following, the sphere shape's outline within the radius
on the noise terrain, a `capture_screenshot` with the tool showing
pixels of the brush color the one without it lacks, a held left drag
changing the heights while held with nothing recorded and `terrain_stroke`
refused, the release recording one entry and raising the height under the
pointer, Escape restoring the heights, undo restoring the hash, a held right
drag with raise selected open as a right lower stroke that sinks the height
while held, its release one lower entry with the camera unmoved, a right
drag with smooth selected opening no stroke, changing nothing and leaving
the camera, smudge on the left and on the right button each opening that
button's smudge stroke and recording one smudge entry that undo restores, a
right drag with material smooth on the terrain without a palette opening no
stroke, a left press while that right button is held beginning
nothing through the motion and the releases, Escape after a left press
before any motion restoring the heights with nothing recorded, Alt +
right drag moving the camera, a pointer beside the terrain giving no brush
and no stroke and a right drag there turning the camera, a pointer on a
skirt wall giving no brush or one on the edge and a stroke there changing allocated
samples only, a brush at each of 98 interior pointer positions of a terrain
at 100 km with 0.25 m spacing; after the cancelled strokes no chunk is
collision dirty and a box dropped at the pointer stays on the surface; turning edge lines on queues no full build of
a chunk and a rebuilt chunk has no Geometry like its neighbours; no warning
or error in the log) and `--only-undo` (a stroke of 40 dabs is one entry and
rebuilds its two dirty chunks once, undo and redo restore the hashes before
and after it, a second stroke is a second entry, the kept height range equals a pass over
the samples; no warning or error in the log) and `--only-save` (the first
save of a never-saved scene writes the terrain item and every region, the
glTF file names no terrain and no chunk mesh, a save after one stroke
rewrites only its region by the items' save serial, stroke, save, undo,
save stores the content from before the stroke, a removed region and a
deleted terrain lose their items and get them back after undo and a save,
a save to a second path writes a complete container, close and reopen give
the same hash and settings (64 checker cells included, stored in the
meta) with a ray hit and a stroke on the reopened
terrain, a container whose terrain meta lacks `checker_cells` opens with
16, a save back to the first path after a second writes every region,
a scene without terrain makes no container, `col.glb` and `col.gltf` keep
apart, a read-only container fails the store in the reply and the next save
writes whole, thirteen unreadable containers (not a container, an SQLite
file without the asset tables, a terrain item of another format version, of
a sample spacing out of the limits or of 48 checker cells, the `terrain.items` record deleted or
short of a key, another scene's container, a region item whose meta names
another storage id, another region or format version 99, two region
payloads of one size swapped, one byte of a region payload changed) are
named at the open, list their unread regions, and two saves refuse them
(with a terrain made in the scene where none loads) and leave them byte for
byte; a reopen after the container is fixed clears the unreadable mark; a
0-byte container opens as none, a truncated region loads as an unread
region that a save to another path reports; two open scenes of one file
and a container restored from a backup under an open scene are written
whole by the next save and reopen with that scene's hash; a hot journal
is rolled back at the open with one warning and the terrain loads with its
committed hash, and an empty or zeroed journal gives no warning; a container of the asset tables alone opens as no terrains
and stores a terrain made then; a first save onto another scene's
container, also in WAL mode, is refused with one error line and leaves the
file's bytes; a Save As onto an older container of the scene that holds a
terrain the reopened scene does not know is refused; a save after every
terrain is deleted leaves an empty `terrain.items` that reopens clean;
`terrain_create` is refused in a prepared run; the save and open times of
a 512 x 512 sample terrain of 16 regions; no warning or error in the log outside the cases
that expect them) and `--only-place` (a Block row dragged from the Level
Kit window with module and surface snap on: over a flat terrain 3.5 m
above the editor grid, over a sculpted plateau, and after the drag crossed
the grid over that terrain, the plateau and a second terrain at height 0,
the preview shows with its base at `terrain_get_height` under its position
within 1 mm and x and z the pointer's rounded to the module, and the
release places one block at the shown pose as one undo entry; the same
holds on a slope of the plateau's falloff band, where the preview shows
with a surface found and its position within the block's size of the
pointer's surface point; the cube palette brush outside kit mode over the
flat terrain, the plateau's top and a slope of it previews with the hover
point at `terrain_raycast`'s height within 1 mm and the brush's centre
along that triangle's normal from it, and a click places one cube at the
preview under the scene root as one undo entry; on a translated box with
Snap to Polygon off the cube previews straight above the hovered point and
with it on away from it; foliage strokes on the flat
terrain and on the slope place grass at `terrain_get_height` within 1 mm,
each a child of the scene root, an erase stroke smaller than the flat stroke
removes exactly the grass inside its radius and its undo brings it back, undo and redo of the slope
stroke, a terrain stroke elsewhere that rebuilds the chunk leaves every item
where it was, and the saved glTF file holds the grass and no chunk, the
reopened scene every item at its position at the root; no warning or error
in the log after the Level Kit window's thumbnails besides a kit item drag's
preview material warning and the Hotbar quad material's glTF export warning) and `--only-navigation` (a
navigation mesh over a flat 64 x 64 sample terrain reads its chunk as one
input mesh of 7938 triangles, the surface without the 504 skirt triangles,
covers the terrain to within 1 m of its edges at the surface's height and
not beyond them, within 5 % of the expected area; a stroke makes it stale;
after a steep 6 m plateau and a gentle mound are sculpted no walkable
polygon lies at the plateau wall's middle heights while its top and the
mound's sides have polygons, the wall has steep polygons and the status
reports them, the top is found but not reachable from the seed and the
ground is, a path across the terrain is found and complete and one onto the
top is not (different islands); moving, hiding and deleting the terrain
make it stale and their undo current, so do a region add, a region removal
and a sculpt stroke, an `agent_max_slope` edit (every chunk mesh rebuilt) is
"settings changed" alone and current when set back, a palette and a surface
paint stroke leave it current, and a build after a 1 m move lays the ground
1 m higher; a stored navigation mesh reopens current, and a sculpt stroke
on the reopened scene makes it stale and its undo current; a
control scene without the terrain has no polygon over its area; over a bell
of 23 m and radius 20 m (one raise dab) the walkable border's vertices lie
within 1.5 cells plus the library's border accuracy of the two circles where
the slope is the 45 degree limit, the flank between them is steep polygons
and nothing else is, the status reports their count and area, a scene image
with `navigation_mesh` `all` is orange on the flank and one with `reachable`
has no orange pixel, and a `terrain_slope_radius` edit makes the mesh stale
until it is set back; on the flat terrain a build with nothing changed is a
flood alone and a build after a walkability stroke a rebuild, a
`mark_blocked` line across it cuts the walkable area into two islands with
every walkable vertex beside the line at the painted border plus the agent
radius (within one cell), its undo and a build join the area again with the
area before the line, and save, close, open and a build give the same
walkability hash and reachable area as before the save; a `mark_walkable`
stroke up the bell's 60 degree flank joins its top to the ground after a
build and `clear_walkability` over it separates them again; no warning or error in the log besides the GPU timer
pool warning) and `--only-surface` (a flat terrain with a 30 m
plateau of radius 40 m and a snow height of 20 m, three materials of
distinct base colors as palette with the rule entries: along a pixel row and
column of a down camera, each pixel's resolved base color (Shader Debug 37,
linear) equals within 0.03 the mix of the palette colors by the
`terrain_get_height` weights at its world position (Shader Debug 36), with
flat ground, the wall, the snow top and a mid slope all sampled and the
weights summing to 1; lit, the lit pixels of the three areas have their
material's hue; the first palette rebuilds every chunk, an entry's material
change rebuilds none and changes the pixels, a rule change rebuilds every
chunk and no body; undo and redo of the edits, and undoing the first palette
renders bit for bit as before any palette; Terrain Checker keeps its tone
ratio over a palette; deleting a palette material from the library keeps the
entry and the look, a call naming it for its unchanged entry records nothing,
and the undo lists it in the library again; the refusals; a palette material
deleted before Save Scene is in the reopened library, and the reopened
terrain keeps the palette and the rule and draws them; a textured palette
material no mesh uses (a texture of the imported
`SM_Deccer_Cubes_Textured.glb`, repeat wrap) tiles a flat terrain every
10 m of world x at UV scale 0.1 and every 4 m at 0.25 (Shader Debug 37 along
a pixel row), also across a chunk border; no warning or error in the log
besides the GPU timer pool warning of three open scenes,
`doc/plans/open_items.md`; then the height map, on a flat terrain of a
written `hb_source.gltf` (two textured layer materials and a material
showing the height texture, sine stripes along u, which no mesh uses) with
entry 1 sprayed in by a falloff brush: the share of the upper entry per
pixel is read against the two layers drawn alone, and the height against
the height texture drawn as a base color; with the height map the image
differs from the linear mix and among the mixed pixels the upper entry
gains where the height is below 0.3 and loses where it is above 0.7 (each
by more than 0.1); Height Influence 0 equals the linear mix within 2e-3 and
Height Blend off exactly; with the palette entries swapped the same
material loses among low heights and gains among high ones; the height
map's scale and its rotation each change the image and undo restores it bit
for bit; at the terrain UV texture source the height reference moves and
the boundary follows the moved reference; the palette materials' own Detail
Blend height textures change nothing; without a height map the image is the
linear mix with Height Blend on, and undo and redo of the clear; the
refusals; save and open keep every height map field, the container names
the texture and the reopened library holds it, a container without
`height_map` opens without one; no warning or error; then painting, on a flat terrain of two regions
with a palette of four materials: `terrain_stroke` refuses paint with an
empty palette and with an entry that holds no material, with the reason, a
bad entry and a spray strength of 20, material smooth and material smudge
with an empty palette (with the reason), at strength 20 and, for material
smudge, off the terrain, changing nothing; a paint stroke gives
entry 3 weight 1 inside the brush and leaves entry 0 outside, in
`terrain_get_height` and in the base color pixels, changes the surface hash
and not the height hash, rebuilds no body and leaves no chunk collision
dirty, and undo and redo restore the surface hashes; spray at 0.05 per second
over 4 s blends the entry in to 0.2 (the mean over 5 x 5 samples, within
0.02), a second stroke to 0.4, the pixel shows the mix, a weak spray of 240
dabs of 1/60 s also reaches 0.2, and undo and redo restore the hashes;
unpaint gives the rule's weights and color back, an unpaint over unpainted
samples records nothing; on a boundary of entries 2 and 3 material smooth
blends both sides and leaves the samples beyond its radius, and material
smudge dragged from entry 2 into entry 3 leaves entry 2's weight falling
along the drag, each one undo entry of the surface map that undo restores,
a material smudge drag of four samples with a full push carries the entry
boundary four samples and keeps it sharp;
the Terrain tool through the input drivers: a left
drag with an empty entry begins no stroke and logs why, a right drag with
paint strokes nothing, a held paint drag changes the surface with nothing
recorded and Escape restores the hash, the release records one paint entry
under the pointer with the heights unchanged, its undo restores the hash,
material smudge on the left and material smooth on the right button over a
painted spot record one entry each of the surface map only;
clearing the painted entry from the palette draws its samples by the rule
and rebuilds every chunk, its undo paints them again; removing the painted
region and undoing keeps the painting; a height stroke keeps the surface
hash; a paint stroke under a sleeping box rebuilds no body, logs no collision
build and leaves the box asleep where it lay; the first save writes a
surface item per painted region, a save after only a height stroke writes
one region and no surface item, after only a paint stroke one surface item
and no region, unpainting a region removes its surface item, save and reopen
keep the surface hash, the painted count and the image; a surface block with
an entry of 9 opens as an unread region with the reason logged, and the save
is refused with the bytes kept; a container saved before painting holds no
surface item and opens unpainted; no warning or error besides the cases'
own and the known ones) and `--only-edges` (edge lines on the noise
terrain, in `capture_screenshot` images of the scene's viewport with the
camera's far plane at 2 km and a magenta line color and width set by
`set_viewport_style`, which refuses non-finite, zero and out-of-range
values without applying them, and gets both styles back at the end: `terrain_get` reports every chunk with an edge list
and 4 distinct lists for the 64 chunks, and with a flat one-region
terrain added to the scene 4 lists for the scene, fewer than the two
terrains' own counts summed; seen straight down, no viewport
pixel has the line color with edge lines off and each quarter of the view
holds line pixels with them on; in a low view across the terrain the
viewport draws chunks at levels above 0 with LOD selection on and level 0
only with it off (`get_lod_stats`), the far half holds at most 0.8 of the
line pixels of level 0 at the coarser levels, every quarter keeps at least
0.1 of them and the near quarter at least 0.7;
a raise stroke leaves every chunk with a list and the list count unchanged,
and the lines change where the surface rose; no warning or error in the
log, and none of the indexed ribbon variants in the whole run) and
`--only-resample` (a painted noise terrain of 2 x 2 regions of 128 at 1 m with
a flat fifth region and 128 checker cells: the paint stroke recorded before
an upsample undoes after its undo on the original data and redo upsamples
the painted terrain again; an upsample halves the spacing,
doubles the region size, keeps the regions and quadruples the samples, chunks
and painted samples as one undo entry, builds a body per chunk with none
dirty, marks every region dirty in both sets and keeps the kept height
range; `terrain_get_height` at 15 points agrees within 0.1 mm and the world
positions of a down-angled view (Shader Debug 36) within 5 cm in all but
0.5% of the pixels, while those after a downsample, the control, do not; a
stroke records on the upsampled terrain; a box asleep on the flat region
stays within 1 cm and asleep again; undo and redo restore the states; a
downsample after the upsample is the original bit for bit; a downsample of
the original clamps the checker cells to 64 and its undo restores 128; the
refusals of a 0.25 m spacing, a region size of 64, a bad or missing
direction, an unknown argument and a chunk id change nothing, and that of
17 regions of 512 (the sample limit, 1088 chunks) is checked by
`--only-resample-limit`, which a whole run leaves out; the Properties buttons are disabled on the
refused terrain and a click upsamples; a save after the upsample rewrites
every region at 256 over those of 128, its undo marks every region dirty,
the next save rewrites them at 128 and reopens as the original, and the
upsampled terrain saved elsewhere reopens as it was; no warning or error
besides the GPU timer pool warning) and `--only-uv` (texture coordinates
on a noise terrain of 2 x 2 regions of 128 at 1 m: a new terrain has none
and a clear is refused; generate returns with the job solving and no
coordinates, and the job finishes applied with its progress at 1; generate
with the transport method is one undo entry rebuilding the 16 chunks
with the measured area error recorded and the solver's under half the
planar one; in a
straight-down Terrain Checker render the image differs from the planar one,
and the pixel pairs across the chunk and region borders straddle a cell edge
as often as those across the planar cell edges inside the chunks, within
0.1 and under one half (the control: on the planar map nearly every pair
across a border does, and almost none between cell edges); undo removes the
coordinates and renders the planar image byte for byte, redo the generated
one; a raise stroke sets out of date with the coordinates kept and its undo
clears it; a region add and a region remove set out of date and their undos
restore the coordinates' hash and clear it; Upsample carries them out of
date and Downsample after it gives them back bit for bit; a save writes a
texcoord item per region, a save after the generate's undo removes them and
writes no region, a save after its redo writes them again; the reopened
terrain has the hash, the freshness and the area error and renders the
generated image byte for byte, a save of it writes nothing and the next
reopen has the same hash; clear is one undo entry rebuilding every chunk;
the refusals (a second clear, a tolerance of 0, an iteration limit of 0, an
unknown argument, a chunk id) change nothing; a job held at the first
iteration is listed running in `get_async_status`, a second generate is
refused with the reason, a cancel finishes it cancelled with nothing
recorded and the background idle, a cancel without a job is refused, a
stroke before the release discards the result with the reason and records
the stroke only; the two methods on the group's noise terrain: a generate
without a method runs the isotropic map, its record has the method and
finite figures, its flatness weighted anisotropy and its area error (rms)
are below the planar map's and its flatness weighted anisotropy below the
transport map's, the transport record holds the job's measured figures and
the same planar figures, the undo of the second generate restores the
first record and the redo the second, a save and reopen keeps the method
and the figures, and the refusals of an unknown method, an isotropy weight
of 3 and of -0.1, a negative smoothing radius, a turning radius of 0, a
floor of 1.5, an isotropic tolerance of 0.1 and isotropic arguments with
`area_transport` change nothing (a steep tilted plane is not checked:
`terrain_create` has no tilt and no tool makes one cheaply); the Properties
window, driven by item label: Generate enabled and Clear disabled without
coordinates, a click on Generate applies one undo entry, Cancel shown and
Generate disabled while a held job runs and a click on Cancel finishes it
cancelled by the user with the coordinates kept, the Method combo and the
Isotropy slider shown, a click on the slider's centre and on Generate runs
the isotropic map at a weight near 1, a pick of Area Transport hides the
slider and Generate runs the transport map, a click on Clear one undo
entry, a pick of Terrain UV in
the Texture Source combo one undo entry (the row texts are read
from the kept `uv_properties.png`, since text runs are not recorded items);
a scene closed with a held job logs it cancelled ("the scene closed") and
the background work ends; the texture source on a terrain at -120 m with a
palette material whose base color texture tiles every 10 m: a new terrain
reports World XZ, the switch to Terrain UV is one undo entry rebuilding
nothing and its straight-down base color render equals the World XZ one
within two steps of the 8-bit texture (float rounding of the coordinate), the same source
records nothing and an unknown name or a number is refused; with generated
coordinates the image differs, and the mean luminance step between
neighbouring pixels across the chunk and region borders is under 1.5 times
that across other lines at both sources and with both maps (the control: a
texture shift of 8 m, which a seam at the region border at local 128 m
would be, steps over 3 times as far); two undos give World XZ and its image
byte for byte, two redos the generated one; the container stores the
source, the reopened terrain keeps it and draws the generated image with a
mean difference under a quarter of a source change's (the reopened texture
filters differently near its texel edges), and a meta without the field
opens at World XZ (the scene is the textured file opened, its cubes moved
out of the view, so its textures save; their LOD chain warnings at the
reopen are the only ones allowed besides the GPU timer pool's); no warning or error besides the GPU timer pool
warning; last, `request_exit` with a held job: the job is cancelled at the
shutdown, the process ends with 0 and logs no warning or error) and
`--only-walkability` (on a flat terrain of 2 regions of 64 at 1 m with a
raised plateau: a new terrain is automatic, flat ground scores 1 and the
plateau wall below 0 over 45 degrees; `terrain_get_walkability` refuses a
bad position, slope limit, smoothing radius and an unknown argument and
replies `outside` beyond the samples; a save of the never painted terrain
writes its region items and no walkability item; the refusals of
`strength`, `falloff`, `time_step`, `entry`, `patch_anchor` and a small
radius for a walkability operation change nothing; `mark_walkable` makes the disk
walkable with score 1, its edge sample included and the sample beyond it
automatic, also on the wall, and changes neither the heights, the surface
map nor a body, rebuilding the meshes of its chunks with the chunk items kept; a navigation mesh built before the stroke is stale
after it, current after its undo and stale after its redo; `clear_walkability` gives the hash of the never painted terrain
back; `mark_blocked` makes the disk blocked with score -1, a repeat records
nothing; one undo entry per stroke, three undos and redos restore each
walkability hash in turn; a `mark_blocked` stroke and its undo under a
sleeping box build no body and the box stays asleep where it lay; region
remove drops the region's painted samples and its undo restores the hash;
Upsample quadruples the blocked count with the brush centre still blocked,
its undo restores the hash and a Downsample after it gives the original
hash; a save writes one walkability item per painted region in the byte
form, a save after a stroke in one region writes that item alone, a region
cleared of paint loses its item at the next save, and save, close and open
keep the hash, the counts and the values; no warning or error besides the
known ones), `--only-walkability-tool` (the same terrain with a
smoothstep hill 20 m high over 20 m, its flank 56 degrees:
`terrain_set_tool_settings` refuses the three walkability operations for
either button, naming the Navigation Paint tool, and changes no value;
Tool Properties shows Strength, Spray Strength, Falloff and the palette
entry combo for raise and spray, and Strength and Falloff without Spray
Strength or the combo for raise and lower (the combos carry no label:
their count is compared); scene images
of the Terrain Walkability mode with a straight-down camera: never painted
flat ground is dim green and the flank dim orange, a color test the black
color and the lit terrain fail; a `mark_blocked` stroke turns its ground
full red and a `mark_walkable` stroke up the flank full green on the next
capture, with no navigation mesh built; undo and redo of the walkable
stroke give orange and green back; `agent_max_slope` 70 degrees draws the
flank green and 45 degrees orange again; a raise stroke steepening flat
ground turns it from green to orange; no warning or error besides the
known ones), `--only-follow` (a flat terrain: a raise under a resting box,
a static box, a box sunk into the ground in the falloff band and a child of
the resting box standing on the ground beside it moves the three boxes by
the rise under each origin and the child once with its parent, one undo
entry with `moved_content` 3; a box 2.5 m clear above the ground, a resting
box with `lock_translation_y`, a box beyond the stroke, an empty and a box
locked by `lock_items` stay, while that box's unlocked child standing on
the ground follows its own rise;
the static box's body follows its node; a dynamic box rises by the lift rule
alone, once; undo and redo give the heights and every pose back together;
a lower moves the same boxes back; `move_content` false and a walkability
stroke move nothing, a non-boolean `move_content` is refused; of two blocks
joined by a connector, the first follows its own rise and the joined one
moves with its join, staying joined, and undo puts both back; a row of
three joined walls over a raise of full falloff moves rigidly by the rise
under its first wall with every join joined, and a raise under the middle
wall alone moves no wall and keeps the joins; a Deccer cubes prefab
instance (an empty root) sunk 5 cm into the ground follows as one node,
none of its parts' local transforms changing; the Terrain
tool: Move Content on by default and shown in Tool Properties, a release
moves the resting box by the rise under it, Escape and Move Content off move
nothing; the walk over about 2,000 meshes is logged with its time; no
warning or error besides the GPU timer pool warning) and `--only-tint` (the walkability group's flat terrain: a save
of the never tinted terrain writes no color item; the refusals of a tint
without a color, a color outside 0 .. 1 or not of 3 numbers, an entry, a
patch anchor, strength 20 and a color for raise change nothing; a tint
stroke gives the disk the color's bytes, its edge sample included and the
sample beyond it white, changes neither the heights, the surface map, the
walkability layer nor a body, rebuilds the one chunk of its samples and
leaves a built navigation mesh current; Shader Debug Base Color captures
of a straight-down camera: without a palette the tinted pixel is the
capture before the stroke times the tint (the ramp's grass there), a test
the untinted grass and black fail, and the ground beyond is unchanged;
painting white gives the neutral hash and the first image bit for bit; one
undo entry per stroke, undo and redo give each side's hash and image bit
for bit; a weak stroke (0.425 units per dab) repeated moves the sample
about 51 units closer per stroke and reaches the color exactly; a tint
stroke and its undo under a sleeping box build no body; region remove and
its undo, Upsample (4 x the painted count) and Downsample (the original
hash) keep the layer; with a palette the tinted pixels are the flat entry's
color times the tint, and a stroke under the palette multiplies the
capture before it; the Terrain tool: `terrain_set_tool_settings` takes tint
and `tint_color` and refuses a bad color, the Tint Color row shows when
either button tints and not for raise and lower, a drag records one tint
entry with the color under the pointer, and Escape restores the layer; a
save writes one color item per tinted region (ERCL, 64 x 64 x 4 bytes), a
save after a stroke in one region writes that item alone, a region painted
white loses its item, save, close and open keep the hash, the count and the
tint, and the never tinted container opens neutral; no warning or error
besides the known ones) and `--only-wetness` (the tint group's flat terrain
under a palette of roughness 0.7: a new terrain has Wet Roughness 0.15 and
Wet Darkening 0.4; wet and dry with a color, an entry, a patch anchor or
strength 20 and the settings outside 0 .. 1 are refused and change nothing;
Shader Debug Base Color, Roughness and Vertex Color Alpha captures of a
straight-down camera: the dry ground reads alpha 0, the flat entry's color
and roughness 0.7; a full wet stroke is one wet undo entry, wetness 255
inside and 0 beyond, one chunk and no body rebuilt, and draws alpha 1, the
dry base color times 0.6 and roughness 0.15 within 1e-3 with the ground
beyond unchanged bit for bit; a weak stroke's partial wetness reads as its
byte / 255 in the alpha capture, and the base color and roughness there
follow D4 at that wetness; each setting edit is one entry that changes the
wet ground by D4 and not the dry, and its undo restores the captures bit
for bit; a box below the wet disk changes neither the debug nor the lit
captures; a dry stroke over both disks gives the neutral hash and the
captures from before bit for bit; save, close and open keep the hash, the
wetness bytes, both settings and the captures; without a palette a wet
stroke stores wetness 255 while the alpha stays 1 and every capture,
the lit one included, stays bit for bit; the Terrain tool takes wet and dry,
shows one empty palette line per wetting button on that terrain, and a
drag records one wet entry with wetness 255 under the pointer; no warning or
error besides the known ones) and `--only-macro` (the same flat terrain
without a palette, Shader Debug Base Color captures of a straight-down
camera: a new terrain has the switch off; scales outside 0.1 .. 10000 m, a
strength or a color outside 0 .. 1 and a switch that is not a boolean are
refused and record nothing; the switch on is one undo entry, rebuilds no
chunk and changes every terrain pixel, not to black, and its undo gives the
off capture bit for bit; strength 0 equals off bit for bit; after the
terrain moves 8 m along x the color at each world point stays within 1e-3
while the color 8 m on differs; with one color white the middle row crosses
its mean more than twice as often at a scale of 4 m as at 16 m, for both
scales; under a palette the switch changes the capture, off gives the
entry's color, on again the first capture bit for bit; save, close and open
keep the six settings and the capture; no warning or error besides the
known ones). `--keep` keeps the work directory with the images.

## Future work

- [plans/terrain.md](../plans/terrain.md)
- [plans/terrain_implementation.md](../plans/terrain_implementation.md)
- [plans/terrain_edge_lines.md](../plans/terrain_edge_lines.md)
- [plans/terrain_resample.md](../plans/terrain_resample.md)
- [plans/terrain_materials.md](../plans/terrain_materials.md)
- [plans/terrain_content_follow.md](../plans/terrain_content_follow.md)
- [plans/terrain_area_preserving_uv.md](../plans/terrain_area_preserving_uv.md)
