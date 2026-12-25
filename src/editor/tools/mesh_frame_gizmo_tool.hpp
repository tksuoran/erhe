#pragma once

#include "level/kit_handle_drag_input.hpp"
#include "scene/analytic_hover_provider.hpp"
#include "tools/mesh_frame_overlay.hpp"
#include "tools/tool.hpp"
#include "transform/protractor.hpp"

#include "erhe_message_bus/message_bus.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace erhe::commands { class Commands; }

namespace editor {

class App_message_bus;
struct Hover_scene_view_message;
class Viewport_scene_view;

// Hovers and drags the rings of the gizmos on selected normals, and keeps which of them is large (doc/editor/transform.md
// "Frame gizmos"). Mesh_frame_tip_tool drags the spheres.
class Mesh_frame_gizmo_tool
    : public Tool
    , public Analytic_hover_provider
    , private IKit_handle_drag
{
public:
    static constexpr int c_priority{4};

    // A ring or sphere by value: the overlay's lists change under it.
    class Part
    {
    public:
        std::weak_ptr<erhe::scene::Mesh> mesh;
        std::vector<GEO::index_t>        corners;
        Frame_gizmo                      gizmo;    // its corners are empty
        Frame_gizmo_part_kind            kind    {Frame_gizmo_part_kind::ring};
        Frame_vector_kind                axis    {Frame_vector_kind::normal};
        glm::vec3                        position{0.0f}; // on the ring or the sphere, at the pointer
    };

    Mesh_frame_gizmo_tool(erhe::commands::Commands& commands, App_context& context, App_message_bus& app_message_bus, Tools& tools);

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

    // The pointer is on a ring, or drags one; in the view, where it hides the components from the pointer as the sphere does.
    [[nodiscard]] auto is_on_ring       () const -> bool;
    [[nodiscard]] auto is_on_ring       (const Scene_view& scene_view) const -> bool;
    [[nodiscard]] auto is_dragging      () const -> bool;
    [[nodiscard]] auto get_ring         () const -> const Part*;                  // the dragged one, turned, else the hovered one; null for none
    [[nodiscard]] auto get_turn_angle   () const -> float;                        // radians, of the drag
    [[nodiscard]] auto get_dragged_gizmo() const -> std::optional<Frame_gizmo_id>; // its rings are drawn here in place of the overlay
    // The one the pointer is over in the view, by the last pick, or drags by a ring or the sphere.
    [[nodiscard]] auto get_large_gizmo  (const Scene_view& scene_view) const -> std::optional<Frame_gizmo_id>;
    // The radius a dragged gizmo keeps, by a ring or the sphere.
    [[nodiscard]] auto get_held_radius  (const Scene_view& scene_view) const -> std::optional<float>;
    // The sphere under the pointer, whether or not a handle of the transform gizmo has the pointer; null for none.
    [[nodiscard]] auto get_sphere       (const Scene_view& scene_view) const -> const Part*;
    [[nodiscard]] auto get_pick_count   () const -> std::uint64_t; // changes with the sphere

private:
    class Press
    {
    public:
        Viewport_scene_view* view{nullptr};
        Part                 ring;
        Kit_handle_pointer   pointer;
        glm::mat3            start_axes   {1.0f};
        glm::vec3            axis         {0.0f}; // of the turn
        glm::vec3            side         {0.0f}; // from the center to where the ring was grabbed
        float                initial_twist{0.0f}; // of the frame about the axis
        bool                 is_shift     {false};
        bool                 is_dragged   {false}; // the pointer has moved, and the edit runs
        float                angle        {0.0f};  // radians, snapped
    };

    // Implements IKit_handle_drag
    [[nodiscard]] auto on_drag_ready      () -> bool override;
    [[nodiscard]] auto on_drag            (Kit_pointer_motion motion) -> bool override;
    void               on_drag_released   () override;
    auto               cancel_pointer_drag() -> bool override;

    void on_hover_scene_view(Hover_scene_view_message& message);
    [[nodiscard]] auto begin_drag     () -> bool;
    [[nodiscard]] auto is_frame_turn  (Frame_vector_kind axis) const -> bool; // the tangents turn with the normals
    void step_drag         (Kit_pointer_motion motion);
    void pick              (const Frame_pick& pick);
    void leave             (const Scene_view& scene_view); // nothing is under the pointer; the large gizmo stays
    void forget            ();                             // no gizmo is large
    void render_rings      (const Render_context& context, const Part& ring);
    void render_protractor (const Render_context& context);
    void render_description(const Render_context& context, const Part& ring);

    std::optional<Frame_pick> m_last_pick;         // what m_found was picked with
    Part                      m_found;             // under the pointer; the capacity of its corners is kept
    bool                      m_is_found{false};
    std::uint64_t             m_pick_count{0};
    const Scene_view*         m_hover_view{nullptr}; // of a hovered ring, compared only; null while a handle of the transform gizmo has the pointer
    const Scene_view*         m_sphere_view{nullptr}; // of a hovered sphere, compared only
    std::optional<Frame_gizmo_id> m_large;
    const Scene_view*         m_large_view{nullptr}; // compared only
    std::optional<Press>      m_press;             // from the press on a ring to the release

    Protractor_renderer               m_protractor_renderer;
    std::vector<erhe::renderer::Line> m_lines;     // scratch
    std::string                       m_text;      // scratch

    Kit_handle_drag_command        m_drag_command;
    Kit_handle_cancel_drag_command m_cancel_drag_command;

    erhe::message_bus::Subscription<Hover_scene_view_message> m_hover_scene_view_subscription;
};

} // namespace editor
