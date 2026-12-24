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
- **S8b Handles, and fixes from review R2:** built (`doc/editor/mesh_component_selection.md` "Marks", `doc/editor/transform.md` "Other edits of the mesh meanwhile", `doc/erhe/geometry.md` "In-place edits and builds"). Open: `paint_vertex_channel` rebuilds a primitive on the same Geometry during a held edit and is neither refused nor ends it, so a cancel could leave edited normals on the screen (from reading the code); a mesh operation started on a worker during a hold can include the held edit; the weight paint tool and `Paint_weights_operation` take the content lock without a check of their own; a drag step can wait for a worker's staging pass, not timed on a large mesh; the marks and stencil order are not tried on a headset.
- **S8c Frame gizmos:** built (`doc/editor/transform.md` "Frame gizmos", `doc/editor/mesh_component_selection.md` "Frame vectors"). Open for the user's eyes: ring size, the nested gizmos of a point with several normals (Move mode most of all), taper width, and whether a plain drag turns the selection (built) or only the grabbed normal. The line shaders ran on Vulkan in one view only: not on Metal or in the headset.
- **S8d Growing gizmos, normal disc, unselected normals:** built (`doc/editor/transform.md` "Frame gizmos", `doc/editor/mesh_component_selection.md` "Frame vectors"). One kind of rings at a time and one gizmo per point in Point mode are the agent's proposal, built without a word from the user. Open for the user's eyes: disc size, the nested rings of several selected corners of one point in Corner mode. Not checked: orthographic views, two viewports, the Paint gesture with a large gizmo. With nothing selected and the pointer off every mesh no normals are drawn.
- **S8e Normal line with the gizmo:** built (`doc/editor/transform.md` "Frame gizmos", `doc/editor/mesh_component_selection.md` "Marks"). Every group of `normal_edit_verify.py` passes. Open for the user's eyes: a line whose tip is outside the view leaves only the rings to grab; the protractor's dark sector covers much of the view on a large sphere; half cyan corners beside cyan hard edges. Not checked: orthographic views, two viewports, the headset, Metal, the cost of 64 gizmos.
- **S8f No loop select in Point and Corner mode:** built (`doc/editor/mesh_component_selection.md` "Loop and ring select"). Alt+click there is a plain click, and the Crease menu is in Edge mode only.
- **S8g Hover ray settings, Escape deselects:** built (`doc/editor/tools.md` `Hover_tool`, `doc/editor/selection.md` "Deselecting everything"). The hover ray is 2 pixels wide by default. `mesh_modeling_verify.py` and `curve_verify.py` check Escape; no check reads the hover ray's settings.
- **S9 Properties:** built (`doc/editor/properties_window.md`): the Selected Elements group edits through `Mesh_frame_transform` with `Frame_turn::Kind::values`. Open: no check drives a pinned window, a mesh locked after its selection, a skinned mesh or play.
- **S10 Commands:** built (`doc/editor/operations.md` "Normal commands"). Open: the command's own refusal during play has no check (MCP refuses first), and the UI check presses one button only.
- **S11 USD:** built (`doc/erhe/usd.md` "Tangents"). USD tree: `build/Ninja_Vulkan_Usd_Debug_clang`. Open: the glTF sections of `scene_roundtrip_verify.py` were not run with it (S12 does); a wrong-sized `normals` array is not reported (from reading the code).
- **S11b Fixes from review R3:** built (`doc/editor/selection.md` "Deselecting everything", `doc/erhe/commands.md` "Binding model", `doc/erhe/imgui.md` "Input routing", `doc/editor/properties_window.md` "Selected elements"); the unit tests of `erhe_commands_tests` and `erhe_primitive_tests` pass.
  - Editor runs still to do, when the `level-kit` session says that the GPU is free, at most 3 editors at a time: `mesh_modeling_verify.py --only loop_select`; `normal_edit_verify.py` with `--only` `frame_gizmo`, `frame_disc`, `properties`, `held`, `held_load` and `move`; `curve_verify.py --sections base,viewport,hover`. With an editor built from commit 74a8200c9, `frame_gizmo` and `held_load` have to fail.
  - `held_load` (a cancelled edit during a mesh's finalize, with `optimize_meshes` off) has never run and depends on the finalize outlasting some frames: it goes if it is unreliable.
  - Open: the generic Properties rows ignore the first item's own value typed into a "mixed" component; brush strokes with Escape and popups of an in-scene ImGui host have no check.
  - Not reviewed by R3: list building, `assign_gizmos()` and drawing of `mesh_frame_overlay.cpp`, `corner_mark.cpp`, `protractor.cpp`, the line shaders, the sphere math of the tip drag.
- **S11c Restore Last Selection:** the next step, coded by Opus (ruling "Restore selection").
  - A command on Shift+Escape and Edit > Restore Last Selection brings back what `Selection::deselect_all()` last removed: the items with the active item, the mesh components with their mode, and the points of a curve or lattice. A click on empty space and Alt+A count too, since they lose a selection the same way; a deselect of nothing keeps what is remembered.
  - It is no undo entry. What is gone or changed since is left out: removed items, closed scenes, and components of a mesh whose Geometry was replaced (`Mesh_component_selection::is_live()`). What is remembered holds no item alive.
  - Its key binding is a fallback (`Command::is_key_fallback()`) with the Shift mask, so the commands that cancel with Escape come first. It is refused as Escape is, during a drag and while another window has the edit focus.
- **S12 Final pass:** documentation, changelog and the full test runs below.

## Risks

- A graph output is replaced at every new evaluation, and a kit piece on a parameter change and at scene load; hand edits are then lost without a message (ruling Q8).
- Corners whose normals agree count as welded, so a vertex pulled out of a flat subdivided face shades smooth until its corners are unwelded.

## Harness

- Follows `doc/agents/orchestration_harness.md`, one coder at a time in this worktree.
- Opus codes S1, S3-S8 (with S5b) and S11; Sonnet codes S2, S8f, S9, S10 and S12.
- Fable medium reviews after S4, S8 and S11 (done), the last also for S8b to S8g, S9 and S10 (the content lock of `Geometry` included), with the Vulkan tree built each time. No OpenGL build (the user, 2026-12-24: "No need for opengl build, skip it").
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
- **Tapered vectors** (the user, 2026-12-24): "Do we need tip diamonds? What if we draw wide line with zero width at tip and some width at root, for each unselected normal?"
- **Unselected normals** (the user, 2026-12-24): "I only see one hovered normal, I was expecting to see all unselected normals to be visible".
- **Ring size** (the user, 2026-12-24): "the selected normal rotate rings should be much bigger while hovering over the rotate area (which is spherical)".
- **Normal disc** (the user, 2026-12-24): "the normal tip should be also shown as small disc which can be dragged and it should work as arc ball on the gizmo".
- **Line and gizmo size** (the user, 2026-12-24; replaces "do not draw the line" of "Frame gizmos"): "while a normal rotate gizmo is rendered, the normal line should be rendered as well - same as for unselected normals. The active gizmo size should match the normal line length".
- **Mark size** (the user, 2026-12-24): "The corner discs are still too big, halve the size from current."
- **Corner color** (the user, 2026-12-24): "The color for corners discs should be half-cyan". Read as the unselected discs, so a selected corner stays distinct.
- **Loop select** (the user, 2026-12-24): "We dont want edge loop selection in point / corner modes". Read as edge rings too, since both walk edges.
- **Checks wait** (the user, 2026-12-24): "Skip your verification runs until I am happy with how the gizmo looks and feels". Steps are built and handed over for a try; the skipped checks run once the user approves the gizmo, before review R3. The user approved the gizmo the same day: "Looks good now".
- **Hover ray** (the user, 2026-12-24): "The hover ray is now in the way when editing normals. It gets very thick close to surface." It has settings for line width, in pixels or scaled with 3D, and for the mesh hit and grid hit colors.
- **Escape** (the user, 2026-12-24): "Also make it so that pressing Esc deselects everything".
- **Restore selection** (the user, 2026-12-24, told that a deselect is not undoable and offered a command that brings the selection back): "Restore last selection command is ok". The key and the menu entry are the agent's choice.
