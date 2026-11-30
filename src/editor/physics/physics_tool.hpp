#pragma once

#include "tools/tool.hpp"
#include "physics/physics_drag_constraint.hpp"
#include "scene/node_raytrace.hpp"

#include "erhe_physics/irigid_body.hpp"
#include "erhe_commands/command.hpp"
#include "app_message.hpp"
#include "erhe_message_bus/message_bus.hpp"

#include <glm/glm.hpp>

#include <memory>

namespace erhe {
    class Item_host;
}
namespace erhe::physics {
    class IConstraint;
    class IRigid_body;
    class IWorld;
}
namespace erhe::raytrace {
    class IScene;
}
namespace erhe::scene {
    class Mesh;
}

namespace editor {

class App_message_bus;
struct Hover_scene_view_message;
class Headset_view;
class Icon_set;
class Node_physics_entry;
class Physics_tool;
class Scene_root;

enum class Physics_tool_mode : int {
    Drag = 0,
    Push = 1,
    Pull = 2
};

class Physics_tool_drag_command : public erhe::commands::Command
{
public:
    Physics_tool_drag_command(erhe::commands::Commands& commands, App_context& context);
    void try_ready  () override;
    auto try_call   () -> bool override;
    void on_inactive() override;

private:
    App_context& m_context;
};

class Physics_tool : public Tool
{
public:
    static constexpr int c_priority{2};

    Physics_tool(
        erhe::commands::Commands& commands,
        App_context&              context,
        App_message_bus&          app_message_bus,
        Headset_view&             headset_view,
        Icon_set&                 icon_set,
        Tools&                    tools
    );
    ~Physics_tool() noexcept override;

    // Implements Tool
    void handle_priority_update(int old_priority, int new_priority) override;
    void tool_render    (const Render_context& context)             override;
    void tool_properties(erhe::imgui::Imgui_window&)                override;

    // Public API
    auto acquire_target() -> bool;
    void release_target();

    // A Drag mode drag run from code (the MCP physics_drag tool) through the
    // same drag start, per-frame goal and release as a right-drag: grab
    // mesh's rigid body at grab_point_in_world, move the grab point's goal
    // with step_scripted_drag() once per frame, end with release_target().
    // Refused while a pointer drag is active; a scripted drag refuses pointer
    // drags and survives hover view changes.
    auto begin_scripted_drag(
        Scene_root&                               scene_root,
        const std::shared_ptr<erhe::scene::Mesh>& mesh,
        glm::vec3                                 grab_point_in_world
    ) -> bool;
    void step_scripted_drag     (glm::vec3 goal_in_world);
    [[nodiscard]] auto is_scripted_drag_active() const -> bool;
    [[nodiscard]] auto is_target_jointed      () const -> bool;
    [[nodiscard]] auto get_drag_constraint    () const -> const Physics_drag_constraint&;

    [[nodiscard]] auto get_mode() const -> Physics_tool_mode;
    void set_mode(Physics_tool_mode value);

    auto on_drag_ready() -> bool;
    auto on_drag      () -> bool;

    // Cached reference, for the MCP get_editor_references query
    // (doc/editor/import_undo_reference_clearing.md).
    [[nodiscard]] auto get_last_target_mesh() const -> const std::shared_ptr<erhe::scene::Mesh>&;
private:
    // The hovered viewport's scene steps (App_scenes::is_simulating()): the setting is on or the scene plays.
    [[nodiscard]] auto is_hovered_scene_simulating() const -> bool;
    // Shared drag start of the right-drag and the scripted drag.
    auto begin_drag(
        Scene_root&                               scene_root,
        const std::shared_ptr<erhe::scene::Mesh>& target_mesh,
        glm::vec3                                 grab_position_in_world
    ) -> bool;
    // Moves the drag point toward m_goal_position_in_world (the grab point's
    // goal) and applies the per-frame velocity damping of unjointed drags.
    void apply_drag_goal();

    void on_message(Hover_scene_view_message& message);
    void tool_hover(Scene_view* scene_view);
    // Scene close: release a drag of the closing scene's content and drop
    // the last-target cache when the closing scene hosts it (write-only debug
    // state; it would keep the dead scene's mesh alive).
    void on_close_scene(erhe::Item_host* closing_host);
    // Content removed without a scene closing (undo of a glTF import):
    // release the drag / drop the reference when it names a removed item.
    void on_items_removed(const Removed_items& removed);

    erhe::message_bus::Subscription<Hover_scene_view_message> m_hover_scene_view_subscription;
    erhe::message_bus::Subscription<Close_scene_message>      m_close_scene_subscription;
    erhe::message_bus::Subscription<Items_removed_message> m_items_removed_subscription;

    // Commands
    Physics_tool_drag_command                 m_drag_command;
#if defined(ERHE_XR_LIBRARY_OPENXR)
    erhe::commands::Redirect_command          m_drag_redirect_update_command;
    erhe::commands::Drag_enable_float_command m_drag_enable_command;
#endif

    Physics_tool_mode                           m_mode       {Physics_tool_mode::Drag};
    erhe::physics::Motion_mode                  m_motion_mode{erhe::physics::Motion_mode::e_kinematic_physical};

    std::shared_ptr<erhe::scene::Mesh>          m_hover_mesh;
    std::shared_ptr<erhe::scene::Mesh>          m_target_mesh;
    std::shared_ptr<erhe::scene::Mesh>          m_last_target_mesh;
    float                                       m_target_distance                 {1.0f};
    glm::vec3                                   m_grab_position_in_node           {0.0f, 0.0f, 0.0f}; // Where object drag started in local node space
    glm::vec3                                   m_grab_position_in_collision_shape{0.0f, 0.0f, 0.0f}; // Where object drag started in local node space
    glm::vec3                                   m_grab_position_world             {0.0f, 0.0f, 0.0f}; // Where object drag started in world space
    glm::vec3                                   m_goal_position_in_world          {0.0f, 0.0f, 0.0f}; // Goal position for the grab point in world space
    // A body held by a live joint: pulled at its center of mass by the
    // bounded jointed-body spring, without the tool's body overrides.
    bool                                        m_target_jointed                  {false};
    glm::vec3                                   m_center_of_mass_in_node          {0.0f, 0.0f, 0.0f};
    bool                                        m_overrides_applied               {false};
    bool                                        m_scripted_drag                   {false};

    erhe::physics::IWorld*                      m_physics_world{nullptr};
    Physics_drag_constraint                     m_drag_constraint;

    float m_force_distance          {1.0f};

    float m_frequency               {0.00f};
    float m_damping                 {1.00f};
    float m_tau                     {0.001f};
    float m_impulse_clamp           {1.00f};
    float m_depth                   {0.00f}; // TODO requires transform for mouse position 0.0 = surface, 1.0 = center of gravity
    float m_override_linear_damping {0.90f};
    float m_override_angular_damping{0.90f};
    float m_override_friction_value {0.01f};
    float m_override_gravity_value  {0.40f};
    bool  m_override_gravity_enable {true};
    bool  m_override_friction_enable{true};
    bool  m_override_damping_enable {true};
    bool  m_extra_damping_enable    {true};
    float m_extra_linear_damping    {0.2f};
    float m_extra_angular_damping   {0.2f};

    float m_original_linear_damping {0.00f};
    float m_original_angular_damping{0.00f};
    float m_original_friction       {0.00f};
    float m_original_gravity        {1.00f};

    glm::vec3 m_to_end_direction  {0.0f};
    glm::vec3 m_to_start_direction{0.0f};
    float     m_target_mesh_size  {0.0f};

    bool          m_show_drag_body{true};
    Ray_hit_style m_ray_hit_style{
        .ray_color     = glm::vec4{1.0f, 0.0f, 1.0f, 1.0f},
        .ray_thickness = 3.0f,
        .ray_length    = 1.0f,
        .hit_color     = glm::vec4{0.8f, 0.2f, 0.8f, 0.75f},
        .hit_thickness = 2.0f,
        .hit_size      = 0.25f
    };
};

}
