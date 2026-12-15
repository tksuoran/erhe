#pragma once

#include "app_message.hpp"
#include "scene/scene_play.hpp"
#include "erhe_commands/command.hpp"
#include "erhe_message_bus/message_bus.hpp"

#include <memory>
#include <string>

namespace erhe::commands { class Commands; }

namespace editor {

class App_context;
class App_message_bus;
class Scene_play_controls;
class Scene_root;

// The two Physics commands (doc/editor/physics.md "Play").
class Physics_toggle_play_command : public erhe::commands::Command
{
public:
    Physics_toggle_play_command(erhe::commands::Commands& commands, Scene_play_controls& controls);
    auto try_call() -> bool override;

private:
    Scene_play_controls& m_controls;
};

class Physics_revert_command : public erhe::commands::Command
{
public:
    Physics_revert_command(erhe::commands::Commands& commands, Scene_play_controls& controls);
    auto try_call() -> bool override;

private:
    Scene_play_controls& m_controls;
};

enum class Play_controls_style : unsigned int {
    icons = 0, // the viewport toolbar
    text       // the Physics window
};

// The play controls of a scene, shared by the viewport toolbar and the Physics window, the Physics commands and the
// status text of the playing scenes (doc/editor/physics.md "Play").
class Scene_play_controls
{
public:
    Scene_play_controls(erhe::commands::Commands& commands, App_context& context, App_message_bus& app_message_bus);

    // ImGui time. A click queues the action, which runs in the prepare phase.
    void imgui(const std::shared_ptr<Scene_root>& scene_root, Play_controls_style style);

    // The scene of the hovered viewport, else of the last hovered one; null when no viewport shows a scene.
    [[nodiscard]] auto pick_scene_root() const -> std::shared_ptr<Scene_root>;

    // Command calls, prepare phase, on pick_scene_root().
    void toggle_play();
    void revert     ();

    [[nodiscard]] auto get_status_text() const -> const std::string&;

private:
    void play  (Scene_root& scene_root);
    void stop  (Scene_root& scene_root, Play_end end);
    void queue_play(const std::shared_ptr<Scene_root>& scene_root);
    void queue_stop(const std::shared_ptr<Scene_root>& scene_root, Play_end end);
    void rebuild_status_text();

    App_context&                                          m_context;
    Physics_toggle_play_command                           m_toggle_play_command;
    Physics_revert_command                                m_revert_command;
    erhe::message_bus::Subscription<Scene_play_message>   m_scene_play_subscription;
    erhe::message_bus::Subscription<Scene_exclusivity_message> m_scene_exclusivity_subscription;
    std::string                                           m_status_text;
};

} // namespace editor
