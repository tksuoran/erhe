#include "grid/grid.hpp"

#include "app_context.hpp"
#include "app_rendering.hpp"
#include "app_settings.hpp"
#include "config/generated/grid_config.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "renderers/render_context.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_view.hpp"
#include "scene/viewport_scene_view.hpp"

#include "erhe_imgui/imgui_helpers.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/node.hpp"

#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <glm/gtx/matrix_operation.hpp>

#include <algorithm>
#include <cmath>

namespace editor {

namespace {

using erhe::property::Dependency_object;
using erhe::property::Property;
using erhe::property::Property_flags;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;
using erhe::property::Weak_object_reference;
using Frame_node_traits = erhe::property::Member_value_traits<std::weak_ptr<erhe::scene::Node>>;

constexpr erhe::property::Enum_entry c_grid_plane_type_entries[] = {
    {"XZ-Plane Y+", static_cast<int32_t>(Grid_plane_type::XZ)},
    {"XY-Plane Z+", static_cast<int32_t>(Grid_plane_type::XY)},
    {"YZ-Plane X+", static_cast<int32_t>(Grid_plane_type::YZ)},
    {"Node",        static_cast<int32_t>(Grid_plane_type::Node)},
};

auto is_free_plane(const Dependency_object& object) -> bool
{
    return object.get_value(Grid::plane_type_property) != Grid_plane_type::Node;
}

auto is_node_plane(const Dependency_object& object) -> bool
{
    return object.get_value(Grid::plane_type_property) == Grid_plane_type::Node;
}

auto slider(const float min, const float max, const std::string_view label, const std::string_view tooltip = {}, const bool logarithmic = false) -> Property_ui
{
    return Property_ui{.min = min, .max = max, .presentation = Property_ui::Presentation::slider, .logarithmic = logarithmic, .tooltip = tooltip, .label = label};
}

auto color(const std::string_view label, const std::string_view group = {}) -> Property_ui
{
    return Property_ui{.presentation = Property_ui::Presentation::color, .group = group, .label = label};
}

constexpr std::string_view c_lines  = "Lines";
constexpr std::string_view c_labels = "Axis Labels";

} // anonymous namespace

const erhe::property::Enum_info c_grid_plane_type_enum_info{"Grid_plane_type", c_grid_plane_type_entries};

// (default and ui are parenthesized: macro arguments split at the commas
// inside braces)
// Entry-stored, inheriting (section 4.11): the members are a mirror
// refreshed by Grid::on_property_changed.
#define ERHE_GRID_PROPERTY(Type, member_name, default_expr, ui_expr)     Property<Type>::register_property(#member_name, Grid::property_owner_type(), Property_metadata{.default_value = default_expr, .inherits = true, .ui = ui_expr})

const Property<Grid_plane_type> Grid::plane_type_property = Property<Grid_plane_type>::register_property(
    "plane_type", Grid::property_owner_type(), c_grid_plane_type_enum_info,
    Property_metadata{.default_value = erhe::property::make_value(Grid_plane_type::XZ), .inherits = true, .ui = Property_ui{.label = "Plane"}}
);
// D6 / D28: a weak reference, so a grid never keeps a node alive. Session
// state: the grid is editor-settings content and a node belongs to a scene,
// so the value carries no serialize flag (D5).
const Property<Weak_object_reference> Grid::frame_node_property = Property<Weak_object_reference>::register_property(
    "frame_node", Grid::property_owner_type(),
    Property_metadata{
        // Per-grid, so it does not inherit: a style shared by several grids
        // holds appearance, never the one node a single grid follows.
        .inherits = false,
        .flags    = Property_flags::none,
        .ui       = Property_ui{
            .tooltip              = "Node whose world transform the Node plane follows; unset, the grid sits in the world frame",
            .label                = "Frame Node",
            .visible_when         = is_node_plane,
            .reference_item_types = erhe::Item_type::xformable
        }
    },
    Frame_node_traits::validate
);
const Property<glm::vec3> Grid::center_property = Property<glm::vec3>::register_property(
    "center", Grid::property_owner_type(),
    Property_metadata{.default_value = glm::vec3{0.0f}, .inherits = true, .ui = Property_ui{.step = 0.01f, .tooltip = "Grid origin in world space", .label = "Offset", .visible_when = is_free_plane}}
);
const Property<float> Grid::rotation_property = Property<float>::register_property(
    "rotation", Grid::property_owner_type(),
    Property_metadata{.default_value = 0.0f, .inherits = true, .ui = Property_ui{.min = -180.0f, .max = 180.0f, .step = 0.05f, .tooltip = "Degrees around the plane normal", .label = "Rotation", .visible_when = is_free_plane}}
);
const Property<bool>      Grid::intersect_enable_property    = ERHE_GRID_PROPERTY(bool,      intersect_enable,    (true), (Property_ui{.tooltip = "The grid takes part in hover and placement ray tests", .label = "Intersect Enable"}));

#undef ERHE_GRID_PROPERTY

void Grid::on_property_changed(const erhe::property::Property_changed_args& args)
{
    if (!erhe::property::is_owner_type_or_descendant(Grid::property_owner_type(), args.property.get_owner_type())) {
        return;
    }
    refresh_mirror();
    const erhe::property::Dependency_property* const property = &args.property;
    if (property == frame_node_property.get_ptr()) {
        update_frame_node_observer();
    }
    if (
        (property == plane_type_property.get_ptr()) ||
        (property == center_property    .get_ptr()) ||
        (property == rotation_property  .get_ptr()) ||
        (property == frame_node_property.get_ptr())
    ) {
        update();
    }
}

void Grid::refresh_mirror()
{
    m_plane_type          = get_value(plane_type_property);
    m_frame_node          = Frame_node_traits::from_value(get_value(frame_node_property.get()));
    m_center              = get_value(center_property);
    m_rotation            = get_value(rotation_property);
    m_intersect_enable    = get_value(intersect_enable_property);
}

Grid::Grid()
{
    update();
}

void Grid::update_frame_node_observer()
{
    // Release before subscribing, so at most one subscription is ever alive
    // and the node the grid stops following stops notifying it.
    m_frame_node_observer.release();
    const std::shared_ptr<erhe::scene::Node> node = m_frame_node.lock();
    if (!node) {
        return;
    }
    m_frame_node_observer = node->add_transform_observer(
        [this](erhe::scene::Xformable&) {
            update();
        }
    );
}

auto Grid::get_frame_node() const -> std::shared_ptr<erhe::scene::Node>
{
    return m_frame_node.lock();
}

void Grid::set_frame_node(const std::shared_ptr<erhe::scene::Node>& node)
{
    set_value(frame_node_property, Weak_object_reference{node});
}

auto Grid::world_from_grid() const -> glm::mat4
{
    return m_world_from_grid;
}

auto Grid::grid_from_world() const -> glm::mat4
{
    return m_grid_from_world;
}

void Grid::render(const Render_context& context)
{
    // The appearance is the scene's; only the placement is the grid's own.
    const App_context& app_context = context.app_context;
    const Grid_config& config = context.scene_root
        ? context.scene_root->get_scene_settings().grid
        : app_context.editor_settings->grid;

    // Graphics_settings::grid_visible is the session-only capture override
    // (MCP set_graphics_settings); it hides the grid without touching the
    // stored Grid_config.
    const bool session_grid = (app_context.app_settings == nullptr) || app_context.app_settings->graphics.grid_visible;
    const bool visible      = session_grid && config.visible && is_visible();

    // Derive the 4 grid LOD level cell sizes from cell size and cell div,
    // preserving the old CPU grid semantics: level1 = cell size (major
    // lines), level2 = cell size / cell div (minor lines = snap step),
    // extended geometrically to level0 (super-major) and level3
    // (sub-minor). Defaults (size 1, div 10) reproduce the historical
    // shader level sizes {10, 1, 0.1, 0.01}.
    const float div  = static_cast<float>(std::max(1, config.cell_div));
    const float size = std::max(0.001f, config.cell_size);

    const Grid_frame frame = get_view_frame(context.camera);
    Grid_pass_state grid{};
    grid.enabled                    = visible;
    grid.parameters.world_from_grid = frame.world_from_grid;
    grid.parameters.grid_flags      = glm::vec4{
        frame.label_sign.x,
        frame.label_sign.y,
        config.behind_content ? 1.0f : 0.0f,
        0.0f
    };
    grid.parameters.grid_label = glm::vec4{
        config.label_enable ? 1.0f : 0.0f,
        config.label_text_fraction,
        std::max(1.0f, std::round(config.label_spacing)), // shader formats integer values only
        config.label_fade
    };
    grid.parameters.grid_color       = {config.level0_color, config.level1_color, config.level2_color, config.level3_color};
    grid.parameters.grid_label_color = config.label_color;
    grid.parameters.grid_line_width  = glm::vec4{config.level0_width, config.level1_width, config.level2_width, config.level3_width};
    grid.parameters.grid_size        = glm::vec4{size * div, size, size / div, size / (div * div)};

    // A viewport records its grid into its render state for the frame being
    // prepared, so each view draws its own grid; the headset (no viewport)
    // sets the grid pass inputs it prepares its composition from.
    if (context.viewport_scene_view != nullptr) {
        context.viewport_scene_view->record_grid(grid);
    } else {
        context.app_context.app_rendering->set_grid(grid);
    }
}

void Grid::update()
{
    if (m_plane_type == Grid_plane_type::Node) {
        // D6: the frame node's world transform, refreshed by the transform
        // observer rather than re-read every frame. No node named: the world
        // frame.
        const std::shared_ptr<erhe::scene::Node> node = m_frame_node.lock();
        m_world_from_grid = node ? node->world_from_node() : glm::mat4{1.0f};
        m_grid_from_world = node ? node->node_from_world() : glm::mat4{1.0f};
        return;
    }
    const float     radians      = glm::radians(m_rotation);
    const glm::mat4 orientation  = get_plane_transform(m_plane_type);
    const glm::vec3 plane_normal = glm::vec3{0.0f, 1.0f, 0.0f};
    const glm::mat4 offset       = erhe::math::create_translation<float>(m_center);
    const glm::mat4 rotation     = erhe::math::create_rotation<float>(radians, plane_normal);
    m_world_from_grid = orientation * rotation * offset;
    m_grid_from_world = glm::inverse(m_world_from_grid); // orientation * inverse_rotation * inverse_offset;
}

void Grid::imgui()
{
    // The Frame Node picker is a generic object-reference row of
    // frame_node_property, drawn by the caller with the other property rows.
    ImGui::InputText("Name", &m_name);
}

auto Grid::normal_in_world() const -> glm::vec3
{
    const glm::mat4 world_from_grid_       = world_from_grid();
    const glm::mat4 normal_world_from_grid = glm::transpose(glm::adjugate(world_from_grid_));
    const glm::vec3 normal_in_world        = glm::vec3{normal_world_from_grid * glm::vec4{0.0f, 1.0f, 0.0f, 0.0f}};
    const glm::vec3 unit_normal_in_world   = glm::normalize(normal_in_world);
    return unit_normal_in_world;
}

auto Grid::tangent_in_world() const -> glm::vec3
{
    const glm::mat4 world_from_grid_      = world_from_grid();
    const glm::vec3 tangent_in_world      = glm::vec3{world_from_grid_ * glm::vec4{0.0f, 0.0f, 1.0f, 0.0f}};
    const glm::vec3 unit_tangent_in_world = glm::normalize(tangent_in_world);
    return unit_tangent_in_world;
}

auto Grid::bitangent_in_world() const -> glm::vec3
{
    const glm::mat4 world_from_grid_        = world_from_grid();
    const glm::vec3 bitangent_in_world      = glm::vec3{world_from_grid_ * glm::vec4{1.0f, 0.0f, 0.0f, 0.0f}};
    const glm::vec3 unit_bitangent_in_world = glm::normalize(bitangent_in_world);
    return unit_bitangent_in_world;
}

auto Grid::intersect_ray(const Grid_frame& frame, const Grid_config& config, const glm::vec3& ray_origin_in_world, const glm::vec3& ray_direction_in_world) const -> std::optional<glm::vec3>
{
    if (!m_intersect_enable) {
        return {};
    }

    const glm::vec3 ray_origin_in_grid    = glm::vec3{frame.grid_from_world * glm::vec4{ray_origin_in_world,    1.0f}};
    const glm::vec3 ray_direction_in_grid = glm::vec3{frame.grid_from_world * glm::vec4{ray_direction_in_world, 0.0f}};
    const auto intersection = erhe::math::intersect_plane<float>(
        glm::vec3{0.0f, 1.0f, 0.0f},
        glm::vec3{0.0f, 0.0f, 0.0f},
        ray_origin_in_grid,
        ray_direction_in_grid
    );
    if (!intersection.has_value() || intersection.value() < 0.0f) {
        return {};
    }
    const glm::vec3 position_in_grid = ray_origin_in_grid + intersection.value() * ray_direction_in_grid;

    // Cell count 0 leaves the intersection region unbounded
    if (config.cell_count > 0) {
        const float extent = config.cell_size * static_cast<float>(config.cell_count);
        if ((std::abs(position_in_grid.x) > extent) || (std::abs(position_in_grid.z) > extent)) {
            return {};
        }
    }

    return glm::vec3{
        frame.world_from_grid * glm::vec4{position_in_grid, 1.0}
    };
}

auto Grid::get_frame() const -> Grid_frame
{
    return Grid_frame{.world_from_grid = world_from_grid(), .grid_from_world = grid_from_world()};
}

namespace {

// The signed world axis v runs along, when it does (zero vector otherwise).
auto get_world_axis(const glm::vec3& v) -> glm::vec3
{
    const glm::vec3 unit = glm::normalize(v);
    for (int i = 0; i < 3; ++i) {
        if (std::abs(unit[i]) > (1.0f - 1.0e-4f)) {
            glm::vec3 axis{0.0f};
            axis[i] = (unit[i] > 0.0f) ? 1.0f : -1.0f;
            return axis;
        }
    }
    return glm::vec3{0.0f};
}

}

auto Grid::get_view_frame(const erhe::scene::Camera* const camera) const -> Grid_frame
{
    if ((camera == nullptr) || (m_plane_type == Grid_plane_type::Node)) {
        return get_frame();
    }
    const erhe::scene::Projection* const projection = camera->projection();
    if ((projection == nullptr) || !projection->is_orthographic()) {
        return get_frame();
    }
    const glm::mat4 world_from_camera = camera->world_from_node();
    const glm::vec3 right = get_world_axis(glm::vec3{world_from_camera[0]});
    const glm::vec3 up    = get_world_axis(glm::vec3{world_from_camera[1]});
    const glm::vec3 back  = get_world_axis(glm::vec3{world_from_camera[2]});
    const glm::vec3 zero{0.0f};
    if ((right == zero) || (up == zero) || (back == zero)) {
        return get_frame();
    }
    const glm::vec3 grid_x = right;
    const glm::vec3 grid_y = back; // normal, towards the camera
    const glm::vec3 grid_z = -up;  // labels draw glyph up along grid -z
    const glm::vec4 origin = world_from_grid() * glm::vec4{0.0f, 0.0f, 0.0f, 1.0f};
    const glm::mat4 view_world_from_grid{glm::vec4{grid_x, 0.0f}, glm::vec4{grid_y, 0.0f}, glm::vec4{grid_z, 0.0f}, origin};
    return Grid_frame{
        .world_from_grid = view_world_from_grid,
        .grid_from_world = glm::inverse(view_world_from_grid),
        .label_sign      = glm::vec2{grid_x.x + grid_x.y + grid_x.z, grid_z.x + grid_z.y + grid_z.z}
    };
}

}
