#pragma once

#include "level/kit_parameter_handle.hpp"

#include "erhe_commands/command.hpp"

#include <glm/glm.hpp>

#include <optional>
#include <string>

namespace erhe::commands { class Commands; }

// The pointer drag of a viewport handle, whatever the handle sets (doc/editor/level_tools.md "Parameter handles").
namespace editor {

class App_context;
class Headset_view;
class Scene_view;
class Tool;

enum class Kit_pointer_motion : unsigned int {
    still = 0,
    moved
};

// What a tool with handles does with the press on a hovered one, the motion, the release and Escape.
class IKit_handle_drag
{
public:
    virtual ~IKit_handle_drag() noexcept = default;

    [[nodiscard]] virtual auto on_drag_ready      () -> bool = 0; // false: nothing under the pointer drags
    [[nodiscard]] virtual auto on_drag            (Kit_pointer_motion motion) -> bool = 0; // false: the drag has ended
    virtual void               on_drag_released   () = 0;
    virtual auto               cancel_pointer_drag() -> bool = 0; // false when none runs
};

class Kit_handle_drag_command : public erhe::commands::Command
{
public:
    Kit_handle_drag_command(erhe::commands::Commands& commands, const std::string& name, IKit_handle_drag& drag);
    void try_ready          () override;
    auto try_call           () -> bool override; // XR: once per frame, the controller has no motion events
    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;
    void on_inactive        () override;

private:
    [[nodiscard]] auto drag(Kit_pointer_motion motion) -> bool;

    IKit_handle_drag& m_drag;
};

class Kit_handle_cancel_drag_command : public erhe::commands::Command
{
public:
    Kit_handle_cancel_drag_command(erhe::commands::Commands& commands, const std::string& name, IKit_handle_drag& drag);
    auto try_call() -> bool override;

private:
    IKit_handle_drag& m_drag;
};

// The commands of one tool, "<tool_name>.drag" and "<tool_name>.cancel_drag", bound to the mouse, Escape and the XR controller.
class Kit_handle_drag_commands
{
public:
    Kit_handle_drag_commands(erhe::commands::Commands& commands, Headset_view& headset_view, Tool& tool, const std::string& tool_name, IKit_handle_drag& drag);

private:
    Kit_handle_drag_command             m_drag_command;
    Kit_handle_cancel_drag_command      m_cancel_drag_command;
    erhe::commands::Redirect_command    m_drag_redirect_update_command;
    erhe::commands::Drag_enable_command m_drag_enable_command;
};

// The geometry of a pointer drag along a direction, fixed at the press.
class Kit_handle_pointer
{
public:
    // 3 degrees: a drag step nearer to the direction's vanishing point is not taken, a pixel there being a large part of the
    // distance to the handle. Below c_kit_handle_min_direction_sine, so a handle that is only just shown still drags both ways.
    static constexpr float c_min_drag_sine{0.05f};

    Kit_handle_pointer(Scene_view& scene_view, const glm::vec3& grab, const glm::vec3& unit_direction);

    void begin(const App_context& context); // once the tool has this drag: it updates the hover, which asks the tool

    enum class Step : unsigned int {
        none = 0, // the pointer and the modifiers are as before, or the drag has not moved yet
        taken
    };
    [[nodiscard]] auto step          (const App_context& context, Kit_pointer_motion motion) -> Step;
    [[nodiscard]] auto has_moved     () const -> bool;
    [[nodiscard]] auto get_scene_view() const -> Scene_view&;
    [[nodiscard]] auto get_motion    () const -> float;     // meters along the direction since the press
    [[nodiscard]] auto get_point     () const -> glm::vec3; // world: the grabbed point where the drag has it
    [[nodiscard]] auto is_alt_held   () const -> bool;
    // The Move tool's snap, its switch or Ctrl held.
    [[nodiscard]] auto get_snap      (const App_context& context) const -> Kit_handle_drag_options;

private:
    // What a step depends on: the pointer and the modifiers.
    class Sample
    {
    public:
        [[nodiscard]] auto operator==(const Sample&) const -> bool = default;

        glm::vec3 position {0.0f}; // in the viewport; XR: the control ray's origin
        glm::vec3 direction{0.0f}; // XR: the control ray's direction
        bool      control  {false};
        bool      alt      {false};
    };
    [[nodiscard]] auto read   (const App_context& context) const -> Sample;
    [[nodiscard]] auto measure() const -> std::optional<float>; // along the direction, from the grab point

    Scene_view* m_scene_view;
    glm::vec3   m_grab;
    glm::vec3   m_direction;
    float       m_origin{0.0f}; // the pointer along the direction from the grab point, where the motion starts
    float       m_offset{0.0f}; // and now
    Sample      m_sample;       // of the last step
    bool        m_moved{false};
};

// Whether the view shows viewport handles: its Parameter Handles switch, and no brush or mesh component mode in the way.
[[nodiscard]] auto shows_kit_handles(const App_context& context, const Scene_view& scene_view) -> bool;

} // namespace editor
