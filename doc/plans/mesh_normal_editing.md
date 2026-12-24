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
- **S3 Curvature debug shader:** built (`doc/erhe/shader_variants.md` "Normal curvature"). Its live-edit check is part of S7. Open: Metal, and the headset view on a device.
- **S4 Vertex moves keep frames:** built (`doc/editor/transform.md`, `doc/erhe/geometry.md` "Corner frames"). For S7: `Live_vertex_writer` writes every drawn vertex copy, and `Geometry_edit` joins the groups on one Geometry. Open: the OpenGL, Metal and null forms of `upload_regions_to_buffer()` are not compiled; `facet_centroid` is not recomputed by a move, so centroid points stay behind.
- **S5 Modes and corner selection:** built (`doc/editor/mesh_component_selection.md`). `Mesh_component_selection::get_selected_corners()` gives the corners any mode's selection names: S5b, S7, S9 and S10 start from it. Corner mode has no gizmo until S7.
- **S5b Weld and Unweld:** built (`doc/editor/mesh_component_selection.md` "Welded corners and hard edges", `doc/erhe/geometry.md`). For S7, S9 and S10: pass `Shared_geometry_edit::geometry_edit_mode` to `make_set_corner_frames_operation()`, so Fork and Shared apply; S7 drops the cached weld state during a live normal drag.
- **S6 Vector display:** built (`doc/editor/mesh_component_selection.md` "Frame vectors"). For S7: `on_corner_frames_edited()` with `Welded_groups::changed` on the first step that splits welded corners, then `kept`. For S8: `get_frame_vectors()` gives the start and tip of each drawn vector. Open: a row hovered in the Geometry Spreadsheet shows no vectors.
- **S7 Gizmo:** Rotate Normals and Rotate Frames modes in new `transform/mesh_frame_transform.*`. Check: drag equals commit, one undo entry, cancel, shared geometry forks.
- **S8 Tip drag:** grab the tip of one vector and swing it. Check: scripted pointer input.
- **S9 Properties:** numeric rows that show "mixed" when values differ. Check: type a value and read it back.
- **S10 Commands:** Reset (smooth, flat, by angle), Flatten, Align, Copy, Paste, Flip Handedness, Regenerate Tangents. Check: one test per command.
- **S11 USD:** write and read tangents; only normals are saved there today. Check: new `scene_roundtrip_verify.py` cases.
- **S12 Final pass:** documentation, changelog and the full test runs below.

## Risks

- Instances of one brush at one scale share the brush's Geometry and Primitive. An in-place edit changes every instance in the scene, and the brush's Geometry without rebuilding the brush's own Primitive, so later instances draw stale buffers. `is_geometry_shared()` looks at the meshes of the scene only, so an edit of a brush's single instance still changes the brush. S7 makes a brush count as a user of its Geometry, for every component edit, and its check includes a brush with one instance.
- A graph output is replaced at every new evaluation, and a kit piece on a parameter change and at scene load; hand edits are then lost without a message (ruling Q8).
- Corners whose normals agree count as welded, so a vertex pulled out of a flat subdivided face shades smooth until its corners are unwelded.

## Harness

- Follows `doc/agents/orchestration_harness.md`, one coder at a time in this worktree.
- Opus codes S1, S3-S8 (with S5b) and S11; Sonnet codes S2, S9, S10 and S12.
- Fable medium reviews after S4, S8 and S11, with the Vulkan tree built each time. No OpenGL build (the user, 2026-12-24: "No need for opengl build, skip it").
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
