# operations/

Stability: stable

## Purpose

Implements the undo/redo operation system and all concrete editor operations.

## Key Types

- **`Operation`** -- Abstract base class with `execute(App_context&)` and `undo(App_context&)`. Has a unique serial ID, a description string, and an error state (`set_error`/`get_error`/`has_error`). What an execute that changes nothing says is in "Refusals and errors"; the level kit flow refuses a change whose floor fit would make an invalid outline (`doc/editor/level_tools.md` "Property flow").

- **`Operation_stack`** -- Manages three vectors: `m_queued`, `m_executed`, `m_undone`. Operations are queued via `queue()`, then executed during `update()` (called once per frame). Undo moves from `m_executed` to `m_undone`; redo moves back. Also an `Imgui_window` that displays the operation history. Binds Ctrl+Z/Ctrl+Y for undo/redo. A refused operation (`execute_now()`, `update()`, a group's `queue()`) is logged as a warning naming it and is not recorded, and it leaves the redo history as it was. A redo that refuses is noted the same way and keeps its entry where it is; the stack calls `clear_refusal()` before it, so the entry can run again. An edit whose new primitive cannot be built (`build_edit_primitive()` returns false, for example because a mesh memory pool is full) refuses with `c_primitive_build_refusal`: an operation that makes new geometry before it swaps a primitive, one that writes a Geometry in place after it has put the found values back, and a drag of mesh components by a cancel (`Mesh_edit_target::refuse()`). A caller that changes something before it has an operation asks `get_execute_now_refusal()` first. A caller of `execute_now()` reads `is_refused()` afterwards: the level kit entry points return the refusal as their error (`Level_kits::execute_entry()`), and the MCP tools that record at once reply an error naming it. `is_recording()` is true during the first execute of a new entry (not during undo, redo or an operation a tool runs outside the stack for a preview), and `get_recording_serial()` counts those first executes: the level kit flow report keys on them (`doc/editor/level_tools.md` "Flow report").

- **`Compound_operation`** -- Groups multiple operations into a single undo step. A child refused during an execute, the first or a redo, makes the compound undo the children before it, in reverse, and refuse with the child's reason (`execute_unless_refused()`).

- **`Mesh_operation`** -- Base for operations that modify mesh geometry. Contains a list of `Entry` objects, each storing before/after mesh primitives and node physics. `make_entries()` helper applies a geometry transformation function to all selected meshes. After each geometry transform, the output is sanitized (`Geometry::sanitize()` - fixes degenerate facets and NaN/Inf vertices) and validated (`Geometry::validate()`). When sanitization fixes problems, the pre-operation input geometry is saved to `debug_geometry/` as a `.geogram` file for investigation. A result with no facets (every face deleted, a merge by distance that collapses the mesh) is a legal result: it yields an empty `Primitive` that renders and raytraces nothing (`doc/erhe/primitive.md` "Empty primitives"), the mesh keeps it (no rigid body, since it has no convex hull), and undo restores the previous primitive like for any other operation. An operation whose function gives a finished mesh sets `m_result_process_flags` (what `process()` does to each result; by default connectivity, edges, smooth vertex normals and facet texture coordinates, which replace those of the mesh) and `m_result_normal_style` (the normals the result shows; by default those of its source) before `make_entries()`, and its callback may refuse with `set_refused()`: `Decimate_operation` does all three, and tells what `decimate_shown_mesh()` warned of in the log and the status line at its first execute.

- **Geometry operations** (all extend `Mesh_operation`):
  - `Catmull_clark_subdivision_operation`, `Sqrt3_subdivision_operation`
  - Conway operators: `Dual`, `Ambo`, `Truncate`, `Kis`, `Join`, `Meta`, `Gyro`, `Chamfer`, `Subdivide`
  - `Triangulate`, `Reverse`, `Normalize`, `Repair`, `Weld`
  - `Generate_tangents`, `Bake_transform`
  - `Merge_faces`
  - Delete and dissolve on the mesh-component selection
    (`doc/plans/mesh_modeling.md` section 4.3, `erhe_geometry/operation/dissolve.hpp`):
    `Delete_components` (a `Delete_context`: vertices, edges, faces, only
    edges and faces, only faces), `Dissolve_faces`, `Dissolve_edges`,
    `Dissolve_vertices` (each with its library options class) and
    `Dissolve_limited`. They read the active mode's set of the
    `Mesh_operation_parameters::component_selection` snapshot, emit a
    primitive without a selection unchanged, and carry the selection over to
    the result. `Dissolve_limited` runs on the component selection when the
    snapshot holds one, else on the whole of every mesh of the object
    selection.
  - Merge on the mesh-component selection (`doc/plans/mesh_modeling.md`
    section 4.4, `erhe_geometry/operation/merge_vertices.hpp`):
    `Merge_vertices` (a `Merge_vertices_options`: at center, at position,
    at first, at last, collapse, and the UVs option) and `Merge_by_distance`
    (a `Merge_by_distance_options`: threshold, centroid, include
    unselected). The library merges the vertices of whichever set the
    snapshot holds (vertices, the endpoints of edges, the vertices of
    facets), so both work in vertex, edge and face mode, and the survivor is
    the selection afterwards. The selection has no history order, so at
    first / at last keep the lowest / highest selected vertex index. The
    editor has no 3D cursor: at position takes the point in each mesh's
    local space - `Merge_vertices_operation` converts a world point (the
    component tool's last hovered content point,
    `Mesh_component_selection_tool::get_hovered_content_position()`) per
    mesh, and the MCP tool passes a mesh-local `position`.
    `Merge_by_distance` runs on the component selection when the snapshot
    holds one, else on the whole of every mesh of the object selection.
  - `Subdivide_edges` (`doc/plans/mesh_modeling.md` section 4.5,
    `erhe_geometry/operation/subdivide_edges.hpp`, a
    `Subdivide_edges_options`: cuts, smoothness, only quads) on the
    mesh-component selection: the library derives the edges from the
    snapshot's set (`get_selection_edges()`: the selected edges, every edge
    of the selected facets, every edge between two selected vertices). In
    edge mode the operation installs the result's inner edges (the edges the
    fills created) as the selection, falling back to the split halves of the
    general remap when no fill ran; in vertex and face mode the general
    remap stays (the selected vertices, the facets descended from the
    selected facets).
  - Split and rip (`doc/plans/mesh_modeling.md` catalog M9,
    `erhe_geometry/operation/split_components.hpp`) on the mesh-component
    selection: `Split_components_operation` splits the region (face mode:
    the selected facets; vertex / edge mode: the facets fully selected) off
    the rest, and in edge mode, when the selected edges hold no complete
    facet, tears the mesh along them (edge split); the region (or the torn
    side's edge copies) is the selection afterwards.
    `Rip_vertices_operation` (a `Rip_options` direction, or a world point
    converted per mesh into the direction from the torn vertices' centroid)
    rips in vertex and edge mode and selects the ripped vertices or edges.
    Positions do not change; the editor has no grab after the rip, so the
    user moves the ripped selection with the transform gizmo or a slide.
  - Fill and connect vertex path (`doc/plans/mesh_modeling.md` section
    4.10, catalog M15 and M16, `erhe_geometry/operation/fill.hpp` and
    `connect_vertices.hpp`) on the mesh-component selection:
    `Fill_operation` runs `fill_selection()` (two vertices closing a
    boundary chain, a free vertex plus a chain, edge cycles and chains or an
    edge net, the selected faces joined, or three or more vertices sorted
    around their centre - the first case that creates anything) and
    selects the new faces; nothing to fill leaves the geometry unchanged.
    `Connect_vertices_operation` runs `connect_selection()` (two vertices
    sharing no face: the cutting plane path; otherwise facet splits between
    the selected corners) and selects the new edges with the selected and
    inserted vertices.
  - Bridge edge loops (`doc/plans/mesh_modeling.md` section 4.10, catalog
    M14, `erhe_geometry/operation/bridge_loops.hpp`):
    `Bridge_loops_operation` runs `bridge_loops()` with its
    `Bridge_loops_options` on the mesh-component selection (face mode: the
    selected faces are deleted and their region boundaries bridged; edge
    and vertex mode: the loops of the selected edges) and selects the
    bridge faces; an invalid loop selection leaves the geometry unchanged.
  - Normals (catalog M10, `erhe_geometry/operation/flip_facets.hpp`):
    `Flip_facets_operation` runs `flip_facets()` on the facets of
    `get_selection_facets()` of the snapshot; `Recalculate_normals_operation`
    runs `recalculate_facet_normals()` with its `Normal_side` on those facets,
    or, when the snapshot is empty (object mode), on every facet of each
    selected mesh (a primitive without a selection in a component mode is
    emitted unchanged). Both keep every index and the selection.

- **Binary operations** (extend `Compound_operation`): `Union`, `Intersection`, `Difference` -- CSG operations.

- **Scene operations**:
  - `Item_insert_remove_operation` -- insert/remove prims from the scene tree; also how a content-library resource enters and leaves a scene (`make_library_attach_operation` / `make_resource_insert_operation`, `operations/library_attach_operation.hpp`, which place the resource prim under an explicit prim or, without one, under its kind `Scope`; the attach form also records the library's per-resource bookkeeping). The first insert keeps the world transform the caller gave the detached prim (`Xformable::set_parent`); a redo of the insert and an undo of a remove put the prim back with the local transform it kept while detached, so its transforms come back bit for bit. Selection: an insert's first execute leaves the selection as the operations before it in the entry made it and records that; its redo puts the recorded selection back and its undo the one from when it was built. A remove drops what left the scene; its undo puts the selection from when it was built back. Each goes through `Selection::set_selection()`, which drops nodes in no scene (`doc/editor/selection.md` "What can be selected")
  - `Item_parent_change_operation` -- reparent any `erhe::Hierarchy`: scene nodes, content-library resource prims and folder `Scope`s alike (the Hierarchy drag and MCP `reparent_item`). Execute keeps the world transform; undo puts back the authored local transform from before it, bit for bit
  - `Item_reposition_in_parent_operation` -- reorder siblings
  - `Node_transform_operation` -- undo/redo node transforms. Reset Transform
    (`Geometry.ResetTransform`, the Operations window and the Geometry menu)
    queues one per selected node, setting its local transform to the identity
    except for its locked channels (`apply_channel_locks()`); a mesh whose
    whole path from the scene root is then the identity draws as world-space
    vertices (`doc/erhe/shader_variants.md` "World-space vertices"). On a node
    that shows a paused pose it adopts it (`doc/editor/editor.md` "Adopting a
    pose").
  - `Pose_adoption_operation` -- first in the entry of a Properties row edit at a
    paused pose: the execute drops the animated layer of the edited properties,
    the undo shows the pose again (`doc/editor/editor.md` "Adopting a pose")
  - `Material_change_operation` -- undo/redo a whole `Material_data` snapshot (MCP `edit_material`); the Properties window records `Property_set_operation`s instead
  - `Property_set_operation` -- one property's local state (value, expression or none) before / after; the Properties window rows, MCP `set_item_property`, and MCP `edit_light` / `edit_camera` (one per field, grouped into a `Compound_operation` with a `Node_transform_operation` for `edit_light`'s position)
  - `Lightmap_tile_overrides_operation` -- a scene's lightmap quadtree leaf overrides before / after (the Lightmap window's and MCP's subdivide / merge); execute and undo let the Lightmap window re-prepare a live partition
  - `Merge_operation` -- merge multiple meshes
  - `Separate_selection_operation` (`operations/separate_operation.hpp`) --
    Blender's separate selection (P): the facets of each mesh's component
    selection (`get_selection_facets()`) become a new `Mesh` named
    `<original> separated` under the original's parent, at the sibling index
    after it, with its authored local transform, material per primitive, persistent flags
    and layer; the original keeps the rest
    (`erhe::geometry::operation::extract_facets()`). The constructor builds
    both geometries and primitives on the main thread from a
    `snapshot_component_selection()` (`items.hpp`); execute swaps the kept
    primitives in and inserts the node, undo removes the node (remembering
    its parent and index for redo) and swaps the original's primitives
    back, one undo entry. The original's rigid body follows the kept
    geometry's convex hull (`Mesh_operation::make_convex_hull_collision_shape()`)
    with its motion mode; the new mesh gets a static body only when the
    original's is static. The object selection is unchanged and the
    original's new geometry has no component selection. Separate by loose
    parts and by material are not implemented.
  - Mesh > Bake World-Space Meshes (MCP `bake_world_space_meshes`) is no
    operation: a `Scene_save_service` job that makes World-space mesh items
    in the editor asset and loads the scene's world-space form from them,
    leaving the node tree and the undo stack as they were
    (`doc/editor/world_space_bake.md`).
  - Mesh > Build Navigation Mesh (MCP `navigation_build`) is no operation
    either: a `Scene_save_service` job that installs the scene's navigation
    mesh, leaving the node tree and the undo stack as they were
    (`doc/editor/navigation.md` "Job").

- **In-place vertex edits** (NOT `Mesh_operation`: they mutate and reuse the SAME `Geometry` object so `Mesh_component_selection` entries keyed on the Geometry pointer survive, then rebuild one `Primitive` and share it across every mesh referencing the Geometry):
  - `Move_mesh_vertices_operation` -- moves a vertex set of one primitive (mesh-component transform commit) and, for a slide, sets the corner texcoords the slide re-interpolated (`doc/editor/transform.md` "Scalar edits"); turns the stored normals and tangents with the surface (`erhe::geometry::Frame_carry`, `doc/erhe/geometry.md` "Corner frames"), so hard edges, smooth meshes and hand-set normals keep their look; keeps the normal style; rebuilds static physics. Each execute reads the before positions, texcoords and frames from the state it finds, earlier queued operations included. Undo restores the primitives, frames and physics from before it ("Undo of an in-place edit" below).
  - `Set_geometry_attribute_operation` -- writes values of any number of attributes, each on its own elements, with the normal style of the rebuilt primitive; one rebuild. Its first execute reads the before values and the style from the state it finds, earlier queued operations included, and undo and redo reapply what it read and wrote. A Geometry Spreadsheet or `set_mesh_attribute_values` edit is one attribute; a corner frame edit is several ("Corner frame edits" below).
  - `Paint_weights_operation` -- rewrites `vertex_joint_indices_0` / `vertex_joint_weights_0` of a vertex set (one `Weight_paint_tool` stroke); no physics or normal work (positions unchanged), but the primitive rebuild refreshes the solid-wireframe / edge-line streams that carry their own copy of the joint data.

- **`Operations`** window -- ImGui window providing buttons for all geometry operations. Its "Components" section holds the delete and dissolve buttons, each enabled in the component mode whose set it reads (Delete Vertices and Dissolve Vertices in vertex mode; Delete Edges, Delete Only Edges and Faces and Dissolve Edges in edge mode; Delete Faces, Delete Only Faces and Dissolve Faces in face mode; Limited Dissolve with a component or a mesh selection), and the dissolve options as widgets; the options are `Operations` members read by the buttons and the `Geometry.Dissolve.*` commands. The commands are `Geometry.Delete.Vertices` / `.Edges` / `.Faces` / `.OnlyEdgesAndFaces` / `.OnlyFaces`, `Geometry.Dissolve.Faces` / `.Edges` / `.Vertices` / `.Limited`, and the mode-dispatching `Geometry.Delete.Selected` (Delete) and `Geometry.Dissolve.Selected` (Ctrl+X) of `doc/editor/mesh_component_selection.md`. The same section holds the merge buttons - Merge at Center, at Cursor, at First, at Last, Collapse (enabled with a selection in vertex, edge or face mode) and Merge by Distance (with a component or a mesh selection) - with the UVs checkbox and the by-distance threshold, centroid and include-unselected widgets as `Operations` members; the commands are `Geometry.Merge.AtCenter` (M) / `.AtCursor` / `.AtFirst` / `.AtLast` / `.Collapse` / `.ByDistance`. `Geometry.Merge.AtCursor` logs and does nothing when no content point is hovered. The Subdivide Edges button (enabled with a selection in vertex, edge or face mode) comes with the cuts, smoothness and only-quads widgets as `Operations` members; its command is `Geometry.Subdivide.Edges` (no key: Blender reaches it from a menu). The Split and Separate buttons (enabled with a selection in vertex, edge or face mode) and the Rip button (vertex or edge mode) run `Geometry.Split.Selected` (Y), `Geometry.Separate.Selection` (P) and `Geometry.Rip.Selected` (V; toward the component tool's last hovered content point); each declines without a live selection in a mode it reads. The Fill button (vertex, edge or face mode) and the Connect button (vertex or edge mode) run `Geometry.Fill.Selected` (F) and `Geometry.Connect.Selected` (J). The Bridge Edge Loops button (vertex, edge or face mode) comes with the connect loops combo (open loop, closed loop, loop pairs), the merge checkbox, merge factor, twist and cuts widgets (`Operations::m_bridge_loops_options`); its command is `Geometry.Bridge.Loops` (no key: Blender reaches it from a menu). The Flip Normals button (vertex, edge or face mode) runs `Geometry.Normals.Flip`; Recalculate Outside and Recalculate Inside (a component selection, or a mesh selection in object mode) run `Geometry.Normals.RecalculateOutside` (Shift+N) and `Geometry.Normals.RecalculateInside`. The Weld Normals and Unweld Normals buttons work in all four component modes ("Weld and unweld" below). The Smooth Vertices button (vertex, edge or face mode) comes with the smoothing factor and repeat widgets (`Operations::m_smooth_vertices_options`); its command `Geometry.Smooth.Vertices` computes the positions with `smooth_vertices()` on the main thread and queues one `Move_mesh_vertices_operation` "Smooth Vertices" per affected primitive (a `Compound_operation` for several), which edits the Geometry in place, so the component selection survives; it is not a `Mesh_operation`. Every other command and button of the section that acts on the component selection goes through one guard (`has_component_mode_selection()` in `operations_window.cpp`): it declines without a live selection in a mode the command reads and while a modal component edit (slide, loop cut, inset, bevel, knife) runs. The Inset button (enabled with a face mode selection) comes with the thickness and depth drags and the boundary, even offset, relative offset, edge rail, outset, individual and interpolate checkboxes (`Operations::m_inset_options`); it runs the numeric inset `Mesh_component_selection_tool::inset()` (one `Fork_geometry_operation` "Inset", `doc/editor/mesh_modeling.md`), not a `Mesh_operation`. The Bevel button (enabled with an edge or vertex mode selection) comes with the amount drag, the offset type combo (offset, width) and the loop slide checkbox (`Operations::m_bevel_options`); it runs the numeric bevel `Mesh_component_selection_tool::bevel()` (one `Fork_geometry_operation` "Bevel", `doc/editor/mesh_modeling.md`), not a `Mesh_operation`.

## Primitive swaps keep the node in place

An operation that replaces a mesh's primitives leaves the mesh node where it
is in the scene tree: same parent, same position among its siblings, so a
geometry edit neither reorders the Scene Hierarchy nor changes the order a
saved scene records.

- The swap goes through `swap_mesh_primitives()`
  (`operations/mesh_primitive_swap.hpp`): `Mesh::set_primitives()` inside the
  `Scene_root::begin_mesh_rt_update()` / `end_mesh_rt_update()` brackets,
  which move the mesh's raytrace instances from the old primitives to the new
  ones. The node stays attached throughout.
- Physics follows separately: `Mesh_operation::restore_physics()` sets the
  node's collision shape and motion mode directly
  (`Node_physics_system::set_collision_shape` recreates the body).
- The in-place vertex edits (`Move_mesh_vertices_operation`,
  `Paint_colors_operation`, `Paint_weights_operation`,
  `Set_geometry_attribute_operation`) share their rebuilt `Primitive` through
  `share_rebuilt_primitive()`: every mesh of the scene that references the
  Geometry gets it, keeping its own material, then its optional per-mesh
  step (the physics rebuild of a vertex move) and a
  `Mesh_geometry_changed_message`.
- `Mesh_material_assign_operation` sends `Mesh_materials_changed_message`
  once per mesh at execute and undo.
- `Merge_operation` is refused, naming the mesh, when the triangle data of a
  source cannot be read.
- `Merge_operation` records each removed source's sibling index when it
  removes it and undo re-inserts the sources in reverse removal order at
  those indices.
- `Separate_selection_operation` swaps the original's primitives in place
  and inserts its new node right after the original; undo takes the node
  out and redo puts it back at the parent and index it had.

`scripts/geometry_edit_node_order_verify.py` checks the sibling order after
Catmull-Clark, attribute and position edits, vertex-selection transforms
(including the fork of shared geometry), merge and separate, each with its
undo.

## Undo of an in-place edit

An undo puts back the state before the edit, so the undone scene exports
to the keys it had (doc/editor/prepared_assets.md "Keys"):

- `share_rebuilt_primitive()` hands back, in `out_retained`, each sharing
  mesh's primitives from before its swap (`Retained_mesh_primitives`), and
  `restore_mesh_primitives()` swaps them back with the edit's notifications
  (the raytrace brackets of `swap_mesh_primitives()`, the per-mesh step,
  `Mesh_geometry_changed_message`).
- `Move_mesh_vertices_operation` holds, from execute to undo, the retained
  primitives, each mesh's physics (`Mesh_operation::capture_physics()`), the
  before positions and texcoords, and the normals, tangents and bitangents the
  move changed as stored before it (`erhe::geometry::Stored_frame_values`).
  Undo writes them back, restores the primitives - the original soup, prepared
  data and GPU buffers, not a rebuild - and the physics, then drops what it
  held; redo runs the edit again from the restored state.
- `Set_geometry_attribute_operation` holds the retained primitives the same
  way and restores them after writing the before values and present flags of
  every attribute it changed; the retained primitives carry the normal style
  from before the edit.
- Both write the Geometry under its content edit lock, so a background build of
  a retained primitive never reads the new values, and their undo queues the
  finalize for a restored primitive that misses a part (`needs_finalize()`,
  `doc/erhe/primitive_shape_locking.md` "Builds and in-place edits").
- A mesh component drag writes positions, stored frames, GPU vertices and
  bounds into the edited Geometry and primitive while it runs
  (`doc/editor/transform.md` "Live vertex writes"); its commit puts them back
  (`Mesh_component_transform::revert_live_writes()`, also its cancel) before
  queueing the `Move_mesh_vertices_operation`, so the primitive the
  operation retains is the one before the drag.
- `Paint_colors_operation` and `Paint_weights_operation` hold the retained
  primitives the same way. A paint stroke writes into the Geometry and the
  primitive's GPU buffers as it runs; its end puts the values before the
  stroke back and queues the operation, which applies the stroke.
- Every one of these operations also holds, from undo to redo, the primitive
  that the undo took away. The redo writes the after values and swaps that
  primitive back, without a build. An entry in the history thus holds the
  mesh memory of one more primitive.

## Refusals and errors

- **Refused** (`set_refused()`): the execute left the state as it found it,
  and the entry is not recorded; a redo keeps its entry where it is.
- **Error** (`set_error()`): the execute did nothing, and the entry is
  recorded. `undo_operation()` skips an operation with an error, so every undo
  of a child or an entry goes through it (or `undo_in_reverse()`). An
  operation that can fail part way refuses, after it has put back what it did.
- **An undo cannot refuse.** The way back needs no build, no file and no free
  mesh memory: an operation keeps what it replaced.
- `clear_refusal()` runs before a redo and forgets the refusal and the error,
  so the redo tries the edit again. An operation that owns other operations
  overrides it and passes the call on.
- An operation that runs others, in its first execute or in a redo, does so
  through `execute_unless_refused()`: at a refused one it undoes the ones
  before it in reverse and returns a copy of the reason. The host then takes
  back its own write and refuses with that reason.

## Corner frame edits

`make_set_corner_frames_operation()` (`operations/corner_frame_edit.hpp`) is the
one way to give corners new tangent frames (`doc/erhe/geometry.md` "Corner
frames"). It checks the input, changes nothing, and returns one
`Set_geometry_attribute_operation` that writes the `corner_normal`,
`corner_tangent` and `corner_bitangent` values of the edited corners. A
`Corner_frame_edit` is a whole frame, or a normal that `set_normal()` applies to
the frame the corner shows when the operation first executes. Corner values show only
under `Normal_style::corner_normals`: for a primitive of another style the
operation also stores on every other corner the normal it shows under the old
style and makes the style `corner_normals`, so only the edited corners change
on screen. It refuses what component editing refuses (`get_component_edit_block()`:
skinned, edit-locked, locked kit layout), read-only parts, meshes outside scene
content and primitives without a Geometry.
`Shared_geometry_edit` says what an edit of a shared Geometry does ("Shared
geometry"): `all_instances` edits it in place, and `geometry_edit_mode` follows the
editor's Shared / Fork setting. The operation makes its fork when it first executes,
so several edits queued in one frame build on each other, and the fork and the edit
are one undo entry.
`make_corner_frame()` turns typed normal, tangent and handedness into a frame
and refuses zero, non-finite and parallel input.

MCP `get_mesh_corner_frames` and `set_mesh_corner_frames` address corners by
exactly one of `corners`, `vertices`, `facets` or `edges` (vertex pairs); a
corner named by two elements is listed once, and `frames` of a set follows the
order the get lists. A get reports at most 4096 corners: per corner the
orthonormal frame it shows and which of the three values it stores. A set takes
`normal` alone (each corner keeps its tangent, `set_normal()`), or `normal`,
`tangent` and `handedness`, as one value or one per corner in `frames`. It follows the
Shared / Fork setting, and is refused while a mesh component edit is held
(`doc/editor/transform.md` "Other edits of the mesh meanwhile").
`scripts/normal_edit_verify.py` checks both.

## Shared geometry

`is_geometry_shared()` (`operations/fork_geometry_operation.hpp`) tells whether a mesh
is the only user of its Geometry. The other users are

- another mesh of any open scene;
- a brush of any open scene's content library, by its own geometry, its parts or a scale
  it has made (`Brush::uses_geometry()`, which builds nothing);
- the brush the mesh is an instance of, which covers level kit brushes: they are in no
  library;
- the clipboard, by a mesh a paste would copy (`Clipboard::uses_geometry()`).

In Fork mode an edit of the components of such a mesh - move, extrude, slide, inset,
bevel, weld, frames - copies the Geometry for that mesh first (`make_geometry_fork()`),
so the brush and the next instances of it keep their shape, also when the mesh is the
brush's only instance. In Shared mode the edit is in place and every mesh with the
Geometry shows it, and so do the next instances, of every scale, of a brush that holds
the Geometry (`doc/editor/brushes.md` "Edits in place"). The copy has the same elements, and the component selection goes along
with the fork, its undo and its redo (`Fork_content::same_elements`).

In Fork mode a paste gives what was copied. In Shared mode the copy in the clipboard
shares the edit. The meshes of a prefab instance are locked against edits.

A vertex move is made for the Geometry the mesh has when it is queued. Queued in the same
frame after an edit that forks, it is refused.

## Weld and unweld

`Operations::weld_normals()` welds or unwelds the normals of the corners the
component selection names, by the rules of `doc/erhe/geometry.md` "Welded
corners and hard edges"; topology stays (Merge, Split and Rip change that). It
acts in Point, Corner, Edge and Face mode on the set of the active mode.
`make_normal_weld_operation()` (`operations/normal_weld.hpp`) makes one undo
entry, "Weld Normals" or "Unweld Normals", for all selected meshes through
`make_set_corner_frames_operation()` with the geometry edit mode: in Shared mode
the selections on instances of one Geometry count as one selection, in Fork mode
each instance gets its own copy. The Geometry or its fork keeps the indices, so
the selection stays. A mesh without a change is left out, and without any change
nothing is queued and the reason is logged.

It is reached from the viewport toolbar (Weld, Unweld), the Operations window
(Weld Normals, Unweld Normals), the commands `Geometry.Normals.Weld` and
`Geometry.Normals.Unweld` (no key) and MCP `weld_mesh_normals` and
`unweld_mesh_normals`, whose reply holds `queued`, `changed_corners`,
`changed_meshes` and, when nothing changed, `reason`. All of them decline without
a live selection and while a modal component edit runs.

## Normal commands

`Operations::run_normal_command()` runs one command on the corners the component
selection names (`doc/editor/mesh_component_selection.md` "The corners a selection
names"), in Point, Corner, Edge and Face mode, over all selected meshes.
`make_normal_command()` (`operations/normal_commands.hpp`) makes one undo entry
with one corner frame edit per mesh primitive ("Corner frame edits"); meshes that
share a Geometry and are not forked count as one. Corners that show the result
already are not written, and a command that changes no corner queues nothing and
says why. A normal edit keeps each corner's tangent, made square to the new normal.

| Command | Selected corners get |
|---------|----------------------|
| Reset Smooth | the smooth normal of their point: the direction of the sum of the unit normals of its faces |
| Reset Flat | the normal of their face |
| Reset By Angle | the smooth normal of their group of the point's faces; faces that meet across an edge at the point at less than the angle (default 30 degrees) are in one group |
| Flatten | per mesh, one normal: the area weighted average of the normals of their faces |
| Align | one normal for all meshes: the average, in world space, of the normals they show |
| Copy Frame | nothing; the frame of the selection (the average, made orthonormal, when corners differ) is remembered |
| Paste Normal | the copied normal |
| Paste Frame | the copied normal, tangent and handedness |
| Flip Handedness | the negated handedness; normal and tangent stay |
| Regenerate Tangents | the tangent and handedness `compute_mesh_tangents()` gives them from texture coordinate set 0 and the shown normals |

The copied frame is plain world space values that `Operations` holds: it
references no scene, mesh or Geometry. A paste takes it into the mesh's space (the
normal through the transpose of the node's matrix, the tangent through its
inverse), so it shows the copied directions on a turned or unevenly scaled node;
the handedness is pasted as it is, on a mirrored node too. Where one unforked
Geometry is selected through several nodes, the first of them gives its transform.

The commands are refused without a live component selection, while a component
edit is held, during play, and on meshes corner frame edits refuse. Regenerate
Tangents is also refused when a mesh has no texture coordinates at its selected
corners, Flatten and Align when the normals to average cancel out, and the paste
commands before the first Copy Frame.

The Operations window's "Normals" section holds a button per command and the angle
of Reset By Angle. The `erhe::commands` names are `Geometry.Normals.ResetSmooth`,
`.ResetFlat`, `.ResetByAngle`, `.Flatten`, `.Align`, `.CopyFrame`, `.PasteNormal`,
`.PasteFrame`, `.FlipHandedness` and `.RegenerateTangents`, without default keys.
MCP has one tool per command: `reset_mesh_normals_smooth`,
`reset_mesh_normals_flat`, `reset_mesh_normals_by_angle` (`angle` in degrees),
`flatten_mesh_normals`, `align_mesh_normals`, `copy_mesh_frame`,
`paste_mesh_normal`, `paste_mesh_frame`, `flip_mesh_handedness` and
`regenerate_mesh_tangents`. `scripts/normal_edit_verify.py` (group `commands`)
checks them.

## Refused geometry operations

`Operations::resolve_operation_items()` decides whether a geometry operation may
run on the current selection: it refuses one that does not take a component
selection while there is one, every one in Corner mode, a locked layout or
read-only part, and a call without an active scene. It logs the reason and keeps
it; `run_reporting_refusal()` runs an operation and returns it, and the MCP
geometry tools reply with it as their error.

A mesh that Geogram cannot take (`doc/erhe/geogram.md` "Input check") is found
when the operation runs on its worker. `Mesh_operation::make_entry()` and
`Binary_mesh_operation` then refuse the operation with the reason: no mesh
changes, nothing is recorded, and the status bar, the log and
`refusal_notice` of the MCP tool `get_async_status` tell it. Make Atlas tells it
in the Lightmap window and falls back to the per-facet unwrap.

## Threading and re-entrancy

`Operation_stack` is main-thread-only and takes no lock around execution.
Every entry point (`queue`, `execute_now`, `undo`, `redo`, `update`,
`clear_history`, `begin_group` / `end_group`, `discard_queued`,
`get_queued_count`) verifies `std::this_thread::get_id() ==
App_context::main_thread_id` with an `ERHE_VERIFY` kept in every build
configuration, so an off-thread caller fails loudly instead of racing
silently. Every operation source runs on the main thread: ImGui windows,
tools and context menus (drawn inside `Editor::frame_prepare_phase()`), command handlers,
MCP handlers (dispatched by `Mcp_server::process_queued_requests()` once
per frame), the startup script and message-bus subscription callbacks.

`queue_from_thread()` is the one entry point legal off the main thread (the
main thread uses it too, for a result that has to wait out a play), for
the async mesh-operation completions that finish on a `tf::Executor`
worker: it appends to a mutex-protected inbox that `update()` drains on the
main thread before it executes anything. Work computed off the main thread
reaches the scene that way - compute on a worker, apply through the
main-thread stack - and never by locking around `execute()`. The stack is
constructed inside an init taskflow task, so it captures no owner thread id
in its constructor; `App_context::main_thread_id` is assigned on the main
thread at the top of editor init.

Re-entrancy contract: while an operation is executing or being undone, the
only legal call is `queue()`. `execute_now()`, `undo()`, `redo()` and
`clear_history()` verify `!m_executing`. `update()` drains with an index
loop, so `m_queued` may grow while it drains and an operation queued during
execution runs later in the SAME update pass, in append order: an operation
that queues another one has its full effect within the frame that triggered
it, and the init-time drain sees a fully drained scene before prewarm.

An action that must be a single undo entry composes instead of queueing from
inside `execute()`: `make_import_gltf_operation()` returns the import
compound, and `Scene_open_operation::execute()` runs that compound inline as
part of its own execution, so opening a glTF scene is one Ctrl+Z. Its
`undo()` only unregisters the scene - the imported content stays alive in
the kept `Scene_root`, so redo re-registers it without re-importing.

## Live edits

A live edit spans frames and records one entry at its end; the foliage
stroke (`Foliage_stroke`, `doc/editor/level_tools.md` "Foliage paint") is
one. The stack holds it (`Live_edit`, `operations/live_edit.hpp`), with
the operations it has executed, so they are in the stack's reach as soon as
they run: `collect_item_references()` reports what they retain, and nothing
outside the stack records or undoes them.

- `begin_live_edit(reason, on_abandoned, out_refusal)` opens one and returns
  its token (`Live_edit_token`, move-only). A save, another live edit or
  a playing scene blocks the request. The stack returns an empty token and
  writes the reason to `out_refusal`.
- The owner's calls take the token, and the stack refuses one (logged,
  returning false or `Live_edit_end::refused`) whose token names no open
  edit: an ended or abandoned edit's token is dead.
  - `execute_in_live_edit(token, operation)`: the first execute of an
    operation, with the recording state of `execute_now()`
    (`is_recording()`, the recording serial, the flow summary reset); the
    edit holds it unless it is refused.
  - `end_live_edit(token)` records the held operations as one entry and
    clears the redo history, as every recording path does (inside an open
    batch group the entry joins the group): `Live_edit_end::recorded`. With
    no operation it records nothing and the redo history stays:
    `Live_edit_end::unchanged`.
  - `cancel_live_edit(token)` undoes the held operations in reverse order
    and records nothing, ending a live kit parameter or layout preview first
    as `undo()` does.
- `abandon_live_edit()` cancels an open edit on the stack's own account and
  then calls the owner's `on_abandoned`, with no operation executing, so the
  callback may call the stack as any main-thread code does; it clears the
  owner's state. The close of any scene abandons an open live edit, the
  stroke's own scene or another one, because the close clears the whole
  history (`Editor::on_close_scene()`, before `clear_history()`, which
  verifies that none is open); so does the editor's shutdown (`~Editor()`,
  before the save service and the parts go), as the Transform tool and the
  kit previews end their gestures at a close.
- `Foliage_stroke`'s destructor cancels a stroke left open, with a warning,
  so no early return or exception of an owner leaves a live edit or its
  callback behind.
- An owner may also apply its change itself and hand the stack one
  operation at the end: the terrain stroke (`Terrain_stroke`,
  `doc/editor/terrain.md` "Strokes") writes the heights dab by dab outside
  the stack, runs one operation in `end()`, whose first execute changes
  nothing, and records it as the entry. The edit holds no operation until
  then, so a cancel or an abandon undoes nothing in the stack: the owner
  writes the heights from before the edit back in its cancel and in its
  `on_abandoned`. The live edit still keeps every other change of the stack
  out while the heights are changing.

While a live edit is open only its owner changes the scene through the
stack, so the history's order is the order of execution. `execute_now()`
of another party is refused with the live edit's reason: it returns
`Operation_outcome::refused`, the operation reads `is_refused()` with that
reason and the stack logs one warning naming it, so a caller that reads the
result reports it (`Level_kits::execute_entry()` returns it as the entry's
error). `queue()` from the main thread waits in the queue and runs after the
live edit's entry, and so do the worker completions of
`queue_from_thread()`. While a scene save holds the stack, `execute_now()`
defers instead (`Operation_outcome::deferred`) and the queue waits too
(`get_operation_admission()`).

`Operation_outcome::refused` means the stack did not change the scene
through this operation, whether the stack refused it or its execute refused
itself. A caller that applied its change live before it records it (the
Curve tool's and the Lattice tool's point edits, a graph node's parameter
widgets, a kit piece's parameter preview) puts the state from before the
edit back when its record is refused, with the restore its own cancel uses
(the parameter widgets: the operation's undo), so a refused commit leaves
the scene as before the edit. The live edits that record through `queue()`
(the Transform tool's releases, the Properties rows' edit sessions, the
paint tools) wait and record after the live edit's
entry; a play refuses them ("While a scene plays").

- `get_undo_block_reason()` names the live edit: `undo()`, `redo()` and the
  Operations window's requests decline with it, and a scene save does not
  start (`Scene_save_service::is_scene_quiescent()`; every path that makes
  the service active, the automatic status job among them, starts from
  `update_requests()` after that test).
- The MCP dispatcher runs only the tools of `Mcp_server::get_live_edit_tools()`
  while a live edit is open: reads that change no scene, undo or asset
  state (the user interface reads `get_imgui_windows`, `get_imgui_items`
  and `get_imgui_item_rect` among them), the input drivers
  (`inject_input_events`, `mouse_*`, `key_press`, `imgui_*`), whose
  commands' operations then wait or are
  refused at the stack, and `request_exit`, whose shutdown abandons the
  live edit as closing the window does. Every other tool is refused with the live edit's
  reason, `batch` too even when it holds only reads, and the scene save
  tools with it. `validate_tool_list_against_dispatch()` verifies at
  startup that every name of the table is a dispatched tool.

## Follow-up of an entry

`set_follow_up_hook()` sets the function that makes what a new entry causes:
it runs after the entry's first execute, and what it executed becomes the last
part of that entry, open group or live edit. For an entry made while ImGui
windows are drawn it runs before the next entry, undo or redo, at the latest
in `update()`. The schematic's links are the one user
(`doc/editor/schematic_view.md` "Links drive parameters"). A second
entry in the same draw joins the first (`Operation_record`), and what both
caused is the last part, so one undo takes both back; the log names such a
pair as an error. A canvas edit goes through `Imgui_windows::queue()`.

`set_settle_hook()` sets what brings lazily followed state up to date before
each entry and after an undo, redo or cancelled live edit. It changes no scene.

## Unsaved changes

`Operation_stack::has_unsaved_changes()` compares the newest undo entry with
the one at which the scene was last like its file, its `Saved_point`
(`operations/saved_point.hpp`): a finished save sets it, and an opened or new
scene gets it once the operations queued with it have run. An undo back to it
makes the scene unchanged again. A scene close clears the history, so each
scene that stays keeps whether it was changed.

- An entry does not say which scenes it changes, so an edit in one scene
  counts for every open one; the question then says "may have".
- A change without an entry calls `Saved_point::note_change_beyond_history()`
  (Make External, Make Internal, Copy to Scene).
- Close in the Scene Hierarchy asks Save / Don't Save / Cancel for a changed
  scene (`Operations::close_scene()`); after Save the scene closes when the
  save has succeeded. MCP `close_scene` does not ask; MCP `list_scenes`
  reports `unsaved_changes`.
- File > Exit and the close button of the window ask once for all changed
  scenes (`Operations::request_exit()`): Save / Save All, Don't Save, Cancel.
  The scenes are saved one after the other and the editor ends after the last
  one; a failed save or a cancelled overwrite keeps it running.
- A save can write the scene file and still leave edits of the user out:
  `Scene_save_result::unsaved_edits` names them with the reason. The scene then
  keeps its unsaved mark, also after an undo, since its file has the later
  state. Close and Exit do not go on, the scenes stay open, the status bar has
  the reason, and both can be asked again; Don't Save closes all the same.

  | Beside the scene file | A failure |
  |---|---|
  | terrain container (refused or failed store) | holds Close and Exit |
  | files of kit shape graphs and group edits (`Scene_save_request::graph_warning`) | holds Close and Exit |
  | content that the file cannot hold (`Scene_save_result::lost_content`) | asks once more, see below |
  | mesh bakes, texture graph bakes, navigation mesh item | goes on: made again from the scene |
  | prepared assets, lightmap tiles, PVS | no part of Save Scene |

  `scripts/save_close_verify.py` checks Close and Exit with a refused and a
  failed terrain store, with a kit shape file that cannot be written and with
  a USD file that cannot hold a curve.
- Content that the file cannot hold holds nothing for ever, since no later
  save would write it. The save is done and the scene is unchanged after it;
  Save Scene shows a warning in the status line. The scene remembers the list
  of its last save (`Scene_root::get_lost_content()`), and Close and Exit ask
  before it is lost: Close Anyway or Exit Anyway goes on, Keep Open (also
  Escape) keeps every scene open.
  - The question comes after Save, after Don't Save, and also for an unchanged
    scene. A new save replaces the list; an undo does not change it. A scene
    that is only opened has none.
  - Exit saves all scenes first and then asks once for all of them.
  - The question shows about eight entries in all, each cut at 160 bytes, with
    the number of the others; `logs/log.txt` has every entry in full.
  - Asked is only for content that a reload does not give back
    (`Usd_save_result::lost_content`, `doc/erhe/usd.md` "Lost content", and
    what `begin_scene_save_usd()` cannot pass on, such as a library texture
    without an image file), and for what a glTF file cannot hold
    (`doc/erhe/gltf.md` "Skins on export"). What the file says another way, and what the scene
    has no use for, stays a warning. Each entry names its prim, node or
    material.
- An end that nobody could answer does not ask: a signal, MCP `request_exit`,
  the window of an automated or a headset run. Cmd+Q on macOS asks, and so
  does a signal there, since SDL reports both alike (`doc/erhe/window.md`
  "Close events"). The question about content the file cannot hold follows
  the same rule, and MCP `close_scene` and `reset_editor_state` do not ask it.

## While a scene plays

While any scene plays (`Scene_play`, `doc/editor/physics.md` "Play") the undo
stack is frozen, so no edit of any scene or shared asset enters it.
`Operation_stack::get_play_refusal(action)` is the one statement of the gate;
it is empty when no scene plays, else "<action> of '<scene>' refused: the scene
is playing; stop or revert the play first", naming the first playing scene.
`get_undo_block_reason()` does not name a play, since the end of a play reads
it. `get_operation_admission()` takes the play as `Play_hold` and looks at it
before a save or a live edit:

| Request | While a scene plays |
|---|---|
| `execute_now()`, `queue()` on the main thread | refused, logged and dropped: `Operation_outcome::refused` |
| `queue_from_thread()` | held until no scene plays |
| `begin_live_edit()`, `undo()`, `redo()`, `free_undone_loads()` | refused |

- A caller that changed the scene before it hands over the operation uses
  `queue_applied()`: the next `update()` undoes a refused one, outside the
  ImGui iteration the caller may be in. A caller with a restore of its own (the
  Transform tool, a Properties row, the mesh component tools) reads the outcome
  and restores itself.
- A caller whose one-shot change has no live state to take back, or that starts
  a load or a computation ending in an operation, asks
  `refuse_during_play(action)` first; it logs the refusal.
- Work that ran when the play started holds its result: a texture file load and
  a terrain texture coordinate solve hand theirs to `queue_from_thread()`. All
  other work in flight refuses the start of a play
  (`Scene_save_service::get_busy_reason()`), a widget that is held or focused
  and has changed its value (`Imgui_renderer::is_value_edit_open()`) among it:
  a row or a slider writes its scene live and records at its release. A text
  field that keeps the focus after typing counts until it loses it. The
  toolbar's Play does not draw itself disabled for such an edit, since the press
  on it ends the edit (`Play_refusal_use::control`).
- A held operation runs when the last play ends, so it is no work a second
  scene's play waits for: `get_queued_count()`, and with it
  `App_context::is_idle()`, leaves it out and `get_held_count()` counts it.
- No job whose result would land after the stop starts during a play: a terrain
  texture coordinate solve (`Terrain_texture_map_jobs::start()`), a mesh
  operation, a prefab instance or an import from the Asset browser, a drop of
  one on a viewport or the Hierarchy, a lightmap or PVS bake, LOD generation.
- `record_play()` records the "Physics play" entry of a kept play past the
  gate, because another scene may still play.
- `Scene_save_service` starts nothing while a scene plays. A requested save,
  Export, bake or navigation build of any scene fails with the refusal; a
  status job waits for the stop.
- Geometry graphs are not evaluated (`doc/editor/geometry_nodes.md`).
- The MCP dispatcher runs only the tools of `Mcp_server::get_play_tools()`:
  reads, the input drivers, selection, viewport and camera tools, the play and
  character tools, `physics_drag`, `drag_selection`, the animation transport,
  `close_scene` and `request_exit`. Every other tool, an editor command called
  by name among them, is refused with the text, its action being the tool name.
  `batch` is refused when any of its calls is, and each call is checked again
  as it runs, so a batch that starts a play edits nothing after it. A new tool
  of those kinds is added to the table; startup verifies that each name is a
  dispatched tool.

### Where the user meets the refusal

- Gestures do not start, neither during a play nor while a job of the
  `Scene_save_service` runs (of any scene, since scenes share mesh data;
  doc/editor/scene_serialization.md "Saving in the background"). A gesture asks
  `refuse_gesture(action)` before it begins; it may ask every frame, and the
  refusal is logged and noted once, until the next press. `get_gesture_refusal(action)`
  gives the text alone.
  The Transform tool's gizmo drag and MCP `drag_selection`
  (`Transform_tool::get_drag_refusal()`), numeric fields and `create_node_from_anchor()`,
  the mesh component tools' slide, loop cut, knife, inset and bevel, the paint,
  weight paint and material paint tools, the curve tool's edits, the brush tool's
  insert (its preview node is not made), the Animation window's key drags, the level
  kit handles and the Hierarchy's drag and drop ask it;
  the terrain, foliage and navigation paint strokes ask it in `begin()`, so their
  refusal is the gate's own text. The exceptions stay open: the Transform tool's
  pull of a jointed body (`Physics_driven_drag::is_pull_of_jointed_bodies()`),
  selection, the Physics tool, cameras and the animation transport. A press on a
  key or a tangent handle of the Animation window selects; the first move of the
  drag is what is refused.
- Controls are drawn disabled with the refusal as their tooltip (a Properties row's key menu included: it opens during a play and asks once when it opens). A window asks
  `Operation_stack::get_play_hold()` once per frame and passes it to
  `Play_gate_scope` (`operations/play_gate_scope.hpp`), an RAII scope around one
  item or, with `Play_gate_extent::group`, a block; `play_gate_tooltip()` serves
  a menu entry. The tooltip text is built only when the item is hovered. The
  Properties rows are disabled by the one row path
  (`Dependency_property_rows::row()`), the Hierarchy's context menu callbacks by
  `Item_tree::Context_menu_effect::edits`, the Commands menu's Edit, Create,
  Geometry, Mesh and File entries by their path, and the controls that edit in
  the Operations, Create, Lightmap, PVS, LOD and Level Kit windows and the
  Animation window's keying buttons by a scope. What edits no scene stays
  enabled: the cancel of a bake, a fetch or a prepare, previews, overlays, tool
  values and the settings of the next bake or generation. A group in which
  nothing was drawn takes no space.
- Code that changes a scene or an asset without the stack refuses in the code
  that performs the action, so a greyed control is not the only guard: Create
  Brush, `Operations::create_brush()`, Prepare World-Space Tiles and Revert
  Tiling (the automatic re-prepare waits for the stop), `Pvs_baker::start_bake()`
  and Clear PVS, `request_lod_generation()`, `Prefab_library::reload()`,
  `make_material_external()` and `make_material_internal()`, the texture graph's
  New Material.
- A refusal that follows an action stays in `Operation_stack::get_refusal_notice()`,
  which `Status_line` draws, until the next press of a key, a mouse button, a
  controller button or an XR boolean action (`Input_event::is_press()`; `Editor`
  clears it when the input events hold a press, before the commands run) or the
  end of the last play (`Scene_play_message`). `refuse_during_play()`, a refused `queue()` and `execute_now()`, a
  declined undo or redo, and a save the user asked for that was refused or failed (`note_failure()`, logged as an error), and an open or save that
  leaves terrain data out (`doc/editor/terrain.md` "Storage") set it; a disabled control sets none, it has its tooltip.
- `get_play_refusal(context, scene_root, use)` (`scene/scene_play.hpp`) also
  names a running PVS bake and a running lightmap bake, the interactive one and
  Batch Process All Tiles: both read the scene's meshes and transforms, and the
  lightmap bake writes its tiles to files. Neither starts during a play, nor do
  Save All Tiles and Clear All Tiles.

## Sequence edits

`Sequence_edit_operation` (`operations/sequence_edit_operation.hpp`) is the undo
entry of an edit of the tracks and clips of an `Animation_sequence`
(`doc/editor/editor.md` "Sequences"). It is given a function that changes a copy
of the arrangement:

- The first execute runs the function on the arrangement the sequence has then,
  so two edits queued in one frame build on each other, and keeps the
  arrangements before and after; undo and redo put those back. A function that
  returns a text, and a result the sequence does not accept, refuse the
  operation with that text (`set_refused()`), and nothing is changed.
- The functions for a track (add, rename and mute, remove) and for a clip (place,
  split, remove) are in `operations/sequence_edits.hpp`, for the Timeline window and
  MCP `sequence_edit` alike. `make_sequence_entry()` makes the entry, and the sequence
  with it for a scene that has none.
- A function takes a clip out with `Sequence_edit::remove_clip()` and puts new
  ones last, so the operation knows which indices moved and the edit clip of the
  playback and the selection of the Timeline window follow them
  (`find_clip_after_edit()`).
- `Sequence_live_edit` (`operations/sequence_live_edit.hpp`) is an edit that spans
  frames, the drags of the Timeline window: a live edit ("Live edits") whose steps
  put each arrangement into the sequence themselves. New clips follow the ones from
  before it, so those keep their indices. Its end runs one `Sequence_edit_operation`
  that has the arrangement from before and changes nothing at its first execute; an
  end without a change records nothing. A cancel and an abandon put the arrangement
  back.
- A clip property has the ordinary `Property_set_operation` on its sub-object,
  since the sequence itself reports the write to its player.

The undo stack keeps a removed item alive, so the weak references to it do not
expire. `Item_insert_remove_operation` therefore lets go of what it takes out:
before it removes an animation it clears the clips that place it, and before it
removes the sequence the scene names it clears `Scene.sequence`
(`append_sequence_release_operations()`); the undo gives both back after the
item. `get_scene_exclusivity_refusal()` asks `get_sequence_move_refusal()` for an
item that enters another scene.

A pasted sequence follows the rule of a load (`doc/erhe/scene.md` "Animation
sequence"), since the animations it places may have got channels after the copy
was made: `Accept_pasted_sequences_operation`, the first of the paste, keeps the
clips that fit, in order, and one notice in the status bar names the others.

## Channel and key edits

`Animation_structure_operation` (`operations/animation_edit_operation.hpp`) is the
undo entry of keying, of the removal of keys and of the removal of channels
(`doc/editor/editor.md` "Keyframing"). Like `Sequence_edit_operation` it is given a
function: the first execute runs it on the keys and channels the animation has
then and keeps the samplers and channels before and after. So two edits queued in
one frame build on each other and undo in order, and a compound that refuses
itself leaves no key behind. The function returns a text to refuse. The keyed
items whose `session_only` flag the key cleared get it back with the undo.

In the Animation window a press can select a key. The first movement of a
key or tangent handle opens a live edit ("Live edits") and snapshots the
affected samplers. The canvas applies the drag directly, so the preview
follows the pointer. The live edit blocks physics play and MCP changes of
target until release. A changed drag records one `Animation_edit_operation`
with the before and after samplers. Escape, hiding the canvas, switching
the window's target or abandoning the edit restores the original samplers
without recording an entry.

## Animation or physics

A node is animated or physics-bound, not both (`doc/editor/physics.md`
"Animation and physics on one node" has the rule and the operations that ask
it). The operations ask `operations/exclusivity_refusal.hpp` in their first
execute and refuse themselves (`set_refused()`), so a compound takes its
earlier children back and nothing is recorded:

- `get_parent_change_refusal()` before an insert or a parent change,
  `get_new_binding_refusal()` before an operation gives a node a body, and
  `Physics_binding_write_guard` around a property write, which compares what the
  node's effective values say before and after it.
- They answer only while the stack records a new entry
  (`Operation_stack::is_recording()`): never in undo or redo, in the operations
  a file's open executes, or in a tool's preview.
- A refusal that follows an action, this one and every other operation's that
  refuses itself, is the status bar's notice (`get_refusal_notice()`).
  `note_refusal()` sets it for an action that made no operation, and
  `set_notice()` for the conflicts a load brought.
- `make_resolution_operation()` (`operations/exclusivity_resolution.hpp`) builds
  the entry that resolves a conflict of loaded data.

## Animation or expression

A property is driven by an expression or by the channels of its scene, not by
both. Whichever comes second is refused:

- a channel on a property that has an expression:
  `get_channel_expression_refusal()`, asked by the keying
  (`doc/editor/editor.md` "Keyframing") and by the insert of an animation that
  names items of the scene (a paste);
- an expression on a property that a channel of an animation of the item's
  scene drives: `get_new_expression_refusal()`, asked by
  `Property_set_operation` before it writes, so every path that sets an
  expression goes through it; MCP `set_item_property` asks
  `get_expression_write_refusal()` first, to reply the text. It walks the
  channels of the scene's animations once for the write; nothing is asked per
  frame, and a row that shows an expression field stays enabled.

The rule is per property: a light with an animated intensity takes an
expression on its range. A style is part of the value the clip plays over and
is never refused. The operations ask during the first execute of a new undo
entry alone, as for "Animation or physics": undo, redo and the open of a file
take what they find. Data that holds both is kept whole, the channel plays over
the expression and a stop gives the expression's value back
(`doc/erhe/property_system.md` D5). `Scene_exclusivity` names each such property
once in a warning (`collect_expression_channels()`), in the scan that a new
animation and a change of channels ask for (`doc/editor/physics.md` "Conflicts in
loaded data").

## Public API / Integration Points

- `Operation_stack::queue()` -- queue an operation for execution
- `Operation_stack::undo()` / `redo()` -- manual undo/redo
- `Operation_stack::update()` -- called once per frame from `Editor::frame_prepare_phase()` (M2; it asserts that phase)

## Async Execution

Geometry operations run asynchronously via `async_for_nodes_with_mesh()` (in `items.cpp`), which creates `tf::AsyncTask` handles chained to any pending tasks for the same items. The operation callback runs on a worker thread, creates the `Mesh_operation`, and queues it to the operation stack. `Operation_stack::update()` executes queued operations on the main thread. `App_context::pending_async_ops` and `running_async_ops` (atomic counters) track in-flight operations, waiting ones included.

A geometry operation starts once the operations made earlier for its items have applied, so each of several quick ones works on the result of the one before. Until then it waits in a list that `update_item_async_tasks()` reads once per frame after the operation stack. The mesh component selection is read when the operation starts, after the earlier one has moved it onto its result. A waiting operation is dropped when its scene closes.

The operation copies what it reads under the scene lock - the geometries, the material, the node's name and transforms (`Mesh_operation_source`), the physics state - and computes on the copies without the lock, so the main thread does not wait for it and an in-place edit (paint, a vertex move) cannot change a geometry it reads. The CSG operations work the same way.

`Async_raytrace_kickoff_operation` (the last sub-op of every glTF import compound, and open-scene / prefab-instantiate flows) launches one such task per mesh node. Each task is the deferred load finalize (doc/editor/async_asset_loading.md): it prepares the Geometry, the real triangle raytrace (replacing the load-time AABB proxy) and, when the load path deferred it, the full edge-lines buffer mesh on the worker without touching the live scene, then enqueues the swap on `App_context::scene_commit_queue` (`Scene_commit_queue`, scene/scene_commit_queue.hpp). `Editor::frame_prepare_phase()` (M2) flushes that queue before any other M2 step reads or edits scenes, so the commit (`Primitive_shape::commit_real_raytrace`, `Primitive_render_shape::commit_geometry_buffer_mesh`, `Mesh::update_rt_primitives`, raytrace instance detach / re-attach) runs on the main thread before the rest of the frame reads the scene - workers never mutate raytrace scenes or mesh primitives. Every step no-ops fast when the result already exists, so re-kickoffs and eager-load configurations are safe. `Operations::make_raytrace` uses the same two phases. `get_async_status.pending_scene_commits` (and `App_context::get_async_in_flight_count()`) counts commits not yet flushed. The swap is shape-level and shapes are shared (glTF instances, brush instances and prefab clones hold the same `Primitive`), so the commit refreshes every mesh naming a committed primitive, not only the task's own mesh; it reads them from the scene's shape-to-meshes index (`Scene_root::collect_meshes_sharing_primitives`, which fills a caller-owned buffer), so a commit costs the sharers of the committed shapes rather than a walk of every mesh of every layer.

## Dependencies

- erhe::scene, erhe::geometry, erhe::primitive, erhe::physics
- erhe::commands (for undo/redo key bindings)
- editor: App_context, Mesh_memory
