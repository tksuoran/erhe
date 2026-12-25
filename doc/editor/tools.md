# tools/

Stability: stable

## Purpose

Defines the Tool abstraction and the Tools container, plus several concrete tools for interacting with the 3D scene.

## Key Types

- **`Tool`** -- Base class extending `erhe::commands::Command_host`. Adds:
  - Priority-based activation (base priority + boost)
  - `tool_render()` for drawing into the viewport: records lines into the
    debug renderer and labels into the text renderer. For the desktop
    viewports it runs on the main thread in M2 (`doc/editor/editor.md`
    "Frame phases and the render thread"), after this frame's transforms,
    hover and selection; the headset view runs it in the render phase.
  - `tool_properties()` for the tool properties panel
  - `handle_priority_update()` callback when priority changes
  - Tool flags: `enabled`, `background`, `toolbox`, `secondary`, `allow_secondary`
  - Hover scene view tracking

- **`Tool_flags`** -- Bit flags controlling tool behavior:
  - `background` -- always active (e.g., hover tool)
  - `toolbox` -- appears in hotbar, subject to priority enable/disable
  - `secondary` -- can remain active alongside the priority tool

- **`Tools`** -- Container managing all registered tools. Maintains:
  - A list of all tools and background tools
  - The "priority tool" (the one with highest priority)
  - A tool scene root (for tool visualization meshes)
  - Pipeline render states for tool mesh rendering (stencil-based hidden/visible)
  - `update_transforms()` and `render_viewport_tools()` called each frame

- **`Fly_camera_tool`** -- Camera navigation (WASD + mouse turn/tumble/track/zoom). Has many command objects for each input axis. Owns a `Frame_controller` (a plain object, `doc/editor/scene.md`) for 6DOF control and points it at the camera node of the hovered viewport. Supports recording input samples for debugging. The mouse wheel drives its own `Frame_controller::zoom` axis, separate from `translate_z` (W / S keys, controller axis): `Frame_controller::update_fixed_step()` sums the two terms, so key motion along the view axis and a wheel glide run at the same time. For a perspective camera `Camera_controls_config::perspective_zoom_mode` selects the wheel direction at each wheel step - the view axis, or the pointer ray (the axis towards the hovered point; the default) - with a step proportional to the hover hit distance, bounded below by the near clip distance. `Camera_controls_config::zoom_glide_direction` selects whether the glide keeps that direction in world space or relative to the view (turning with the camera; the default). Orthographic camera zoom is described in `doc/editor/four_view.md`.

- **`Selection_tool`** -- Click-to-select in viewport. Delegates to `Selection` (a `Command_host` that manages the selection set).

- **`Hover_tool`** -- Background tool that tracks what the pointer hovers over and displays information. Subscribes to hover messages. It draws the surface normal at the hovered point; its length, line width (pixels or a size in the scene) and the colors on a mesh and on a grid are the Hover Ray group of Settings > Debug Visualizations Style (`Debug_visualizations_style::hover_normal_*`), and "Show Hover Normal" in its window turns it off for the session.

- **`Hotbar`** -- VR/desktop toolbar showing tool icons for quick switching. Its slots are the Inventory window's hotbar row, saved in the settings with the names of the toolbox tools known at that save (`Inventory_config::known_tools`). A toolbox tool missing from that list at startup (a tool new to the build, a first run) resets the row: every slot is cleared, the slot count grows to the tool count when it is smaller, and the tools fill the slots in registration order. An empty slot draws as a disabled box. A slot holds a tool, a brush, a material, an operation, a graph node or a level kit item (a kit slot, `doc/editor/level_tools.md` "Kit slots").

- **`Hud`** -- Head-up display for VR mode (rendertarget-based ImGui host).

- **`Point_set_tool`** -- Base of the viewport point editing tools: `Lattice_tool` (a designated lattice's control points, `doc/editor/lattice_deform_geometry_node.md` "Viewport editing") and `Curve_tool` (the selected curve's points and handle ends, `doc/editor/curves.md` "Viewport editing"). The pick, the click selection, the Escape cancel, the handle drawing and the gizmo adapter are shared (`doc/editor/point_set_editing.md`).

- **`Paint_tool`** -- Vertex color painting: the modes Point, Corner and Polygon paint the palette color on the hovered vertex, corner or polygon; Brush paints with the channel brush ("Paint tool brush").

- **`Material_paint_tool`** -- Assigns materials to faces.

- **`Foliage_paint_tool`** (`level/foliage_paint_tool.hpp`) -- Paints foliage kit pieces onto the surfaces under a spherical brush with a left drag and removes them with a right drag, one undo entry per stroke; Shift + wheel sets the brush radius and Escape cancels a stroke (`doc/editor/level_tools.md` "Foliage paint").

- **`Terrain_tool`** (`terrain/terrain_tool.hpp`) -- Sculpts or paints a terrain under a circular brush laid on its surface with a left drag (raise, lower, smooth or flatten the heights; paint, spray or unpaint a palette entry on the surface map) and the opposite of raise or lower with a right drag, one undo entry per stroke; Shift + wheel sets the brush radius and Escape cancels a stroke (`doc/editor/terrain.md` "Terrain tool").

- **`Navigation_paint_tool`** (`tools/navigation_paint_tool.hpp`, `ERHE_USE_DETOUR`) -- Paints the area of the polygons of the scene's installed navigation mesh (Mark Walkable, Mark Blocked or Mark Steep, one per mouse button) under a circular brush around the hovered point, one undo entry per stroke; Shift + wheel sets the brush radius and Escape cancels a stroke (`doc/editor/navigation.md` "Painting").

- **`Clipboard`** -- Cut/copy/paste for scene items.

- **`Debug_visualizations`** -- Renders debug overlays (light visualization, skin joints, physics shapes, joint constraints, animation paths, navigation seed markers - `doc/editor/navigation.md` "Seeds", curve prims - `doc/editor/curves.md` "Drawing"). Its popup's "Navigation Mesh" combo (off / reachable / all, per view), "Navigation Span Tops" checkbox and "Navigation Depth Bias" slider are the settings the navigation mesh passes draw by (`doc/editor/navigation.md` "Visualization"). The Animation Paths mode (off / selected / all, per view, `animation_paths_visualization()`) draws the animation targeted in the Animation window: for each target node (all of them, or the selected ones) the translation sampled every `animation_path_interval` seconds from the first to the last key as a polyline whose segments alternate cyan and magenta, in the parent's current frame, and the node's axes at the player's current time, so the triad moves with the playhead. Nodes with only rotation or scale channels get the triad alone. A light is visualized when the view's Lights mode admits it and it has the Show Debug Visualizations flag (`Debug_visualizations::is_light_visualized()`). It is drawn as a camera-facing ring of rays around its position in the light color (`light_ray_ring()`); a directional light's ring sits at the window-space vanishing point of its source direction (`get_light_visual_position()`: the point on the camera ray along that direction at view depth 0.99 of the far distance, depth tested against the scene and clear of far plane clipping; nothing while the direction is behind the camera, and nothing in an orthographic view); `Debug_visualizations_style::light_ray_count`, `light_ray_inner_radius`, `light_ray_length` and `light_ray_width` set the count and the sizes in pixels (`get_light_ring_radii()`). A spot light with a cone (range and outer angle above 0, `has_spot_cone()`; any other spot light draws like a point light) keeps only the rays whose line of sight passes through its cone (`spot_light_ring`, default on) and can draw the edges of its outer cone out to its range (`spot_light_cone`, default off; `Primitive_renderer::add_cone()` with `Cone_lines::edges`) and draws the edges of a cylinder behind its cone tip along the light's +Z, as wide as the ring's outer radius mapped from pixels to world units at the light and half that long (`spot_light_cylinder`, default on); a point light with a range above 0 draws the silhouette circle of a sphere of that radius (`point_light_range_sphere`, default on; `add_sphere()` with `Sphere_lines::silhouette`, nothing while the camera is inside it). A directional light adds its shadow frustum box / planes only when those toggles are on (`light_line_width`). `Light_hover_provider` (an `Analytic_hover_provider`) picks a visualized light by a sphere as large as its ring and replaces the content hover with it (`Hover_entry::item_weak`; `Analytic_hover_merge::replace`, the ring is drawn over the content), so a viewport click selects the light (`Selection::toggle_node_selection()`).
  - Joint constraints (`Joint_constraint_visualization`, `tools/joint_constraint_visualization.hpp`; geometry from the pure builders of `tools/joint_visualization.hpp`): the per-view setting `joint_constraints` (`Joint_constraint_filter`) chooses which constraints are drawn - `off`, `all`, `hovered_mesh` (the physics joints whose frame node or body node is the hovered mesh; the bones of the hovered mesh's skin and the bone ancestors of a rigidly bound mesh) or `hovered_bone` (the IK limits of the hovered bone and the physics joints whose frame or body node it is) - and `joint_constraints_physics` / `joint_constraints_ik` which kinds. Hovered is `Item_base::is_hovered()`: the viewport hover (bones are hovered in the viewport in bone selection mode) or the item tree hover; a `Joint` prim hovered in the item tree shows in both hovered modes. Drawn in the x-ray line bucket.
  - A physics joint (`Physics_joint_state`, from `Joint_system`'s entry): a live joint draws the frames its constraint was built with, carried by the bodies (`body * frame_in_a`, `body * frame_in_b` or the world frame); a pending one draws its frame nodes' world transforms in `joint_pending_color`. Axis triads at both frames (frame B shorter), a link from each frame to its body's origin, translation axes along frame A (free: thin line, limited: segment with end ticks, fixed: nothing) with a cross at frame B's origin, and the rotation limits drawn as where the body's arm - body A's center relative to the pivot, held in frame A (for a pending joint the mesh its first frame node sits in) - can go, fixed to frame B: a limit rotation q puts the arm at `frame_b * inverse(q) * arm`. That is the swing boundary (pyramid: the edges of the swing angle rectangle with spokes to its corners; cone: a circle with four spokes), the twist range arc (swept by the part of the arm across the twist axis), and the current arm as the spoke to the body. So a hinge's sector hangs through the body it limits whatever the joint frames' orientation, and draws alike on both backends although Jolt states a hinge about Z as a pyramid swing of its X twist axis and Box3D as a twist about Z. A body centered on the pivot has no arm; its limits are drawn with the frame axis the limit moves (the twist axis for a swing, a swing axis for the twist). Two levels, each a per-view toggle: `joint_constraints_contract` (default on) draws `erhe::physics::get_contract_joint_limits()` - the erhe::physics joint contract, the same on every backend - in `joint_limit_color`, and `joint_constraints_backend` (default off) draws `erhe::physics::get_enforced_joint_limits()` - what the built backend simulates - in `joint_backend_color`, or `joint_approximated_color` where the backend differs from the contract (`is_exact` false); with both on, the frames are drawn once and the two limit sets overlay. Each level's current values are `measure_joint_coordinates()` against that level's shape; a value outside its range by more than 1 mm / 1 degree is drawn in `joint_violation_color`. Size: `Debug_visualizations_style::joint_size`, or with 0 half the larger of the body's bounding radius and the frame-to-body distance.
  - An IK bone (`Ik_limit_state`): every bone (and any node with its own `Ik.*` value) whose constraint - `resolve_ik_constraint()` with the twist axis from `Rig.tail`, or the running IK drag's resolved constraint for a joint of its chain (`Ik_drag::find_joint_constraint()`) - is enabled. The swing boundary is `sample_ik_swing_boundary()` (the authored region in the solver's clamp space; a locked swing axis pinned at the current rotation, or the drag-start one during a drag) drawn at bone length about the rest frame `parent world * rest_rotation`, with the current bone direction as a spoke; a limited, unlocked twist axis adds the twist range arc and the current twist. `joint_violation_color` marks a rotation outside the authored limits (`is_ik_rotation_within_limits()`).
  - MCP: `set_joint_constraint_visualization` sets the filter, kinds and levels per viewport; `get_joint_constraint_state` reports every physics joint (live; per level `contract` / `backend` the limits, coordinates, in-range flags and exactness; `box3d_compatible` / `box3d_note`) and IK-constrained bone, and per viewport the ids it drew last frame. `scripts/joint_visualization_verify.py` checks the reported values and the three filter modes against a running editor; the joint constraint test asset (`doc/editor/joint_constraint_test_asset.md`) has one station per constraint kind.

- **`Bone_visualization`** -- Makes skeleton joints visible and pickable. Owns two unit-bone `Primitive`s - the octahedron (head at the origin, tail at +Y, ring at y = 0.1; 6 vertices / 8 triangles) and a square prism (x, z in [-1, 1], y in [0, 1]) - and instances the one the bone's `Rig.display_shape` names (skeleton_editing.md R17: `octahedral`; `box` the prism as wide as the ring; `stick` a quarter as wide): for each bone (a node carrying `Item_flags::bone` in an editor scene, skinned or not), a proxy `Node` parented *under* the bone carrying a `Mesh` in the `bone` mesh layer. The entire bone shape lives in the instance transform (scale `half_width, length, half_width` after `orient_y_to`), which is what lets the raytrace side keep a single BVH and pose it per instance -- `Mesh::handle_node_transform_update` pushes world matrices into `IInstance`, so animation needs no BVH rebuild.
  - The tail is the bone's `Rig.tail` (doc/plans/rigging/skeleton_editing.md R3), expressed in BONE-LOCAL space so a rotation-only animation never dirties it: a local value when authored, else the computed default `compute_default_bone_tail()` (`src/editor/rig/bone_tail.hpp`) - for a skinned joint `infer_skinned_bone_tail()` (child joints agreeing on a location give it; a leaf or a fanning joint points along the hierarchy direction, sized by the skinned-vertex bounds, else its own offset length along +Y), for an unskinned bone the first bone child's head, else the parent's bone length along +Y, else one unit along +Y.
  - Flags: `Item_flags::bone` marks bones. It is authored and persistent (saved by name in the `ERHE_node` flags list, the `bone` property on nodes); `erhe::scene::mark_skin_joints` sets it on a skin's joints from `Scene_root::register_skin`, and nothing clears it but an edit, so a node stays a bone when no skin lists it. `Editor_item_flags::bone_proxy` marks the proxy meshes and keeps them out of the item tree, save, export and prefabs. Proxies deliberately carry no `content` bit. Note that Item_TYPE cannot serve here: `Item<>::get_type()` returns `Self::get_static_type()`, i.e. it is per-class, and a joint is an ordinary `Node`.
  - Every input drives its own part; there is no per-frame update. `Bone_changed_message` (queued by `Rig_system`, the per-scene node system in `src/editor/rig/rig_system.hpp`: a bone entering or leaving its scene, a change of the bone flag by any writer, a `Rig.tail` or `Rig.display_*` change; queued so proxy nodes are not attached mid node-attach traversal) creates, drops or reshapes the node's proxy and reshapes its parent's; `Skin_registered_message` (queued, published by `Scene_root::register_skin` / `unregister_skin`) reconciles the skin's joints, whose default tails follow the skin; `Close_scene_message` drops the closed scene's proxies; `Node_touched_message` + `Animation_update_message` refresh the bone shape (compare tail/width, rebuild only on change); `Selection_message` and a direct `Hover_tool::on_hover_mesh` call (`update_hover()` -- direct because a subscriber registered before `Hover_tool` would read the hovered flags before they flip) swap materials; `Mesh_component_mode_changed_message` (published by `Mesh_component_selection::set_mode`) gates visibility/pickability; the settings UI calls `apply_style_colors()` / `apply_style_shape()` at the edit.
  - Picking gating: `Item_flags::id` and the raytrace mask are set only in bone mode. The rt mask is written DIRECTLY rather than derived from the flags, because `bone_proxy` must stay set as the proxy's identity while pickability toggles; mask 0 = unhittable, so in object mode a ray passes straight through to the mesh. In practice picking is served by raytrace: the ID path drops bone proxies anyway under the default `Mesh_filter::deformed_only` (`id_renderer.cpp`).
  - Three unlit materials (normal / selected / hover), plus one builtin `bone color #rrggbb` material per distinct 8-bit `Rig.display_color` of a `custom` bone (R17), are swapped onto the proxy's primitive as the joint's `is_selected()` / `is_hovered()` change, and must be registered with each scene's content library (`register_materials()`) or they get no material buffer slot and the shader falls back to a default. The selected / hover colors come from `Debug_visualizations_style` and are pushed in at the edit via `apply_style_colors()`; the normal material is white, because the solid pass shades N.V times the material color (`Shader_debug::vdotn_tinted`), which keeps a `style` bone the plain N.V grey. Hover wins over selection. The materials are builtin-scope assets (`register_builtin`): they deliberately outlive every scene, and the builtin pin is what keeps the scene-close leak watchdog from reporting them.
  - Delete/undo never records proxies: `Selection::delete_items` and `Item_insert_remove_operation` both skip `bone_proxy` items. A recorded proxy would replay against a node Bone_visualization already detached when its bone left the scene (tripping undo's parent VERIFY), and undo would resurrect it next to the fresh proxy the re-registered skin creates.
  - Two display styles, user-selectable: lines (default, via the debug renderer, drawn per skin from `Bone_visualization::get_bone_tail()`, the shape the proxy was last built from) or N.V shaded solid bones (see `doc/editor/renderers.md` for the composition pass).
  - Selection resolves proxy -> joint via `get_joint_for_proxy()` and selects the JOINT through the ordinary `Selection`, so Properties / undo / gizmo need no special cases.
  - Bone selection is a value of `Mesh_component_mode`, not a separate mode holder, so exactly one selection granularity is active and a viewport click has one unambiguous owner. Guards must test `is_mesh_component_mode()` rather than comparing against `object` (see `mesh_component_selection.hpp`).
  - `Scene_view::get_pickable_slot_mask()` centralizes the rule "in bone mode content is not a hover candidate, the bone slot is" -- necessary because `get_nearest_hover`'s mask is a filter that resolves by DISTANCE, which would always pick the skin surface over a bone inside it. Routed through it: `Hover_tool::get_hover_node()` / `tool_render()`, and `Fly_camera_tool`'s tumble/track pivot. Deliberately NOT routed: the asset-drop anchor and the paint / brush / material tools, which target content by definition. Consequence: the grid hover candidate is dropped in bone mode, so "Show Snapped Grid Position" does nothing there.

- **`Weight_display`** -- Tracks the active joint for the "Joint Weight Ramp" shader debug mode (`Shader_debug::joint_weight_ramp`, see doc/editor/weight_paint.md) and keeps `App_rendering::debug_joint_indices` pointing at it: `.x` = the joint's global joint-buffer index (computed by walking `Scene::get_skins()` in order, the order `Joint_poses::capture()` assigns the slots in -- NOT by reading back `Skin_data::joint_buffer_index`, which is only assigned during the capture), `0xffffffffu` = no joint; `.y` = show-zero-weights-as-black flag. Purely message-driven (`Selection_message`: a newly selected `Item_flags::bone` node becomes the active joint and stays active when deselected; `Skin_registered_message` / `Close_scene_message`: re-resolve). Its `imgui()` (status line + zero-black checkbox) renders inside `App_rendering::imgui()`'s "Skin Debug" section and in the Weight Paint Tool properties.

- **`Weight_paint_tool`** -- Blender-style weight-paint brush, simplified (design + Blender calibration: doc/editor/weight_paint.md). Left-drag paints the active joint's (from `Weight_display`) weight on the hovered skinned mesh. A stroke locks onto the first-hit primitive; each dab CPU-skins candidate vertices (`Skin_data::get_world_from_bind`, so painting a POSED mesh hits what is under the cursor) and tests them against a world-space sphere, smooth falloff `3p^2-2p^3`, mix/add/subtract blending toward the Weight value, clamped [0,1] with < 1e-4 snapped to 0. Non-accumulate by default: per-stroke snapshot + alpha_max per vertex, so overlapping dabs converge to the target instead of compounding (Blender's key "feel" behavior). Auto-normalize rescales the OTHER influences to total 1 keeping the painted value (all-zero others stay, so a single influence may sum < 1 -- erhe's skinning shader does not renormalize). Slot insert evicts the smallest of the 4 influences only when the new weight exceeds it. Float truth lives in `Mesh_attributes::vertex_joint_indices_0/weights_0`; the fill mesh's unorm8 GPU attributes are patched live per dab (paint_vertex-style byte-offset writes); stroke end queues one `Paint_weights_operation` (operations/) whose primitive rebuild refreshes the wireframe / edge-line streams that carry their own joint data, and which is the undo unit.

- **`Tool_window`** -- Helper class that creates an `Imgui_window` for a tool's properties.

## Headset scene

The global tools - `Hud`, `Hotbar` and, under OpenXR, `Headset_view` - are
homed in one scene at a time: their nodes (the Hud and Hotbar quads, the
headset's root and pointer pick cameras, the controller visualization and
its materials) are content of that scene, and the headset renders it.
`Editor` owns the homing (`attach_tools()`, `detach_tools()`,
`home_tools()`):

- The first scene created or loaded homes the tools (`Scene_created_message`).
  A `--no-scene` start homes them in the empty "Scene 1".
- Closing the scene the tools are homed in (the Scene row's Close, MCP
  `close_scene`) detaches them and homes them in the most recently opened
  remaining scene. Closing the last scene leaves them sceneless; the next
  created or loaded scene homes them.
- Every way of opening a scene homes sceneless tools: a created scene, a
  loaded erhe scene or USD file, and a foreign glTF opened as a scene
  (`Scene_open_operation`, each execute). Undo of such an open takes the
  scene out of the list without a close; a `Release_tools_message` then
  moves tools homed in it to the most recently opened remaining scene.
- A `Home_tools_message` (MCP `set_headset_scene`, the headset window's
  scene combo) moves them into a named open scene. It is queue-only: the
  move destroys and creates the tools' rendertarget ImGui hosts.
- The headset's persisted scene (the "Headset" scene view in
  `editor_settings.json`) is resolved the same way: once a scene of that
  name is open, the tools are homed in it.

On the desktop the Hotbar quad (and the radial menu) follows the hovered
view, so its node sits under the root of that view's scene, which need not
be the home scene; the Hotbar takes it out of a scene when that scene
closes (`Hotbar::on_close_scene()`), so a close never counts it as the
closed scene's content.

`Headset_view::detach_from_scene()` keeps its camera objects (a frame in
flight may still read the pointer pick camera) and reparents them on the
next attach. The frame of a move renders no headset layers. The render phase
renders the scene of the frame's render view
(`Headset_view::prepare_render_view()`, taken after the message bus pump),
and the eye cameras follow that scene (`Headset_view_resources::update()`).

## Headset locomotion

The headset camera root places the XR stage space in the headset scene's
world: `Headset_view::get_world_from_stage()` is
a translation (the camera offset). Every stage-space XR pose (head,
eyes, controllers, the controller ray, the Hud summon point) goes through
it, and the quad composition layers map back with
`get_stage_from_world()`. Every move goes through
`Headset_view::translate_camera_root()`, which re-poses the registered quad
composition layers (`Quad_view::on_world_from_stage_changed()`): their pose
is handed to the compositor in stage space, so without that the Hud and
Hotbar would travel with the user while the ray and hover tests kept their
world position. These inputs move it, in M2:

- **Travel tool** (`Headset_travel_tool`, `xr/headset_travel_tool.hpp`;
  hotbar tool, the default priority tool under OpenXR). While the right
  trigger is pressed, the camera root moves so that the user's floor point
  under the head approaches the point the controller ray hits (content or
  grid hover). Speed is `min(max speed, approach rate * distance)` times the
  analog trigger value, per fixed step (defaults 1.5 1/s and 12 m/s, in the
  tool properties). A ray that hits no content or grid (nothing there, or
  "Controller Ray Scene Object Hits" off) flies along the ray at max speed
  times the trigger value. A ray that hits a rendertarget (Hud, Hotbar)
  moves nothing. The trigger value is read from the action state each fixed
  step, not from input events (which the first consuming command takes);
  a pressed trigger that moves nothing logs why once per press
  (`editor.xr` "Travel tool: trigger pressed but not moving").
- **Left thumbstick** (`Headset.locomotion`, always active): forward / back
  along the horizontal head direction and strafe across it, up to 3 m/s
  with a 0.15 dead zone. The right thumbstick belongs to the Hotbar.
- **Left Y / X buttons** (always active, outside benchmark mode): up / down
  along world +Y at 2 m/s while held, read from the action state in
  `Headset_view::update_fixed_step()`. Nothing else binds them.

## Hotbar

The Hotbar quad sits `hotbar.z` in front of the camera of the hovered view,
facing it, offset by `hotbar.x` and touching the top or bottom of the view
(`hotbar.anchor`, inset by `hotbar.padding`). Its height is `hotbar.height` of
the view's vertical extent at that depth, capped so that every slot fits the
horizontal extent. On the desktop it is drawn on top of the scene, so a
floor or wall nearer than `hotbar.z` does not hide it; under OpenXR it is an
object in the world and is depth tested. On the desktop it also covers what is
behind it for the pointer (`Scene_view::is_pointer_on_hotbar()`): gizmo handles,
the other analytic hover sources and mesh components take no press through it,
and a drag that began beside it goes on over it.

In the headset the Hud and the Hotbar are quad layers, depth tested against the
scene. Of the two the nearer one is drawn over the other: `Xr_session::end_frame()`
submits depth-tested quads far to near. A press goes to what is drawn in front:
a quad covers handles and mesh components that are farther along the controller ray
(`Scene_view::get_ui_quad_distance()`, `is_behind_ui_quad()`), and a handle counts from where
the ray enters its drawn arrow head or cube, not by its axis (`Handle_pick::front_t`). A quad has no
cursor while a nearer quad or handle is under the ray or a handle is dragged
(`Headset_view::is_quad_view_covered()`); a press that began on a quad keeps its cursor.
The inside of the rotation sphere and the faces of the scale box, where nothing is drawn,
take no press from a quad.
Scene content nearer than a quad hides it, and the quad is not hovered there
(`Headset_view::update_quad_layer_hover()`). The gizmo shows only before the quads, also where
content hides the quad: `Render_context::get_gizmo()` draws it clipped by the quads
(`doc/erhe/renderer.md` "Compositor quads") and writes its depth, which the compositor tests the quads against.
The frame vectors write their depth but are not clipped, as a mesh can have very many: a quad covers those behind it,
and where content hides the quad they show through the content.

**Headset capture.** Holding the left controller's trigger for 0.6 s logs a numbered request
(`editor.xr` "Headset capture") with the place of every quad; `scripts/quest_capture.py` on the PC
answers each with an image of what the headset shows.

**Pointer trace.** Holding the right controller's A logs what the control ray meets, after 0.6 s and
then every 0.5 s (`editor.xr` "Pointer trace"): each hover slot, quad and gizmo handle with its
distance along the ray, and which of them has the press.

On the desktop the extents are the camera's frustum at the
hotbar's depth. Under OpenXR, with the headset camera, they are the rectangle
at that depth that both eyes see (`Headset_view::get_binocular_extents_at_depth()`,
from each eye's located pose and fov), inset on every side by
`hotbar.xr_fov_margin` (default 0.06) of its width and height, which keeps
the hotbar off the blurry lens edges, and `hotbar.xr_padding` (default 0.27,
tuned on Quest 3) replaces `hotbar.padding`.

## Hud

The Hud quad (`Hud`, `tools/hud.hpp`) hosts the ImGui windows under OpenXR.
The right controller's menu or B button toggles it (decided on release);
holding either for half a second summons it. Hiding the Hud remembers its
pose relative to the head (session only), and the next show restores that
pose in the current head frame, so a grab-dragged Hud (`doc/editor/tools.md`
"Headset controller ray") comes back where the user left it relative to
the view. Without a remembered pose - the first show, the show at homing
(`hud.show`), and every summon, which forgets it - the quad is placed as
the init status display does: `hud.summon_distance` (0.7 m) along the
head forward direction, level (world up; the head's up when looking nearly
straight up or down), facing the user, then moved by `hud.summon_offset_x
/ y / z` in view space (right, up, toward the user; the Scene Control
window's "Hud Placement" sliders); on desktop, without a head pose, at the
control pose.

## Headset controller ray

The headset's controller ray hit tests in the prepare phase
(`Headset_view::update_pointer_context_from_controller()`): the raytrace
(`Scene_view::update_hover_with_raytrace(slot_bits)`), the merge of the
previous frame's deformed mesh ID pick, the analytic tool hovers, the grid
and the quad composition layers (Hud, Hotbar). The render phase records the
ID pick pass (`update_id_render()`).

The ray to a tool or rendertarget hit writes depth where it is in front of
the scene (`Debug_renderer_config::write_depth`): with the Hud and Hotbar
quad layers depth tested against the projection depth
(`XR_FB_composition_layer_depth_test`), the ray then shows in front of the
quad it points at. A ray that hits a rendertarget narrows back to zero
width over its last 12 cm and ends 3 cm before the quad, leaving the ImGui
cursor at the hit uncovered. A runtime without that test composites the quads over
the whole projection layer, the ray included.

The Scene Control window's "Controller Ray Scene Object Hits" checkbox (main
thread; copied into the frame's settings slot by `prepare_render_view()`
for the render phase) turns off the hits on 3D scene objects: the content
and bone slots of the raytrace, the ID pick pass and its merge. The ray
still hits rendertargets, tools, brushes and the grid (the Travel tool
moves towards the grid, or flies along the ray). While on, `editor.xr` logs every 10 s the
average and maximum time per frame of the prepare phase hit testing and of
the ID pick pass recording (CPU; "Controller ray ...").

## Headlamp

The Scene Control window's headlamp button adds (first press), disables and
enables a spot light, "Headlamp" (`Headlamp`, `src/editor/scene/headlamp.*`;
the button is queued to the prepare phase), 15 cm above a camera along its
up axis, aimed along the view direction; range 30 m, cone 0.25 / 1.5 rad (inner / outer, full cone angles) by default; the Scene Control window's Headlamp Cone Min / Max sliders set them (`Headlamp::set_spot_angles()`, inner clamped to outer). The camera is the headset's root camera (the head pose,
the eye midpoint) under OpenXR (`Headset_view` owns that headlamp), and
otherwise the camera the Fly Camera controls - the camera of the viewport
it was last bound to, chosen in that viewport's toolbar
(`Fly_camera_tool::set_camera()` re-attaches it; it stays with the last
camera while the pointer is outside the viewports). Enabling puts it at the
front of the scene's light layer
(`erhe::scene::Light_layer::move_to_front()`), so it is the first spot light
the light set resolves: it takes the first spot shadow slot (or the first
unshadowed spot slot without shadows). The Scene Control window's "Headlamp
only" lighting makes it the only light. Disabling takes it out of the scene;
moving to a camera of another scene (a re-home of the headset, a viewport
showing another scene) moves it into that scene. Closing the camera's scene
or removing the camera detaches it; deleting the light itself disables it
(the next Add creates a new one). Intensity (slider up to 20000 and
100 - 5000 shortcut buttons) and shadows apply at once. It is
`session_only`: never saved. The headset's headlamp starts disabled on every
platform; the MCP tool `set_headlamp` enables and disables it.

## Scene Control window

The Scene Control window (`Scene_control_window`, developer menu) holds
session controls for the scene being viewed. Everywhere it shows the
lighting and LOD controls below. Under OpenXR it first shows the headset's
own controls (`Headset_view::scene_control_imgui()`): the editor status
line (the headset shows no editor window), the headset scene combo, the
headset view's toolbar (shader debug and overdraw modes), the headlamp
("Headlamp") and the controller ray's scene object hits switch. Without
OpenXR it first shows the Fly Camera's headlamp controls ("Headlamp").

The lighting and LOD controls edit the graphics preset in effect for the
session (`queue_session_preset_edit()`: a copy of
`Graphics_settings::current_graphics_preset` through `apply_limits()` and
`apply_preset()`, as MCP `set_graphics_preset`; `graphics_presets.json` is
not written, the next Settings window preset edit or selection re-applies
the stored preset):

- Lighting: "Scene lights (clustered)" - clustered light shading with the
  stored preset's per type light counts; "Single directional light" -
  per type loops, one shadowed directional light, every other count 0 (the
  first directional light is the only light); "Headlamp only" - per type
  loops, one spot light slot (shadow mapped when the headlamp casts
  shadows, re-applied when the Headlamp Shadows checkbox changes) and no
  other light, so the headlamp, the first spot light, is the only light.
- LOD: selection on / off, threshold (0.125 - 512 pixels, the Settings
  window's range too), bias (-7 - 7: added to each selected level, then
  clamped to the mesh's chain; off selection draws level 0 and ignores it)
  and hysteresis band.

Below them, "Culling": the stored editor settings the Settings window also
edits (culling classification, occlusion culling, PVS culling and query
margin, light cluster binning) and the session-only headset culling (OpenXR)
and content draws switches, here so a headset session can change them from
the Hud.

## Channel painting

The channel brush paints chosen channels of a mesh primitive's vertex color
`corner_color_0`. Its scene-free core is `tools/channel_brush.hpp`
(`Channel_brush_settings`, `Channel_brush_stroke`, `apply_dab()`, unit tests
in `editor_ik_solver_tests`, `Channel_brush.*`):

- Settings: radius, strength, a `vec4` target, the blend mode (`mix`, `add`,
  `subtract`) and a channel mask (bit i is component i, `r`, `g`, `b`, `a`).
- A dab is a world-space sphere. A vertex inside it gets alpha = strength
  times the falloff `3p^2 - 2p^3`, `p = 1 - distance / radius`, at most 1.
  The stroke keeps per vertex the value before the stroke and the greatest
  alpha its dabs reached; a dab blends only where its alpha exceeds that
  maximum, and blends from the value before the stroke, so overlapping dabs
  converge to the target. Mix is `target * a + before * (1 - a)`, add
  `before + target * a`, subtract `before - target * a`, clamped to [0, 1],
  in the masked channels only.

`Channel_paint_stroke` (`tools/channel_paint.hpp`) runs the core on one
primitive: `begin()` takes the mesh, the primitive index and the settings and
refuses, with the reason, a primitive without a `Geometry` or one whose base
vertex buffer is not built yet. The vertex positions are taken through the
node's world transform, and the value of a vertex is that of its first
corner. A `Geometry` loaded from a scene file has no vertex-to-corner table,
so the paint tools build it before their first write
(`ensure_vertex_corners()`; user ruling 2026-11-22: build the table, never
scan the corners). Each `dab()` writes every corner of each changed vertex alike in the
masked channels (the other channels of each corner keep their values),
patches the GPU vertex buffer, and on its first write takes the primitive's
optimization hold. `end()` writes the values before the stroke back and
returns one `Paint_colors_operation`, which applies the stroke, for the
caller to queue (a corner without a color before the stroke takes its vertex
color, else white, as its undo value); `cancel()` writes the values before
the stroke back. `make_channel_fill_operation()` sets the masked channels of
every corner of the given meshes to a value (`fill`) or to one minus their
value (`invert`): one `Paint_colors_operation` per `Geometry`, in one
compound operation.

The MCP tools are `paint_vertex_channel` (one stroke from a list of
world-space centers), `fill_vertex_channel` and `invert_vertex_channel`
(meshes by node ids or names); each is one undo entry. Values are read back
with `get_mesh_attribute_values` (`domain` `corner`, attribute
`corner_color_0`). `scripts/detail_blend_verify.py --only-paint` checks them
against a CPU model of the brush.

## Paint tool brush

`Paint_tool`'s mode Brush paints a `Channel_paint_stroke` with a left drag:
the press begins the stroke on the hovered mesh primitive, and each hover
change on that primitive is a dab at the hovered surface point; over
anything else the drag paints nothing. The release queues the stroke's
operation, one undo entry. Escape during the drag cancels the stroke and
queues nothing, as does the tool losing priority mid-drag (its drag command
is then made inactive) and the stroke's mesh leaving the editor (a scene
close, an undo).

- Brush Paints: Weight paints one channel toward Target. The channel is the
  weight channel of the hovered primitive's material when its detail blend
  is on, else the tool's Channel value; Tool Properties states which and
  why. Color paints all four channels toward the selected palette color.
- Brush Radius, Strength and Blend (mix, add, subtract) are the channel
  brush settings; a radius change reaches the open stroke's next dabs.
- The brush sphere is drawn at the hovered surface point as three circles
  of the radius in the world axis planes. Shift + wheel over a viewport
  scales the radius by 1.1 per wheel step; the plain wheel zooms.
- Fill and Invert act on the selected meshes, one undo entry each, with the
  Weight channel rule (the material of each mesh's first primitive) and
  Target as the fill value (`make_channel_fill_operation()`).
- Show Detail Weight sets the viewport last hovered to
  `Shader_debug::detail_blend_weight` and, switched off, gives it back the
  mode it had; the tool's deactivation switches it off. A view whose mode
  was changed since by other means keeps that mode, and the switch then
  reads off.
- A refused stroke (a primitive without a `Geometry`, a base vertex buffer
  not built yet) paints nothing; Tool Properties shows the reason.

The brush values (Brush Paints, Brush Radius, Strength, Target, Blend,
Channel) are `Paint_brush_config`, saved with the editor settings
(`Editor_settings_config::paint_brush`). The MCP tools
`get_paint_brush_settings` and `set_paint_brush_settings` read and write them
and the mode; the reply also reports the open stroke, the brush point, the
channel the last hovered primitive gives, the last stroke and the viewport
the switch set. `scripts/detail_blend_verify.py --only-tool` drives the tool
through the input MCP tools.

## Public API / Integration Points

- `Tools::register_tool()` -- register a tool
- `Tools::set_priority_tool()` -- set the active tool
- `Tools::render_viewport_tools()` -- render all tool overlays
- `Tool::tool_render()` -- per-tool viewport rendering
- `Tool::get_priority()` -- combined base + boost priority
- `Bone_visualization::get_joint_for_proxy()` -- proxy mesh -> joint node, used by selection and hover
- `compute_default_bone_tail()` (`rig/bone_tail.hpp`) -- the default of `Rig.tail`, which the line and solid bone styles and Add Bone Tip Nodes read

## Dependencies

- erhe::commands, erhe::imgui, erhe::scene
- editor: App_context, App_message_bus, Icon_set, Mesh_memory, Scene_view

## Future work

- [plans/detail_blend_weight.md](../plans/detail_blend_weight.md): brush painting of a per vertex weight channel.
- [plans/terrain.md](../plans/terrain.md): terrain and its sculpting and painting tool.
