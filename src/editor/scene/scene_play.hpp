#pragma once

#include "erhe_profile/profile.hpp"
#include "erhe_scene/trs_transform.hpp"
#include "erhe_scene/xform_op.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace erhe::scene {
    class Xformable;
    using Node = Xformable;
}

namespace editor {

class App_context;
class Scene_root;

enum class Scene_play_state : unsigned int {
    stopped = 0,
    playing
};

// Whether a play with a player runs a round of the collection game (doc/editor/game.md "Rules").
enum class Round_rules : unsigned int {
    off = 0,
    on
};

// Who drives the play's player: the player's input, or the goals a script gives (character_set_goal).
enum class Player_driver_kind : unsigned int {
    input = 0,
    bot
};

[[nodiscard]] auto c_str(Player_driver_kind kind) -> const char*;

// How a play ends: what it moved stays, as one undo entry, or every node it moved goes back.
enum class Play_end : unsigned int {
    keep = 0,
    revert
};

[[nodiscard]] auto c_str(Play_end end) -> const char*;

class Play_options
{
public:
    const erhe::scene::Node* player       {nullptr}; // a character node of the scene, or none; read at the start only
    Round_rules              round        {Round_rules::on};
    Player_driver_kind       player_driver{Player_driver_kind::input};
};

// The authored local transform of a node the simulation can write, as it was at play.
class Play_node_start
{
public:
    std::shared_ptr<erhe::scene::Node>         node{};
    erhe::scene::Trs_transform                 parent_from_node{};
    std::optional<erhe::scene::Xform_op_stack> xform_op_stack{};
    // Serve only a node an edit reparented during the play (Scene_play::restore_node()).
    const erhe::scene::Node*                   parent{nullptr};
    erhe::scene::Trs_transform                 world_from_node{};
};

// A scene's play state and the record its stop restores (doc/editor/game.md "Play and stop").
class Scene_play
{
public:
    explicit Scene_play(Scene_root& scene_root);

    // Main thread, prepare phase; play_scene() and stop_scene() check the refusals. False without a physics world.
    [[nodiscard]] auto play(const Play_options& options) -> bool;
    // Returns the record of each node whose authored transform the play changed: kept, or written back by a revert.
    [[nodiscard]] auto stop(Play_end end) -> std::vector<Play_node_start>;
    // Ends play without writing any node: the scene is being destroyed.
    void abandon();

    [[nodiscard]] auto is_playing    () const -> bool;
    // The fixed steps since play(); kept after the stop until the next play().
    [[nodiscard]] auto get_step_count() const -> uint64_t;

    // Each fixed step, before the characters'; counts while the scene plays.
    void on_fixed_step();

    // Scene_characters calls these two under its mutex. A node already recorded keeps its first record.
    void record_character (erhe::scene::Node& node);
    // The character leaves the play: its node goes back to its start pose and its record is dropped.
    void restore_character(erhe::scene::Node& node);

private:
    [[nodiscard]] static auto make_start (erhe::scene::Node& node) -> Play_node_start;
    [[nodiscard]] static auto is_changed (const Play_node_start& start) -> bool;
    [[nodiscard]] static auto has_parent_changed(const Play_node_start& start) -> bool;
    static void restore_node(const Play_node_start& start);

    void record_bodies();
    void restore_nodes(const std::vector<Play_node_start>& starts);

    Scene_root&                            m_scene_root;
    // Taken inside Scene_characters' mutex, so no call into Scene_characters holds it.
    mutable ERHE_PROFILE_MUTEX(std::mutex, m_mutex);
    Scene_play_state                       m_state     {Scene_play_state::stopped};
    uint64_t                               m_step_count{0};
    std::vector<Play_node_start>           m_body_starts;      // the dynamic bodies' nodes, parents first
    std::vector<Play_node_start>           m_character_starts; // in the characters' registration order
};

// The result of play_scene().
class Scene_play_result
{
public:
    bool        started{false};
    std::string refusal;
};

// Why play_scene() refuses the scene, or nullptr; no side effects, so a disabled control and the start share it.
[[nodiscard]] auto get_play_refusal(App_context& context, const Scene_root& scene_root) -> const char*;

// Starts play in `scene_root`, which then simulates whatever the editor's simulation setting.
[[nodiscard]] auto play_scene(App_context& context, Scene_root& scene_root, const Play_options& options) -> Scene_play_result;

class Scene_stop_result
{
public:
    bool        stopped{false}; // the scene was playing
    std::size_t changed_node_count{0}; // the nodes the "Physics play" entry holds (keep), or that went back (revert)
    std::string refusal;
};

// Why stop_scene() refuses to end the play with `end`, or nullptr; no side effects.
[[nodiscard]] auto get_stop_refusal(App_context& context, const Scene_root& scene_root, Play_end end) -> const char*;

// Ends the play of `scene_root` (doc/editor/game.md "Play and stop"); a play with a player ends with a revert only.
[[nodiscard]] auto stop_scene(App_context& context, Scene_root& scene_root, Play_end end) -> Scene_stop_result;

} // namespace editor
