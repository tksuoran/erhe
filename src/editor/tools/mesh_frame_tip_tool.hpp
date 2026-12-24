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
namespace erhe::scene    { class Mesh; }

namespace editor {

class App_message_bus;
struct Hover_scene_view_message;
class Viewport_scene_view;

// Hovers and drags the tip of a normal, tangent or bitangent drawn in the component modes (doc/editor/transform.md "Tip drag").
class Mesh_frame_tip_tool
    : public Tool
    , public Analytic_hover_provider
    , private IKit_handle_drag
{
public:
    static constexpr int   c_priority {4};
    static constexpr float c_grab_radius{12.0f}; // pixels, that of the point handles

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
    void clear_analytic_hover(Scene_view& scene_view) override;

    // The pointer is on a tip, or drags one: the hovered component stays the one the vector belongs to.
    [[nodiscard]] auto is_on_tip     () const -> bool;
    [[nodiscard]] auto is_dragging   () const -> bool;
    [[nodiscard]] auto get_tip       () const -> const Tip*; // the dragged one, else the hovered one; null for none
    [[nodiscard]] auto get_turn_angle() const -> float;      // radians, of the drag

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

    // Everything a pick depends on. The pointer reports no change, so it is compared each frame.
    class Pick_key
    {
    public:
        [[nodiscard]] auto operator==(const Pick_key&) const -> bool = default;

        const Scene_view*    scene_view     {nullptr};
        glm::mat4            clip_from_world{1.0f};
        glm::vec3            ray_origin     {0.0f};
        glm::vec3            ray_direction  {0.0f};
        std::optional<float> content_t;
        std::uint64_t        stamp          {0};
        Draggable_tips       draggable_tips {Draggable_tips::none};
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
    [[nodiscard]] auto pick_tip        (Viewport_scene_view& view, const Pick_key& key) const -> std::optional<Frame_vector>;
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

    std::optional<Pick_key> m_last_pick;    // what m_found was picked with
    Tip                     m_found;        // under the pointer; the capacity of its corners is kept
    bool                    m_is_found{false};
    const Scene_view*       m_hover_view{nullptr}; // compared only; null while a gizmo handle has the pointer
    std::optional<Press>    m_press;        // from the press on a tip to the release
    std::optional<Drag>     m_drag;         // from the first motion

    std::string             m_text;         // scratch

    Kit_handle_drag_command        m_drag_command;
    Kit_handle_cancel_drag_command m_cancel_drag_command;

    erhe::message_bus::Subscription<Hover_scene_view_message> m_hover_scene_view_subscription;
};

} // namespace editor
