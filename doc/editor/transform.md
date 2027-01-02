# transform/

Stability: stable

## Purpose

Transform gizmo system for interactive translate, rotate, and scale operations.

## Key Types

- **`Transform_tool`** -- Coordinates the three sub-tools (move, rotate, scale). Manages gizmo visualization meshes, handle hit detection, and drag state. Subscribes to hover and selection messages. Binds keyboard shortcuts for switching between transform modes and toggling coordinate space (local/world). Hover previews (rotation plane circle + disc for a ring) show pre-drag only; axis handles have no hover preview (the infinite axis guide line was dropped as noise), and the plane-translate hover grid was dropped in favor of Handle_visualizations showing both direction arrows of the plane's two axes while the sector is hovered. During an active translate drag `render_translate_drag_guides()` draws the NODE's travel: the traveled segment (axis drag) or an axis-aligned rectangle + diagonal spanning the anchor's initial and current positions (plane drag; edges color-coded per axis, diagonal yellow), 1 px, reduced alpha; the yellow segment / diagonal gets a short end-stop marker line across each end, orthogonal to it in screen space. `render_drag_readout()` adds drag text: translate shows bare coordinate values - initial position at its own window projection, yellow delta at the travel midpoint (hidden when its ink box would run into the initial or current label, same policy as the rotate delta label), current position below the hover mesh name (mirrors Hover_tool's +50 px x anchor and 16 px line step, so it needs a valid hover and the viewport path); scale shows labeled initial/current anchor scale under the gizmo; rotation text is drawn by `Rotate_tool::render()`. `Transform_tool_config::translate_snap_absolute` (default on; "Snap settings") makes translate snapping land the anchor's resulting position coordinates on snap multiples instead of snapping the drag delta; all translate snapping happens component-wise in the ACTIVE space's basis (world components in Global, anchor-frame components in Local / Reference), mapped back to world after. `Transform_tool_config::translate_cast_rays` (default off, Settings window) enables a translate-drag debug visualization: rays cast from each dragged node along the world axes, nearest hits marked with purple lines (like the physics tool's drag visualization; `render_rays()`). While an IK drag gesture is running (`Ik_drag::is_active()`), `render_ik_drag()` draws the chain the solver owns: a polyline through the chain joints' world positions, a three-axis cross at the fixed root and at the effector, under Pin Chain End the polyline continued through the lower chain with a root-colored cross at its end joint, and - when a pole governs the drag - a line from the pole's drag-start position to the root plus a cross there. The line list is built by the pure `build_ik_drag_lines()` beside the solver (unit tested without a display), into reused scratch that holds no node reference; colors and widths are `Debug_visualizations_style::ik_*` (see `doc/plans/rigging/ik_drag_options.md` section 2).

- **`Move_tool`** -- Subtool for translation. Renders axis arrows and plane handles. Computes translation from pointer ray intersection with the appropriate constraint plane/line.

- **`Ik_drag`** (`ik_drag.hpp`) -- The IK side of a translate drag of a bone with the Move tool's "Bone IK" on: `Ik_drag::begin` discovers the chain on the drag's first update (`Transform_tool::try_translate_ik`) and stores the gesture's `Ik_drag_options`, each `apply` solves the chain toward the target, and the gesture is one undo step, recorded by its caller ("Edits at a pose"). The options are session state in `Transform_tool_settings::ik_drag_options`, edited in the Move tool group of the Transform window after "Bone IK": Effector Orientation (Keep World / Follow Last Segment), Mid-Chain Drag (Rigid Children / Pin Chain End: a lower chain from the dragged bone to its end joint is solved so the end joint keeps its drag-start world pose), Solve From (Drag Start: path independent / Previous Step: continuous), Pole Alignment (Snap / Ease In, with Pole Ease Distance as a fraction of the chain's reach). The MCP `ik_drag` tool takes the same options as arguments and never reads the settings. Requirements: `doc/plans/rigging/ik_drag_options.md`.

- **`Rotate_tool`** -- Subtool for rotation. Computes rotation angle from pointer position relative to the gizmo center. During an active drag `render()` draws a protractor in place of the gizmo ring: radius = view scale * `Transform_tool_config::rotate_ring_size` (default 4.0 = the gizmo rings' own radius; slider in the Transform window), a black background disc behind the whole protractor (`rotate_background_alpha` codegen setting, 0 disables; depth-tested visible-pass-only on stencil reference 1, so it never covers geometry in front of the rotation plane while every protractor line draws over it), thin (1 px) axis-colored ring, step markers on a fixed grid (small every 5 deg, medium every 10 deg, major every 45 deg; thinner than the spokes/ring; inner radii scale with the ring) and the two indicator spokes (initial and current = initial + snapped angle). `Transform_tool_config::rotate_snap_absolute` (default on; "Snap settings") makes rotation snapping land the resulting absolute angle (initial twist + delta) on snap multiples instead of snapping the drag delta. `Transform_tool_config::rotate_sector_anchoring` (enum, Settings window) picks the protractor frame: Drag Relative anchors the initial spoke to the pointer position at drag start; Axis Absolute anchors theta = 0 to the active space's plane side, so the spokes sit at the anchor's absolute twist angles around the rotation axis (the drag delta amount is computed identically in both modes). The swept sector is emphasized in yellow: 1.41 px ring arc (per-segment classification of one polyline, not overdraw) and in-sector step markers, plus a 0.14-alpha fill. Angle labels: initial and current (white) sit just outside the ring at their directions - initial is the swing-twist decomposition of the anchor's start orientation about the rotation axis, current = initial + snapped drag angle (continuous past +/-180 deg); the on-screen upper label is bottom-anchored and the lower top-anchored (exact font measure bounds, framebuffer-origin aware) so they can never overlap. The yellow delta label sits on the sector bisector at the same radius with its ink box centered on the anchor (baseline anchoring would hang the text above the anchor, crowding the upper label while leaving room below), and is hidden when its box would intersect either label's box - a rect test, so horizontal separation counts as fitting just like vertical.

- **`Scale_tool`** -- Subtool for scaling. Computes scale factor from drag distance ratios relative to the gizmo center, so handle placement is free to move without affecting drag math. The basic-scale axis handles are cube-tipped shafts (cube vs the translate arrows' cone is the at-a-glance shape cue). Their placement composes with the `show_translate` TOGGLE, never transient drag hiding (placement must not jump mid-drag): with translate off they take exactly the translate layout (camera-facing side, `arrow_start` outside the rotate sphere, protractor-radius start during a rotate drag); with translate on, each axis line reads inside-out as rotate sphere -> translate arrow -> scale cube (shaft resuming past the translate cone tip after `scale_handle_gap`, running `scale_shaft_length`). During an active scale drag of an axis both directions of that axis are shown, mirroring the translate arrows' rule. Drag-time hiding (`hide_inactive`) is exact-match: only the handle whose axis mask equals the dragging subtool's mask stays up (so a uniform-scale drag keeps only the uniform wedges, not the per-axis scale handles), the translate-arrow pair and the rotate-drag arrow exceptions aside. Plane and uniform handles live INSIDE the rotate sphere as concentric shells, inside-out: uniform-scale wedge (the innermost sector of EVERY plane, starting at the center - the three wedges are together the one uniform handle, hovering and dragging as one), plane-translate annular sector (fill alpha 0.5), plane-scale annular sector (half fill alpha) ending `ring_sector_gap` short of the rotate ring radius (a larger gap than between shells, keeping the ring visually separate). The config radii (`uniform_scale_outer_radius`, `plane_translate_outer_radius`) define the all-visible layout; `get_plane_shell_layout()` reflows it from the tools' visibility TOGGLES (never drag hiding) - a hidden shell donates its space and the visible shells stretch proportionally, always keeping `plane_sector_gap` between neighbors and `ring_sector_gap` below the ring. Each sector's pick zone grows radially by half the gap, so pick zones never overlap. Drag-time constraint matching requires the handle's tool family besides the axis mask (translate_xy and scale_xy share a mask). In positive-only translate mode each plane's sectors span the camera-facing quadrant; in negative-handles mode they are full annuli. With the plane shells always ending at the ring radius, the axis arrows start at `arrow_start` in every mode (the old fixed-octant quad-end start is gone).

- **`Subtool`** -- Base class for transform sub-tools with shared handle visualization logic.

- **`Handle_visualizations`** -- Draws the gizmo handles (arrows, plane quads, rings, scale cones/cube) with the debug primitive renderer (x-ray lines and filled triangles; no scene meshes) and hit tests them analytically (`pick()`). Rendering and picking share the same per-handle visibility rules, so a handle is pickable exactly when it is drawn. `pick()` takes the eye separately from the intersection ray: view-dependent shown/hidden choices (camera-facing arrow, quad quadrant, ring-arc occlusion, view-ring plane) use the camera node position - one mono decision, in XR the head, shared by both eyes even if slightly off per eye - while intersection runs on the control ray (in XR the controller aim ray). On desktop viewports the two coincide. The view-ring drag plane (Rotate_tool view mode) uses the same camera eye so the drag measures angles in the plane the ring is drawn in. Text readouts are window-space and are skipped when `context.viewport_scene_view` is null (headset render context) - no gizmo text in XR for now. The gizmo is a hover source of its own: `Transform_tool` implements `Analytic_hover_provider` (scene/analytic_hover_provider.hpp), so every hover update of a view (`Viewport_scene_view::update_hover`, `Headset_view::update_pointer_context_from_controller`) runs `pick_analytic_hover()` after raytrace and ID render and merges the result into `Hover_entry::tool_slot` by ray-t. The entry is valid while a handle (arcball region and box faces included - both arm a drag) is hovered, at the pick / box-face hit point; during a drag it is valid in the view the drag started in, at the grab point carried by the anchor's motion projected onto the ray. The same pick writes the hover state (`m_hover_handle`, pick / box-face points, rotation sphere crossings), tagged with the view that picked; `on_drag_ready()` starts a drag only from the state of the view the press happened in, and the state is dropped when the hover view changes or the view stops picking (`Scene_view::reset_hover()` -> `clear_analytic_hover()`). The pick reads the previous `m_hover_handle` for its hover-driven handle exemptions, so `update_hover()` overwrites it only at the end. A parameter handle of a kit piece (`doc/editor/level_tools.md` "Parameter handles") takes the pointer from the arcball region and the box faces, never from a drawn handle (`yield_area_hover()`). Tool-slot consumers therefore see the gizmo: Selection refuses to arm a viewport click over it, Fly_camera_tool refuses to start over it, paint tools see it as the nearest hover. The XR controller ray (Headset_view::render) stops at `get_hover_handle_position_in_world()` instead of the gizmo's tool_slot entry, because its stop rule is richer than a Hover_entry: first hit on a visible handle, the arcball region and box faces excluded, falling back to the rotation sphere exit; it also reads `intersect_rotate_sphere()` entry and first-axis-plane-crossing points. The ray draws x-ray (never depth-dimmed): light gray to the sphere entry or handle, cyan inside the rotation sphere, dark cyan after crossing the first gizmo axis plane, stopping at the first visible handle hit or the sphere exit. The translate presentation is view-dependent: without negative handles, each axis shows the one camera-facing arrow (placed outside the rotate-ring sphere so arrows and rings never contest the same radius) and each plane quad sits at the gizmo center extending into the camera-facing quadrant (min corner on the center, so the three quads share edges). The camera-facing octant selection is always active, whether or not the rotate rings are shown via the show_rotate toggle (the plane sectors would otherwise render into a quadrant facing away from the camera). Draw order is inside-out (quads, rings, arrows) because the x-ray debug lines layer by submission order (first-wins per pixel: stencil greater/replace at a shared reference, so it only orders draws within one bucket - line vs triangle buckets have no defined mutual order). The translate axis arrows render through their own stencil-reference-3 buckets so their pixels always land in front of the reference-2 gizmo pixels (rings in particular); pick() matches by never letting a ring take the pick from a ray that already hit a translate arrow. Every rotate ring is hidden during ANY active drag (the drag-time axis-mask match would otherwise keep the same-axis ring up during axis translate/scale drags); the rotate protractor / travel guides replace them. In visible-arcs mode only SHOWN rings occlude arcs; the single-shown-ring presentation (full circle + tangent/bitangent guides fading in from the center) is currently unreachable because drags hide all rings. Two optional Houdini-style rotate handles (both codegen settings, Settings window): `rotate_view_ring` (default on) draws a light gray camera-aligned ring outside the rotate sphere (`e_handle_rotate_view`, `Axis_mask::view`) whose drag rotates around the viewing axis (Rotate_tool view mode: plane normal = eye-to-anchor); `rotate_arcball` (default on) makes a ray inside the rotate sphere that hits NO other handle pick `e_handle_rotate_free` (`Axis_mask::free`, lowest pick priority - it never goes through the nearest-t comparison), dragging it arcball-rotates (pointer mapped to a virtual sphere of the gizmo radius, silhouette-clamped outside; no protractor is drawn). Hovering a handle (pre-drag; arcball excluded) dims every other handle's alpha by `hover_dim_factor` (codegen setting, default 0.4), except handles RELATED to the hovered one which keep full strength: a plane-translate hover keeps the axis arrows of the plane's two axes - showing BOTH directions of each (positive and negative, exempt from the single-arrow filter; the hovered handle itself is always exempt too, so hover can rest on an opposite arrow it brought up - pick() reads the previous frame's hover from Transform_tool for this) - while fully HIDING (alpha 0, regardless of the dim factor) the perpendicular translate arrow and every scale-axis handle, a plane-scale hover mirrors this for scale (the plane's two scale-axis handles show fully with both sides; the perpendicular scale handle and every translate arrow hide fully; hovering a scale-axis handle itself also shows both its sides, since one handle covers both directions), a rotate-ring hover keeps the translate arrow along the rotation axis, a uniform-scale hover keeps every scale handle while fully hiding all translate arrows. Sector outlines draw ONLY on the hovered/active sector handle - at rest the whole sector stack is fill-only (the uniform-scale handle counts as one: hovering it outlines all three wedges). At `hover_dim_factor` 0 the dimmed handles are skipped entirely in render (never in pick - they must stay pickable for hover to reach them). Per-axis handle colors are codegen settings (`axis_color_x/y/z`), as are the hovered/active handle colors (`hover_color_x/y/z`, `hover_uniform_scale_color`, `hover_view_ring_color` - defaults are 2x the base colors; the hot color replaces the base outright, fills and outlines alike); the drag-time emphasis colors used by the protractor and the rotate hover highlight (`get_axis_color()` in handle_enums.cpp) are the codegen `active_color_x/y/z/view` settings (defaults are 2x-bright axis colors - components above 1 over-brighten when blended; plane masks map to their perpendicular axis). The solid tips are flat-shaded: translate cone lateral triangles and scale cube faces modulate by a fixed world-space light (ambient 0.55 + diffuse 0.45, constants in handle_visualizations.cpp), and the translate cone's base disc darkens by a fixed 0.5 to read as the underside.

- **`Physics_driven_drag`** -- The pull of jointed bodies by a node drag in a playing scene (`Transform_tool::m_physics_drag`), started with the drag (`on_drag_ready()` / `begin_scripted_drag()`) and ended at release. A translate or rotate drag of a dynamic body held by a live joint constraint (`Scene_root::is_jointed_rigid_body()`) keeps the body dynamic and pulls its center of mass toward the center of mass of the pose the gizmo asks for with a `Physics_drag_constraint` spring (`make_jointed_body_drag_settings()`), the target projected onto the positions the body's joint lets the center of mass reach (see `doc/editor/physics.md`, joint-space projection); `adjust()` / `adjust_translation()` / `adjust_rotation()` hand that pose to `drive()` instead of writing the node, and the simulation writes the node as usual - so the joints, gravity and contacts decide where the body goes, and release keeps its velocity (a cradle ball dragged sideways rides its swing arc and swings back into the row on release). Every other drag writes the nodes directly, and the bodies of the stopped scene follow them (`doc/editor/physics.md` "Bodies of a stopped scene"). `begin()` re-captures the drag-start pose of the nodes it takes over. Scene close and items removed release what belongs to them (`on_close_scene` / `on_items_removed`). `scripts/physics_drag_joint_sweep.py` checks that these drags keep a jointed body's joint together (see `doc/editor/physics.md`).

- **Scripted drags** -- `begin_scripted_drag(kind)` / `end_scripted_drag()` run a node drag of the selection from code with the same drag start, `adjust_*` steps and release as a gizmo drag. The subtool of that kind (Move / Rotate / Scale) is the active tool for the drag, as after a press on one of its handles, so a translate drag of one selected bone solves its IK chain (Bone IK on) and draws the chain visualization; `end_scripted_drag()` ends the IK part the way `end_drag()` does (`end_ik_drag()`). The subtool's own `begin()` / `update()` are not called - they resolve pointer rays. The MCP `drag_selection` tool steps one per frame through its deferred request (translation, rotation_axis + rotation_angle_deg + center, or scale; `frames`; `release` false holds the drag, `action: "move"` retargets a held drag at once with a new full delta, `action: "release"` ends it). A held scripted drag refuses pointer drags.

- **`Handle_enums`** -- Enumerations for handle types (axis, plane) and coordinate spaces.

- **`Transform_tool_settings`** -- Settings for gizmo behavior (snap, local/world space). `reference_mode` (`Transform_reference_mode`, the Transform window's "Coordinate System" and the viewport toolbar's W / L / R / S / B) picks the gizmo frame. Every mode except BBox anchors the gizmo at the selected node's origin (with several targets, the average of their origins). BBox (`Transform_reference_mode::bbox`) anchors it, with world axes, at the center of a selected mesh's world bounding box (`erhe::scene::Mesh::get_aabb_world()`; any other node at its origin). Drags apply relative to the anchor (`Transform_tool::adjust()`), so in BBox mode rotate and scale pivot about the bounding box center: meshes whose node origin lies far from their vertices (Bistro props) rotate in place. A translate drag with Snap To Surface and Surface Rest Anchor (or Orient To Surface) snaps the anchor itself to a surface (`doc/editor/level_tools.md` "Transform tool"), so in BBox mode the bounding box center rests on it. The anchor is only where the gizmo is drawn and dragged: `Transform_tool_shared::anchor_from_origin` holds the node-origin frame as a translation in anchor space, and the Transform window shows and edits that frame (`get_world_from_origin()`, `adjust_from_origin()`), so its values are the node's in every mode. While the two differ, `Handle_visualizations::render_origin_indicator()` draws axes at the node origin and a cone outside the gizmo pointing at it; neither is pickable.

- **`Edit_state`** -- The Transform window's Translation, Rotation, Scale and Skew rows. Without a selection the rows stay, disabled, with the values of an identity transform, so the window keeps its shape. The group "Move tool" below them, with Bone IK and its options, is closed at the start.

- **`Rotation_inspector`** -- The Transform window's Rotation group: the rotation shown and edited as a quaternion, a matrix, axis-angle, or Euler angles in any of the 12 axis orders. The Euler angles are read from and written to the quaternion directly (`erhe_math/euler_angles.hpp`, see [../erhe/math.md](../erhe/math.md)), so they cover the quaternion's double cover: q and -q show different angles, and editing an angle keeps the node's quaternion in the hemisphere the angles name. While the angles shown still give nearly the node's quaternion (within 30 degrees, sign-aware) - after an edit in the row ends, or while the gizmo turns the node - reading the rotation back picks, of every angle triple that gives the quaternion, the one nearest to the angles shown (`quaternion_to_euler_angles_near()`), so angles dragged or typed anywhere in (-360, 360] degrees stay as edited and gizmo rotation moves them continuously; a rotation that jumped (selection change, undo) is shown in the canonical ranges; MCP `get_transform_rotation` reports the angles shown. `scripts/rotation_inspector_smoke_test.py` checks this in a headless editor by typing into the Euler fields.

## Live vertex writes

Every step of a mesh component edit shows what its commit leaves: moved
positions, and stored normals and tangents turned with the surface
(`doc/erhe/geometry.md` "Corner frames"), so hard edges stay hard, smooth
meshes stay smooth and hand-set normals keep their angle.

- The first step that moves something captures one
  `erhe::geometry::Frame_carry` per Geometry, at the start positions and after a
  fork or an extrude. Meshes that share a Geometry (edit mode Shared) are one
  capture over the vertices any of them moves, and one operation at the commit;
  a vertex that two of them move goes where the last one puts it. Each step
  writes every position first, then computes the frames from that capture and
  writes them into the Geometry; a step back at the start writes the captured
  frames.
- `Live_vertex_writer` (`transform/live_vertex_writer.hpp`) then writes, from
  the Geometry and through the rules of the primitive build, every GPU copy of
  the original build that holds them: position, normal, tangent and smooth
  normal of the fill vertices; the same in the expanded vertices solid
  wireframe draws; the centroid points; and the edge line endpoints with their
  face normals. The optimized build and its levels of detail are dropped at the
  drag start and rebuilt after the commit. No shader reads the smooth normal;
  it is written so that the streams equal a rebuild.
- The drawn frame vectors of the captured corners follow each step
  (`doc/editor/mesh_component_selection.md` "Frame vectors").
- The bytes of one step go out as one scattered upload per vertex stream
  (`Mesh_memory::enqueue_vertex_data_regions()`), with buffers that keep their
  capacity.
- The held bytes are those of the commit's rebuild, except where the commit
  computes more than the step: a slide re-samples its corner texcoords only at
  the commit, the side faces of extruded faces get their texture coordinates
  there, and inset, bevel and the extrude along normals run their operation
  again with the final values: its texture coordinates come with the commit,
  and so does the weld at a limit.
- Extrude: the faces an extrude adds store a zero facet normal until they have
  an area, and show their facet normal. The moved faces keep their corner
  frames, turned with the drag. A vertex normal at the cut takes the smooth
  normal. The commit stores the facet normals on the corners of the new faces.
  The extrude along normals shows the frames of its operation instead
  ("Extrude along normals").
- Extrude of faces: the side faces come from
  `erhe::geometry::operation::detach_facets_with_walls()` and
  `finish_detached_walls()` (`doc/erhe/geometry.md` "Walls of detached
  facets"). The first step of the drag builds them with the attributes of the
  edge they stand on, the tag `side` in a mesh with tags, and the sharpness of
  each extruded edge on its moved edge. The commit calls
  `finish_detached_walls()` again for their texture coordinates and normal: a
  side face that has an area keeps the normal the drag showed, one without
  has none. New vertices have the attributes of the vertex they are a copy of.
- An extrude dragged back to its start has side faces without area alone: its
  release cancels it, and nothing is queued. The gizmo is at its start when its
  travel is below what float places there tell apart (`is_resolved_travel()`,
  `transform/mesh_edit_target.hpp`: no turn or scale, and a translation of at
  most four units in the last place of the anchor position, 1e-6 at least);
  such a step writes the captured start places, so on a turned node far from
  the origin too the release finds no moved vertex.

`scripts/normal_edit_verify.py --only move` checks the held bytes against the
committed ones, undo, redo and cancel; `scripts/mesh_modeling_verify.py --only
extrude` the side faces of the three extrude modes, their cancel and their
release at the start, and the limit of the mode along the normals.

### Extrude along normals

In face mode the transform mode `extrude_group_normal` ("Extrude (Group
Normal)") drags the mesh of `erhe::geometry::operation::extrude_faces()` in
its mode `region` (`doc/erhe/geometry.md` "Extruding facets"): every face keeps
the distance, faces joined by an edge stay joined, and a vertex at a fold moves
along the miter of its faces. The modes `extrude` and `extrude_vertex_normal`,
and all three modes on edges and vertices, move the vertices of
`extrude_mesh_components()` as "Live vertex writes" says, without a limit.

- **The first step that moves** runs `extrude_facets_along_normals()`
  (`transform/mesh_component_extrude.hpp`): `extrude_faces()` at distance 0
  with `Extrude_overlap::allow`, whose result names the moved vertices and
  their move per unit of distance in mesh space. The selection keeps its
  facets, which keep their indices.
- **A step** takes the gizmo translation along the mean of the world
  directions of the moved vertices (the up axis of the anchor where they
  cancel) as the amount. The distance of a mesh is the amount over the mean
  scale of its node (the cube root of the determinant), so a node scale that
  is not uniform moves the faces along their mesh normals, and a mirrored node
  moves them outward. Each vertex goes to its place of distance 0 plus the
  distance times its direction, computed as `extrude_faces()` does, so the
  places of a step are those of the commit to the bit. A node whose scale is 0
  along an axis has no such distance: the first step refuses the edit
  (`Mesh component edit refused: the node has a scale of 0, ...`).
- **The frames of a step** are those `extrude_faces()` stores, as for inset
  and bevel ("Scalar edits"): the faces taken keep their planes, so the stored
  normals, tangents and bitangents of their corners, of their vertices and of
  the faces themselves stay those of the source, also at the vertices at the
  cut, which keep their vertex normal. A side face shows its facet normal,
  which follows the places. Smooth vertex normals follow the places.
- **The commit** runs `extrude_faces()` from the geometry of before the drag
  with the distance of the last step and `Extrude_overlap::clamp`
  (`commit_normal_extrude()`): the mesh of the node Extrude Faces at that
  distance, below the limit and at it, where the clamp welds what met. So the
  release changes no normal that was drawn. Below the limit the smooth vertex
  normals are those of the drag, and each side face takes as its facet normal
  and on its corners the normal the drag showed, which is the operation's but
  for the last bit. A
  welded commit computes the smooth vertex normals where the source has any. Where the weld joins
  vertices, a corner without a normal of its own gets the one its corner of
  the source shows (`resolve_raw_corner_frame()` with the normal style of the
  build), as the node sets it on every corner: one vertex normal cannot hold
  what several vertices showed. The
  selection is the facets that the facets taken are now: none where a face is
  used up. Texture coordinates of side faces and of faces that changed shape
  come with the commit. One `Fork_geometry_operation` per mesh, "Extrude (Group
  Normal)"; a distance of 0 cancels and queues nothing.

### Limit of a drag

An edit whose value has a limit stops there, tells why, and commits what it
shows. `Component_edit_limit` (`transform/component_edit_limit.hpp`) is the
limit of one sign of the value as the operation reports it: the limit, the
stop (the limit, or just short of it), the cause
(`erhe::geometry::operation::Limit_cause`), the length of the edge or the
facet of the geometry before the edit, and the count of turned walls, which
stop nothing. `Component_edit_state` is what the edit tells:
`Mesh_component_transform::get_edit_state()` and
`Transform_tool::get_component_edit_state()` give it while the edit runs, null
for an edit without a limit. The edits with a limit are the extrude along
normals, inset and bevel.

- **The stop of an extrude along normals** is where the clamp of the commit
  ends a distance beyond the limit (`make_limit()` in
  `mesh_component_extrude.cpp` asks `extrude_faces()` with the clamp): the
  limit where the faces use each other up and the weld leaves a sound mesh,
  0.999 of it at a reach and where it does not (`doc/erhe/geometry.md`
  "Extrude limit"). The limit above 0 comes with the first step, the one
  below 0 with the first step whose value is below 0.
- **The stop of an inset or a bevel** is where the clamp of the commit ends an
  amount over the limit that the topology step reports
  (`Inset_faces_result::thickness_limit`, `Bevel_edges_result::amount_limit`,
  `Scalar_topology_step::limit`): the limit where the weld leaves a sound
  mesh, 0.999 of it where it does not (`doc/erhe/geometry.md` "Bevel limit",
  "Inset limit"). The stop is the limit until the factor first comes within
  that last thousandth at a depth; then
  `Scalar_topology_step::stop_at_limit` asks the operation with the clamp,
  once per depth, so a drag that stays below asks nothing.
  `Mesh_component_transform::apply_scalar()`
  stops the factor there, so the vertices, the value told and the input of the
  rebuild are the stopped ones, while the mode keeps what the pointer asks
  for. The depth of an inset changes the limit of a region over a fold:
  `Scalar_topology_step::limit_at_depth`, set for a region where the depth
  directions of the step are not all one, is asked when the depth of a step is
  another than that of the limit. Value and limit are in the units of the mesh. Between
  0.99999 of the limit and the limit the commit is that of the limit.
- **Several meshes** in one drag stop at the least stop in world units (the
  stop times the mean scale of the node). The state names that mesh, its value
  is in the units of that mesh, and with more than one mesh the texts name the
  mesh after a face number (`face 3 of Box is reached`).
- **The gizmo stops with the vertices**: `Mesh_component_transform::apply()`
  returns the anchor the edit is at, which lacks the part of the translation
  along the mean direction that the limit did not take.
- **The texts** are made when the mesh or the sign they tell of changes, by
  the functions of `operations/amount_limit.hpp`, which the nodes of the
  geometry graph use for their warnings: `limit 1: an edge 1 long is used up`,
  `limit -1.998: face 3 is reached`, `face 12 has no room left`, and `4 side
  faces lie on the faces beside them or go through them`. A stopped value is
  written as the limit is, cut to four digits, so the two are the same number
  in the text.
- **Where it shows.** The drag readout of a translate handle has the limit and
  the turned walls under the yellow travel; an edit without a handle (inset,
  bevel) has them on its scale ("Amount scale"). The status line
  (`windows/status_line.cpp`; in the headset at the top of Scene Control) has
  label, value and both texts: `Extrude (Group Normal) -1.998, limit -1.998:
  face 3 is reached`, `Inset 0.5, depth -0.12, limit 0.5: an edge 1 long is
  used up`. MCP `get_transform_state` gives `component_edit` (kind, value,
  depth, stopped, mesh, limit, stop, cause, edge_length, limit_facet,
  turned_walls, text), and `transform_selection` gives the same for the edit
  of its call, read before `end_edit` commits it. `transform_selection` is
  refused while an edit begun with a topology step is held (inset, bevel, loop
  cut): the pointer and the keys of its mode drive that edit.

`Mesh_edit_target` (`transform/mesh_edit_target.hpp`) is what the vertex edits and
the frame rotation share per mesh primitive: the hold that keeps an optimized build
away, the fork of a shared Geometry (`doc/editor/operations.md` "Shared geometry"),
and the primitive a cancel puts back.

### Other edits of the mesh meanwhile

A held edit, of vertices or of frames, writes its Geometry in place, so nothing else
may read or write that Geometry as if it were the committed state.

- **Another Geometry.** When a kit piece, a geometry graph or an operation gives a mesh
  of the edit another Geometry (`Mesh_edit_target::is_geometry_replaced()`), the whole
  edit is cancelled and queues nothing. The start values go back into the Geometry the
  edit wrote, which an undo entry, a brush or another instance can still use; every
  other mesh of the edit gets its start back; the mesh keeps its new primitive, also
  when the edit had forked or extruded the old one. The fork and the extrude of the
  edit itself are not such a change.
- The `mesh_geometry_changed` handler only queues the cancel, for the start of the next
  frame: the sender can hold the scene's mutex, which a cancel locks. Steps in between
  write nothing, and a release cancels.
- An operation that made the change recorded what it replaced. After an edit that had
  forked, its undo shows the start state on the fork, which the other instances do not
  share; after an extrude, the extruded faces as they were at the change.
- **An operation on a worker** (`async_for_nodes_with_mesh()`) reads the committed state:
  an edit held on the Geometry of one of its meshes is cancelled on the main thread before
  the worker starts, and none begins on a Geometry that such an operation waits for or
  reads (`has_pending_mesh_operation()`).
- **Writes over MCP.** `set_mesh_corner_frames`, `set_mesh_attribute_values` and the
  vertex channel tools are refused while an edit is held, as undo and Weld are; so are the
  strokes and fills of the Paint tool and the strokes of the Weight Paint tool.
- **An operation queued before the edit began** executes under it. The operations that
  write positions, frames, attributes, colors or weights in place end an edit of their mesh or Geometry
  first (`Transform_tool::cancel_component_edit_on()`), so they execute, and are undone,
  on the committed state.

`scripts/normal_edit_verify.py --only held` checks this.

## Frame rotation

`Mesh_frame_transform` (`transform/mesh_frame_transform.hpp`) turns the corner frames
(`doc/erhe/geometry.md` "Corner frames") of the corners that `get_selected_corners()`
names, in Point, Corner, Edge and Face mode. Points stay where they are. The two
transform modes are

- **Rotate Normals** (`rotate_normals`): turns the normal; the tangent is made square
  to it again (`set_normal()`).
- **Rotate Frames** (`rotate_frames`): turns normal and tangent together.

**The mode setting.** `corner_transform_mode` is the transform mode of Corner mode,
where only these two act, by default Rotate Normals. `transform_mode` is that of
Point, Edge and Face mode. Neither changes the other, so each component mode comes
back with the mode the user chose for it. `get_component_transform_mode()` gives the
one in force, and MCP `set_transform_mode` sets it.

**The rotation** is one turn R in the world from the drag start, applied to the start
frame of every corner, so corners with different normals keep the angles between them.
With M the 3 x 3 part of world_from_node, the normal and tangent in mesh space become

    n' = normalize(transpose(M) R transpose(inverse(M)) n)
    t' = normalize(inverse(M) R M t)

The fill shader shows the normal by the inverse transpose of M and the tangent by M, so
on the screen both turn by exactly R under any scale, mirrored ones included. n' stays
square to t', and the handedness stays. A corner whose stored frame does not change is
not an edit, for example a normal turned about itself: it keeps what it stores, held and
committed, and a mesh without a turned corner keeps its Geometry and its normal style.

**The gizmo.** While the normals are shown, the selected ones have gizmos of their own
("Frame gizmos" below). Otherwise, and in the headset, one gizmo shows the rotate rings alone,
whatever the toolbar's gizmo switches say, at the place a component move has it (the mean of
the selected points). In the headset its axes are always those of the Selection system, it has no
view ring, and a drag from any place on the sphere turns the normals freely, as that of a frame gizmo
does (`Handle_visualizations::has_normal_sphere()`). The controller's ray ends at the sphere, hovered or dragged; off the
sphere a drag ends it beside the center. Snapping, the
readout and the coordinate systems are those of a component rotation; the Selection
system has the mean normal of the selected corners as Y and their mean tangent as X, and
Local is the first mesh's node. In the Transform window the rotation is active and the
other rows are disabled; MCP `transform_selection` refuses their arguments.

**A drag.** The first step that turns something forks a shared Geometry in Fork mode.
Each step computes from the start frames, writes the Geometry and the normals and tangents
of every GPU copy (`Live_vertex_writer`), and moves the drawn vectors; the held bytes are
those of the commit. A primitive of another normal style shows its stored corner normals
from that step on, and its other corners store the normal they show. The weld state is
made again only by a step that welds or splits corners of a point. The commit puts the
start back and queues `make_set_corner_frames_operation()` for each Geometry as one undo
entry, "Rotate Normals" or "Rotate Frames"; an edit that ends where it began queues
nothing.

**What cancels it**, with everything as before the drag: Escape, MCP
`cancel_component_edit`, a change of the component mode, the transform mode or the
selection, the removal of an edited node, the close of its scene, and another Geometry
for one of its meshes ("Other edits of the mesh meanwhile"). Undo and Weld are refused
while it is held.

One step on half the faces of a sphere of 73344 corners takes 0.1 to 0.2 s in a debug
build, frame included; a face move of the same selection takes 0.12 s.

**Typed values.** The Properties window's Normal, Tangent and Handedness rows
(`doc/editor/properties_window.md` "Selected elements") are the same edit without
the gizmo, which is hidden meanwhile: `Transform_tool::begin_frame_value_edit()` and
`apply_frame_values()`, with a `Frame_turn` of kind `values` that gives each corner
the typed components.

`scripts/normal_edit_verify.py --only gizmo` checks this section.

### Frame gizmos

A selected normal that is shown (`doc/editor/mesh_component_selection.md` "Frame vectors") has,
beside its line, a gizmo on its point: three rings, whose axes are the shown frame - normal (blue),
tangent (red) and bitangent (green, magenta where the handedness is -1) - and the
sphere they lie on, which can be dragged anywhere and is not drawn. A frame without a tangent has any two square axes, the
same ones in every frame. `Mesh_frame_overlay` makes and draws the gizmos and finds what is at a
ray; `Mesh_frame_gizmo_tool` (`tools/mesh_frame_gizmo_tool.hpp`) keeps which one is large and hovers
and drags the rings; `Mesh_frame_tip_tool` does the same for the sphere.

**One kind of rings at a time** (`Mesh_component_selection_tool::get_shown_gizmos()`):

| Transform mode | Selection | Shown |
|----------------|-----------|-------|
| Rotate Normals, Rotate Frames | any | Frame gizmos only |
| The others | one point | Arrows and boxes of the transform gizmo, without its rings, which would turn a point about itself; the frame gizmo |
| The others | several points, an edge, a face | The transform gizmo with its rings; the selected normals are lines alone, whose tips can be dragged ("Tip drag") |

**One gizmo per normal; in Point mode one per point.** Welded corners share one gizmo. In Point
mode the gizmo of a point with several normals has the frame of its lowest selected corner and turns
all the point's corners; its other normals are lines alone, bright as selected ones. In the other modes
separate normals of one point have a gizmo each. They are around each other at rest, 0.1 of the
transform gizmo's ring radius apart; when the pointer comes, that of the lowest corner is large and
the lines of the others end on the same sphere, and the one whose tip is hovered, within 12 pixels, becomes
the large one.

**What a drag turns.** The selection, by one rotation in the world: the
edit of "Frame rotation", with its live writes, fork, commit, undo entry and cancel. With Shift
held at the press only the corners of the gizmo turn. The gizmos and the lines turn with their
frames at every step.

| Part | Edit |
|------|------|
| Sphere, anywhere beside a ring | Rotate Normals; Rotate Frames while that is the transform mode. The normals swing freely: the grabbed place follows the pointer over the sphere |
| Ring about the tangent, bitangent | The same, about that axis |
| Ring about the normal | Rotate Frames: the tangents turn too. A normal the turn leaves as it is keeps its bits |

The place on the sphere is dragged as the tip of a vector as long as the sphere's radius ("Tip drag": snapping,
readout), always on the near side. Off the sphere the turn goes on from the silhouette (`turn_sphere()`): the
place moves on over the far side, by a radian for each radius that the pointer is farther out, without a limit. The turn
is that of the pointer's place alone, so the way back undoes it. The arcball of Shoemake (Graphics Interface '92) turns
by twice the arc and wraps at the silhouette; here the grabbed place stays under the pointer.
The angle of a ring follows the pointer as that of a level kit ring handle does
(`make_turn_constraint()`): a ring seen edge on is dragged along its line. Its snapping is that of
the Rotate tool (`snap_rotation()`, "Snap settings"), and
so is the protractor with its angle readouts (`Protractor_renderer`), a band outside the ring that is
no wider on the screen than that of the transform gizmo. When the current angle's place outside the
band is not in the view, the readouts are inside the ring.

**Size.** At rest a gizmo has the same size on the screen at every distance: 0.36 of the radius of
the transform gizmo's rings, so it follows the gizmo scale setting. While the pointer is over it, in
the circle its sphere fills on the screen, it is large: its radius is the length of the normal's line,
so the line's tip is on the sphere. The content hides the rings where it is before them, large or at rest, and a part it
hides is not grabbed; the protractor of a drag is seen through it. The rotate rings of the transform gizmo
in Rotate Normals and Rotate Frames are hidden in the same way. A line shorter than the gizmo at
rest (of several on one point the outermost) leaves it at that size. A drag keeps the radius of
the press.

A gizmo grows when the pointer comes within 4 pixels of the sphere at rest and shrinks when it is 12
pixels outside the large one, so it does not flicker at an edge, also when the two are equal. One
gizmo is large at a time: of several under the pointer one that the content does not cover, then
the one whose center is nearest. Those with their center inside its sphere on the screen are neither
drawn nor picked; their lines stay. Any held edit leaves the choice as it is.
The size changes with the pick that a change of the pointer, the camera, the gizmos or their nodes
makes; when the pointer leaves the view, `Hover_scene_view_message` ends it.

**A sphere that fills the view** has no outside for the pointer to go to: it covers a place just
inside the middle of all four sides of the view, or the eye is inside it
(`Frame_gizmo_view::is_view_filled()`). The other gizmos are then drawn at rest, and the pointer on one
that the content does not cover makes that the large one, unless a ring of the large one is
there or the pointer is still in the sphere that one has at rest. The sphere
itself does not keep the pointer from another gizmo there. An eye inside the sphere sees whole rings, with no arc
hidden behind the disc of another ring.

**Hover.** Only the large gizmo has parts to grab, by the pick before the press: the nearest ring within
7 pixels, else the sphere. The hovered part is white,
with a line of text that says what a drag does; on the sphere a small plus along its longitude and latitude, with the
normal as the pole, shows the place (`append_sphere_cross()`), no larger on the screen for a longer normal. To the pointer the sphere and the rings are opaque: nothing on the far
side or behind them is hovered, clicked or grabbed. Content before the sphere is. An eye inside the
sphere does not point at it. A press is a drag only once the pointer moves; a click on the gizmo does nothing. With the Paint gesture, a brush tool or a modal
edit, and on a mesh that takes no edit, the gizmos are dimmed, stay small and cannot be dragged.

**The limit** is 64 gizmos (`Mesh_frame_overlay::c_max_gizmos`), those nearest to the point last
hovered on the mesh; the other selected normals are lines alone, and the toolbar's Vectors menu says
how many. At the limit drawing them takes 3 to 7 ms a frame in a debug build. Nothing is searched in a
steady view.

**Commands.** `Mesh_frame_gizmo_tool.drag` (left drag, any modifiers) and
`Mesh_frame_gizmo_tool.cancel_drag` (Escape) for the rings, those of the tip drag for the sphere. MCP
`get_mesh_frame_vectors` gives the hovered or dragged ring as `ring`, the sphere as `tip` with `sphere` true,
and with `gizmo_limit` the gizmos: corners, center, axes, radius, size, the length of the line, whether
it fills the view, the normal's tip, and a window pixel to grab each part at while the gizmo is large. `scripts/normal_edit_verify.py --only frame_gizmo
--only frame_sphere` checks this section.

### Tip drag

The tip of a normal, tangent or bitangent (`doc/editor/mesh_component_selection.md` "Frame vectors")
is a handle, except that of a normal with a frame gizmo, whose sphere is the handle: `Mesh_frame_tip_tool` (`tools/mesh_frame_tip_tool.hpp`)
hovers it and swings the vector about its start with the left button, in Point, Corner,
Edge and Face mode. It is the edit of "Frame rotation" with a turn of its own
(`Transform_tool::begin_vector_turn()`): the same live writes, fork, commit, undo entry
and cancel. The gizmo is hidden during the drag.

| Tip | Edit |
|-----|------|
| Normal | Rotate Normals; Rotate Frames while that is the transform mode. One rotation in the world, the shortest from the start direction |
| Tangent, bitangent | A twist (undo entry "Rotate Frames"): each corner's tangent turns by the dragged angle about the corner's own normal, which stays bit for bit |

**What turns.** The selection. A vector that is not selected selects its element first: its
point; its corners; the hovered edge or face, else one the vector is on. With Shift held at
the press only the corners that share the vector turn, and the selection stays. Escape, and
a drag that is refused at its start, give back the selection from before the drag.

**Where the tip goes.** The start, which is the point, and the length stay. A normal's tip is where the pointer's
ray meets the sphere around the start, on the side (toward the camera or away) it was on at
the press. A ray that misses the sphere takes the nearest point of the silhouette, where
the two sides meet, so the way out and back has no jump; to reach the other side, turn the
view. A tangent's or bitangent's tip points where the ray meets the plane of the normal; a
plane seen at less than 6 degrees is a line on the screen, and there the tip follows the
sphere's point laid on the plane. Because the edit turns what is shown, a normal's tip stays
under the pointer on stretched and mirrored nodes too. The distance between the pointer and
the tip at the press is kept.

**Snapping.** Ctrl or Rotate Snap ("Snap settings") rounds the angle from the start to the
Rotate Snap Value; there is no absolute snapping, since the axis changes.

**Hover.** The nearest tip within 12 pixels, less for a vector that is short on the screen
(0.35 of its length); of tips a pixel apart, which the vectors of one point can have, a selected
one, then the one nearest to the camera. A tip the
content covers gives way to one it does not, and a dimmed one that is covered is not
picked. The order at the pointer is

1. a drawn handle of the transform gizmo (ring, arrow, sector);
2. a ring, then the sphere of the large frame gizmo;
3. a tip;
4. the inside of the rotation sphere, and the Box gesture;
5. the corner marks and the component under the pointer.

The hovered vector is white with a circle around its tip, as a hovered point handle: the circle
is what says that the tip can be dragged. A line of text says what a drag does. The hovered component stays the vector's own while the
pointer is on the tip. A press on a tip is a drag only once the pointer moves: a click there
selects the component under the pointer, as anywhere. With the Box gesture only the tips of
selected elements can be dragged, since a box can start anywhere on a mesh. There are none with
the Paint gesture, a brush tool, a modal edit, and in the headset;
the commands have no controller binding.

**Readout.** The angle from the start and the new direction in the world above the tip, and
a faint line where the vector was. The name of the hovered thing is not written meanwhile.

**Commands.** `Mesh_frame_tip_tool.drag` (left drag, any modifiers) and
`Mesh_frame_tip_tool.cancel_drag` (Escape). Everything that cancels a frame rotation
cancels the drag.

**Cost.** The tips are searched when the pointer, the camera, the drawn vectors or their
nodes change, never in a steady view, and without an allocation: at the limit of 8192 vectors
4 ms a search in a debug build.

MCP `get_mesh_frame_vectors` gives the window pixel of each tip and, as `tip`, the hovered
or dragged one. `scripts/normal_edit_verify.py --only tip` checks this section.

## Amount scale

A modal edit that the pointer gives an amount draws a scale in the viewport
and reads the amount from it: the bevel, the thickness of the inset, its depth
(Ctrl held), the edge slide and the slide of a loop cut. `Amount_scale`
(`transform/amount_scale.hpp`, without ImGui, tests in `transform/test/`) turns
a pointer place into a value and back and gives the ticks; `draw_amount_scale()`
draws it from `Mesh_component_selection_tool::draw_gesture_overlay()`.

- **One axis.** Only the pointer's place along the scale counts; a move across
  it changes nothing. The scale of a bevel and an inset is horizontal. That of
  an edge slide is horizontal or vertical, whichever the edges follow more on
  the screen, and its signs are so that the edges go with the pointer.
- **Where it starts.** The value of the edit is under the pointer when the
  scale appears: 0 at the start, the value reached when Ctrl changes between
  thickness and depth. The scale of a bevel or a thickness goes to the right,
  or to the left where the right has no room; left of 0 is 0. The scale stays
  where it is for the whole edit.
- **Amounts** go from 0 to the limit of the edit, or to half the width of the
  view in units of the mesh where that is less. The value grows with the square of the
  distance from 0: a hundredth of the end is a tenth of the way, so small
  amounts have room. A value is rounded to a step of 1, 2 or 5 times a power of
  ten that is not above what one pixel changes. The depth has both signs.
  An edge slide has even steps in percent of the way to the next edge, over the
  length of that way on the screen.
- **What it shows.** Ticks with labels, a marker with the value that the edit
  has, a line from the pointer, and the text of the limit. An option that lowers
  the limit leaves the scale as it is and draws the part over the limit in red.
  The pointer can go past the end: the value stops at the limit.
- MCP `get_transform_state` gives `amount_scale`: label, axis, kind, value, the
  ends and the places of 0 and of the end in viewport pixels, from which a script
  computes where to put the pointer (`place_on_scale()` in
  `scripts/mesh_modeling_verify.py`).

## Scalar edits

`Mesh_component_transform` has, beside its gizmo-matrix path, a scalar path
for the modeling operations driven by one number (`doc/plans/mesh_modeling.md`
D4, section 4.6): `begin_scalar(context, Scalar_edit_kind)` builds the slide
data of the live mesh component selection, `apply_scalar(context,
Scalar_input)` places the vertices for one factor (through the same live
writes as the matrix path, "Live vertex writes"), `commit()` queues the edit and `cancel()` restores its start.
The slide data is persistent scratch on the transform (`Slide_vertex`: the
vertex, its world-space start and the world-space offsets to its two rail
ends), cleared and refilled per edit. Fork mode forks a shared geometry on
the first step that moves a vertex, as for a move.

- **Edge slide** (`Scalar_edit_kind::edge_slide`) takes the selected edges
  of every live entry (edge and face mode, and the derived edges in vertex
  mode). It refuses to start unless every selected vertex is on one or two
  selected edges and every selected edge has one or two facets. The
  vertices chain into loops (open loops from an end, closed loops from any
  vertex). The first loop edge's facets are side 0 and side 1; each later
  edge's facets take the side of the previous edge's facet their fan around
  the shared vertex reaches first (which covers the same facet and the same
  rail target), and a facet whose fan ends at a boundary takes the side the
  previous edge had no facet on. A vertex's rail end on a side is the far
  vertex of the other edge, at that vertex, of the side facet of its loop
  edge(s): when its two loop edges give the same far vertex, or only one
  loop edge has a facet on that side, that vertex; when both loop edges lie
  in one facet on that side and the vertex has valence 2, the opposite
  corner of a quad or, in an n-gon, the point where the facet's in-plane
  direction perpendicular to the loop leaves the facet; otherwise (the loop
  turns) the intersection of the line through the previous rail end
  parallel to the previous loop edge and the line through the next rail end
  parallel to the next loop edge when it lies inside the cone the two rails
  span, else the midpoint of the two rail ends. A side without a facet is a
  zero rail. The factor is in [-1, 1]: positive slides each vertex toward
  its side 0 end, negative toward side 1. Loops orient against the active
  slide vertex's rails (world space: the loop vertex nearest to it; pointer
  drag: on screen), so parallel loops move together.
- **Vertex slide** (`Scalar_edit_kind::vertex_slide`) takes the selected
  vertices; each slides toward one of its edge neighbours (refused for a
  vertex without one). The neighbour is the one whose direction has the
  largest dot product with the drag direction, re-picked on every step
  while clamped and frozen once picked when unclamped. The factor is in
  [0, 1]; 1 lands on the neighbour.
- `Scalar_input::even` moves every vertex the same distance along its rail:
  the factor times the active vertex's rail (edge slide; the first non-zero
  rail on that side when the active one has none) or chosen edge (vertex
  slide) length. `flipped` (with even) measures that distance from the far
  end of each rail. `clamp` off leaves the factor unclamped; the edge slide
  keeps the side of the last clamped step and extrapolates along it.
- **Correct UVs**: `commit()` of a slide re-samples, for every corner of
  every facet around a slid vertex, the corner texcoords (sets 0 to 2, where
  every corner of the facet has one) at the vertex's new position from the
  facet's pre-slide corners, with mean value coordinates in the facet's
  pre-slide plane (Blender's "correct UVs", always on). The queued
  `Move_mesh_vertices_operation` (labelled "Edge Slide" / "Vertex Slide")
  carries those corner texcoords beside the positions, so undo and redo
  restore both.
- **Transform modes** `edge_slide` and `vertex_slide` (the toolbar's
  transform mode combo, MCP `set_transform_mode`) make the gizmo drive the
  scalar path: `begin()` builds the slide, and `apply()` maps the
  translation of the gizmo delta (its rotation and scale do not apply) to
  the factor - for edge slide the translation projected on the first slide
  vertex's rail on the side it points to (`dot(t, a) / |a|^2` when
  `dot(t, a - b) >= 0`, else `-dot(t, b) / |b|^2`), for vertex slide the
  translation re-picks the neighbours and is projected on the first
  vertex's chosen edge - so the Transform window's numeric translation
  drives a slide as well.
- **Pointer drag**: `Transform_tool::begin_scalar_drag(kind, view)` starts a
  modal scalar edit at the pointer position without a gizmo handle; the
  component tool's G key (`Mesh_component_selection.slide`,
  `doc/editor/mesh_component_selection.md`) calls it: vertex slide in vertex
  mode, edge slide in edge and face mode, in every transform mode. The
  active slide vertex is the one projecting nearest to the pointer. Each
  frame, while the drag runs and only when the pointer or an option
  changed, `update_scalar_drag()` reads the factor: edge slide from its scale
  ("Amount scale"), vertex slide from the drag since the start, projected on
  the edge toward the chosen neighbour (re-picked by the drag direction on
  screen while clamped), so it has no scale. The
  start view is dereferenced only while it is the hovered view. Enter or a
  left click confirms (`confirm_scalar_drag()` commits); Escape or a right
  click cancels; E, F and C toggle even, flipped and clamp, and Alt held
  unclamps. While the drag runs the gizmo drag, the component click, box and
  paint gestures and the loop select stand down.
- **Cancel**: `Mesh_component_transform::cancel()` writes the start
  positions and the stored frames back or, for an extruded or forked group, swaps the
  before primitive back, which also makes the pre-edit selection entry live
  again; it releases the optimization holds, queues the re-optimization of
  the restored primitive and queues no operation.
  `Transform_tool::cancel_component_edit()` cancels the pointer drag or the
  mesh component edit of a gizmo drag (Escape, MCP `cancel_component_edit`),
  and a scene close cancels an edit of that scene's meshes.
- **Undo and redo decline while a mesh component edit is live** (the G
  slide, a gizmo component drag, a numeric component edit in progress):
  `Operation_stack::get_undo_block_reason()` names the edit, `can_undo()` /
  `can_redo()` are false and `undo()` / `redo()` return without acting, so
  the Undo / Redo commands (Ctrl+Z / Ctrl+Y), the Operations window buttons
  and the MCP `undo` / `redo` (an error naming the edit) all decline.
- **Topology step**: `begin_scalar()` (and `Transform_tool::begin_scalar_drag()`
  / `run_scalar_edit()`) take an optional `Scalar_topology_step`, a
  primitive a modal tool built and swapped in before the slide (loop cut,
  `doc/editor/mesh_modeling.md`). The edit then covers that mesh primitive
  only; `commit()` writes the re-sampled corner texcoords into the geometry
  and queues one `Fork_geometry_operation` from the step's before primitive
  (labelled by the step), and `cancel()` swaps the before primitive back and
  restores the step's mode.
- **Inset** (`Scalar_edit_kind::inset`) runs only with a topology step
  that carries its vertices and their mesh-local thickness and depth
  directions (the inset mode, `doc/editor/mesh_modeling.md`);
  `Scalar_input::factor` is the thickness and `Scalar_input::depth` the
  depth, each vertex at its start plus both offsets. The inset mode drives
  it through `Transform_tool::begin_scalar_edit()`, `apply_scalar_edit()`
  and `commit_scalar_edit()` (`cancel_component_edit()` cancels) rather
  than the pointer scalar drag, and its step's `rebuild` replaces the
  edited geometry at commit, with the selection of its remap. The thickness
  stops at the limit of the step ("Limit of a drag"). A vertex goes to its
  start plus thickness times direction, plus depth times depth direction, in
  the order of `inset_faces()`, so the places of a step are those of the
  commit to the bit. The facets at an inset vertex start without area, so
  nothing can turn the frames of its corners and of the vertex: they keep
  those of the topology step, which are the operation's; facet normals and
  smooth normals follow the positions. A commit at thickness and depth 0
  cancels.
- **Bevel** (`Scalar_edit_kind::bevel`) is the inset path with the bevel
  mode's topology step (`doc/editor/mesh_modeling.md`): the step carries the
  new vertices with their directions per unit amount (zero depth
  directions), and `Scalar_input::factor` is the amount. Limit, frames and
  the commit are as for inset; an amount of 0 cancels.
- MCP `slide_mesh_components` (`kind` edge | vertex, `factor`, `even`,
  `flipped`, `clamp`, `direction` for vertex slide) runs begin, one step and
  commit through `Transform_tool::run_scalar_edit()`.

## Snap settings

The viewport toolbar has two groups for the steps of drags, between the Move / Rotate / Scale buttons and the
surface settings (`transform/transform_snap_toolbar.hpp`). Each is one `Flow_item`: a toggle button, a combo with the
step and a toggle button. The names below are those of the tooltips and of the item recorder.

| Name | Icon | Setting |
| --- | --- | --- |
| Move Snap | ruler | `Transform_tool_settings::translate_snap_enable`, off at the start |
| Move Snap Value | | `translate_snap` in meters, 0.1 at the start |
| Move Snap Absolute | grid | `Transform_tool_config::translate_snap_absolute`, persistent |
| Rotate Snap | angle-acute | `Transform_tool_settings::rotate_snap_enable`, off at the start |
| Rotate Snap Value | | `rotate_snap` in degrees, 15 at the start |
| Rotate Snap Absolute | compass-outline | `Transform_tool_config::rotate_snap_absolute`, persistent |

Ctrl held snaps also while the toggle is off. Without the icon font the toggles have the texts "Move", "Rotate" and "Abs".

## Surface settings

With Snap To Surface or Orient To Surface on (the viewport toolbar, the Level Kit window), a translate drag of
the gizmo snaps the moved set along the Surface Drag Direction (an explicit
vector, or the camera ray through the anchor) within the Surface Max Distance
at every step: by Surface Rest, the lead mesh's leading bounds face rests
flush (the default) or the anchor lands on the surface, and the set moves by
that displacement; `drag_selection` does so with its `surface_*` arguments, and
`transform_selection` rests each moved mesh by its bounds. The rules (the
axis rule, rotate and scale left alone, the anchor, undo) are in
`doc/editor/level_tools.md` "Surface settings".
With Connector Snap above 0 a translate, rotate or scale drag then moves the
dragged nodes so that their connector nearest another kit piece's connector
meets it within the distance; `drag_selection` and `transform_selection` take
`connector_snap_distance`. The connector snap starts only after the pointer
has moved, Connector Snap On Axis keeps a translate drag on its axis or plane
handle (a rotate or scale drag takes the full offset),
Connector Snap Orientation (Off, Rotate, Full) also turns the snapped set of
any drag kind so the pair's frames face each other, Rotate only about the up
axis Orient To Surface set (U44, U50),
and `Transform_tool.suspend_connector_snap` (Shift) held suspends it. A translate step's order is the tool's translate,
the snap to surface, the connector snap, then the live layout preview; a
rotate or scale step's is the tool's rotation or scale about the press pivot,
the connector snap, then the live layout preview. An identity step
(`restore_start_pose()`) and the box scale's per node path
(`finish_drag_step()`) run the connector snap too
(`doc/editor/level_tools.md` "Connector snap").

## Rigid descendants

A translate step (`Transform_tool::adjust_translation()`) does not write a
target whose ancestor is also a target the drag moves
(`has_moved_ancestor_entry()`; a locked ancestor does not count): it rides on
the ancestor, so a parent and child selected together move rigidly whatever
the order of the targets.

## Undo record

A node edit - a gizmo drag on any handle, a Transform window value edit, a
`drag_selection` or `transform_selection` call - records one undo entry at
its end (`Transform_tool::record_transform_operation()`) exactly when at
least one entry's local transform or xform op stack differs, bit for bit,
from its drag-start value; otherwise it records nothing (autokey keys nothing
either, `all_paths` included), and a moved layout's preview ends as at any
record. An identity delta - an unmoved pointer, a pointer back on the press
pixel, an unmoved box scale face, a value edited back to its start - puts
every entry back at its drag-start pose exactly (`restore_start_pose()`)
rather than recomposing it, so it compares equal. A zero translate step of an
IK drag under Solve From 'Previous Step' is the exception: IK solves it from
the previous step's pose, which depends on the path
(`doc/plans/rigging/ik_drag_options.md` R26). A zero translate step with
surface snap or orient on then snaps to the surface as any step does (`doc/editor/level_tools.md`
"Transform tool"): a hovering piece snaps and records, a snapped one stays
equal. The connector snap does not snap a drag that has not moved
(`doc/editor/level_tools.md` "Connector snap"), so a press and release with
only the connector snap on records nothing. The move and scale subtools take their pointer baseline from the
line or plane projection their updates use, at the press (`Move_tool::begin()`,
`Scale_tool::begin()`). The Transform window's rotation fields give back the
shown rotation exactly when their values equal the ones shown at the edit
start (`Rotation_inspector`: the Euler field edits the degrees it shows).

## Edits while a scene plays

While any scene plays, the end of a node edit records no operation, keys
nothing and follows no layout or attachment
(`record_transform_operation()`, `doc/editor/operations.md` "While a scene
plays"). `take_back_node_edit()` puts every entry the edit moved back at its
authored local transform and xform op stack from the start of the edit, from where the
pose pass places its body (`doc/editor/physics.md` "Bodies of a stopped scene"), and logs the refusal; `drag_selection` replies it as its error.
An entry with Lock Transform is not moved by a drag, so neither this nor
`cancel_node_drag()` writes it (`is_moved_by_drag()`): a character beside a
pulled body keeps the pose its controller gives it.

The node of a dynamic body in a playing scene is not put back: the
simulation writes it, so where the drag left it belongs to the play, whose
revert or kept entry covers it. That keeps the physics-driven drag of a jointed
body usable during a play.

A gizmo drag or an MCP `drag_selection` starts during a play
(`get_drag_refusal()`) only as the pull of a jointed body
(`Physics_driven_drag::is_pull_of_jointed_bodies()`: a translate or rotate drag
whose every moved node is a jointed dynamic body of a playing scene); every
other drag, a component edit among them, is refused at its start with the
status bar notice, and the numeric fields are drawn disabled and refuse their
edits (`apply_translation_edit()` and the others). Nothing is moved, so the
take-back is the guard of a drag that began before the play of another scene.

A mesh component edit that ends during a play is cancelled.

## Edits at a pose

`transform/node_edit.hpp` holds the edits that write a node's transform live:
the Transform tool's drags and numeric fields, the MCP `ik_drag` and a kit
connector join. `Node_edit_start`, the base of `Transform_entry`, keeps what the
node showed (`parent_from_node_before`, the pose while an animation shows one)
and what it authors (`authored_from_node_before`, the xform op stack). The
selection, a seek and a touched node only capture it.

- `Transform_tool::begin_node_edit()` runs when a drag has started, at every step
  of a numeric field, and when an IK drag has appended its joints.
  `adopt_node_pose()` takes the animated layer off each entry the drag moves,
  where `doc/editor/editor.md` "Adopting a pose" allows it, and the node keeps
  standing where it stood. The steps compute from what the node showed.
- While the edit runs, an animation update does not capture the entries again,
  so a drag over a playing clip has one start. A seek during the edit poses the
  node anew; the next step and the end take that layer off.
- `end_node_edit()` compares the components with what the node showed
  (`get_changed_transform_properties()`, with a tolerance for the rounding of
  the parents' matrices). The changed ones stay as edited; the others get their
  authored value and their pose back, so a translate drag adopts the
  translation alone. Skew has no property and no layer: a changed skew takes all
  three components. The undo entry goes from the authored transform and stack to
  the new authored transform, and autokey keys the changed components.
- `give_up_node_edit()` puts the authored transform, the stack and the pose back:
  for a cancel, a take-back during a play, and an edit whose entries are rebuilt
  before it ended.

## Drag cancel

`Transform_tool::cancel_node_drag()` cancels a node drag - a gizmo drag on
any handle (translate axis or plane, rotate ring, scale) or a held scripted
drag - and records nothing. It ends the subtool without its record
(`Subtool::cancel()`), ends the live layout preview (the moved locked
layouts get their children from before the drag back, `doc/editor/level_tools.md`
"Live layout preview"), detaches the springs of a pull, gives up every entry's
edit ("Edits at a pose"; so snaps to the surface, orients and
an IK chain's joints are undone too; the bodies follow as after any edit),
ends the IK part and rebuilds the entries from the selection. A body pulled in
a playing scene is let go where it is: its place belongs to the play
("Edits while a scene plays"). A pointer drag's command goes inactive, so the
rest of the held drag moves nothing and its release records nothing; the
next press starts a new drag.

- Escape (`Transform_tool.cancel_drag`, any modifiers, so the connector
  snap's suspend key or the grid snap's Ctrl may be held) cancels a pointer
  drag of nodes or mesh components; it consumes the key only then. While the drag runs, the
  key bindings of the drag command's host (the Transform tool) dispatch
  before all others (`doc/erhe/commands.md` "Binding model"), so the cancel
  wins over the earlier Escape bindings of other tools.
- MCP `cancel_transform_drag` cancels a pointer drag of nodes or a held
  `drag_selection` drag (refused while one is still stepping) and replies
  `cancelled` and `drag` (`pointer`, `drag_selection` or `none`).
- A mesh component or point drag cancels through `cancel_component_edit()`
  ("Scalar edits").

## Snap to vertices / edges

The viewport toolbar's "Snap" checkbox (shown in Point, Edge and Face
mode with the Move transform mode;
`Transform_tool_settings::snap_to_components`, session state) snaps a gizmo
translate drag of mesh components: on each drag update `Move_tool` runs
`Screen_snap` (`doc/editor/mesh_modeling.md` "Screen snap") on the facet under
the pointer (the content hover) with an edge radius of 10 pixels times the UI
scale and a vertex radius of 0.75 of it, the selected vertices of that
mesh's live entry (the dragged ones) and their edges excluded. When it finds
a vertex or an edge point, the translation is the one that lands the anchor
(its drag-start position) there, projected onto the dragged axis or plane,
in place of the pointer's translation and the translate snap; otherwise the
drag follows the pointer as usual.

## Public API / Integration Points

- `Transform_tool` is registered as a tool and activated from the hotbar
- `Transform_tool::update_target_nodes()` resolves the selection to the nodes the gizmo actually drives, via `resolve_transform_target()`. This is identity for everything except a skinned mesh whose joints live outside its own subtree: glTF 2.0 requires skinning to ignore the mesh node's transform (and erhe's `Joint_buffer` / `standard.vert` do), so dragging the host node would move the gizmo and leave the mesh in place. Such a selection redirects to `erhe::scene::get_skin_transform_root()`, and the Transform window shows a note naming the driven node. Targets are de-duplicated, so several meshes sharing one skin produce a single entry (otherwise a drag would apply its delta once per mesh). Selection itself is untouched - the host node stays selected, so delete / duplicate / Properties keep acting on what the user picked.
- Each entry's drag-start state (`parent_from_node_before`, `world_from_node_before`) is refreshed on a `Node_touched_message` for the touched node and for every target below it: an operation that moves an ancestor (a parent bone's rotation edited in Properties, set over MCP or undone while its child is selected) moves the target too, and a stale baseline would start the next drag - and draw the gizmo - from the old position. An entry whose running edit adopted a pose refreshes `world_from_node_before` alone.
- One producer owns the gizmo at a time, decided each idle frame in `update_for_view()` (`Transform_tool::m_component_source`): the node selection, the mesh component selection (for as long as a vertex / edge / face mode is active, including while that selection is empty and the gizmo is hidden), or the selected points of a point set tool - a designated lattice node's control point, the selected curve's points and handle ends (`Point_set_transform`, `doc/editor/point_set_editing.md`). The node-selection entries (`Transform_tool_shared::entries`) exist only while the node selection owns the gizmo, so the node-selection message handlers (selection, active scene, active item, animation update, `Node_touched_message`, reference settings) act only then; leaving the component or point set mode rebuilds the entries from the selection.
- Creates `Node_transform_operation` entries on the operation stack for undo/redo ("Edits at a pose")
- Uses `Time::begin_transform_animation()` for animated transform transitions

## Dependencies

- erhe::scene, erhe::commands, erhe::imgui, erhe::renderer (debug lines)
- editor: App_context, Tools, Operation_stack, Selection, Mesh_memory
