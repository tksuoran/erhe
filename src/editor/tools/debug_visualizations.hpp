#pragma once

#include "renderable.hpp"
#include "game/character_debug_shape.hpp"
#include "level/kit_connector.hpp"
#include "level/kit_layout_indicators.hpp"
#include "tools/joint_constraint_visualization.hpp"
#include "windows/property_editor.hpp"

#include "config/generated/debug_visualizations_settings.hpp"
#include "config/generated/debug_visualizations_style.hpp"

#include "erhe_imgui/imgui_window.hpp"
#include "erhe_renderer/generated/visualization_mode.hpp"
#include "app_message.hpp"
#include "erhe_message_bus/message_bus.hpp"
#include "erhe_math/math_util.hpp"

#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace erhe::graphics { class Command_buffer; }
namespace erhe::imgui    { class Imgui_windows; }
namespace erhe::renderer { class Debug_renderer; }
namespace erhe::scene {
    class Camera;
    class Curve;
    class Layout_data;
    class Light;
    class Mesh;
    class Xformable; using Node = Xformable;
    class Skin;
}
namespace erhe::scene_renderer {
    class Program_interface;
}

namespace editor {

class App_context;
class App_message_bus;
class App_rendering;
class Programs;
class Scene_root;
class Scene_view;

// Visualization_mode is the codegen enum from
// erhe_renderer/generated/visualization_mode.hpp (off, selected, hovered,
// all) so the modes can be serialized in editor settings.
static constexpr const char* c_visualization_mode_strings[] = {
    "Off",
    "Selected",
    "Hovered",
    "All"
};

class Debug_visualizations
    : public Renderable
{
public:
    // Implements Renderable
    void render(const Render_context& context) override;

    void imgui(Scene_view& scene_view, App_context& app_context);

    // Renders the editor-global Debug_visualizations_style controls (colors, line
    // widths, label geometry), grouped to match the former popup layout. Emits only
    // push_group/add_entry/pop_group (no reset / show_entries) so it composes into a
    // caller-owned Property_editor. Called from the Settings window; the per-view
    // toggles stay in the scene-view Debug Visualization popup (imgui() above).
    // `context` is needed so an edit can be pushed straight into the part that
    // owns the affected derived state (the bone proxy materials).
    static void style_imgui(Property_editor& property_editor, App_context& context, Debug_visualizations_style& style);

    // Pushes the style fields that configure the debug renderer itself
    // (anti-aliased lines) to it. Called once at startup and from the
    // style_imgui edit site; there is no per-frame push.
    static void apply_debug_renderer_style(erhe::renderer::Debug_renderer& debug_renderer, const Debug_visualizations_style& style);

    // Whole-struct copy in / out of m_settings. Persistence is owned by
    // Scene_view, whose collect callback (registered with
    // Editor_settings_store) calls write_config.
    void read_config (const Debug_visualizations_settings& settings);
    void write_config(Debug_visualizations_settings& settings) const;

    // The per-view toggles; the solid-bone composition pass reads the Skins
    // visualization mode of the view being rendered through this (via
    // Scene_view::get_debug_visualizations_settings).
    [[nodiscard]] auto get_settings() const -> const Debug_visualizations_settings& { return m_settings; }

    // Writable per-view toggles, for the MCP tools that set them explicitly
    // (set_joint_constraint_visualization).
    [[nodiscard]] auto edit_settings() -> Debug_visualizations_settings& { return m_settings; }

    // The joint constraint visualization of this view
    // (doc/editor/tools.md "Debug_visualizations"); reports what it drew.
    [[nodiscard]] auto get_joint_constraint_visualization() const -> const Joint_constraint_visualization& { return m_joint_constraint_visualization; }

    // Whether the given Skins visualization mode shows at least one skin of
    // the scene: off = none, all = any, selected / hovered = a skin whose
    // mesh or any joint has the flag (the same skin-level aggregation the
    // skeleton line drawing uses). Used by the solid-bone composition pass
    // gate; pass granularity means that with selected / hovered ANY
    // qualifying skin shows every skin's proxies - per-skin subsetting would
    // need per-view mesh flags, which do not exist.
    [[nodiscard]] static auto skins_shown(const Debug_visualizations_settings& settings, Scene_root& scene_root) -> bool;

    // A light is drawn when the view's Lights mode admits it and it has the
    // Show Debug Visualizations flag; Light_hover_provider picks the same set.
    [[nodiscard]] static auto is_light_visualized(const Debug_visualizations_settings& settings, const erhe::scene::Light& light) -> bool;
    // Where a light's ring is drawn and picked: its position, or for a
    // directional light the window-space vanishing point of its source
    // direction (nullopt behind the camera or in an orthographic view).
    [[nodiscard]] static auto get_light_visual_position(const erhe::scene::Light& light, const erhe::scene::Camera& camera) -> std::optional<glm::vec3>;
    // A spot light with a positive range and cone angle; any other spot draws like a point light.
    [[nodiscard]] static auto has_spot_cone(const erhe::scene::Light& light) -> bool;
    // World radii (inner, outer) of a light's ray ring seen from camera_position.
    [[nodiscard]] static auto get_light_ring_radii(
        const Debug_visualizations_style& style,
        Scene_view&                       scene_view,
        const glm::vec3&                  camera_position,
        const glm::vec3&                  light_position
    ) -> std::optional<glm::vec2>;

    // Bone display settings (solid style, bone width) live in the editor-global
    // Debug_visualizations_style, not here: they drive Bone_visualization, whose
    // proxies are shared by every scene view.

private:
    [[nodiscard]] auto get_selected_camera(const Render_context& render_context) -> std::shared_ptr<erhe::scene::Camera>;

    class Light_visualization_context
    {
    public:
        const Render_context&                render_context;
        std::shared_ptr<erhe::scene::Camera> selected_camera;
        const erhe::scene::Light*            light           {nullptr};
        glm::vec4                            light_color     {0};
    };

    void shadow_debug            (const Render_context& render_context);
    void world_axes_visualization(const Render_context& render_context);

    void mesh_visualization(const Render_context& render_context, erhe::scene::Mesh* mesh);
    void skin_visualization(const Render_context& render_context, erhe::scene::Skin& skin);

    void mesh_primitive_boxes_visualization(const Render_context& context);
    void bone_boxes_visualization          (const Render_context& context);

    void light_visualization(
        const Render_context&                render_context,
        std::shared_ptr<erhe::scene::Camera> selected_camera,
        const erhe::scene::Light*            light
    );

    void directional_light_visualization (const Light_visualization_context& context);
    void shadow_frustum_fit_visualization(const Render_context& context);
    void light_ray_ring                  (const Light_visualization_context& context);
    void spot_light_cone                 (const Light_visualization_context& context);
    void spot_light_cylinder             (const Light_visualization_context& context);
    void point_light_range_sphere        (const Light_visualization_context& context);
    void camera_visualization            (const Render_context& render_context, const erhe::scene::Camera* camera);
    void layout_visualization            (const Render_context& render_context, const erhe::scene::Node& node, const erhe::scene::Layout_data& layout);
    void selection_visualization         (const Render_context& context);
    // The targeted animation's transform paths (doc/editor/tools.md
    // "Debug_visualizations"): each target node's translation sampled at
    // animation_path_interval as a polyline of alternating cyan and magenta
    // segments, and the node's axes at the playhead time.
    void animation_paths_visualization   (const Render_context& context);
    void navigation_seeds_visualization  (const Render_context& context, const Scene_root& scene_root);
    void characters_visualization        (const Render_context& context, Scene_root& scene_root);
    void curves_visualization            (const Render_context& context, const Scene_root& scene_root);
    void connectors_visualization        (const Render_context& context, const Scene_root& scene_root);
    void kit_layouts_visualization       (const Render_context& context, Scene_root& scene_root);
    void physics_nodes_visualization     (const Render_context& context);
    void raytrace_nodes_visualization    (const Render_context& context);
    // Spatial lightmap tiles (Lightmap_baker::get_show_tile_bounds): x-ray
    // wireframe world AABBs, 2 px constant width; white = active
    // (gathering), cyan = resident (display slot, not gathering),
    // purple = not resident.
    void lightmap_tiles_visualization    (const Render_context& context);
    // The PVS window's debug overlay (doc/plans/pvs.md "Editor"): the grid
    // cells around the view camera and its query box.
    void pvs_visualization               (const Render_context& context);
    void mesh_labels                     (const Render_context& context, erhe::scene::Mesh* mesh);

    void label(
        const Render_context& context,
        const glm::mat4&      clip_from_world,
        const glm::mat4&      world_from_node,
        const glm::vec3&      position_in_world,
        uint32_t              text_color,
        std::string_view      label_text
    );

    void make_combo(const char* label, Visualization_mode& visualization);

    erhe::math::Bounding_volume_combiner m_selection_bounding_volume;

    // Persisted settings, used in place (rendering reads them, imgui()
    // edits them). Defaults come from the generated struct, which mirrors
    // debug_visualizations_settings.py. Scene_view owns persistence via
    // read_config() / write_config().
    Debug_visualizations_settings m_settings;

    // Live-only tuning knob, not persisted.
    float m_selection_node_axis_width{2.0f};

    // Light the shadow frustum fit visualization targets (the fit and its
    // caster affecting/culled classification are per light). Live-only
    // selection, chosen in imgui(); defaults to the first light with valid
    // fit debug data.
    std::weak_ptr<erhe::scene::Light> m_shadow_fit_light;

    // Set by the "Dump Shadow Fit to Log" button; consumed once on the next
    // shadow_frustum_fit_visualization() so the dump is emitted a single time
    // rather than every frame.
    bool m_shadow_fit_dump_requested{false};

    // Diagnostics: shadow_frustum_fit_visualization() logs a one line gating
    // summary whenever the boolean state changes (shadow node present, fit
    // valid, view-frustum corners valid), so a run shows why nothing is drawn
    // (no shadow node, no valid fit debug data, ...) without per-frame log spam.
    bool        m_dbg_last_node_found      {false};
    bool        m_dbg_last_fit_valid       {false};
    bool        m_dbg_last_corners_valid   {false};

    Property_editor m_property_editor;

    Joint_constraint_visualization m_joint_constraint_visualization;

    // selection_visualization() projected-hull scratch, cleared at use so
    // the capacity is kept.
    // navigation_seeds_visualization() scratch, cleared after use so it pins no node.
    std::vector<std::shared_ptr<erhe::scene::Node>> m_navigation_seed_nodes;
    // characters_visualization() scratch (cleared at use, capacity kept).
    std::vector<Character_debug_shape> m_character_shapes;
    std::vector<glm::vec3>             m_character_path_points;
    // curves_visualization() scratch, cleared after use so it pins no curve.
    std::vector<std::shared_ptr<erhe::scene::Curve>> m_curves;
    // connectors_visualization() scratch (cleared, capacity kept).
    std::vector<Kit_connector_indicator> m_connector_indicators;
    // kit_layouts_visualization() scratch (cleared after use, capacity kept).
    std::vector<Kit_layout_shown> m_kit_layouts_shown;
    std::vector<glm::vec2> m_ndc_points;
    std::vector<glm::vec2> m_ndc_convex_hull;
    std::vector<glm::vec3> m_projected_convex_hull_points;
};

}
