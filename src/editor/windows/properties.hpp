#pragma once

#include "app_message.hpp"
#include "level/kit_layout_editor.hpp"
#include "level/kit_parameter_rows.hpp"
#include "operations/scene_settings_edit.hpp"
#include "terrain/terrain_settings.hpp"
#include "terrain/terrain_texture_map_job.hpp"
#include "windows/property_editor.hpp"
#include "windows/dependency_property_rows.hpp"

#include "erhe_message_bus/message_bus.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_imgui/imgui_window.hpp"
#include "erhe_math/curve_path.hpp"
#include "erhe_terrain/isotropic_map.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"

#include <glm/glm.hpp>

#include <memory>
#include <string_view>
#include <vector>

namespace GEO {
    class Mesh;
}
namespace erhe {
    class Item_base;
}
namespace erhe::imgui {
    class Imgui_windows;
}
namespace erhe::scene {
    class Animation;
    class Camera;
    class Curve;
    class Light;
    class Mesh;
    class Xformable; using Node = Xformable;
    class Scene;
    class Skin;
}
namespace erhe::physics {
    class Physics_joint_settings;
}
namespace erhe::geometry {
    class Geometry;
}
namespace erhe::primitive {
    class Buffer_mesh;
    class Primitive_raytrace;
    class Primitive_shape;
}

namespace editor {

class Brush;
class App_context;
class App_message_bus;
class Joint;
class Rendertarget_mesh;
class Scene_root;
class Terrain;
enum class Prepared_drop : unsigned int; // assets/prepared_status.hpp

// The Detach row of the kit piece rows: with the connection rows, or also for a surface attachment alone (S7.1).
enum class Kit_detach_row : unsigned int {
    with_connections = 0,
    shown
};

// The Terrain group's previewed sliders: the drag writes the terrain, the release records one operation.
enum class Terrain_blend_slider : unsigned int {
    blend_width = 0,
    height_influence,
    height_map_rotation,
    height_map_scale,
    height_map_offset,
    wet_roughness,
    wet_darkening,
    macro_color_0,
    macro_color_1,
    macro_scale_0,
    macro_scale_1,
    macro_strength
};

class Properties : public erhe::imgui::Imgui_window, public Property_editor
{
public:
    // title / ini_label default to the primary singleton's values; the
    // Editor_windows manager passes a unique title + empty ini_label for the
    // extra "Open Properties" instances (issue #252).
    Properties(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        App_context&                 app_context,
        App_message_bus&             app_message_bus,
        std::string_view             title     = "Properties",
        std::string_view             ini_label = "properties"
    );

    // Implements Imgui_window
    void imgui   () override;
    void hidden  () override; // a row edit the hidden window leaves open is given up
    void on_begin() override;
    void on_end  () override;

    // Issue #252: pin this Properties window to an explicit target item. When
    // set, the window shows only the target; when unset (or the target was
    // deleted - stored as a weak_ptr) it falls back to the global selection
    // (the original behavior). Used by the "Open Properties" context menu and
    // the target selector row at the top of the window.
    void set_target(const std::shared_ptr<erhe::Item_base>& item);

    // Cached reference, for the MCP get_editor_references query
    // (doc/editor/import_undo_reference_clearing.md).
    [[nodiscard]] auto get_target            () const -> std::shared_ptr<erhe::Item_base>;
    [[nodiscard]] auto get_target_items      () const -> const std::vector<std::shared_ptr<erhe::Item_base>>&;
    [[nodiscard]] auto get_inspected_material() const -> const std::shared_ptr<erhe::primitive::Material>&;
private:

    // The items whose properties to show: { target } when pinned, else the
    // global selection. Reuses m_target_items scratch for the pinned case.
    [[nodiscard]] auto effective_items() -> const std::vector<std::shared_ptr<erhe::Item_base>>&;
    // Draws the target-item selector row (item_reference_imgui, any type) plus
    // a "pinned" indicator. Bound to m_target.
    void target_selector_imgui();

    // How a multi-selection is shown (the selector next to Pin): every
    // item on its own with its diagnostics, or one section
    // per property owner type editing the items together (mixed values
    // shown per component, one operation per edit). A single item always
    // draws the individual form.
    enum class Selection_mode : unsigned int {
        individual = 0,
        combined   = 1
    };


    // Whether a shape's geometry counts are already the primitive's computed
    // properties (the render shape) or listed by shape_properties itself.
    enum class Shape_kind : unsigned int {
        render = 0,
        other  = 1
    };

    // The rows of the shared property groups an item section draws by hand
    // (Dependency_property_rows::add_group_rows in the constructor):
    // "Scene Overrides", "Variants", "Skin", "Primitives", "Mesh Raytrace",
    // "Texture" and "Polygons"; each draws the rows of its group only.
    void scene_override_properties    (erhe::scene::Scene& scene);
    void variant_properties           (Scene_root& scene_root);
    void skin_properties              (erhe::scene::Skin& skin);
    void mesh_primitive_properties    (erhe::scene::Mesh& mesh);
    void mesh_raytrace_properties     (erhe::scene::Mesh& mesh);
    void texture_properties           (const std::shared_ptr<erhe::graphics::Texture>& texture);
    void kit_piece_properties         (const std::shared_ptr<erhe::scene::Mesh>& piece);
    void kit_layout_properties        (const std::shared_ptr<erhe::scene::Node>& layout);
    void kit_connection_properties    (Kit_connection_rows& connection_rows, Kit_detach_row detach_row = Kit_detach_row::with_connections);
    void curve_properties             (const std::shared_ptr<erhe::scene::Curve>& curve);
    // One curve edit: a widget edit applies live; its end records one Curve_set_operation from the path at its start.
    void curve_edit(const std::shared_ptr<erhe::scene::Curve>& curve, const erhe::math::Curve_path& after, const char* what);
    void brush_placement_properties   (const erhe::scene::Node& node);
    // A terrain's "Terrain" group (doc/editor/terrain.md "Properties"): settings, snow height and the region grid.
    void terrain_properties           (const std::shared_ptr<Terrain>& terrain);
    void terrain_region_grid          (const std::shared_ptr<Terrain>& terrain);
    void terrain_resample_buttons     (const std::shared_ptr<Terrain>& terrain);
    void terrain_texture_coordinate_buttons(const std::shared_ptr<Terrain>& terrain);
    void terrain_texture_job_row      (const std::shared_ptr<Terrain>& terrain);
    void terrain_palette_rows         (const std::shared_ptr<Terrain>& terrain);
    void terrain_surface_rule_rows    (const std::shared_ptr<Terrain>& terrain);
    void terrain_blend_slider         (const std::shared_ptr<Terrain>& terrain, Terrain_blend_slider slider);
    void terrain_height_map_texture   (const std::shared_ptr<Terrain>& terrain);
    void terrain_height_map_channel   (const std::shared_ptr<Terrain>& terrain);
    void terrain_macro_edit           (const std::shared_ptr<Terrain>& terrain, Terrain_blend_slider slider);
    void terrain_height_map_drag      (const std::shared_ptr<Terrain>& terrain, Terrain_blend_slider slider);
    // Writes the pre-drag value back when a previewed drag ends without its release.
    void cancel_terrain_blend_preview ();
    // After the rows are drawn: a drag whose row was not drawn this frame is given up (ImGui reports no deactivation).
    void end_lost_terrain_blend_edit  ();

    void animation_properties         (const std::shared_ptr<erhe::scene::Animation>& animation);
    void light_properties             (erhe::scene::Light& light);
    void geometry_properties          (erhe::geometry::Geometry& geometry);
    void buffer_mesh_properties       (Property_row_id group, const char* label, const erhe::primitive::Buffer_mesh* buffer_mesh);
    void primitive_raytrace_properties(erhe::primitive::Primitive_raytrace* primitive_raytrace);
    void shape_properties             (Property_row_id group, const char* label, erhe::primitive::Primitive_shape* shape, Shape_kind shape_kind);
    void mesh_properties              (erhe::scene::Mesh& mesh);
    void material_properties          (const std::vector<std::shared_ptr<erhe::Item_base>>& items);
    // Read-only rows of the node's rigid body, drawn inside the generic
    // "Rigid Body" group through Dependency_property_rows::add_group_rows.
    void node_physics_properties      (const erhe::scene::Node& node);
    void node_navigation_properties   (const std::shared_ptr<erhe::scene::Node>& node);
    void navigation_seed_properties   (Scene_root& scene_root);
    // The navigation mesh rows of the scene's "Navigation" group: its status, Build and Clear.
    void navigation_mesh_properties   (Scene_root& scene_root);
    void joint_properties             (Joint& joint);
    void joint_limits_portability     (const erhe::physics::Physics_joint_settings& settings);
    // Generic rows for the item's registered properties
    // (doc/erhe/property_system.md D12), inside the item's group.
    void dependency_properties        (const std::shared_ptr<erhe::Item_base>& item);
    void item_flags                   (const std::shared_ptr<erhe::Item_base>& item);
    void item_properties              (const std::shared_ptr<erhe::Item_base>& item);
    void item_diagnostics             (const std::shared_ptr<erhe::Item_base>& item);
    // The status rows and drop controls of the scene's Export group (doc/editor/prepared_assets.md "Status").
    void prepared_status_properties   (Scene_root& scene_root);

    // Scene-hosted references (see doc/editor/coding_rules.md "Scene-hosted references in
    // editor parts"): drop the pinned target and the material-edit latch
    // when their host scene closes - the window's own strong references
    // would otherwise keep the closed scene's items alive (a weak_ptr
    // target alone does not expire while m_target_items pins the item).
    void on_close_scene(erhe::Item_host* closing_host);
    // Content removed without a scene closing (undo of a glTF import).
    void on_items_removed(const Removed_items& removed);

    App_context& m_context;

    Dependency_property_rows m_dependency_rows;
    Scene_settings_edit      m_scene_settings_edit; // the "Scene Overrides" group's rows

    Selection_mode                     m_selection_mode{Selection_mode::combined};

    // A drop button clicked once waits here for Confirm.
    std::weak_ptr<Scene_root>          m_armed_drop_scene;
    Prepared_drop                      m_armed_drop{};

    erhe::message_bus::Subscription<Close_scene_message>   m_close_scene_subscription;
    erhe::message_bus::Subscription<Items_removed_message> m_items_removed_subscription;
    erhe::message_bus::Subscription<Selection_message>             m_selection_subscription;
    erhe::message_bus::Subscription<Active_item_changed_message>   m_active_item_subscription;
    erhe::message_bus::Subscription<Mesh_geometry_changed_message> m_mesh_geometry_changed_subscription;
    erhe::message_bus::Subscription<Kit_layout_changed_message>    m_kit_layout_changed_subscription;
    erhe::message_bus::Subscription<Kit_piece_connectors_changed_message> m_kit_piece_connectors_changed_subscription;
    erhe::message_bus::Subscription<Curve_changed_message>         m_curve_changed_subscription;
    erhe::message_bus::Subscription<Terrain_regions_changed_message> m_terrain_regions_changed_subscription;

    // The "Kit Piece" group of a single selected kit piece (doc/editor/level_tools.md "Parameter rows").
    Kit_piece_editor m_kit_piece_editor;
    // The "Kit Layout" group of a single selected kit layout node (doc/editor/level_tools.md "Kit layout rows").
    Kit_layout_editor m_kit_layout_editor;
    Kit_connection_rows m_floor_connection_rows; // a selected floor layout's connections (C6.3)

    // Issue #252: the explicit pinned target (weak_ptr so a deleted item
    // reverts the window to selection mode), and the reused single-element
    // list handed to the property renderers when pinned.
    std::weak_ptr<erhe::Item_base>                m_target;
    std::vector<std::shared_ptr<erhe::Item_base>> m_target_items;

    // Individual mode: the selection with the active item moved to the front
    // (doc/editor/active_item.md D5). Scratch, filled in effective_items() and
    // cleared at the end of imgui() so it pins no item between frames.
    std::vector<std::shared_ptr<erhe::Item_base>> m_ordered_items;

    // Multi-selection: the selected items partitioned by property owner
    // type, one row set per group (scratch, cleared each frame with the
    // capacity kept).
    std::vector<std::vector<std::shared_ptr<erhe::Item_base>>> m_type_groups;

    // The material whose preview the window renders (the MCP
    // get_editor_references query reports it).
    std::shared_ptr<erhe::primitive::Material> m_inspected_material;

    std::vector<std::string> m_vertex_stream_labels;
    std::vector<std::string> m_primitive_labels;
    std::vector<std::string> m_rt_primitive_labels;
    std::vector<std::string> m_ngon_labels;
    std::vector<std::string> m_curve_point_labels;
    erhe::math::Curve_path   m_curve_edit_before;

    // The terrain group: the fill of a region the grid adds, the region a first click armed for removal and the refusal
    // shown under the grid (each by terrain id, 0 for none), and the snow height while its drag is active.
    void reset_terrain_grid_state();
    erhe::terrain::Region_fill m_terrain_region_fill{};
    // The method and the isotropy weight of the next Texture Coordinates generate.
    erhe::terrain::Texture_map_method m_terrain_texture_method{default_texture_map_method};
    float                      m_terrain_isotropy_weight{static_cast<float>(erhe::terrain::Isotropic_map_parameters{}.isotropy_weight)};
    std::size_t                m_terrain_armed_id{0};
    glm::ivec2                 m_terrain_armed_region{0, 0};
    std::size_t                m_terrain_message_id{0};
    std::string                m_terrain_message;
    std::size_t                m_terrain_snow_edit_id{0};
    float                      m_terrain_snow_edit{0.0f};
    std::size_t                m_terrain_checker_edit_id{0};
    int                        m_terrain_checker_exponent{0};
    std::size_t                m_terrain_collision_edit_id{0};
    int                        m_terrain_collision_level{0};
    std::size_t                m_terrain_blend_edit_id{0}; // terrain id while a previewed drag is active
    Terrain_blend_slider       m_terrain_blend_edit_slider{Terrain_blend_slider::blend_width};
    float                      m_terrain_blend_edit_value{0.0f};
    Terrain_height_map         m_terrain_height_map_edit{}; // the height map rows' previewed value
    Terrain_macro_variation    m_terrain_macro_edit{};
    int                        m_terrain_blend_seen_frame{0};
    std::weak_ptr<Terrain>     m_terrain_blend_target;
    std::vector<std::shared_ptr<erhe::Item_base>> m_terrain_palette_candidates; // scratch of the palette rows

    // Reused scratch for the mesh-primitive material picker (cleared + refilled each use).
};

}
