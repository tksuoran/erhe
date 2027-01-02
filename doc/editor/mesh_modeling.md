# Mesh modeling tools

Stability: experimental

The modal mesh modeling tools of the editor: gestures that change a mesh's
topology interactively in a viewport, in a mesh component mode
(`doc/editor/mesh_component_selection.md`): loop cut, inset, bevel and
knife (`doc/plans/mesh_modeling.md` holds the remaining work and the
Blender files each tool's rules were read from). The discrete operations
(delete, dissolve, merge, subdivide, split, rip, separate, fill, connect,
bridge, normals, smooth) are Operations window buttons and are described in
`doc/editor/operations.md`; the slides in `doc/editor/transform.md` "Scalar
edits".

## Gesture lifecycle

A modal tool runs in four steps, following `doc/plans/mesh_modeling.md` D3:

1. **Preview.** The tool draws what a confirm would do, recomputed only when
   its input changes (the hovered mesh or edge, the tool's options, the
   mode, the geometry), never per frame, into persistent scratch on
   `Mesh_component_selection_tool`. Nothing is edited: cancel leaves the
   mesh and the operation stack untouched, and undo and redo stay
   available.
2. **Topology step.** Confirm builds the result `Geometry` once, builds its
   Primitive (`make_renderable_mesh` + `make_raytrace`), swaps it in place
   with `swap_mesh_primitives()` and installs the result selection with
   `Mesh_component_selection::set_after_operation()`. The pre-step selection
   entry stays with the before geometry, dormant.
3. **Slide.** The tool chains into a scalar edit of `Mesh_component_transform`
   (`Transform_tool::begin_scalar_drag()` with a `Scalar_topology_step`, or
   `run_scalar_edit()` for the numeric form) that moves the new elements'
   positions in place. While it runs, undo and redo decline
   (`Operation_stack::get_undo_block_reason()`).
4. **Commit or cancel.** Commit re-samples the corner texcoords around the
   slid vertices into the result geometry, recomputes its normals when a
   vertex moved, rebuilds the Primitive and queues one
   `Fork_geometry_operation` (before primitive, after primitive), so the
   whole gesture is one undo entry. Cancel swaps the before primitive back
   and switches back to the mode the gesture started in, which makes the
   pre-step selection entry the selection again; nothing is queued. A scene
   close cancels a running slide the same way.

`Scalar_topology_step` (`transform/mesh_component_transform.hpp`) carries the
mesh, the primitive index, the before and after `Mesh_primitive`, the undo
label and the mode to restore; with it, `Mesh_component_transform` edits only
that mesh primitive and treats it as an extruded group for commit and cancel.
For inset and bevel it also carries the vertices the edit moves with their
thickness (bevel: amount) and depth directions, the limit of the thickness
(amount) with a way to ask it for another depth, and a `rebuild` function:
commit then re-runs the topology step from the before geometry with the final
values and the clamp of the operation, and commits that geometry (every
attribute interpolated by the operation) with the selection of its remap
(`Scalar_rebuild`) in place of the edited one. The value stops at the limit
and tells why (`doc/editor/transform.md` "Limit of a drag").

## Gesture window

While a bevel, an inset, a slide or a loop cut runs, one window holds its
scale (`doc/editor/transform.md` "Amount scale"), every option with its value
and its keys, and the buttons Commit and Cancel
(`Mesh_component_selection_tool::draw_gesture_window()`). It is beside the
place where the gesture started, below it where the view has room, so that the
way into it changes the amount by little. A gesture without a scale (loop cut,
vertex slide) has it in the upper left corner of the view.

- **The pointer.** Over the view and over the scale it drives the amount; over
  the rest of the window the amount stays. From the first click in the window
  on the pointer over the view no longer drives it (`is_held`): then a drag on
  the scale, or the number field, sets it. A loop cut goes on following the
  pointer, which picks its edge; over the window it keeps the last one.
- **Changes** run in `gesture_update()` and not in the ImGui frame
  (`update_gesture_window()`): an amount moves the vertices, an option runs the
  topology step again, as its key does.
- **The end.** Commit and Cancel do what Enter and Escape do, as do a left and a
  right click in the view. A click in the window ends nothing. Commit of a loop
  cut from the window leaves the cuts in the middle; a click in the view goes on
  to the slide of the new loops.

The option rows are those of the Operations window
(`tools/gesture_options_imgui.hpp`). MCP `get_transform_state` has
`gesture_held`. `scripts/mesh_modeling_verify.py --only gesture_window` drives
the window.

## Loop cut

Blender's loop cut (`doc/plans/mesh_modeling.md` section 4.5).

- **Start.** Ctrl+R over a content mesh (one component selection can
  address) in vertex, edge or face mode starts the loop cut mode, with one
  cut and smoothness 0. It is refused while a slide or another component
  edit runs.
- **Preview.** The seed is the edge of the hovered facet nearest to the
  pointer. The ring is `erhe::geometry::walk_edge_ring()` from it when the
  seed has a quad facet, else the seed alone. The preview draws, in the
  hover color, the cut points (`cuts` points at `i / (cuts + 1)` along every
  ring edge) and the cut segments between consecutive ring edges: the
  endpoints of the next edge pair with the current edge's through the quad
  holding both, so segments at one fraction never cross; a closed ring adds
  the segments between its last and first edge. The preview is straight
  (smoothness is not drawn).
- **Cut.** Left click or Enter cuts: `erhe::geometry::operation::subdivide_edges()`
  of the ring's edges with the cut count and smoothness, `only_quads` off
  (grid fill), into a new Geometry swapped in as above. The mode switches to
  edge mode (after the swap, so the dormant pre-cut entry is not converted)
  and the inner edges (the new loops) become the selection. The edge slide
  of those loops starts at the click position; its confirm (left click,
  Enter) commits "Loop Cut", its cancel (right click, Escape) restores the
  mesh, the mode and the selection. A seed without a quad facet cuts that
  one edge (its facets fill by the subdivide patterns), selects nothing and
  commits at once without a slide. A click with no edge under the pointer
  keeps the mode running.
- **Cancel.** Right click or Escape ends the mode; leaving the mesh
  component modes ends it too.

| Command | Key | Action |
|---------|-----|--------|
| `Mesh_component_selection.loop_cut` | Ctrl+R | Start the loop cut mode |
| `Mesh_component_selection.loop_cut_more_cuts` | PageUp, Numpad+ | One more cut (at most 500) |
| `Mesh_component_selection.loop_cut_fewer_cuts` | PageDown, Numpad- | One cut fewer (at least 1) |
| `Mesh_component_selection.loop_cut_more_smoothness` | Alt+PageUp, Alt+Numpad+ | Smoothness + 0.05 (at most 1) |
| `Mesh_component_selection.loop_cut_less_smoothness` | Alt+PageDown, Alt+Numpad- | Smoothness - 0.05 (at least -1) |
| `Mesh_component_selection.loop_cut_digit_0` .. `_9` | 0 .. 9, Numpad 0 .. 9 | Type the cut count (digits accumulate; past 500 the count restarts from the digit) |
| `Mesh_component_selection.loop_cut_wheel` | Wheel, Alt+Wheel | Cut count, smoothness |
| `Mesh_component_selection.modal_confirm` / `modal_confirm_click` | Enter, left press | Cut, then confirm the slide |
| `Mesh_component_selection.modal_cancel` / `modal_cancel_click` | Escape, right press | Cancel the mode, then the slide |

The keys carry exact modifier masks and consume their input only while the
mode runs, so PageUp / PageDown (fly camera) and the digits (hotbar) keep
their bindings otherwise. While the mode runs, the wheel command is Ready
(it out-ranks the fly-camera zoom), the modal click commands own the clicks,
the component click, box, paint and loop select gestures, the G slide and
the gizmo drag stand down, and the pointer hover highlight is replaced by
the preview.

### Numeric form

`Mesh_component_selection_tool::loop_cut(target, edge_key, cuts, smoothness,
slide, result, error)` cuts the ring through one edge, slides the new loops
with one `Scalar_input` step (edge slide factor in [-1, 1], even, flipped)
and commits, all in one call and one undo entry (D6). MCP `loop_cut_mesh`
(`scene_name`, `node_id` / `node_name`, `primitive_index`, `edge` [v0, v1],
`cuts` default 1, `smoothness` default 0, `factor` default 0, `even`,
`flipped`; schema in `config/editor/mcp_tools.json`) calls it and returns
the selection plus `ring_length`, `ring_closed`, `inner_edges`,
`slide_vertices`, `moved_vertices`, `loops` and the result's vertex, edge and
facet counts. It needs a mesh component mode.

## Inset

Blender's inset faces (`doc/plans/mesh_modeling.md` section 4.8; the rules
are in `doc/erhe/geometry.md` "Inset"). A flat face is one face however it
is divided: the rim follows its outline, in individual mode too.

- **Start.** I in face mode, with the pointer over a viewport and a live
  face selection, starts the inset mode on the first live entry with
  selected facets (one mesh primitive). It is refused while a loop cut, a
  slide or another component edit runs. There is no preview step: the
  topology step runs at once.
- **Topology step.** `erhe::geometry::operation::inset_faces()` of the
  selected facets with thickness and depth 0 builds the result Geometry,
  swapped in as above; the inset facets become the selection (face mode
  stays). A region without boundary edges (every facet of a closed mesh)
  ends the mode with nothing changed.
- **Slide.** A `Scalar_edit_kind::inset` edit
  (`Transform_tool::begin_scalar_edit()`) moves each inset vertex to its
  start position plus thickness times its thickness direction plus depth
  times its depth direction (`Inset_faces_result`). The pointer picks the
  thickness on a scale (`doc/editor/transform.md` "Amount scale"). With Ctrl
  held it picks the depth on a scale of its own; a Ctrl press or release starts
  the other scale with the value reached under the pointer, so neither value
  jumps. Thickness and limit are in the units of the mesh, whatever the
  scale of the node.
- **Limit.** The thickness stops at `Inset_faces_result::thickness_limit`
  of the topology step (`doc/erhe/geometry.md` "Inset limit"), where the
  faces have no room left, and the scale and the status
  line say why: `Inset 0.5`, `limit 0.5: an edge 1 long is used up`
  (`doc/editor/transform.md` "Limit of a drag"). The pointer can go on; the
  value follows it again when it comes back below the limit, or when an
  option raises the limit. Where the weld at the limit would leave no sound
  mesh the value stops at 0.999 of it, which the mode asks of `inset_faces()`
  when the value first gets that near (`doc/editor/transform.md` "Limit of a
  drag"); the bevel mode does the same. After a depth the
  thickness goes on from the value shown. Where the depth moves the inset vertices of a region in more than one
  direction (a region over a fold) it changes the limit: each new depth runs
  `inset_faces()` once more at thickness 0 for its report (about 85 ms in a
  Debug build for 3362 of 10086 facets; a flat region asks nothing).
- **Options.** The mode starts from the library defaults (boundary, even
  offset and interpolate on; relative offset, edge rail, outset and
  individual off). O, I, B, E and R toggle outset, individual, boundary,
  even offset and relative offset; each toggle cancels the running edit
  (the before primitive back) and re-runs the topology step with the new
  options, keeping the thickness and depth the pointer asks for: the limit
  is that of the new step, and the value obeys it at once.
- **Confirm / cancel.** Enter or a left click commits one
  `Fork_geometry_operation` "Inset": the step's rebuild re-runs the inset
  from the before geometry with the final thickness and depth and
  `Inset_overlap::clamp`, so the result equals the numeric form's. Below the
  limit it has the vertices and the shown normals of the drag to the bit. At
  the limit the clamp welds the vertices that met and drops the facets
  without area: the places are those of the drag, and the selection is the
  inset facets that are left, none where a face is used up as a whole. A
  thickness and depth of 0 (Enter without a move) cancel.
  Escape or a right click cancels: the before primitive and the selection
  come back and nothing is queued.
  Undo and redo decline while the mode runs.

| Command | Key | Action |
|---------|-----|--------|
| `Mesh_component_selection.inset` | I | Start the inset mode |
| `Mesh_component_selection.inset_toggle_outset` | O | Toggle outset |
| `Mesh_component_selection.inset_toggle_individual` | I | Toggle individual |
| `Mesh_component_selection.inset_toggle_boundary` | B | Toggle boundary |
| `Mesh_component_selection.inset_toggle_relative` | R | Toggle relative offset |
| `Mesh_component_selection.modal_toggle_even` | E | Toggle even offset |
| `Mesh_component_selection.modal_confirm` / `modal_confirm_click` | Enter, left press | Commit |
| `Mesh_component_selection.modal_cancel` / `modal_cancel_click` | Escape, right press | Cancel |

The keys carry the exact modifier mask 0 and consume their input only while
they apply: I starts the mode only while it does not run and toggles
individual only while it does, and O, B and R fall through otherwise (B to
the box gesture). While the mode runs the modal click commands own the
clicks and the selection gestures, the G slide and the gizmo drag stand
down.

### Numeric form

`Mesh_component_selection_tool::inset(options, result, error)` insets the
live face selection with the options' thickness and depth and
`Inset_overlap::clamp`, and queues one `Fork_geometry_operation` "Inset" (D6);
a region without boundary edges, or a thickness and depth of 0, changes
nothing (`Inset_result::changed` false, nothing queued). `Inset_result` has the
thickness used and the limit with its cause (`Amount_limit`). The
Operations window's "Inset" button (Components section) runs it with the
window's thickness, depth and option checkboxes, and tells a thickness that
the limit stopped in the status line, in the words of the drag (`Inset 0.5,
limit 0.5: an edge 1 long is used up`). MCP `inset_mesh_faces`
(`thickness`, `depth` default 0; `boundary`, `even_offset`, `interpolate`
default true; `relative_offset`, `edge_rail`, `outset`, `individual`
default false; schema in `config/editor/mcp_tools.json`) calls it and
returns the selection plus `changed`, `inset_vertices`, `inset_facets`,
`rim_facets`, `thickness_used`, `thickness_limit` (null without one),
`limited`, `limit_cause`, `limit_edge_length`, `limit_facet` and the mesh's
vertex, edge and facet counts. It needs face mode.

## Extrude

The extrude modes of the transform tool are no modal tool of this page
(`doc/editor/transform.md` "Live vertex writes",
`doc/editor/mesh_component_selection.md`). The modes `extrude` and
`extrude_vertex_normal` build the side faces of faces once
with `detach_facets_with_walls()`, move the new vertices with the gizmo, and
give the side faces their attributes, tag, normal and texture with
`finish_detached_walls()`, the code that the Extrude Faces node runs
(`doc/erhe/geometry.md` "Walls of detached facets"). A vertex that faces outside the
selection use too stays with them, also where two parts touch in that vertex
alone and every face of one of them there is selected. The drag keeps the topology, and
the distance of these two modes has no limit: past the room of the faces
(`doc/erhe/geometry.md` "Extrude limit") they fold, and a face moved into
the mesh goes through its far side.

Faces in the mode `extrude_group_normal` are the Extrude Faces node in its
mode region (`doc/editor/transform.md` "Extrude along normals"): the drag
moves the mesh of `extrude_faces()` along its directions, stops at its limit
and tells the cause and the side faces that lie on their neighbours in the
words of the node (`doc/editor/geometry_nodes.md` "Nodes that change a
selection"), and the commit is `extrude_faces()` with its clamp
(`doc/editor/transform.md` "Limit of a drag"). Every face of a group over a
fold keeps the distance; the rigid move of such a group is the mode `extrude`.

`py -3 scripts/mesh_modeling_verify.py --only extrude` checks the three modes
on a face (cancel, release at the start, commit, undo, redo, the side faces),
on an edge and a vertex, the free drag of faces of two meshes at once, and
along the normals: top and side of a box, a sunk top with its turned side
faces, a panel sunk to its reach, the inner sides of an L against the node at
the same distance, node scales and a mirrored node, two meshes with the least
limit, and a pointer drag of the gizmo with and without snapping.

## Bevel

Blender's bevel (`doc/plans/mesh_modeling.md` section 4.9, M13a and part of
M13b): edges only (in face mode the edges around the selected faces), offset types `offset` and `width`, loop slide, segments and
profile. A beveled edge becomes a strip of `segments` quads following the
profile (0 a straight chamfer, 0.5 a quarter circle, 1 the square corner);
at a vertex with three or more beveled edges the corner is filled by the
cutoff patch (a centre facet at the profiles' middle samples, triangles and
quads toward each corner), or round (below). Offset adjustment, vertex bevel and outer miters remain for M13b; the tool stops
the amount at its limit (`doc/erhe/geometry.md` "Bevel limit"), keeps loop
slide on and gives the edges between two beveled ones one common vertex
(`Bevel_between::one_vertex`), where the Bevel Edges node has its own defaults.
An edge inside a flat face that is not selected is no edge for the bevel, so a
triangulated mesh gets the bevel of the same mesh with whole faces ("Flat
faces" there). A bevel runs through a vertex in the middle of a crease between
two faces, also where only two edges meet.
The rules are in `doc/erhe/geometry.md` "Bevel edges".

- **Start.** Ctrl+B in edge mode (the selected edges), vertex mode (the
  edges between selected vertices) or face mode (the edges where the selected
  faces end), with the pointer over a viewport, starts
  the bevel mode on the first live entry with such edges (one mesh
  primitive). It is refused while a loop cut, inset, knife, slide or another
  component edit runs. There is no preview step: the topology step runs at
  once.
- **Topology step.** `erhe::geometry::operation::bevel_edges()` of the edges
  with amount 0 builds the result Geometry (valid topology, the new vertices
  at their original vertices), swapped in as above; the edge facets with
  their edges and vertices become the selection (the mode stays). A
  selection with only boundary or non-manifold edges ends the mode with
  nothing changed, and the status line says so.
- **Faces.** The edges are those of Select Outline
  (`doc/editor/mesh_component_selection.md` "Selection commands"), so the
  result is that of Select Outline and a bevel. Edges between two selected
  faces stay, where Blender bevels them too: edge mode does that. Faces with no
  outline, as of a whole closed mesh, start nothing, and the status line names
  the reason.
- **Slide.** A `Scalar_edit_kind::bevel` edit
  (`Transform_tool::begin_scalar_edit()`) moves each new vertex to its
  original vertex's position plus the amount times its direction
  (`Bevel_edges_result`; every placement rule, the profile samples
  included, is linear in the amount, so the directions are exact for any
  segments and profile and an amount change never re-runs the topology
  step). The pointer picks the amount on a scale, as for
  inset.
- **Limit.** The amount stops at `Bevel_edges_result::amount_limit` of the
  topology step, with scale and status line as for inset (`Bevel 1`,
  `limit 1: an edge 2 long is used up`). No amount changes the limit; an
  option does, and the value obeys the limit of the new step at once (the
  width of a right angle has 1.41 times the room of its offset).
- **Options.** The mode starts from the library defaults (offset type
  `offset`, loop slide on, one segment, profile 0.5) and smooth shading
  (`make_bevel_options()`). W cycles the offset
  type (offset, width), L toggles loop slide, H changes between smooth and flat, R between sharp and round corners, PageUp / PageDown change the
  segment count (1 .. 32), ] / [ the profile by 0.05 (0 .. 1). S hands the
  mouse wheel to the segment count for the rest of the mode (before it the
  wheel zooms the camera); Shift+wheel changes the profile, Ctrl+wheel the
  spread of round corners by 0.25 (0.25 .. 10). Each change
  cancels the running edit and re-runs the topology step, keeping the
  amount.
- **Corners** (`doc/erhe/geometry.md` "Round corners"). Sharp: two beveled
  edges that share a corner meet in a crease. Round: they join without one,
  round in the face they share and down to a point on the third edge, which
  stays sharp; the spread says how wide, in amounts. Three beveled edges
  join in a part of a sphere.
- **Shading** (`doc/erhe/geometry.md` "Bevel shading"). Smooth gives the new
  faces the normals of the round profile: no hard edge in the bevel, its
  corners or beside it, and the faces around keep their look. Flat gives
  each new face its own normal. Smooth strips need corner normals, so
  a mesh that shows other ones (a flat shaded cube has one per face) gets on its
  corners what it shows, in the same undo entry
  (`make_bevel_source()`). The angle of Reset By Angle plays no part.
- **Confirm / cancel.** Enter or a left click commits one
  `Fork_geometry_operation` "Bevel": the step's rebuild re-runs the bevel
  from the before geometry with the final amount and `Bevel_overlap::clamp`,
  so the result equals the numeric form's: below the limit the vertices and
  shown normals of the drag to the bit, at the limit its places with what
  met welded, and the edge facets that are left selected with their edges
  and vertices. An amount of 0 cancels. Escape or a right click cancels: the before primitive and
  the selection come back and nothing is queued. Undo and redo decline
  while the mode runs.

| Command | Key | Action |
|---------|-----|--------|
| `Mesh_component_selection.bevel` | Ctrl+B | Start the bevel mode |
| `Mesh_component_selection.bevel_cycle_offset_type` | W | Cycle the offset type |
| `Mesh_component_selection.bevel_toggle_loop_slide` | L | Toggle loop slide |
| `Mesh_component_selection.bevel_toggle_shading` | H | Smooth or flat shading |
| `Mesh_component_selection.bevel_toggle_corner` | R | Sharp or round corners |
| `Mesh_component_selection.bevel_segments_wheel` | S | The wheel changes the segment count |
| `Mesh_component_selection.bevel_more_segments` / `bevel_fewer_segments` | PageUp / PageDown | One segment more / fewer |
| `Mesh_component_selection.bevel_more_profile` / `bevel_less_profile` | ] / [ | Profile + / - 0.05 |
| `Mesh_component_selection.bevel_wheel` | wheel (after S), Shift+wheel, Ctrl+wheel | Segments, profile, spread |
| `Mesh_component_selection.modal_confirm` / `modal_confirm_click` | Enter, left press | Commit |
| `Mesh_component_selection.modal_cancel` / `modal_cancel_click` | Escape, right press | Cancel |

W, L, H, R, S, PageUp, PageDown, ] and [ carry the exact modifier mask 0 and
consume their key only while the mode runs, falling through otherwise (W and
S to the fly camera, PageUp / PageDown to the loop cut and the fly camera, L
to select linked; the bevel's L is declared first, so it sees the key before
select linked while the mode runs). The wheel command is Ready only while the
mode runs and declines a plain wheel before S, so the camera still zooms.

### Numeric form

`Mesh_component_selection_tool::bevel(options, result, error)` bevels the
edges that Ctrl+B takes with the options' amount and
`Bevel_overlap::clamp`, and queues one `Fork_geometry_operation` "Bevel" (D6);
a selection without a bevelable edge changes nothing (`Bevel_result::changed`
false, nothing queued; `changed` is true whenever an edge was beveled, also
where the weld at the limit leaves no edge facet). `Bevel_result` has the amount used and the limit with
its cause. The Operations window's "Bevel" button (Components section) runs it
with the window's amount, offset type, loop slide, segments, profile, shading, corners and spread, and
tells an amount that the limit stopped in the status line. MCP
`bevel_mesh_edges` (`amount` default 0, `offset_type` `offset` | `width`
default `offset`, `loop_slide` default true, `segments` 1 .. 1000 default 1,
`profile` 0 .. 1 default 0.5, `shading` `smooth` | `flat`, `corner` `sharp` |
`round` default `sharp`, `spread` 0 .. 10 default 1; schema in `config/editor/mcp_tools.json`) calls
it and returns the selection plus `changed`, `beveled_edges`, `round_corners`,
`boundary_vertices`, `edge_facets`, `vertex_facets`, `amount_used`,
`amount_limit` (null without one), `limited`, `limit_cause`,
`limit_edge_length`, `limit_facet` and the mesh's vertex, edge and facet
counts. It needs vertex, edge or face mode, and in face mode an outline.

## Knife

Blender's knife (`doc/plans/mesh_modeling.md` section 4.7; the cut rules
are in `erhe_geometry/operation/knife_cut.hpp` and `doc/erhe/geometry.md`).
The knife has no slide: steps 1, 2 and 4 of the gesture lifecycle, with the
topology step at the confirm.

- **Start.** K over a content mesh in vertex, edge or face mode starts the
  knife mode, with cut through off and no constraint. It is refused while a
  loop cut, inset, slide or another component edit runs. The first cut
  point picks the mesh the session cuts (one mesh primitive per session)
  and the view it is cut from: a `Knife_view` built from the viewport's
  camera at that moment (`clip_from_mesh` = clip_from_world times
  world_from_node, the eye and the camera's -Z in mesh space, perspective
  unless the projection is orthographic), kept for the session.
- **Point under the cursor.** The hovered facet (the content hover) of the
  session mesh gives the point: `Screen_snap` (below) snaps it to the
  facet's nearest vertex within the vertex radius, else its nearest edge
  within the edge radius (the edge point under the pointer, with Shift the
  edge's midpoint), else it is the hover point inside the facet
  (`Knife_snap::vertex` / `edge` / `facet`). Ctrl held skips snapping. The
  edge radius is 10 pixels times the UI scale, divided by half the number of
  the knife's cut vertices (the ends of its pending cut edges) within twice
  that radius of the pointer when that shrinks it; the vertex radius is 0.75
  of it.
- **Constraints.** A cycles the angle constraint off, screen, relative: the
  pointer's screen direction from the previous point is rounded to 30 degree
  steps, measured from the screen X axis (screen) or from the screen
  direction of the edge the previous point lies on (relative; the screen X
  axis when the previous point is not on an edge), and the pointer moves to
  its projection on that direction. X / Y / Z lock the world axis through
  the previous point (the same key again unlocks; the lock wins over the
  angle constraint): the pointer moves to the projection of the axis point
  nearest to the pointer ray. A constrained point is where a ray at the
  moved position hits the session mesh (`Scene_root::get_raytrace_scene()`),
  a facet point, without snapping.
- **Preview.** In the hover color: the pending cut edges
  (`Knife_cut::get_preview_segments()`), the cut points, the point under the
  pointer, and the rubber band from the last point of the open polyline to
  it. With nothing of the session mesh under the pointer the rubber band ends
  on the view plane through the previous point, and a click adds nothing.
  The preview is recomputed on the hover, modifier and key changes only.
- **Cut points.** A left press adds the point under the pointer
  (`Knife_cut::add_point()`); holding the button and moving adds a point each
  time the point moved more than the snap radius since the last one, while
  cut through is off. A second press within 0.3 s and 6 pixels of the
  previous (a double click) closes the polyline back to its first point
  (three points or more; `Knife_cut::close_polyline()`) and ends it. A right
  press ends the polyline (`Knife_cut::end_polyline()`): the next point
  starts a new polyline, and the earlier cut edges stay. Ctrl+Z removes the
  last point (`Knife_cut::undo_last_point()`, which also drops an end or
  close after it). C toggles cut through: the session's record of points,
  ends and closes is replayed into a new `Knife_cut` with the option, since
  occlusion changes every segment. Nothing touches the mesh before the
  confirm, and undo and redo decline while the mode runs
  (`Operation_stack::get_undo_block_reason()`), so Ctrl+Z reaches the knife.
- **Confirm.** Enter or Space finishes the cut into a new Geometry
  (`Knife_cut::finish()`), builds its Primitive, swaps it in, switches to
  edge mode with the cut edges selected and queues one
  `Fork_geometry_operation` "Knife". Points that make no cut edge (a single
  point, two facet points in one facet) change nothing and queue nothing.
- **Cancel.** Escape ends the mode with the mesh untouched; so do leaving
  the mesh component modes and MCP `cancel_component_edit`. A swap of the
  session mesh's geometry by something else, or the mesh leaving its scene,
  ends the mode at the next hover or geometry change.

| Command | Key | Action |
|---------|-----|--------|
| `Mesh_component_selection.knife` | K | Start the knife mode |
| `Mesh_component_selection.modal_confirm_click` | Left press | Add a cut point (double click: close the polyline) |
| `Mesh_component_selection.modal_cancel_click` | Right press | End the polyline |
| `Mesh_component_selection.modal_confirm` / `knife_confirm` | Enter, Space | Cut (one undo entry) |
| `Mesh_component_selection.modal_cancel` | Escape | Cancel |
| `Mesh_component_selection.knife_undo_point` | Ctrl+Z | Remove the last cut point |
| `Mesh_component_selection.modal_toggle_clamp` | C | Toggle cut through |
| `Mesh_component_selection.knife_cycle_angle` | A | Angle constraint off / screen / relative |
| `Mesh_component_selection.knife_lock_x` / `_y` / `_z` | X, Y, Z | Lock (unlock) a world axis |

The keys carry exact modifier masks and consume their input only while the
mode runs (K only to start it), so Space (hotbar), A (fly camera), X / Z
(brush rotation) keep their bindings otherwise. The Undo command, which
Ctrl+Z also triggers, declines while the knife runs, so the knife's binding
sees the chord. The click commands are re-armed Ready every frame of the
mode (a press leaves them inactive) and act on the press only; the
component click, box, paint and loop select gestures, the G slide and the
gizmo drag stand down. Split (Y) and separate (P) decline while any modal
gesture runs (`has_component_mode_selection()` in the Operations window), so
Y reaches the knife's axis lock.

### Numeric form

`Mesh_component_selection_tool::knife_cut(target, view, points, options,
result, error)` runs the one polyline of `points` (mesh space) through a
`Knife_cut` seen from `view` (mesh space, from `make_knife_view()`) or, when
it is null, from the camera of the last hovered viewport, and commits it like
the confirm (D6). MCP `knife_cut_mesh` (`scene_name`, `node_id` /
`node_name`, `primitive_index`, `points` as a list of {`position` [x, y, z]
mesh-local, `snap` vertex | edge | facet, `vertex`, `edge` [v0, v1],
`facet`}, `cut_through`, `close` and an optional `view` {`eye` [x, y, z]
world, `direction` [x, y, z] world, `perspective`, `viewport_width`,
`viewport_height`, `clip_from_world` 16 floats column-major}; schema in
`config/editor/mcp_tools.json`) calls it and returns the selection plus
`changed`, `cut_vertices`, `cut_edges` and the result's vertex, edge and
facet counts. It needs a mesh component mode.

## Screen snap

`Screen_snap` (`tools/screen_snap.hpp`, `doc/plans/mesh_modeling.md` D5)
snaps a viewport pixel position to one facet of a mesh: it projects the
facet's corners with `Viewport_scene_view::project_to_viewport()` and
reports the nearest vertex within `vertex_radius_px`, else the nearest edge
within `edge_radius_px` (the edge point nearest to the pointer ray, or the
midpoint with `Screen_snap_edge_point::midpoint`), else nothing, with the
mesh-local, world and viewport positions of the snapped point.
`excluded_vertices` (a per-vertex flag span) removes vertices and the edges
at them from the candidates. `Screen_snap::get_snap_radius()` is the
density rule: with n candidate points within twice the base radius of the
cursor, base / (n / 2), never more than base. The projection scratch lives
on the object, so a call allocates nothing after warm-up. The knife uses it
for its cut points and the move transform mode for its vertex / edge snap
(`doc/editor/transform.md` "Snap to vertices / edges").

## MCP tools

- `loop_cut_mesh` - the numeric loop cut (above).
- `inset_mesh_faces` - the numeric inset (above).
- `bevel_mesh_edges` - the numeric bevel (above).
- `knife_cut_mesh` - the numeric knife (above).
- `cancel_component_edit` - cancels the knife mode, the G slide or the
  mesh component edit of a gizmo drag.

## Verification

`py -3 scripts/mesh_modeling_verify.py` checks loop cut through
`loop_cut_mesh` on a box (one and two cuts, a slide factor, the selection and
a single undo step), a ring closing across a quad on a Catmull-Clark box and
the single edge case on an octahedron, and through Ctrl+R in a viewport
(Escape in the preview, wheel + click + move + click, Escape in the slide);
inset through `inset_mesh_faces` on the box (one facet with an inset vertex
position, two adjacent facets, every facet, individual on two facets, each
with the selection and one undo step) and through I in a viewport (move +
Enter, move + Escape, the I and E option keys), and its limit (the top of an
L of arms 1 and 2 by I and by `inset_mesh_faces`: the stop at 0.5, the weld,
the wide arm selected; a top of 2 x 1 used up, also under a node scale of -2,
1, 1; Enter without a move; the limit after O, I, B, E and R and after a depth
over a fold against that of `inset_mesh_faces`; the commit against the drag
in vertices and shown normals); bevel through
`bevel_mesh_edges` on the box (one edge with the edge quad selected at the
offset, every edge, width on one edge, one edge with three segments, every
edge with two segments, each with one undo step) and through Ctrl+B in a
viewport (move + Enter: one "Bevel" entry; W, L, Escape: unchanged, no entry;
S, two wheel steps, Enter: the three segment strip and one "Bevel" entry), and
its limit (the uprights of a box of 2 by Ctrl+B and by `bevel_mesh_edges` at
3: the stop at 1, the weld, the four edge facets selected; the limit after
segments, profile, width and loop slide; the commit against the drag) and its
scale (0 under the pointer, 0.01 of a limit of 1 picked, a move across it,
left of 0, past the end); the
stops (section `stops`: every edge of a box bevelled to an octahedron, two
opposite edges and an individual inset of a subdivided quadrant stopped at
0.999 of the limit, `transform_selection` refused during the inset mode, an
extrude released at its start on a turned node, the extrude along normals on a
node of scale 0, the normals of a band of a ball sunk to its stop, the text of
a stopped value); the
knife through
`knife_cut_mesh` on the box (two edge midpoints across the top face, a
vertex to vertex diagonal, three points over two faces with and without cut
through, each with the selection and one undo step) and through K in a
viewport (click, move, click, Enter: one "Knife" entry; click, Escape; click,
click, Ctrl+Z, Enter: no cut).
