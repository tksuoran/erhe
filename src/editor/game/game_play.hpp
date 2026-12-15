#pragma once

#include "app_message.hpp"
#include "game/follow_camera.hpp"
#include "game/player_driver.hpp"
#include "game/scene_characters.hpp"
#include "scene/scene_play.hpp"

#include "erhe_commands/command.hpp"
#include "erhe_message_bus/message_bus.hpp"
#include "erhe_scene/trs_transform.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace erhe::commands {
    class Commands;
    struct Input_arguments;
}
namespace erhe::scene {
    class Camera;
    class Xformable;
    using Node = Xformable;
}

namespace editor {

class App_context;
class App_message_bus;
class Game_play;
class Scene_root;
class Viewport_scene_view;

enum class Player_move : unsigned int {
    forward = 0,
    backward,
    left,
    right
};

enum class Key_state : unsigned int {
    released = 0,
    pressed
};

// Bound to the press and the release of a key, as the fly camera's moves are; input only while a player plays.
class Game_move_command : public erhe::commands::Command
{
public:
    Game_move_command(erhe::commands::Commands& commands, Game_play& game_play, std::string_view name, Player_move move);
    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;
    auto is_focus_only      () const -> bool override;

private:
    Game_play&  m_game_play;
    Player_move m_move;
};

// Bound to the press and the release: a key repeat of a held key is no new press.
class Game_jump_command : public erhe::commands::Command
{
public:
    Game_jump_command(erhe::commands::Commands& commands, Game_play& game_play);
    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;
    auto is_focus_only      () const -> bool override;

private:
    Game_play& m_game_play;
};

// Mouse look on a drag, as the fly camera's turn is.
class Game_look_command : public erhe::commands::Command
{
public:
    Game_look_command(erhe::commands::Commands& commands, Game_play& game_play);
    void try_ready          () override;
    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;
    void on_inactive        () override;
    auto is_focus_only      () const -> bool override;

private:
    Game_play& m_game_play;
};

class Game_toggle_play_command : public erhe::commands::Command
{
public:
    Game_toggle_play_command(erhe::commands::Commands& commands, Game_play& game_play);
    auto try_call() -> bool override;

private:
    Game_play& m_game_play;
};

// What get_game_state reports of the follow camera.
class Follow_camera_report
{
public:
    std::optional<std::size_t> camera_node_id{};
    Follow_camera_pose         pose          {};
    float                      yaw           {0.0f};
    float                      pitch         {0.0f};
    float                      full_boom_length{0.0f};
};

// The editor's play state with a player (doc/editor/game.md): the player's input commands, which take the input
// ahead of the tools while a player plays, and the follow camera that drives a viewport's camera node.
class Game_play
    : public erhe::commands::Command_host
    , public Play_observer
{
public:
    Game_play(erhe::commands::Commands& commands, App_context& context, App_message_bus& app_message_bus);
    ~Game_play() noexcept override;

    // Main thread, prepare phase. `options.player` is a character node of the scene, or nullptr for play without a player.
    [[nodiscard]] auto play(Scene_root& scene_root, const Play_options& options) -> Scene_play_result;
    [[nodiscard]] auto stop(Scene_root& scene_root, Play_end end) -> Scene_stop_result;
    // Stops the player's play, or plays the hovered (else the last hovered) viewport's scene with its first player.
    void toggle_play();

    // Editor teardown, while every part is alive: ends the player's side, so the destructor has nothing to release.
    void shutdown();

    // Implements Play_observer
    void on_player_moved  () override;
    void on_play_abandoned() override;

    [[nodiscard]] auto is_player_scene     (const Scene_root& scene_root) const -> bool;
    [[nodiscard]] auto has_input_focus     () const -> bool;
    [[nodiscard]] auto get_follow_camera   (Follow_camera_report& out_report) const -> bool;

    // ImGui time, inside the viewport window's child: the round's HUD over a viewport of the player's scene.
    void draw_hud(const Viewport_scene_view& viewport_scene_view) const;

    // The commands' calls; false when no player plays, so the input goes on to the tools.
    auto on_move       (Player_move move, Key_state key_state) -> bool;
    auto on_jump       (Key_state key_state) -> bool;
    auto try_ready_look() -> bool;
    auto on_look       (float dx, float dy) -> bool;
    // The hovered viewport holds the cursor while the look drag runs.
    void begin_cursor_hold();
    void end_cursor_hold  ();

private:
    void push_controls       ();
    void update_follow_camera();
    void take_camera         (Scene_root& scene_root);
    [[nodiscard]] auto find_play_camera  (const Scene_root& scene_root) const -> std::shared_ptr<erhe::scene::Camera>;
    // The follow camera writes the authored transform of its camera, so no animation may move it; empty when none does.
    [[nodiscard]] auto get_camera_refusal(const Scene_root& scene_root) const -> std::string;
    void release_held_controls();
    // The camera's transform goes back to its pose at play unless the scene is closing.
    enum class Camera_return : unsigned int { restore = 0, drop };
    void end_player_play     (Camera_return camera_return);

    erhe::commands::Commands&                                   m_commands;
    App_context&                                                m_context;
    Game_move_command                                           m_move_forward_command;
    Game_move_command                                           m_move_backward_command;
    Game_move_command                                           m_move_left_command;
    Game_move_command                                           m_move_right_command;
    Game_jump_command                                           m_jump_command;
    Game_look_command                                           m_look_command;
    Game_toggle_play_command                                    m_toggle_play_command;
    erhe::message_bus::Subscription<Close_scene_message>        m_close_scene_subscription;
    erhe::message_bus::Subscription<Items_removed_message>      m_items_removed_subscription;
    erhe::message_bus::Subscription<Hover_scene_view_message>   m_hover_scene_view_subscription;

    std::weak_ptr<Scene_root>                                   m_scene;  // the player's scene, while a player plays
    Player_controls                                             m_controls{};
    bool                                                        m_jump_held{false};
    Follow_camera                                               m_follow_camera;
    Follow_camera_pose                                          m_pose{};
    bool                                                        m_has_pose{false};
    std::weak_ptr<erhe::scene::Node>                            m_camera_node;
    erhe::scene::Trs_transform                                  m_camera_parent_from_node{};
};

} // namespace editor
