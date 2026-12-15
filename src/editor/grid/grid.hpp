#pragma once

#include "grid/grid_frame.hpp"
#include "editor_item_bits.hpp"
#include "renderers/render_context.hpp"

#include "erhe_item/item.hpp"
#include "erhe_property/dependency_property.hpp"
// erhe::scene::Node is an alias of Xformable, so it cannot be forward declared.
#include "erhe_scene/node.hpp"
#include "erhe_scene/transform_observer.hpp"

#include <glm/glm.hpp>

#include <array>
#include <memory>

struct Grid_config;

namespace erhe::renderer { class Line_renderer_set; }
namespace erhe::scene    { class Camera; }

namespace editor {

class Editor_settings_store;
class Selection_tool;

// TODO Negative half planes
enum class Grid_plane_type : unsigned int {
    XZ = 0,
    XY,
    YZ,
    Node
};

static constexpr const char* grid_plane_type_strings[] = {
    "XZ-Plane Y+",
    "XY-Plane Z+",
    "YZ-Plane X+",
    "Node"
};

auto get_plane_transform(Grid_plane_type plane_type) -> glm::mat4;

extern const erhe::property::Enum_info c_grid_plane_type_enum_info;

// A grid is an item of its own, owned by Grid_tool in every case
// (doc/editor/grid.md "Frame"). It is
// editor-settings content that outlives every scene, so it is never part of a
// scene hierarchy and is never cloned.
class Grid : public erhe::Item<erhe::Item_base, erhe::Item_base, Grid, erhe::Item_kind::not_clonable>
{
public:
    Grid();
    // Implements Item_base
    static constexpr std::string_view static_type_name{"Grid"};
    [[nodiscard]] static constexpr auto get_static_type() -> uint64_t { return editor::Editor_item_types::grid; }

    // Registered properties (erhe::property, doc/erhe/property_system.md
    // section 4.11), stored in the entry store and inheriting from the
    // node chain (D30): a node or a style holds "Grid.cell_size" for the
    // grids below it. The members below are a mirror of the effective
    // values kept current by on_property_changed, which also asks the
    // settings store for the autosave and re-derives the grid transform
    // after plane_type, center or rotation.
    static const erhe::property::Property<Grid_plane_type> plane_type_property;
    // D6: the node whose world transform the Node plane follows. Null is the
    // world frame. Session state - a grid lives in the editor settings, which
    // cannot name a node of a scene - so it carries no serialize flag.
    static const erhe::property::Property<erhe::property::Weak_object_reference> frame_node_property;
    static const erhe::property::Property<glm::vec3>       center_property;
    static const erhe::property::Property<float>           rotation_property;
    static const erhe::property::Property<bool>            intersect_enable_property;

    // Public API
    [[nodiscard]] auto world_from_grid    () const -> glm::mat4;
    [[nodiscard]] auto grid_from_world    () const -> glm::mat4;
    [[nodiscard]] auto normal_in_world    () const -> glm::vec3;
    [[nodiscard]] auto tangent_in_world   () const -> glm::vec3;
    [[nodiscard]] auto bitangent_in_world () const -> glm::vec3;
    // D6: the node the Node plane follows, null when none is named (or the
    // named one is gone).
    [[nodiscard]] auto get_frame_node     () const -> std::shared_ptr<erhe::scene::Node>;
    void set_frame_node(const std::shared_ptr<erhe::scene::Node>& node);

    // The grid's own plane.
    [[nodiscard]] auto get_frame          () const -> Grid_frame;
    // The plane a view through camera shows and hovers: for a free-plane
    // grid seen through an axis-aligned orthographic camera, the axis plane
    // facing the camera through the grid origin, with grid x along the
    // camera's right and grid z along its down (upright, unmirrored
    // labels); the grid's own plane otherwise.
    [[nodiscard]] auto get_view_frame     (const erhe::scene::Camera* camera) const -> Grid_frame;
    [[nodiscard]] auto intersect_ray      (const Grid_frame& frame, const Grid_config& config, const glm::vec3& ray_origin_in_world, const glm::vec3& ray_direction_in_world) const -> std::optional<glm::vec3>;

    void render          (const Render_context& context);
    // The one row that is not a property: the name.
    void imgui           ();

    // Implements erhe::property::Dependency_object: refreshes the mirror
    // on every change of a Grid property, whatever its source, re-derives
    // the transform and touches the settings store.
    void on_property_changed(const erhe::property::Property_changed_args& args) override;

private:
    void update();
    void refresh_mirror();
    // D7: re-takes the transform observer token on the node frame_node names,
    // so the grid transform follows that node's world transform on change
    // instead of being re-read every frame.
    void update_frame_node_observer();

    Grid_plane_type m_plane_type      {Grid_plane_type::XZ};
    bool            m_intersect_enable{true};
    float           m_rotation        {0.0f}; // Used only if plane type != node
    glm::vec3       m_center          {0.0f}; // Used only if plane type != node
    glm::mat4       m_world_from_grid {1.0f};
    glm::mat4       m_grid_from_world {1.0f};
    // Mirror of frame_node_property and the subscription to it.
    std::weak_ptr<erhe::scene::Node>      m_frame_node;
    erhe::scene::Transform_observer_token m_frame_node_observer;
};

}
