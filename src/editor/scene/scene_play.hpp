#pragma once

#include "erhe_profile/profile.hpp"
#include "erhe_scene/trs_transform.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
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

class Play_options
{
public:
    const erhe::scene::Node* player       {nullptr}; // a character node of the scene, or none; read at the start only
    Round_rules              round        {Round_rules::on};
    Player_driver_kind       player_driver{Player_driver_kind::input};
};

// A scene's play state and the record its stop restores (doc/editor/game.md "Play and stop").
class Scene_play
{
public:
    explicit Scene_play(Scene_root& scene_root);

    // Main thread, prepare phase; play_scene() and stop_scene() check the refusals. False without a physics world.
    [[nodiscard]] auto play(const Play_options& options) -> bool;
    void stop();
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
    // A dynamic body's node and motion at play.
    class Body_start
    {
    public:
        std::weak_ptr<erhe::scene::Node> node;
        const erhe::scene::Node*         parent{nullptr}; // compared only: the local pose is restored under the same parent
        erhe::scene::Trs_transform       parent_from_node{};
        erhe::scene::Trs_transform       world_from_node{};
        glm::vec3                        linear_velocity {0.0f};
        glm::vec3                        angular_velocity{0.0f};
    };

    // A character node's world pose at play; the record goes when the node leaves the scene.
    class Character_start
    {
    public:
        erhe::scene::Node*         node{nullptr};
        erhe::scene::Trs_transform world_from_node{};
    };

    void record_bodies ();
    void restore_bodies(const std::vector<Body_start>& body_starts);

    Scene_root&                            m_scene_root;
    // Taken inside Scene_characters' mutex, so no call into Scene_characters holds it.
    mutable ERHE_PROFILE_MUTEX(std::mutex, m_mutex);
    Scene_play_state                       m_state     {Scene_play_state::stopped};
    uint64_t                               m_step_count{0};
    std::vector<Body_start>                m_body_starts;
    std::vector<Character_start>           m_character_starts; // in the characters' registration order
};

// The result of play_scene().
class Scene_play_result
{
public:
    bool        started{false};
    std::string refusal;
};

// Starts play in `scene_root`, which then simulates whatever the editor's simulation setting.
[[nodiscard]] auto play_scene(App_context& context, Scene_root& scene_root, const Play_options& options) -> Scene_play_result;

class Scene_stop_result
{
public:
    bool        stopped{false}; // the scene was playing
    std::string refusal;
};

// Stops play in `scene_root`; refused while a save, Export or navigation build reads the scene.
[[nodiscard]] auto stop_scene(App_context& context, Scene_root& scene_root) -> Scene_stop_result;

} // namespace editor
