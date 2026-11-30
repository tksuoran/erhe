#pragma once

#include "tools/tool.hpp"
#include "app_message.hpp"
#include "navigation/navigation_build_settings.hpp"
#include "scene/navigation_paint_stroke.hpp"

#include "erhe_commands/command.hpp"
#include "erhe_message_bus/message_bus.hpp"

#include <glm/glm.hpp>

#include <memory>
#include <optional>
#include <string>

struct Navigation_paint_config;

namespace erhe { class Item_host; }

// The Navigation Paint tool (doc/editor/navigation.md "Painting").
namespace editor {

class App_context;
class App_message_bus;
class Icon_set;
class Navigation_paint_tool;
class Scene_root;
class Scene_view;
class Tools;

enum class Navigation_paint_button : unsigned int
{
    left,
    right
};

// A drag of one button: the press begins a stroke, the release of that button ends it.
class Navigation_paint_stroke_command : public erhe::commands::Command
{
public:
    Navigation_paint_stroke_command(erhe::commands::Commands& commands, const char* name, Navigation_paint_tool& tool, Navigation_paint_button button);
    void try_ready          () override;
    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;
    void on_inactive        () override;

private:
    Navigation_paint_tool&  m_tool;
    Navigation_paint_button m_button;
};

// Shift + wheel: the brush radius.
class Navigation_paint_radius_command : public erhe::commands::Command
{
public:
    Navigation_paint_radius_command(erhe::commands::Commands& commands, Navigation_paint_tool& tool);
    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;

private:
    Navigation_paint_tool& m_tool;
};

// Escape: cancels the open stroke.
class Navigation_paint_cancel_command : public erhe::commands::Command
{
public:
    Navigation_paint_cancel_command(erhe::commands::Commands& commands, Navigation_paint_tool& tool);
    auto try_call() -> bool override;

private:
    Navigation_paint_tool& m_tool;
};

// Each update (an update binding): one dab of the open stroke.
class Navigation_paint_dab_command : public erhe::commands::Command
{
public:
    Navigation_paint_dab_command(erhe::commands::Commands& commands, Navigation_paint_tool& tool);
    auto try_call() -> bool override;

private:
    Navigation_paint_tool& m_tool;
};

// The pointer's hover point on the scene content, in the scene root's space and in world space.
class Navigation_paint_brush
{
public:
    std::weak_ptr<Scene_root> scene_root;
    glm::vec3                 center      {0.0f}; // the scene root's space: the navigation mesh's
    glm::vec3                 world_center{0.0f};
    glm::mat4                 world_from_root{1.0f};
};

class Navigation_paint_tool : public Tool
{
public:
    static constexpr int c_priority{4};

    Navigation_paint_tool(
        Navigation_paint_config&  config,
        erhe::commands::Commands& commands,
        App_context&              context,
        App_message_bus&          app_message_bus,
        Icon_set&                 icon_set,
        Tools&                    tools
    );
    ~Navigation_paint_tool() noexcept override;
    Navigation_paint_tool(const Navigation_paint_tool&) = delete;
    auto operator=(const Navigation_paint_tool&) -> Navigation_paint_tool& = delete;

    // Implements Tool
    void tool_render           (const Render_context& context)           override;
    void tool_properties       (erhe::imgui::Imgui_window& imgui_window) override;
    void handle_priority_update(int old_priority, int new_priority)      override;

    // Commands
    [[nodiscard]] auto is_stroke_ready(Navigation_paint_button button) const -> bool;
    void               begin_stroke   (Navigation_paint_button button);
    void               end_stroke     (Navigation_paint_button button);
    [[nodiscard]] auto cancel_stroke  () -> bool;
    [[nodiscard]] auto adjust_radius  (float wheel_steps) -> bool;
    void               apply_dab      ();

    // The tool's values, as its Tool Properties widgets set them.
    void set_area  (Navigation_paint_button button, Navigation_area area);
    void set_radius(float radius); // clamped to 0 .. c_navigation_paint_max_radius
    [[nodiscard]] auto get_area  (Navigation_paint_button button) const -> Navigation_area;
    [[nodiscard]] auto get_radius() const -> float;

private:
    void on_hover_scene_view(Hover_scene_view_message& message);
    void on_close_scene     (const erhe::Item_host* closing_host);
    void on_stroke_abandoned();
    void update_brush       ();
    void finish_stroke      ();
    void on_settings_changed();
    [[nodiscard]] auto is_pointer_in_view(const Scene_view& scene_view) const -> bool;

    Navigation_paint_config&                                  m_config;
    erhe::message_bus::Subscription<Hover_scene_view_message> m_hover_scene_view_subscription;
    erhe::message_bus::Subscription<Hover_mesh_message>       m_hover_mesh_subscription;
    erhe::message_bus::Subscription<Close_scene_message>      m_close_scene_subscription;
    Navigation_paint_stroke_command                           m_stroke_command;
    Navigation_paint_stroke_command                           m_right_stroke_command;
    Navigation_paint_radius_command                           m_radius_command;
    Navigation_paint_cancel_command                           m_cancel_command;
    Navigation_paint_dab_command                              m_dab_command;
    Navigation_paint_stroke                                   m_stroke;
    Navigation_paint_button                                   m_stroke_button{Navigation_paint_button::left}; // of the open stroke
    std::optional<Navigation_paint_brush>                     m_brush;
    std::optional<glm::vec3>                                  m_last_dab_center; // a dab at the same centre and radius changes nothing
    float                                                     m_last_dab_radius{0.0f};
    std::string                                               m_last_stroke; // what the last stroke did, for Tool Properties
};

} // namespace editor
