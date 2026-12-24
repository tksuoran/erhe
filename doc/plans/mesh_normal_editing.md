# Mesh normal and tangent frame editing

Status: in progress

Extends `doc/editor/mesh_component_selection.md` and `doc/editor/transform.md`.

## Goal

- Select vertices, corners, edges or faces of a mesh and edit their normals, or their whole tangent frames, together or one at a time.
- See the vectors in the viewport. Each edit is one undo entry and survives vertex moves, save and load.
- A debug shader colours the surface by local curvature.

## What exists today

- Vertices, corners and faces can each store a normal, tangent and bitangent. Edges store only sharpness.
- By default the renderer uses the corner's value, then the face's, then the vertex's.
- The shader derives the bitangent from normal, tangent and a handedness sign, so only square (orthonormal) frames can be shown.
- Reusable: vertex / edge / face selection, the gizmo with live GPU updates and undo, the Geometry Spreadsheet, shader debug views, MCP attribute access.
- Missing: corner selection, vector display, a normal / frame gizmo, Properties rows, commands.
- Existing problem: moving a vertex recomputes all stored normals of that geometry as smooth, so hard edges are lost, and leaves tangents stale.

## Decisions

- **Storage:** every edit writes corner values. Vertex, edge and face are ways to select corners; edges get no normal of their own.
- **Edge meaning:** the corners at the edge's two ends, in the faces on either side of it.
- **Modes:** the viewport toolbar has one button each for Object, Point, Corner, Edge and Face, with the active one highlighted, in place of the mode combo. "Point" is the UI name of the vertex mode. Bone mode stays reachable beside them.
- **Weld and Unweld** say whether corners share a normal; they change normals and tangents only, never the mesh's topology (Merge, Split and Rip do that). They act on the selection of the active mode:
  - Point: Weld gives all corners of the point their common smooth normal. Unweld gives each corner its own face's normal.
  - Corner: the same, for the selected corners of each point only.
  - Edge: Weld joins the two sides at both ends of the edge (soft edge). Unweld separates them (hard edge). As in other modelers, one hard edge that ends inside a smooth surface does not split its end point; a chain does.
  - Face: Weld smooths between the selected faces. Unweld separates them from everything around them.
  - The state is read from the normals: corners of a point that agree are welded. Welded corners show one marker, separate ones a marker each, and hard edges are highlighted.
  - Editing one welded corner in Corner mode separates it.
- **Relative edits** (gizmo, tip drag) turn each corner's own frame, so splits stay. **Absolute edits** (typed value, align, average, paste) give all selected corners one value.
- **Normal edit:** the tangent is made square to the new normal. **Frame edit:** both rotate together. Handedness changes only by Flip Handedness or mirroring.
- **Protection:** a vertex move turns the stored frames with the surface instead of replacing them. Smooth meshes look as they do today, hard edges stay hard, hand edits keep their angle.
- **Topology operations** (Catmull-Clark, Conway) keep interpolating the values. Smooth Normals, Generate Tangents and Reset overwrite them on request.
- **Live:** every drag step shows the full result, including in solid wireframe, which has its own vertex copy. Release makes one undo entry; cancel restores the start.
- **Placement:** Properties edits the selected elements' Normal, Tangent and Handedness. Display settings are in Settings > Mesh Component Style and the toolbar's Vectors menu, command defaults in the Operations window.
- **Display:** normal blue, tangent red, bitangent green (magenta when mirrored). Selected and hovered elements are bright, others dimmed, with a cap on the number drawn.
- **Scope:** the meshes component selection accepts today: not skinned, not locked, with a Geometry (imported meshes after Make Geometry).

## Steps

- **S1 Frame library:** built (`doc/erhe/geometry.md` "Corner frames"). The corner sets need `process_flag_build_edges`.
- **S2 Operation and MCP:** built (`doc/editor/operations.md` "Corner frame edits"). `make_set_corner_frames_operation()` is the entry point for S7, S9 and S10.
- **S3 Curvature debug shader:** built (`doc/erhe/shader_variants.md` "Normal curvature"). Open: Metal, and the headset view on a device.
- **S4 Vertex moves keep frames:** built (`doc/editor/transform.md`, `doc/erhe/geometry.md` "Corner frames"). For S7: `Live_vertex_writer` writes every drawn vertex copy, and `Geometry_edit` joins the groups on one Geometry. Open: the OpenGL, Metal and null forms of `upload_regions_to_buffer()` are not compiled; `facet_centroid` is not recomputed by a move, so centroid points stay behind.
- **S5 Modes and corner selection:** built (`doc/editor/mesh_component_selection.md`). `Mesh_component_selection::get_selected_corners()` gives the corners any mode's selection names: S5b, S7, S9 and S10 start from it.
- **S5b Weld and Unweld:** built (`doc/editor/mesh_component_selection.md` "Welded corners and hard edges", `doc/erhe/geometry.md`). For S7, S9 and S10: pass `Shared_geometry_edit::geometry_edit_mode` to `make_set_corner_frames_operation()`, so Fork and Shared apply; S7 drops the cached weld state during a live normal drag.
- **S6 Vector display:** built (`doc/editor/mesh_component_selection.md` "Frame vectors"). For S7: `on_corner_frames_edited()` with `Welded_groups::changed` on the first step that splits welded corners, then `kept`. For S8: `get_frame_vectors()` gives the start and tip of each drawn vector. Open: a row hovered in the Geometry Spreadsheet shows no vectors.
- **S7 Gizmo:** built (`doc/editor/transform.md`): Rotate Normals and Rotate Frames, `Mesh_frame_transform`. For S8: a tip drag is the same edit with a rotation of its own. Open: the clipboard is no user of a Geometry, so an in-place edit changes a later paste; Shared mode leaves the brush's own built primitive stale; the Geometry Spreadsheet and `set_mesh_attribute_values` edit all instances in both modes.
- **S8 Tip drag:** built (`doc/editor/transform.md` "Tip drag"). The headset has no vectors and no tip drag. Open: orthographic views have no check.
- **S8b Handles, and fixes from review R2:** the next step, coded by Opus. Each review finding comes from reading the code: reproduce it with a check first.
  - Handles, from the user's test of S8 (ruling "Handles"): point and corner marks are round discs, clearly smaller than the present squares. The vectors are drawn in front of the marks. While a drag is active (gizmo, tip, vertex move) no point or corner mark is drawn, the hover of others included. Every vector starts exactly at its point, also those of separate corners; the corner marks keep their inset, which tells the corners of a point apart. The tip pick, `get_mesh_frame_vectors`, the checks that read vector starts, and `doc/editor/mesh_component_selection.md` follow.
  - Unweld Edge splits more than was selected (`compute_weld_normals()` in `corner_frame.cpp`, the rule `is_selected || !is_welded_at_end`). Case A: a smooth grid, unweld point B in Point mode, then unweld edge V-A in Edge mode; V splits across V-B too, expected is no change. Case B: a smooth cone with a split apex; unweld of a ring chain also splits up the side. Fix: an unselected edge that is hard at its far end continues only where exactly one selected edge and exactly one such edge meet the point.
  - A mesh whose Geometry is replaced during a frame drag (graph evaluation, kit piece rebuild, a queued operation) gets the edit on the new Geometry's corners. The `mesh_geometry_changed` handler of `transform_tool.cpp` and `Mesh_frame_transform::commit()` cancel when a group's mesh no longer has `group.geometry`. `Mesh_component_transform::commit()` has the same gap.
  - Escape, or a refused start, of a tip drag on an unselected vector gives back the selection from before it (`mesh_frame_tip_tool.cpp`, `select_vector_element()`).
  - A corner whose frame does not turn is neither written live nor part of the commit (`mesh_frame_transform.cpp`), as `doc/editor/transform.md` says.
  - Small: the unused result of `queue()` after the start state is written back; `update_anchor()` polls and builds a refusal string per idle frame; `to_tip()` allocates while the pointer moves over tips; `normal_weld.cpp` refuses Point and Corner mode for missing edge connectivity, which they do not need; the vectors of a mesh forked by a drag are missing for one frame; the hover label overlaps the readout of a tip drag.
- **S8c Frame gizmos:** after S8b, coded by Opus (ruling "Frame gizmos").
  - Each selected normal that is shown gets a rotation gizmo on its point in place of its line and its tip handle: three rings aligned with that normal's own tangent frame, so one axis is the normal and the others are the tangent and bitangent. Welded corners share one gizmo. A frame without a tangent takes any axes square to the normal, the same ones in every frame.
  - The gizmos take the place of the one rotate gizmo at the mean of the selection. They turn with their frame during a drag.
  - A drag on a ring turns the whole selection by that rotation in the world (relative edit); with Shift only the corners of that gizmo, as a tip drag. The ring about the normal twists the tangent also under Rotate Normals, where a turn about the normal is otherwise no edit.
  - Hovered and other unselected vectors keep their lines; the tip of a hovered one can still be dragged.
  - The number of gizmos has a cap; selected normals past it keep their lines, and the toolbar says so as it does for vectors.
  - Snapping, readout, undo entry, Escape and MCP follow "Frame rotation" in `doc/editor/transform.md`. Check: a group in `normal_edit_verify.py` that picks each ring by pixel, and screenshots of a box corner, a face and a sphere selection.
- **S9 Properties:** built (`doc/editor/properties_window.md`): the Selected Elements group edits through `Mesh_frame_transform` with `Frame_turn::Kind::values`. Open: no check drives a pinned window, a mesh locked after its selection, a skinned mesh or play; an MCP `set_mesh_corner_frames` queued while any frame edit is held applies underneath it (settle with the replaced-Geometry item of S8b).
- **S10 Commands:** Reset (smooth, flat, by angle), Flatten, Align, Copy, Paste, Flip Handedness, Regenerate Tangents. Check: one test per command.
- **S11 USD:** write and read tangents; only normals are saved there today. Check: new `scene_roundtrip_verify.py` cases.
- **S12 Final pass:** documentation, changelog and the full test runs below.

## Risks

- A graph output is replaced at every new evaluation, and a kit piece on a parameter change and at scene load; hand edits are then lost without a message (ruling Q8).
- Corners whose normals agree count as welded, so a vertex pulled out of a flat subdivided face shades smooth until its corners are unwelded.

## Harness

- Follows `doc/agents/orchestration_harness.md`, one coder at a time in this worktree.
- Opus codes S1, S3-S8 (with S5b) and S11; Sonnet codes S2, S9, S10 and S12.
- Fable medium reviews after S4 and S8 (done) and after S11, which also covers S8b to S10, with the Vulkan tree built each time. No OpenGL build (the user, 2026-12-24: "No need for opengl build, skip it").
- Each step runs only its own check. The final pass runs the geometry unit tests, the normal edit, mesh modeling, spreadsheet and round-trip scripts, the MCP tests and the doc link check.
- For your eyes: vector readability (S6), tip drag feel (S8), curvature colours on a real model (S3).

## Rulings

The user, 2026-12-24: "proceed as recommended".

- **Q1** A normal edit keeps the tangent and makes it square to the new normal; regeneration from UVs is the explicit command.
- **Q2** A vertex move turns the stored frames with the surface on every mesh, hand-edited or not.
- **Q3** Vector length is relative to the mesh (a multiplier of the mean edge length).
- **Q4** Vectors are drawn up to a cap; the shader debug views show whole large meshes. GPU-drawn vectors are not built.
- **Q5** USD tangents are included (S11).
- **Q6** Corner normals in plain glTF for other viewers are a separate task.
- **Q7** The curvature view shows mean curvature of the shading normals only.
- **Q8** Geometry graph and kit meshes take frame edits under the same rule as vertex edits today.
- **Modes and welding** (the user, 2026-12-24): "The ui should have explicit point / corner / face / edge modes, and way to weld/unweld points<->corners (and maybe edges)". Read as welding of normals, edges included; see "Weld and Unweld".
- **Handles** (the user, 2026-12-24, after trying S8): "The corner, vertex handles should be circular discs / round points, not squares. Current handles are too big. The normal vector line (blue) should be in front and the corner/point handles should be behind. During active drag, point/corner handles should not be drawn, including hover for other corners/points. The corner lines should start from the corner exactly, not offset toward face center."
- **Frame gizmos** (the user, 2026-12-24, after trying the new handles): "For each selected normal, do not draw the line nor line line end handle - Instead, replace that with rotation gizmo that is aligned with the tangent frame of the normal - so one of the axis is the normal vector".
