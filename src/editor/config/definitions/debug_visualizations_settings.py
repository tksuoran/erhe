from erhe_codegen import *

# Per-Scene_view persisted state of the editor's Debug Visualizations window
# (tools/debug_visualizations.cpp): the enable toggles and per-view modes.
# The appearance of these visualizations (colors, line widths, label geometry)
# is editor-global and lives in Debug_visualizations_style instead. Defaults
# match the C++ member defaults. Not to be confused with
# Debug_visualizations_config, the per-viewport light/camera visualization
# modes in Viewport_config_data.
struct("Debug_visualizations_settings",
    version=13,
    short_desc="Debug Visualizations",
    long_desc="Settings for the Debug Visualizations window",
    developer=False,
    fields=[
        # Per scene view:
        field("lights",                      EnumRef("Visualization_mode"), added_in=1, default="Visualization_mode::off", short_desc="Lights"),
        field("cameras",                     EnumRef("Visualization_mode"), added_in=1, default="Visualization_mode::off", short_desc="Cameras"),
        field("layouts",                     EnumRef("Visualization_mode"), added_in=1, default="Visualization_mode::off", short_desc="Layouts"),
        field("skins",                       EnumRef("Visualization_mode"), added_in=1, default="Visualization_mode::off", short_desc="Skins"),
        field("node_axises",                 EnumRef("Visualization_mode"), added_in=1, default="Visualization_mode::off", short_desc="Node Axises"),
        # Transform animation paths (doc/editor/tools.md "Debug_visualizations"):
        # the active animation's translation of each target node sampled at
        # animation_path_interval, and the node axes at the playhead time.
        field("animation_paths",             EnumRef("Visualization_mode"), added_in=4, default="Visualization_mode::off", short_desc="Animation Paths", long_desc="Paths of the targeted animation's nodes: off, the selected nodes, or all target nodes"),
        field("animation_path_interval",     Float, added_in=4, default="0.1f", short_desc="Path Interval", long_desc="Seconds between the sampled points of an animation path"),
        # Navigation seed markers (doc/editor/navigation.md "Seeds").
        field("navigation_seeds",            Bool,  added_in=5, default="true", short_desc="Navigation Seeds", long_desc="A marker at the origin of every navigation seed node of the scene"),
        # Game characters (doc/editor/character_controller.md "Visualization").
        field("characters",                  Bool,  added_in=12, default="true", short_desc="Characters", long_desc="Each game character's capsule, facing and ground normal, colored by its ground state while playing"),
        # Navigation mesh polygons (doc/editor/navigation.md "Visualization").
        field("navigation_mesh",             EnumRef("Navigation_mesh_visualization"), added_in=6, default="Navigation_mesh_visualization::reachable", short_desc="Navigation Mesh", long_desc="Polygons of the scene's navigation mesh: off, the reachable ones, or all"),
        field("navigation_mesh_depth_bias",  Float, added_in=10, default="0.5f", short_desc="Navigation Mesh Depth Bias", long_desc="Meters the navigation mesh polygons are drawn nearer to the camera, so polygons slightly under a surface show while those behind bigger features stay hidden", ui_min="0.0", ui_max="5.0", hard_min="0.0"),
        # The span tops a build kept (doc/editor/navigation.md "Span tops").
        field("navigation_span_tops",        Bool,  added_in=11, default="false", short_desc="Navigation Span Tops", long_desc="The voxel span tops the navigation mesh build kept (Keep Span Tops setting), coloured by area: walkable blue, steep yellow, no area grey"),
        # Curve prims (doc/editor/curves.md "Drawing"): the curve, its control points and handles.
        field("curves",                      EnumRef("Visualization_mode"), added_in=7, default="Visualization_mode::selected", short_desc="Curves", long_desc="Curve prims with their control points and handles: off, the selected curves, or all curves (unselected ones thin and dim)"),
        # Kit piece connector indicators (doc/editor/level_tools.md "Connector indicators").
        field("connectors",                  EnumRef("Visualization_mode"), added_in=8, default="Visualization_mode::selected", short_desc="Connectors", long_desc="Connector frames of kit pieces: off, those of the selected pieces (and of the pieces below selected nodes), or all; a snapping drag shows its own"),
        # Kit layout node outlines (doc/editor/level_tools.md "Kit layout drawing").
        field("kit_layouts",                 EnumRef("Visualization_mode"), added_in=9, default="Visualization_mode::selected", short_desc="Kit Layouts", long_desc="Outlines of line, grid, ring and scatter kit layout nodes with a tick per element, and a scatter's spacing circles: off, the layouts at or above the selection, or all"),
        # Parameter handles of the selected kit piece (doc/editor/level_tools.md "Parameter handles").
        field("parameter_handles",           Bool,  added_in=13, default="true", short_desc="Parameter Handles", long_desc="Handles of the selected kit piece's dimension parameters: small and dim until the pointer is on one"),
        field("physics",                     EnumRef("Visualization_mode"), added_in=1, default="Visualization_mode::off", short_desc="Physics"),
        field("raytrace",                    EnumRef("Visualization_mode"), added_in=1, default="Visualization_mode::off", short_desc="Raytrace"),
        field("vertex_labels",               EnumRef("Visualization_mode"), added_in=1, default="Visualization_mode::off", short_desc="Show Vertices"),
        field("facet_labels",                EnumRef("Visualization_mode"), added_in=1, default="Visualization_mode::off", short_desc="Show Facets"),
        field("edge_labels",                 EnumRef("Visualization_mode"), added_in=1, default="Visualization_mode::off", short_desc="Show Edges"),
        field("corner_labels",               EnumRef("Visualization_mode"), added_in=1, default="Visualization_mode::off", short_desc="Show Corners"),
        field("world_axes",                        Bool,  added_in=1, default="false", short_desc="World Axes"),
        field("shadow_debug",                      Bool,  added_in=1, default="false", short_desc="Shadow Debug"),
        field("shadow_fit_debug",                  Bool,  added_in=1, default="false", short_desc="Shadow Fit",           long_desc="Master toggle for the shadow frustum fit visualizations"),
        field("shadow_fit_casters",                Bool,  added_in=1, default="false", short_desc="Fit Casters",          long_desc="Per-caster world AABBs, colored by whether the caster affects the selected light's shadow (intersects F_shadow) or is culled"),
        field("shadow_fit_caster_hull",            Bool,  added_in=1, default="false", short_desc="Fit Caster Hull",      long_desc="Convex hull around the caster bounds, before clipping to the shadow caster volume"),
        field("shadow_fit_view_frustum",           Bool,  added_in=1, default="false", short_desc="Fit View Frustum",     long_desc="Main camera view frustum, truncated to the shadow range - the region shadow receivers are filtered against"),
        field("shadow_fit_receivers",              Bool,  added_in=1, default="false", short_desc="Fit Receivers",        long_desc="Receiver world AABBs, colored by whether they pass the view frustum filter (and so contribute to the receiver-aware caster cull) or fail it"),
        field("shadow_fit_receiver_hull",           Bool, added_in=1, default="false", short_desc="Fit Receiver Hull Clipped",   long_desc="Convex hull of the receivers that intersect the view frustum, clipped to the view frustum - the body extruded toward the light into the caster cull volume (receiver analogue of the caster hull)"),
        field("shadow_fit_receiver_hull_unclipped", Bool, added_in=1, default="false", short_desc="Fit Receiver Hull Unclipped", long_desc="Convex hull of the receivers that intersect the view frustum, before the clip to the view frustum"),
        field("shadow_fit_volume_planes",          Bool,  added_in=1, default="false", short_desc="Fit Volume Planes",    long_desc="Shadow caster volume (F_shadow) planes the caster AABBs are tested against, drawn as bounded frustum faces"),
        field("shadow_fit_far_plane_hull",         Bool,  added_in=1, default="false", short_desc="Fit Far Plane Hull",   long_desc="Receiver silhouette (the 2D hull of the clipped receiver hull projected along the light onto the flat far cap) drawn as a closed loop in world space - the polygon the receiver caster-cull volume side planes are swept from; drawn directly, independent of the volume-planes reconstruction"),
        field("shadow_fit_points",                 Bool,  added_in=1, default="false", short_desc="Fit Points",           long_desc="Point set the light space box was fitted to (clipped caster hull or view frustum corners)"),
        field("shadow_fit_light_plane_hull",       Bool,  added_in=1, default="false", short_desc="Fit Light Plane Hull", long_desc="2D hull on the light plane with the rotating calipers OBB and its supporting edge"),
        field("shadow_fit_box_fit",                Bool,  added_in=1, default="false", short_desc="Fit Box: Points",      long_desc="Light space box after fitting to the point set"),
        field("shadow_fit_box_frustum",            Bool,  added_in=1, default="false", short_desc="Fit Box: Frustum",     long_desc="Light space box after the view frustum / near constraints"),
        field("shadow_fit_box_cap",                Bool,  added_in=1, default="false", short_desc="Fit Box: Range Cap",   long_desc="Light space box after the shadow range cap"),
        field("shadow_fit_box_final",              Bool,  added_in=1, default="false", short_desc="Fit Box: Final",       long_desc="Final light space box after quantize and texel snap; matches the light projection"),

        field("selection",                         Bool,  added_in=1, default="true",   short_desc="Selection"),
        field("selection_bounding_points",         Bool,  added_in=1, default="false",  short_desc="Bounding Points"),
        field("selection_box",                     Bool,  added_in=1, default="false",  short_desc="Selection Box"),
        field("selection_sphere",                  Bool,  added_in=1, default="false",  short_desc="Selection Sphere"),
        field("selection_parts",                   Bool,  added_in=1, default="false",  short_desc="Selection Parts"),
        field("selection_convex_hull",             Bool,  added_in=1, default="false",  short_desc="Selection Convex Hull"),
        field("selection_convex_hull_projected",   Bool,  added_in=1, default="false",  short_desc="Selection Projected Hull"),
        field("debug_convex_hull",                 Bool,  added_in=1, default="false",  short_desc="Debug Convex Hull"),
        field("convex_hull_edge",                  Int,   added_in=1, default="0",      short_desc="Convex Hull Edge"),
        field("gap",                               Float, added_in=1, default="0.003f", short_desc="Gap"),
        field("tool_hide",                         Bool,  added_in=1, default="false",  short_desc="Tool Hide"),
        field("frustum_box",                       Bool,  added_in=1, default="false",  short_desc="Frustum Box"),
        field("frustum_planes",                    Bool,  added_in=1, default="false",  short_desc="Frustum Planes"),
        field("camera_cull_test",                  Bool,  added_in=1, default="false",  short_desc="Camera Cull Test"),

        field("mesh_primitive_boxes",              Bool,  added_in=1, default="false", short_desc="Primitive Boxes", long_desc="Per-primitive bounding boxes of every mesh, drawn under the mesh node's world transform. For a skinned mesh the box is posed from the primitive's per-joint rest bounds (skinning ignores the node transform), falling back to the rest-pose box when no joint bounds exist"),
        field("bone_boxes",                        Bool,  added_in=1, default="false", short_desc="Bone Boxes",      long_desc="Per-joint rest-pose bounding boxes of every skinned mesh, posed by the joints' current world transforms (the boxes GPU skinning is bounded by)"),

        # Joint constraint visualization (doc/editor/tools.md "Debug_visualizations"
        # D4): which constraints are drawn, and which kinds.
        field("joint_constraints",                 EnumRef("Joint_constraint_filter"), added_in=2, default="Joint_constraint_filter::off", short_desc="Joint Constraints", long_desc="Which joint constraints are drawn: all, those moving the hovered mesh, or those of the hovered bone"),
        field("joint_constraints_physics",         Bool,  added_in=2, default="true",   short_desc="Physics Joints", long_desc="Draw physics joints (Joint prims): frames, ranges and current values"),
        field("joint_constraints_ik",              Bool,  added_in=2, default="true",   short_desc="IK Limits",      long_desc="Draw IK bone limits: twist range and swing region"),
        field("joint_constraints_contract",        Bool,  added_in=3, default="true",   short_desc="Contract Level", long_desc="Draw physics joint limits as the erhe::physics joint contract states them (the authored limits in the D6 convention), the same on every physics backend"),
        field("joint_constraints_backend",         Bool,  added_in=3, default="false",  short_desc="Backend Level",  long_desc="Draw physics joint limits as the built physics backend simulates them, in the backend color; magenta where that differs from the contract"),

        field("max_labels",                        Int,   added_in=1, default="400",    short_desc="Max Labels"),
        field("vertex_positions",                  Bool,  added_in=1, default="false",  short_desc="Vertex Positions"),

        # Removed in version 10: bone_solid and bone_width_scale moved to
        # Debug_visualizations_style. They drive Bone_visualization, which is
        # editor-global (one set of proxies shared by every scene view), so a
        # per-view copy meant the last view to render won.
    ],
)
