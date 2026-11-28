# Terrain

Stability: experimental

The editor puts a height map terrain into a scene: the `Terrain` item, its
chunk meshes, its regions, its user interface and the MCP tools that create,
read and edit it. The terrain's data
and arithmetic (sample grid, regions, fills, queries, the chunk mesh
builder) are `erhe::terrain` (`doc/erhe/terrain.md`); this document is layer
two of `doc/plans/terrain_design.md` D1. The code lives in
`src/editor/terrain/` and `src/editor/mcp/mcp_server_terrain.cpp`. A terrain
lives in memory only: Save Scene does not write it, and a scene opened from
a file has none.

## The terrain item

- `editor::Terrain` (`terrain/terrain.hpp`) is a transform prim
  (`erhe::scene::Xformable`) with the type bit `Editor_item_types::terrain`,
  the label `Terrain` and the grid icon in an earth color. It owns its
  `erhe::terrain::Terrain_data`, the snow height of the color ramp (120 m),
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
  run of coordinates stored as one gap entry. The caller then calls
  `update_chunks()`.
- `make_terrain()` makes the item with the flags `content`, `show_in_ui` and
  `session_only` and the channel locks `lock_rotation_mask` and
  `lock_scale_mask`: a terrain keeps world axes and unit scale, and the
  transform tools move it only (D6, Q4). `session_only` keeps the glTF and USD
  exporters off the item and everything below it; the item tree, the
  selection, rename, hide (the inherited `visible` hides the chunks with it),
  delete and undo treat it as any other node.
- The shared material is a child prim of the item: white base color,
  roughness 0.9, non-metal, `session_only` and without `show_in_ui`, so the
  content library does not list it. The chunks' vertex colors carry the ramp
  and the material's base color multiplies them.
- World positions reach the data through the item's transform:
  `get_local_position()` maps world (x, z) into the terrain's local (x, z),
  and `get_world_height()` / `get_world_normal()` answer the height and the
  normal of `Terrain_data::get_height()` / `get_normal()` in world space,
  empty where no quad exists.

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
  (position, normal, color as 32-bit floats) whose index list is level 0, the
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
  it. Neither build has an edge-line stream: a terrain draws no edge lines, at
  any level. Both variants are marked vertex colored.
- Per chunk the GPU holds two vertex copies of 4486 vertices (the editor's
  vertex format and the optimized one), level 0's indices twice (24 576
  surface and 1 536 skirt indices) and levels 1 .. 4 once (about a third of
  level 0 more), all 16-bit. The CPU keeps the soup (4486 vertices of 40 bytes
  and the level 0 indices) and the raytrace's Geometry and BVH. A rebuild of
  one chunk runs `build_chunk_mesh()`, fills a new soup and a new stored chain
  (reserved to size; the build takes the chain by move and frees it, so it is
  not reused), uploads two vertex and two index ranges, and builds the
  Geometry and the BVH of the raytrace.
- `make_raytrace()` builds the chunk's raytrace shape from the soup, that is
  level 0 with its skirt triangles: the terrain is hovered, hit by `raycast`
  and a surface of the placement rays like any mesh, and the skirt walls on
  the outer edge of the allocated area are such surfaces too (a raytrace of
  the surface triangles alone would need a second soup).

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
- `snow_height_refusal()`: finite, within +-1e5 m.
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
- `Terrain_snow_height_operation` sets the snow height and rebuilds every
  chunk, since the ramp's colors are vertex data; undo sets the earlier
  height. The Properties window records one per committed edit, so a
  snow height change rebuilds every chunk once.
- A `Terrain_region_operation` execute, undo or redo sends
  `Terrain_regions_changed_message` (the terrain's id) on the
  `App_message_bus`.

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
- Snow Height: the drag edits a copy, and its release queues one
  `Terrain_snow_height_operation`, so the chunks are rebuilt once per
  committed edit.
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

## MCP

Handlers in `src/editor/mcp/mcp_server_terrain.cpp`, schemas in
`config/editor/mcp_tools.json`. Positions are world positions. A tool that
addresses a terrain takes `terrain_id` (a non-negative integer) or
`terrain_name`, or none when the scene has exactly one terrain. Every
argument is checked for its type and range and refused with an MCP error.
The editing tools (`terrain_create`, `terrain_add_region`,
`terrain_remove_region`) run their operation through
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
- `terrain_get`: name, id, position, sample spacing, region size, snow
  height, region count and coordinates, sample count, sample bounds, lowest
  and highest height (a pass over the samples), `kept_height_range` (the
  item's kept range, which equals them), `hash`
  (`Terrain_data::hash_heights()` as 32 hex digits), chunk count and the
  chunks (coordinate, node id, name).
- `terrain_get_height`: the world height, position and normal at world
  (x, z), or `outside` where no quad exists.
- `terrain_add_region`: `region` [i, j] and `fill` (that of
  `terrain_create`); refused with an MCP error by
  `terrain_region_add_refusal()`. Executes a `Terrain_region_operation` at
  once and replies with the `terrain_get` fields.
- `terrain_remove_region`: `region` [i, j]; refused by
  `terrain_region_remove_refusal()` (not allocated, or the last region).
  Executes at once and replies with the `terrain_get` fields.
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
(`render_scene_image` coverage against the empty scene in the ramp's lit
colors, level 0 under the camera and a higher level far away from
`lod_nodes`, a hidden terrain leaves the image) and `--only-pick`
(`raycast` straight down meets `terrain_get_height` within 1 mm, a viewport
click on a chunk selects the terrain) and `--only-regions` (a noise region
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
MCP add, a Snow Height drag as one undo entry; no warning or error in the
log). `--keep` keeps the work directory with the images.

## Future work

- [plans/terrain.md](../plans/terrain.md)
- [plans/terrain_implementation.md](../plans/terrain_implementation.md)
