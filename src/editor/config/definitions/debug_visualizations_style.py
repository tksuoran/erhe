from erhe_codegen import *

# Editor-global styling for the Debug Visualizations (colors, line widths and
# label geometry). Split out of Debug_visualizations_settings, which stays
# per-Scene_view: the per-view struct keeps the enable toggles / modes, while
# the appearance of those visualizations is shared by all views and edited in
# one place. Stored in Editor_settings_config (debug_visualizations_style) and
# read live by tools/debug_visualizations.cpp. Negative line widths are in
# pixels and do not scale by distance.
struct("Debug_visualizations_style",
    version=20,
    short_desc="Debug Visualizations Style",
    long_desc="Editor-global colors and line widths for the debug visualizations",
    developer=False,
    fields=[
        # Wide-line edge treatment of the debug renderer (doc/erhe/renderer.md
        # "Line widths"). Applied to Debug_renderer::set_anti_aliasing at
        # startup and at the style_imgui edit site
        # (Debug_visualizations::apply_debug_renderer_style).
        field("anti_aliased_lines",                Bool,  added_in=5, default="true", short_desc="Anti-aliased Lines", long_desc="Analytic anti-aliasing of the debug renderer's wide lines (one-pixel fringe, sub-pixel fade). Off draws a binary edge."),

        # Shadow frustum fit visualization colors and line widths.
        field("shadow_fit_casters_color",          Vec4,  added_in=1, default="0.2f, 1.0f, 0.3f, 0.6f", short_desc="Fit Casters Color",        long_desc="Caster that affects the selected light's shadow (its bounds intersect F_shadow)"),
        field("shadow_fit_casters_culled_color",   Vec4,  added_in=1, default="1.0f, 0.2f, 0.2f, 0.4f", short_desc="Fit Casters Culled Color", long_desc="Caster culled from the fit (its bounds do not intersect F_shadow), so it cannot affect the selected light's shadow"),
        field("shadow_fit_casters_width",          Float, added_in=1, default="1.0f",                   short_desc="Fit Casters Width"),
        field("shadow_fit_caster_hull_color",      Vec4,  added_in=1, default="1.0f, 1.0f, 1.0f, 0.8f", short_desc="Fit Caster Hull Color"),
        field("shadow_fit_caster_hull_width",      Float, added_in=1, default="1.0f",                   short_desc="Fit Caster Hull Width"),
        field("shadow_fit_view_frustum_color",     Vec4,  added_in=1, default="1.0f, 1.0f, 1.0f, 0.7f", short_desc="Fit View Frustum Color"),
        field("shadow_fit_view_frustum_width",     Float, added_in=1, default="2.0f",                   short_desc="Fit View Frustum Width"),
        field("shadow_fit_receivers_color",        Vec4,  added_in=1, default="0.4f, 0.8f, 1.0f, 1.0f", short_desc="Fit Receivers Color",        long_desc="Receiver that passes the view frustum filter"),
        field("shadow_fit_receivers_culled_color", Vec4,  added_in=1, default="1.0f, 0.2f, 0.2f, 0.4f", short_desc="Fit Receivers Culled Color", long_desc="Receiver that fails the view frustum filter"),
        field("shadow_fit_receivers_width",        Float, added_in=1, default="2.0f",                   short_desc="Fit Receivers Width"),
        field("shadow_fit_receiver_hull_color",    Vec4,  added_in=1, default="0.2f, 1.0f, 0.6f, 0.8f", short_desc="Fit Receiver Hull Clipped Color"),
        field("shadow_fit_receiver_hull_width",    Float, added_in=1, default="1.0f",                   short_desc="Fit Receiver Hull Clipped Width"),
        field("shadow_fit_receiver_hull_unclipped_color", Vec4,  added_in=1, default="1.0f, 0.6f, 0.2f, 0.8f", short_desc="Fit Receiver Hull Unclipped Color"),
        field("shadow_fit_receiver_hull_unclipped_width", Float, added_in=1, default="1.0f",                   short_desc="Fit Receiver Hull Unclipped Width"),
        field("shadow_fit_volume_planes_color",    Vec4,  added_in=1, default="1.0f, 0.6f, 0.0f, 0.5f", short_desc="Fit Volume Planes Color"),
        field("shadow_fit_volume_planes_width",    Float, added_in=1, default="8.0f",                   short_desc="Fit Volume Planes Width"),
        field("shadow_fit_far_plane_hull_color",   Vec4,  added_in=1, default="1.0f, 0.0f, 0.4f, 1.0f", short_desc="Fit Far Plane Hull Color"),
        field("shadow_fit_far_plane_hull_width",   Float, added_in=1, default="3.0f",                   short_desc="Fit Far Plane Hull Width"),
        field("shadow_fit_points_color",           Vec4,  added_in=1, default="0.2f, 1.0f, 1.0f, 1.0f", short_desc="Fit Points Color"),
        field("shadow_fit_points_width",           Float, added_in=1, default="1.0f",                   short_desc="Fit Points Width"),
        field("shadow_fit_light_plane_hull_color", Vec4,  added_in=1, default="1.0f, 0.0f, 1.0f, 0.7f", short_desc="Fit Light Plane Hull Color"),
        field("shadow_fit_light_plane_hull_width", Float, added_in=1, default="2.0f",                   short_desc="Fit Light Plane Hull Width"),
        field("shadow_fit_obb_color",              Vec4,  added_in=1, default="1.0f, 0.3f, 0.6f, 1.0f", short_desc="Fit OBB Color"),
        field("shadow_fit_obb_width",              Float, added_in=1, default="1.0f",                   short_desc="Fit OBB Width"),
        field("shadow_fit_obb_edge_color",         Vec4,  added_in=1, default="0.4f, 1.0f, 0.1f, 1.0f", short_desc="Fit OBB Edge Color"),
        field("shadow_fit_obb_edge_width",         Float, added_in=1, default="3.0f",                   short_desc="Fit OBB Edge Width"),
        field("shadow_fit_box_fit_color",          Vec4,  added_in=1, default="1.0f, 0.2f, 0.2f, 1.0f", short_desc="Fit Box: Points Color"),
        field("shadow_fit_box_frustum_color",      Vec4,  added_in=1, default="1.0f, 1.0f, 0.2f, 1.0f", short_desc="Fit Box: Frustum Color"),
        field("shadow_fit_box_cap_color",          Vec4,  added_in=1, default="0.3f, 0.5f, 1.0f, 1.0f", short_desc="Fit Box: Range Cap Color"),
        field("shadow_fit_box_final_color",        Vec4,  added_in=1, default="0.2f, 1.0f, 0.2f, 1.0f", short_desc="Fit Box: Final Color"),
        field("shadow_fit_box_width",              Float, added_in=1, default="2.0f",                   short_desc="Fit Box Width"),

        field("selection_major_color",             Vec4,  added_in=1, default="2.0f, 1.6f, 0.1f, 1.0f", short_desc="Selection Major Color"),
        field("selection_minor_color",             Vec4,  added_in=1, default="2.0f, 1.6f, 0.1f, 0.5f", short_desc="Selection Minor Color"),
        field("group_selection_major_color",       Vec4,  added_in=1, default="2.0f, 1.2f, 0.1f, 1.0f", short_desc="Group Major Color"),
        field("group_selection_minor_color",       Vec4,  added_in=1, default="2.0f, 1.2f, 0.1f, 0.5f", short_desc="Group Minor Color"),
        field("selection_major_width",             Float, added_in=1, default="4.0f",   short_desc="Selection Major Width"),
        field("selection_minor_width",             Float, added_in=1, default="2.0f",   short_desc="Selection Minor Width"),
        field("sphere_step_count",                 Int,   added_in=1, default="80",     short_desc="Sphere Step Count"),

        field("light_line_width",                  Float, added_in=1, default="8.0f",   short_desc="Light Line Width", long_desc="Directional light shadow frustum box and planes"),
        # Every visualized light: a camera-facing ring of rays in the light color.
        field("light_ray_count",                   Int,   added_in=6, default="12",     short_desc="Light Ray Count"),
        field("light_ray_inner_radius",            Float, added_in=6, default="8.0f",   short_desc="Light Ray Inner Radius", long_desc="Pixels from the light position to the start of each ray"),
        field("light_ray_length",                  Float, added_in=6, default="8.0f",   short_desc="Light Ray Length",       long_desc="Ray length in pixels"),
        field("light_ray_width",                   Float, added_in=6, default="2.0f",   short_desc="Light Ray Width",        long_desc="Ray line width in pixels"),
        field("spot_light_ring",                   Bool,  added_in=7, default="true",   short_desc="Spot Light Ring",        long_desc="Draw the rays of the ring that are seen inside the spot light's cone"),
        field("spot_light_cone",                   Bool,  added_in=7, default="false",  short_desc="Spot Light Cone",        long_desc="Draw the edges of the spot light's outer cone out to its range"),
        field("spot_light_cylinder",               Bool,  added_in=9, default="true",   short_desc="Spot Light Cylinder",    long_desc="Draw a cylinder behind the spot light's cone tip, as wide as the ring, half as long"),
        field("point_light_range_sphere",          Bool,  added_in=8, default="true",   short_desc="Point Light Range Sphere", long_desc="Draw a sphere of the point light's range"),
        field("camera_line_width",                 Float, added_in=1, default="8.0f",   short_desc="Camera Line Width"),
        field("camera_line_color",                 Vec4,  added_in=1, default="1.0f, 1.0f, 1.0f, 1.0f", short_desc="Camera Line Color"),
        field("layout_line_width",                 Float, added_in=1, default="2.0f",   short_desc="Layout Line Width"),
        field("layout_line_color",                 Vec4,  added_in=1, default="0.2f, 0.8f, 1.0f, 1.0f", short_desc="Layout Line Color"),

        # Curve prims (doc/editor/curves.md "Drawing"): the curve line, its point and handle markers and handle lines.
        field("curve_selected_color",              Vec4,  added_in=10, default="0.25f, 1.0f, 1.0f, 1.0f", short_desc="Curve Selected Color",     long_desc="Line of a selected or hovered curve"),
        field("curve_selected_width",              Float, added_in=10, default="-4.0f",                   short_desc="Curve Selected Width",     long_desc="Line width of a selected or hovered curve; negative is pixels"),
        field("curve_unselected_color",            Vec4,  added_in=10, default="0.3f, 0.75f, 0.9f, 0.8f", short_desc="Curve Unselected Color",   long_desc="Line of an unselected curve (Curves mode All)"),
        field("curve_unselected_width",            Float, added_in=10, default="-2.0f",                   short_desc="Curve Unselected Width",   long_desc="Line width of an unselected curve; negative is pixels"),
        field("curve_handle_line_color",           Vec4,  added_in=10, default="1.0f, 0.35f, 0.8f, 1.0f", short_desc="Curve Handle Line Color",  long_desc="Line from a control point to each of its handle ends"),
        field("curve_handle_line_width",           Float, added_in=10, default="-2.0f",                   short_desc="Curve Handle Line Width",  long_desc="Line width of the handle lines; negative is pixels"),
        field("curve_point_marker_color",          Vec4,  added_in=10, default="1.0f, 1.0f, 0.3f, 1.0f",  short_desc="Curve Point Marker Color", long_desc="Axis cross at a smooth or free control point"),
        field("curve_corner_marker_color",         Vec4,  added_in=10, default="1.0f, 0.5f, 0.2f, 1.0f",  short_desc="Curve Corner Marker Color", long_desc="Axis cross at a corner control point"),
        field("curve_handle_marker_color",         Vec4,  added_in=10, default="1.0f, 0.35f, 0.8f, 1.0f", short_desc="Curve Handle Marker Color", long_desc="Axis cross at a handle end"),
        field("curve_marker_size",                 Float, added_in=10, default="0.012f",                  short_desc="Curve Marker Size",        long_desc="Half size of the axis crosses per metre of distance to the camera"),
        field("curve_marker_width",                Float, added_in=10, default="-2.0f",                   short_desc="Curve Marker Width",       long_desc="Line width of the axis crosses; negative is pixels"),
        field("curve_hidden_strength",             Float, added_in=15, default="0.5f",                    short_desc="Curve Hidden Strength",    long_desc="Strength of the curve lines where geometry hides them; 1 is undimmed, 0 hides them"),
        # Point handles of the curve and lattice tools (doc/editor/point_set_editing.md): camera-facing circles.
        field("point_handle_color",                Vec4,  added_in=10, default="1.0f, 0.6f, 0.1f, 1.0f",  short_desc="Point Handle Color",       long_desc="Circle of a point that can be grabbed"),
        field("point_handle_size",                 Float, added_in=10, default="0.006f",                  short_desc="Point Handle Size",        long_desc="Radius of a point handle circle per metre of distance to the camera"),
        field("point_hover_color",                 Vec4,  added_in=10, default="1.0f, 1.0f, 1.0f, 1.0f",  short_desc="Point Hover Color",        long_desc="Circle of the point under the pointer"),
        field("point_hover_size",                  Float, added_in=10, default="0.008f",                  short_desc="Point Hover Size",         long_desc="Radius of the hovered point circle per metre of distance to the camera"),
        field("point_selected_color",              Vec4,  added_in=10, default="1.0f, 1.0f, 0.0f, 1.0f",  short_desc="Point Selected Color",     long_desc="Circle of a selected point"),
        field("point_selected_size",               Float, added_in=10, default="0.009f",                  short_desc="Point Selected Size",      long_desc="Radius of a selected point circle per metre of distance to the camera"),
        field("point_hidden_strength",             Float, added_in=14, default="0.5f",                    short_desc="Point Hidden Strength",    long_desc="Strength of a point circle where geometry hides it; 1 is undimmed, 0 hides it"),
        field("point_circle_width",                Float, added_in=15, default="-2.0f",                   short_desc="Point Circle Width",       long_desc="Line width of the point circles; negative is pixels"),

        # Connector indicators of kit pieces (doc/editor/level_tools.md "Connector indicators").
        field("connector_color",                   Vec4,  added_in=11, default="0.4f, 0.9f, 0.4f, 1.0f",  short_desc="Connector Color",          long_desc="Connector of a shown kit piece"),
        field("connector_chosen_color",            Vec4,  added_in=11, default="1.0f, 0.85f, 0.2f, 1.0f", short_desc="Connector Chosen Color",   long_desc="Connector chosen in the Level Kit window's Connect rows"),
        field("connector_moved_color",             Vec4,  added_in=11, default="0.3f, 0.7f, 1.0f, 1.0f",  short_desc="Connector Moved Color",    long_desc="Connector of the dragged pieces during a snapping drag"),
        field("connector_target_color",            Vec4,  added_in=11, default="0.8f, 0.8f, 0.8f, 1.0f",  short_desc="Connector Target Color",   long_desc="Connector within reach of a dragged connector during a snapping drag"),
        field("connector_snapped_color",           Vec4,  added_in=11, default="1.0f, 0.2f, 0.9f, 1.0f",  short_desc="Connector Snapped Color",  long_desc="The connector pair the drag snapped by"),
        field("connector_wall_color",              Vec4,  added_in=13, default="1.0f, 0.55f, 0.15f, 1.0f", short_desc="Connector Wall Color",       long_desc="Connector of a shown kit piece accepting the wall type (doc/plans/level_kit_connections.md C1.8)"),
        field("connector_wall_floor_color",        Vec4,  added_in=13, default="0.2f, 0.75f, 1.0f, 1.0f",  short_desc="Connector Wall-floor Color", long_desc="Connector of a shown kit piece or floor accepting the wall-floor type"),
        field("connector_rail_color",              Vec4,  added_in=16, default="0.95f, 0.35f, 0.35f, 1.0f", short_desc="Connector Rail Color",     long_desc="Connector of a shown kit piece or floor accepting the rail type: a rider's base, a wall's top, a floor's rail (doc/plans/level_kit_connections.md C10)"),
        field("connector_size",                    Float, added_in=11, default="0.04f",                   short_desc="Connector Size",           long_desc="Outward arrow length per metre of distance to the camera; the up tick is half of it"),
        field("connector_width",                   Float, added_in=11, default="-2.0f",                   short_desc="Connector Width",          long_desc="Line width of the connector indicators; negative is pixels"),

        # Kit layout node outlines (doc/editor/level_tools.md "Kit layout drawing").
        field("kit_layout_color",                  Vec4,  added_in=12, default="1.0f, 0.6f, 0.15f, 1.0f", short_desc="Kit Layout Color",         long_desc="Outline and element ticks of a kit layout node"),
        field("kit_layout_width",                  Float, added_in=12, default="-2.0f",                   short_desc="Kit Layout Width",         long_desc="Line width of the outline and ticks; negative is pixels"),
        field("kit_layout_tick_size",              Float, added_in=12, default="0.015f",                  short_desc="Kit Layout Tick Size",     long_desc="Half length of an element tick per metre of distance to the camera"),
        field("kit_layout_footprint_color",        Vec4,  added_in=12, default="0.9f, 0.9f, 0.3f, 0.8f",  short_desc="Scatter Footprint Color",  long_desc="Footprint circle of a scatter point"),
        field("kit_layout_spacing_color",          Vec4,  added_in=12, default="0.4f, 0.8f, 1.0f, 0.6f",  short_desc="Scatter Spacing Color",    long_desc="Circle at the footprint radius plus half the minimum spacing; two points at the minimum gap touch"),
        field("kit_layout_circle_width",           Float, added_in=12, default="-1.5f",                   short_desc="Scatter Circle Width",     long_desc="Line width of the scatter circles; negative is pixels"),

        # Parameter handles of the selected kit piece (doc/editor/level_tools.md "Parameter handles"): idle, and hovered or dragged.
        field("parameter_handle_idle_color",       Vec4,  added_in=19, default="0.55f, 0.35f, 1.0f, 0.8f", short_desc="Parameter Handle Idle Color", long_desc="A parameter handle the pointer is not on"),
        field("parameter_handle_idle_size",        Float, added_in=19, default="0.009f",                  short_desc="Parameter Handle Idle Size",  long_desc="Half side of an idle face handle, and half length of an idle line handle's bar, per metre of distance to the camera"),
        field("parameter_handle_idle_width",       Float, added_in=19, default="-1.0f",                   short_desc="Parameter Handle Idle Width", long_desc="Line width of an idle handle; negative is pixels"),
        field("parameter_handle_hover_color",      Vec4,  added_in=19, default="1.0f, 1.0f, 1.0f, 1.0f",  short_desc="Parameter Handle Hover Color", long_desc="The hovered or dragged parameter handle"),
        field("parameter_handle_hover_size",       Float, added_in=19, default="0.02f",                   short_desc="Parameter Handle Hover Size", long_desc="Half side of the hovered or dragged face handle, and half length of a line handle's bar, per metre of distance to the camera; also the pick area of an idle handle"),
        field("parameter_handle_hover_width",      Float, added_in=19, default="-2.5f",                   short_desc="Parameter Handle Hover Width", long_desc="Line width of the hovered or dragged handle; negative is pixels"),
        field("parameter_handle_fill_strength",    Float, added_in=19, default="0.25f",                   short_desc="Parameter Handle Fill Strength", long_desc="Strength of the hovered or dragged face handle's fill; 0 draws no fill"),

        # The Foliage Paint tool's brush (doc/editor/level_tools.md "Foliage paint").
        field("foliage_paint_color",               Vec4,  added_in=17, default="0.35f, 0.95f, 0.35f, 1.0f", short_desc="Foliage Paint Color",  long_desc="The foliage brush circle and normal, and during a paint stroke"),
        field("foliage_remove_color",              Vec4,  added_in=17, default="1.0f, 0.35f, 0.25f, 1.0f",  short_desc="Foliage Remove Color", long_desc="The foliage brush circle and normal during a remove stroke"),

        # The Terrain tool's brush (doc/editor/terrain.md "Terrain tool").
        field("terrain_brush_color",               Vec4,  added_in=18, default="1.0f, 0.85f, 0.2f, 1.0f",   short_desc="Terrain Brush Color",  long_desc="The terrain brush's circles while no stroke is open"),
        field("terrain_stroke_color",              Vec4,  added_in=18, default="1.0f, 0.45f, 0.1f, 1.0f",   short_desc="Terrain Stroke Color", long_desc="The terrain brush's circles during a stroke"),

        field("skin_bone_color_a",                 Vec4,  added_in=1, default="0.0f, 1.0f, 1.0f, 1.0f", short_desc="Skin Bone Color A", long_desc="Color for joints at even hierarchy depth; alternates with Skin Bone Color B"),
        field("skin_bone_color_b",                 Vec4,  added_in=1, default="1.0f, 0.0f, 1.0f, 1.0f", short_desc="Skin Bone Color B", long_desc="Color for joints at odd hierarchy depth; alternates with Skin Bone Color A"),
        field("skin_bone_width",                   Float, added_in=1, default="2.0f",   short_desc="Skin Bone Width"),
        field("bone_selected_color",               Vec4,  added_in=1, default="1.0f, 0.95f, 0.5f, 1.0f", short_desc="Bone Selected Color", long_desc="Color for a selected bone, in both the line and the solid style"),
        field("bone_hover_color",                  Vec4,  added_in=1, default="1.0f, 1.0f, 0.4f, 1.0f", short_desc="Bone Hover Color",    long_desc="Color for the bone under the pointer in bone selection mode"),
        # Moved here from Debug_visualizations_settings in version 3: these drive
        # Bone_visualization, which is editor-global (one set of proxies for all
        # scene views), so a per-view copy had the last view to render win.
        field("bone_solid",                        Bool,  added_in=1, default="false", short_desc="Solid Bones", long_desc="Draw skeleton bones as N.V shaded solid octahedra (the pickable bone proxies) instead of lines"),
        field("bone_aspect_ratio",                 Float, added_in=1, default="0.1f",  short_desc="Bone Aspect Ratio",  long_desc="Bone half-width as a fraction of bone length, so a short bone is drawn as thin as it is short; also the click target size in bone selection mode"),
        field("skin_bone_xray",                    Bool,  added_in=1, default="true",   short_desc="Skin Bone X-Ray", long_desc="Draw bones occluded by geometry at full strength instead of the dim hidden-line look; bone visibility is then the bone colors' alpha"),

        # Chain visualization of a running IK drag (Transform_tool::tool_render,
        # doc/plans/rigging/ik_drag_options.md section 2). Drawn only while an
        # IK drag gesture is active.
        field("ik_chain_color",                    Vec4,  added_in=2, default="0.2f, 0.9f, 1.0f, 1.0f", short_desc="IK Chain Color",  long_desc="Color of the IK chain polyline and of the effector marker during an IK drag"),
        field("ik_chain_width",                    Float, added_in=2, default="4.0f",                   short_desc="IK Chain Width",  long_desc="Line width of the IK chain polyline and of the pole line during an IK drag"),
        field("ik_root_color",                     Vec4,  added_in=2, default="1.0f, 0.4f, 0.1f, 1.0f", short_desc="IK Root Color",   long_desc="Color of the marker at the IK chain's fixed root during an IK drag"),
        field("ik_pole_color",                     Vec4,  added_in=2, default="1.0f, 0.2f, 0.8f, 1.0f", short_desc="IK Pole Color",   long_desc="Color of the line to the governing pole target and of the pole marker during an IK drag"),
        field("ik_marker_width",                   Float, added_in=2, default="2.0f",                   short_desc="IK Marker Width", long_desc="Line width of the IK root, effector and pole markers during an IK drag"),

        # Joint constraint visualization (Debug_visualizations, the Joint
        # Constraints filter; doc/editor/tools.md "Debug_visualizations"):
        # physics joint frames, ranges and current values, and IK bone limits.
        field("joint_size",                        Float, added_in=3, default="0.0f",                    short_desc="Joint Size",               long_desc="World-space size of the joint constraint visuals (frame axes, arc radii); 0 derives it per joint from the body size (physics joints) or the bone length (IK limits)"),
        field("joint_line_width",                  Float, added_in=3, default="-2.0f",                   short_desc="Joint Line Width",         long_desc="Line width of limited ranges, current values and frame axes; negative is pixels"),
        field("joint_thin_line_width",             Float, added_in=3, default="-1.0f",                   short_desc="Joint Thin Line Width",    long_desc="Line width of free axes and body links; negative is pixels"),
        field("joint_limit_color",                 Vec4,  added_in=3, default="1.0f, 0.6f, 0.1f, 1.0f",  short_desc="Joint Limit Color",        long_desc="Limited translation segments, rotation arcs and swing boundaries of a physics joint"),
        field("joint_free_color",                  Vec4,  added_in=3, default="0.6f, 0.6f, 0.6f, 0.6f",  short_desc="Joint Free Color",         long_desc="Free axes of a physics joint"),
        field("joint_value_color",                 Vec4,  added_in=3, default="1.0f, 1.0f, 1.0f, 1.0f",  short_desc="Joint Value Color",        long_desc="Current joint coordinate markers inside their range"),
        field("joint_violation_color",             Vec4,  added_in=3, default="1.0f, 0.1f, 0.1f, 1.0f",  short_desc="Joint Violation Color",    long_desc="Current joint coordinate markers outside their range"),
        field("joint_pending_color",               Vec4,  added_in=3, default="0.5f, 0.5f, 0.5f, 0.5f",  short_desc="Joint Pending Color",      long_desc="Every line of a physics joint that has no live constraint (inactive, no physics world, body not built yet)"),
        field("joint_approximated_color",          Vec4,  added_in=3, default="1.0f, 0.2f, 1.0f, 1.0f",  short_desc="Joint Approximated Color", long_desc="Limits of a physics joint the physics backend enforces differently from how they were authored"),
        field("joint_backend_color",               Vec4,  added_in=4, default="0.35f, 0.55f, 1.0f, 1.0f", short_desc="Joint Backend Color", long_desc="Limits of a physics joint at the backend level, where the backend simulates the contract exactly"),
        field("joint_body_link_color",             Vec4,  added_in=3, default="0.4f, 0.8f, 1.0f, 0.8f",  short_desc="Joint Body Link Color",    long_desc="Line from each joint frame to the origin of the body it is attached to"),
        field("ik_limit_swing_color",              Vec4,  added_in=3, default="0.2f, 0.9f, 0.6f, 1.0f",  short_desc="IK Limit Swing Color",     long_desc="Swing region boundary of an IK-limited bone"),
        field("ik_limit_twist_color",              Vec4,  added_in=3, default="1.0f, 0.9f, 0.2f, 1.0f",  short_desc="IK Limit Twist Color",     long_desc="Twist range arc of an IK-limited bone"),

        field("mesh_primitive_box_color",          Vec4,  added_in=1, default="0.0f, 0.8f, 1.0f, 1.0f", short_desc="Primitive Box Color"),
        field("mesh_primitive_box_width",          Float, added_in=1, default="1.0f",  short_desc="Primitive Box Width"),
        field("bone_box_color",                    Vec4,  added_in=1, default="1.0f, 0.6f, 0.1f, 1.0f", short_desc="Bone Box Color"),
        field("bone_box_width",                    Float, added_in=1, default="1.0f",  short_desc="Bone Box Width"),

        field("hover_normal_length",               Float, added_in=1, default="0.5f",   short_desc="Hover Normal Length", long_desc="World-space length of the surface normal the Hover tool draws at the hovered point. The normal is normalized first, so this is the drawn length regardless of the hit geometry's scale"),
        field("hover_normal_width",                Float, added_in=20, default="-2.0f",                  short_desc="Hover Normal Width", long_desc="Line width of that normal; negative is pixels"),
        field("hover_normal_mesh_color",           Vec4,  added_in=20, default="1.0f, 0.0f, 0.0f, 1.0f",  short_desc="Hover Normal Mesh Color", long_desc="That normal on a mesh"),
        field("hover_normal_grid_color",           Vec4,  added_in=20, default="0.0f, 1.0f, 0.0f, 1.0f",  short_desc="Hover Normal Grid Color", long_desc="That normal on a grid"),

        field("vertex_label_text_color",           Vec4,  added_in=1, default="0.3f, 1.0f, 0.3f, 1.0f", short_desc="Vertex Label Text Color"),
        field("vertex_label_line_color",           Vec4,  added_in=1, default="0.0f, 0.8f, 0.0f, 1.0f", short_desc="Vertex Label Line Color"),
        field("vertex_label_line_width",           Float, added_in=1, default="1.0f",   short_desc="Vertex Label Line Width"),
        field("vertex_label_line_length",          Float, added_in=1, default="0.1f",  short_desc="Vertex Label Line Length"),
        field("edge_label_text_color",             Vec4,  added_in=1, default="1.0f, 0.3f, 0.3f, 1.0f", short_desc="Edge Label Text Color"),
        field("edge_label_text_offset",            Float, added_in=1, default="0.1f",   short_desc="Edge Label Text Offset"),
        field("edge_label_line_color",             Vec4,  added_in=1, default="0.8f, 0.0f, 0.0f, 1.0f", short_desc="Edge Label Line Color"),
        field("edge_label_line_width",             Float, added_in=1, default="1.0f",   short_desc="Edge Label Line Width"),
        field("edge_label_line_length",            Float, added_in=1, default="0.5f",   short_desc="Edge Label Line Length"),
        field("facet_label_text_color",            Vec4,  added_in=1, default="1.0f, 1.0f, 5.0f, 1.0f", short_desc="Facet Label Text Color"),
        field("facet_label_line_color",            Vec4,  added_in=1, default="1.0f, 0.5f, 0.0f, 1.0f", short_desc="Facet Label Line Color"),
        field("facet_label_line_width",            Float, added_in=1, default="1.0f",   short_desc="Facet Label Line Width"),
        field("facet_label_line_length",           Float, added_in=1, default="0.1f",   short_desc="Facet Label Line Length"),
        field("corner_label_text_color",           Vec4,  added_in=1, default="0.5f, 1.0f, 1.0f, 1.0f", short_desc="Corner Label Text Color"),
        field("corner_label_line_color",           Vec4,  added_in=1, default="0.0f, 0.5f, 0.5f, 1.0f", short_desc="Corner Label Line Color"),
        field("corner_label_line_width",           Float, added_in=1, default="1.0f",   short_desc="Corner Label Line Width"),
        field("corner_label_line_length",          Float, added_in=1, default="0.05f",  short_desc="Corner Label Line Length"),
    ],
)
