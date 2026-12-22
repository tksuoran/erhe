#pragma once

#include "level/kit_parameter_handle.hpp"
#include "level/kit_shape.hpp"
#include "scene/analytic_hover_provider.hpp"
#include "tools/tool.hpp"

#include "erhe_commands/command.hpp"
#include "erhe_message_bus/message_bus.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct Debug_visualizations_style;

namespace erhe::commands { class Commands; }
namespace erhe::scene {
    class Camera;
    class Mesh;
}

namespace editor {

class App_message_bus;
struct Close_scene_message;
class Headset_view;
struct Hover_scene_view_message;
struct Items_removed_message;
class Kit_layout_changed_message;
struct Mesh_component_mode_changed_message;
struct Mesh_geometry_changed_message;
struct Selection_message;
struct Tool_select_message;

enum class Kit_pointer_motion : unsigned int {
    still = 0,
    moved
};

// The press on a hovered handle, the motion and the release.
class Kit_piece_handle_drag_command : public erhe::commands::Command
{
public:
    Kit_piece_handle_drag_command(erhe::commands::Commands& commands, App_context& context);
    void try_ready          () override;
    auto try_call           () -> bool override; // XR: once per frame, the controller has no motion events
    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;
    void on_inactive        () override;

private:
    [[nodiscard]] auto drag(Kit_pointer_motion motion) -> bool;

    App_context& m_context;
};

// Escape during a pointer drag.
class Kit_piece_handle_cancel_drag_command : public erhe::commands::Command
{
public:
    Kit_piece_handle_cancel_drag_command(erhe::commands::Commands& commands, App_context& context);
    auto try_call() -> bool override;

private:
    App_context& m_context;
};

// Shows, picks and drags the parameter handles of the selected kit piece (doc/editor/level_tools.md "Parameter handles").
class Kit_piece_handle_tool
    : public Tool
    , public Analytic_hover_provider
{
public:
    static constexpr int   c_priority          {4};
    static constexpr float c_face_pick_pixels  {12.0f}; // the least width of a face handle's pick area
    static constexpr float c_line_pick_pixels  {8.0f};  // the reach of the pick around a line handle's bar
    static constexpr float c_face_size_limit   {0.6f};  // of the side's shorter half; the room from the grip to its edges also limits
    static constexpr float c_min_direction_sine{0.17f}; // 10 degrees: a handle nearer to the line of sight is not shown
    // 3 degrees: a drag step nearer to the direction's vanishing point is not taken, a pixel there being a large part of the
    // distance to the piece. Below the limit above, so a handle that is only just shown still drags both ways.
    static constexpr float c_min_drag_sine     {0.05f};

    Kit_piece_handle_tool(
        erhe::commands::Commands& commands,
        App_context&              context,
        App_message_bus&          app_message_bus,
        Headset_view&             headset_view,
        Tools&                    tools
    );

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
    // The readout's texts (cleared, then filled) and its handle, the dragged one, else the hovered one; the change only during a drag.
    [[nodiscard]] auto get_readout(std::string& out_value, std::string& out_change) const -> std::optional<std::size_t>;

    // The pointer drag, through the handle drag of Level_kits.
    [[nodiscard]] auto on_drag_ready      () -> bool;
    [[nodiscard]] auto on_drag            (Kit_pointer_motion motion) -> bool; // false: the drag has ended
    void               on_drag_released   ();
    auto               cancel_pointer_drag() -> bool; // false when none runs
    // A view's Parameter Handles switch changed: a pointer drag whose view shows the handles no more is cancelled.
    void               on_handles_hidden  ();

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
        glm::vec3       face           {0.0f}; // face: the center of the piece's whole side
        glm::vec3       face_u         {0.0f}; // and its halves
        glm::vec3       face_v         {0.0f};
        glm::vec2       half_sizes     {0.0f}; // full, as hovered and picked: along side_u and side_v; a line bar's is x
        glm::vec2       idle_half_sizes{0.0f};
        float           world_per_pixel{0.0f}; // at the grip
        glm::vec3       pull           {0.0f}; // toward the eye: a handle lies on the mesh, its lines are drawn before it
    };

    void update_target     ();
    void on_items_removed  (const Items_removed_message& message);
    void on_close_scene    (const Close_scene_message& message);
    void set_target        (const std::shared_ptr<erhe::scene::Mesh>& target);
    [[nodiscard]] auto find_handle_shape(std::size_t handle_index) const -> const Kit_handle_shape*; // null when it does not apply at the values
    // The target when the view shows its handles, else null.
    [[nodiscard]] auto get_target_in_view(Scene_view& scene_view) const -> std::shared_ptr<erhe::scene::Mesh>;
    [[nodiscard]] auto make_view_handle(
        const Scene_view&          scene_view,
        const View_eye&            eye,
        const glm::mat4&           world_from_node,
        const Kit_handle_shape&    handle_shape
    ) const -> std::optional<View_handle>;

    // What a step depends on: the pointer and the modifiers.
    class Pointer_sample
    {
    public:
        [[nodiscard]] auto operator==(const Pointer_sample&) const -> bool = default;

        glm::vec3 position {0.0f}; // in the viewport; XR: the control ray's origin
        glm::vec3 direction{0.0f}; // XR: the control ray's direction
        bool      control  {false};
        bool      alt      {false};
    };

    // The gesture's geometry, fixed at the press; its values are in Level_kits' handle drag.
    class Pointer_drag
    {
    public:
        Scene_view*    scene_view{nullptr};
        glm::vec3      grab      {0.0f}; // world
        glm::vec3      direction {0.0f}; // world, unit
        float          origin    {0.0f}; // the pointer along the direction from the grab point, where the motion starts
        float          offset    {0.0f}; // and now
        Pointer_sample sample;           // of the last step
        bool           moved     {false};
    };

    [[nodiscard]] auto is_pointer_drag_live() const -> bool;
    [[nodiscard]] auto read_pointer        (Scene_view& scene_view) const -> Pointer_sample;
    [[nodiscard]] auto measure_pointer     (const Pointer_drag& drag) const -> std::optional<float>; // along the direction, from the grab point
    [[nodiscard]] auto get_drag_options    (const Pointer_sample& sample) const -> Kit_handle_drag_options;
    void on_hover_scene_view(Hover_scene_view_message& message);
    void render_readout     (const Render_context& context, const View_handle& handle);

    std::weak_ptr<erhe::scene::Mesh> m_target;
    Kit_parameter_values             m_values;        // what the target shows
    std::vector<Kit_handle_shape>    m_handle_shapes; // at m_values, in the target's frame

    class Hovered
    {
    public:
        const Scene_view* scene_view{nullptr}; // compared only, never dereferenced
        std::size_t       index     {0};
        glm::vec3         position  {0.0f}; // on the control ray
    };
    std::optional<Hovered>      m_hovered;
    std::optional<Pointer_drag> m_pointer_drag; // from the press to the release; is_pointer_drag_live() says whether it still drags

    std::string m_readout_value; // scratch of render_readout()
    std::string m_readout_change;

    Kit_piece_handle_drag_command        m_drag_command;
    Kit_piece_handle_cancel_drag_command m_cancel_drag_command;
    erhe::commands::Redirect_command     m_drag_redirect_update_command;
    erhe::commands::Drag_enable_command  m_drag_enable_command;

    erhe::message_bus::Subscription<Selection_message>             m_selection_subscription;
    erhe::message_bus::Subscription<Mesh_geometry_changed_message> m_mesh_geometry_changed_subscription;
    erhe::message_bus::Subscription<Kit_layout_changed_message>    m_kit_layout_changed_subscription;
    erhe::message_bus::Subscription<Items_removed_message>         m_items_removed_subscription;
    erhe::message_bus::Subscription<Close_scene_message>           m_close_scene_subscription;
    erhe::message_bus::Subscription<Hover_scene_view_message>      m_hover_scene_view_subscription;
    erhe::message_bus::Subscription<Tool_select_message>           m_tool_select_subscription;
    erhe::message_bus::Subscription<Mesh_component_mode_changed_message> m_mesh_component_mode_changed_subscription;
};

} // namespace editor
