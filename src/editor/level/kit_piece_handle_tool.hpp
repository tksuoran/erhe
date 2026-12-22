#pragma once

#include "level/kit_parameter_handle.hpp"
#include "level/kit_shape.hpp"
#include "scene/analytic_hover_provider.hpp"
#include "tools/tool.hpp"

#include "erhe_message_bus/message_bus.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct Debug_visualizations_style;

namespace erhe::scene {
    class Camera;
    class Mesh;
}

namespace editor {

class App_message_bus;
struct Close_scene_message;
struct Items_removed_message;
class Kit_layout_changed_message;
struct Mesh_geometry_changed_message;
struct Selection_message;

// Shows and picks the parameter handles of the selected kit piece (doc/editor/level_tools.md "Parameter handles").
class Kit_piece_handle_tool
    : public Tool
    , public Analytic_hover_provider
{
public:
    static constexpr int   c_priority          {4};
    static constexpr float c_face_pick_pixels  {12.0f}; // the least width of a face handle's pick area
    static constexpr float c_line_pick_pixels  {8.0f};  // the reach of the pick around a line handle's bar
    static constexpr float c_face_size_limit   {0.6f};  // of the face's shorter side
    static constexpr float c_min_direction_sine{0.17f}; // 10 degrees: a handle nearer to the line of sight is not shown

    Kit_piece_handle_tool(App_context& context, App_message_bus& app_message_bus, Tools& tools);

    // Implements Tool
    void tool_render(const Render_context& context) override;

    // Implements Analytic_hover_provider
    [[nodiscard]] auto get_analytic_hover_name () const -> const std::string& override;
    [[nodiscard]] auto get_analytic_hover_merge() const -> Analytic_hover_merge override;
    [[nodiscard]] auto pick_analytic_hover(
        Scene_view& scene_view,
        glm::vec3   ray_origin,
        glm::vec3   ray_direction
    ) -> std::optional<Hover_entry> override;
    void clear_analytic_hover(Scene_view& scene_view) override;

    [[nodiscard]] auto get_target        () const -> std::shared_ptr<erhe::scene::Mesh>; // null when no handles are shown
    [[nodiscard]] auto get_hovered_handle() const -> std::optional<std::size_t>;         // index into Kit_shape_definition::handles
    [[nodiscard]] auto get_dragged_handle() const -> std::optional<std::size_t>;
    // The handles the view draws and picks (cleared, then filled).
    void get_shown_handles(Scene_view& scene_view, std::vector<std::size_t>& out_handles) const;

private:
    // The eye of a view; every ray of an orthographic one is parallel to back.
    class View_eye
    {
    public:
        explicit View_eye(const erhe::scene::Camera& camera);

        [[nodiscard]] auto get_to_eye(const glm::vec3& position) const -> glm::vec3; // unit

        glm::vec3 position    {0.0f};
        glm::vec3 back        {0.0f}; // unit
        bool      orthographic{false};
    };

    // A handle in world space, sized for one view; drawing and pick share it.
    class View_handle
    {
    public:
        std::size_t     index          {0};
        Kit_handle_kind kind           {Kit_handle_kind::face};
        glm::vec3       grip           {0.0f};
        glm::vec3       direction      {0.0f}; // unit
        glm::vec3       start          {0.0f}; // line
        glm::vec3       side_u         {0.0f}; // unit: a face rectangle's sides, a line bar's direction
        glm::vec3       side_v         {0.0f}; // face
        glm::vec3       face_u         {0.0f}; // face: half of the piece's whole side
        glm::vec3       face_v         {0.0f};
        float           half_size      {0.0f}; // full, as hovered and picked
        float           idle_half_size {0.0f};
        float           world_per_pixel{0.0f}; // at the grip
        glm::vec3       pull           {0.0f}; // toward the eye: a handle lies on the mesh, its lines are drawn before it
    };

    void update_target     ();
    void on_items_removed  (const Items_removed_message& message);
    void on_close_scene    (const Close_scene_message& message);
    void set_target        (const std::shared_ptr<erhe::scene::Mesh>& target);
    // The target when the view shows its handles, else null.
    [[nodiscard]] auto get_target_in_view(Scene_view& scene_view) const -> std::shared_ptr<erhe::scene::Mesh>;
    [[nodiscard]] auto make_view_handle(
        const Scene_view&          scene_view,
        const View_eye&            eye,
        const glm::mat4&           world_from_node,
        const Kit_handle_shape&    handle_shape
    ) const -> std::optional<View_handle>;

    std::weak_ptr<erhe::scene::Mesh> m_target;
    Kit_parameter_values             m_values;        // what the target shows
    std::vector<Kit_handle_shape>    m_handle_shapes; // at m_values, in the target's frame

    class Hovered
    {
    public:
        const Scene_view* scene_view{nullptr}; // compared only, never dereferenced
        std::size_t       index     {0};
    };
    std::optional<Hovered> m_hovered;

    erhe::message_bus::Subscription<Selection_message>             m_selection_subscription;
    erhe::message_bus::Subscription<Mesh_geometry_changed_message> m_mesh_geometry_changed_subscription;
    erhe::message_bus::Subscription<Kit_layout_changed_message>    m_kit_layout_changed_subscription;
    erhe::message_bus::Subscription<Items_removed_message>         m_items_removed_subscription;
    erhe::message_bus::Subscription<Close_scene_message>           m_close_scene_subscription;
};

} // namespace editor
