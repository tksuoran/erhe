#pragma once

#include "level/kit_handle_drag_input.hpp"
#include "scene/analytic_hover_provider.hpp"
#include "tools/mesh_component_selection.hpp"
#include "tools/mesh_frame_overlay.hpp"
#include "tools/tool.hpp"

#include "erhe_message_bus/message_bus.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace erhe::commands { class Commands; }
namespace erhe::scene    { class Mesh; class Xformable; using Node = Xformable; }

namespace editor {

class App_message_bus;
struct Hover_scene_view_message;
class Viewport_scene_view;

// Hovers and drags the tip of a normal, tangent or bitangent drawn in the component modes (doc/editor/transform.md "Tip drag"),
// and the disc of a frame gizmo as the tip of a normal as long as the gizmo's radius ("Frame gizmos").
class Mesh_frame_tip_tool
    : public Tool
    , public Analytic_hover_provider
    , private IKit_handle_drag
{
public:
    static constexpr int   c_priority {4};
    static constexpr float c_grab_radius{12.0f}; // pixels, that of the point handles and the discs

    // The vector of a tip, by value: the overlay's lists change under it.
    class Tip
    {
    public:
        std::weak_ptr<erhe::scene::Mesh> mesh;
        std::size_t                      primitive_index{0};
        std::vector<GEO::index_t>        corners;
        Frame_vector_kind                kind           {Frame_vector_kind::normal};
        Frame_vector_strength            strength       {Frame_vector_strength::other};
        glm::vec3                        start          {0.0f}; // world space
        glm::vec3                        tip            {0.0f};
        glm::vec3                        normal         {0.0f};
        std::optional<Frame_gizmo_id>    disc;                  // of a gizmo; none: the tip of a line
    };

    Mesh_frame_tip_tool(erhe::commands::Commands& commands, App_context& context, App_message_bus& app_message_bus, Tools& tools);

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
    [[nodiscard]] auto is_analytic_drag_held(const Scene_view& scene_view) const -> bool override;
    void clear_analytic_hover(Scene_view& scene_view) override;

    // The pointer is on a tip, or drags one: the hovered component stays the one the vector belongs to.
    [[nodiscard]] auto is_on_tip     () const -> bool;
    [[nodiscard]] auto is_dragging   () const -> bool;
    [[nodiscard]] auto get_tip       () const -> const Tip*; // the dragged one, else the hovered one; null for none
    [[nodiscard]] auto get_turn_angle() const -> float;      // radians, of the drag
    [[nodiscard]] auto get_hot_disc    (const Scene_view& scene_view) const -> std::optional<Frame_gizmo_id>; // hovered or dragged: drawn here
    [[nodiscard]] auto get_dragged_disc(const Scene_view& scene_view) const -> std::optional<Frame_gizmo_id>;
    [[nodiscard]] auto get_dragged_length() const -> std::optional<float>; // of the dragged vector, that of the press

private:
    enum class Sphere_side : unsigned int
    {
        front = 0, // toward the camera
        back
    };

    class Aim_ray
    {
    public:
        [[nodiscard]] auto operator==(const Aim_ray&) const -> bool = default;

        glm::dvec3 origin         {0.0};
        glm::dvec3 direction      {0.0}; // unit
        bool       is_orthographic{false};
    };

    class Press
    {
    public:
        Viewport_scene_view* view       {nullptr};
        Tip                  tip;
        glm::vec2            grab_offset{0.0f}; // from the pointer to the tip, in the viewport
        bool                 is_shift   {false};
        std::optional<std::vector<Mesh_component_entry>> selection_before; // when the drag selected the vector's element
    };

    class Drag
    {
    public:
        glm::dvec3             start_direction{0.0};
        glm::dvec3             normal         {0.0}; // the axis of a twist
        double                 length         {0.0};
        Sphere_side            side           {Sphere_side::front};
        bool                   is_edge_on     {false}; // a twist whose plane the view looks along
        glm::dvec3             axis           {0.0};   // of the last turn
        double                 angle          {0.0};
        std::optional<Aim_ray> last_ray;
        bool                   last_snap      {false};
    };

    // Implements IKit_handle_drag
    [[nodiscard]] auto on_drag_ready      () -> bool override;
    [[nodiscard]] auto on_drag            (Kit_pointer_motion motion) -> bool override;
    void               on_drag_released   () override;
    auto               cancel_pointer_drag() -> bool override;

    void on_hover_scene_view(Hover_scene_view_message& message);
    [[nodiscard]] auto begin_drag      () -> bool;
    [[nodiscard]] auto begin_turn      () -> bool; // selects the vector's element first when it is not selected
    void restore_selection();                      // the one from before begin_turn()
    [[nodiscard]] auto is_press_selected() const -> bool; // some corner of the vector is
    void step_drag        ();
    [[nodiscard]] auto get_aim_ray() const -> std::optional<Aim_ray>;
    [[nodiscard]] static auto aim_at_sphere(const Aim_ray& ray, const glm::dvec3& center, double radius, Sphere_side side) -> glm::dvec3;
    // The direction from the vector's start to the pointer; none where the pointer says nothing.
    [[nodiscard]] auto get_aimed_direction(const Aim_ray& ray) const -> std::optional<glm::dvec3>;
    [[nodiscard]] auto is_twist() const -> bool;
    [[nodiscard]] auto is_snapping() const -> bool;
    void render_vector(const Render_context& context, const erhe::scene::Node& camera_node, const Tip& tip);
    void render_disc  (const Render_context& context, const Tip& tip);

    std::optional<Frame_pick> m_last_pick;  // what m_found was picked with
    Tip                     m_found;        // under the pointer; the capacity of its corners is kept
    bool                    m_is_found{false};
    std::uint64_t           m_gizmo_pick_count{0}; // of Mesh_frame_gizmo_tool, at that pick
    const Scene_view*       m_hover_view{nullptr}; // compared only; null while a gizmo handle or ring has the pointer
    std::optional<Press>    m_press;        // from the press on a tip to the release
    std::optional<Drag>     m_drag;         // from the first motion

    std::string                      m_text; // scratch
    std::vector<erhe::renderer::Dot> m_dots; // scratch

    Kit_handle_drag_command        m_drag_command;
    Kit_handle_cancel_drag_command m_cancel_drag_command;

    erhe::message_bus::Subscription<Hover_scene_view_message> m_hover_scene_view_subscription;
};

} // namespace editor
