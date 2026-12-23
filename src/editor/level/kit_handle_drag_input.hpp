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

// What a pointer drag moves along in world space, fixed at the press.
class Kit_pointer_constraint
{
public:
    enum class Kind : unsigned int {
        line = 0,
        plane,
        turn // about an axis, in the plane of axis_u and axis_v
    };
    Kind      kind     {Kind::line};
    glm::vec3 direction{0.0f}; // unit: along the line, else across the plane
    float     scale    {1.0f}; // line: the motion for a meter
    glm::vec3 center   {0.0f}; // turn
    glm::vec3 axis_u   {0.0f}; // turn: the places of 0 and 90 degrees from the center, of any lengths and angle
    glm::vec3 axis_v   {0.0f};
};

// The turn, its motion in degrees. Where the view is nearly edge on to its plane the arc is a line on the screen, and the pointer
// moves along that as on the rim of a wheel, with the side the grip is on.
[[nodiscard]] auto make_turn_constraint(
    const glm::vec3& center,
    const glm::vec3& axis_u,
    const glm::vec3& axis_v,
    const glm::vec3& grip,
    const glm::vec3& to_eye
) -> Kit_pointer_constraint;

// The plane across the unit normal. Where the view is nearly edge on to it the drag goes along the line it is on the screen.
[[nodiscard]] auto make_plane_constraint(const glm::vec3& normal, const glm::vec3& to_eye) -> Kit_pointer_constraint;

// Which of the Transform tool's snap settings a drag takes.
enum class Kit_pointer_snap : unsigned int {
    translate = 0,
    rotate // a step in degrees
};

// The geometry of a pointer drag, fixed at the press.
class Kit_handle_pointer
{
public:
    // 3 degrees: a drag step nearer to the direction's vanishing point is not taken, a pixel there being a large part of the
    // distance to the handle. Below c_kit_handle_min_direction_sine, so a handle that is only just shown still drags both ways.
    static constexpr float c_min_drag_sine{0.05f};
    static constexpr float c_min_turn_radius{0.1f}; // of the arc's: nearer to its center no step is taken

    Kit_handle_pointer(Scene_view& scene_view, const glm::vec3& grab, const Kit_pointer_constraint& constraint);

    void begin(const App_context& context); // once the tool has this drag: it updates the hover, which asks the tool

    enum class Step : unsigned int {
        none = 0, // the pointer and the modifiers are as before, or the drag has not moved yet
        taken
    };
    [[nodiscard]] auto step          (const App_context& context, Kit_pointer_motion motion) -> Step;
    [[nodiscard]] auto has_moved     () const -> bool;
    [[nodiscard]] auto get_scene_view() const -> Scene_view&;
    [[nodiscard]] auto get_motion    () const -> float;     // since the press: meters along the line times its scale, or degrees; 0 in a plane
    [[nodiscard]] auto get_offset    () const -> glm::vec3; // line and plane: since the press, in world space
    [[nodiscard]] auto get_point     () const -> glm::vec3; // world: the grabbed point where the drag has it
    [[nodiscard]] auto is_alt_held   () const -> bool;
    // The snap of the Move or the Rotate tool, its switch or Ctrl held.
    [[nodiscard]] auto get_snap      (const App_context& context, Kit_pointer_snap snap) const -> Kit_handle_drag_options;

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
    // Where the pointer is along the constraint, a turn's within half a turn; the measured point goes to m_point.
    [[nodiscard]] auto measure() -> std::optional<float>;
    void advance(); // m_offset to where the pointer is; a turn takes the shorter way there

    Scene_view* m_scene_view;
    glm::vec3   m_grab;
    glm::vec3   m_point;        // the grabbed point where the drag has it
    glm::vec3   m_start_point;  // and where the motion starts
    Kit_pointer_constraint m_constraint;
    std::optional<float>   m_angle; // turn: as last measured
    float       m_origin{0.0f}; // the pointer along the constraint, where the motion starts
    float       m_offset{0.0f}; // and now
    Sample      m_sample;       // of the last step
    bool        m_moved{false};
};

// Whether the view shows viewport handles: its Parameter Handles switch, and no brush or mesh component mode in the way.
[[nodiscard]] auto shows_kit_handles(const App_context& context, const Scene_view& scene_view) -> bool;

} // namespace editor
