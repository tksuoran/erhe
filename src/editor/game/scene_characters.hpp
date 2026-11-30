#pragma once

#include "game/character_controller.hpp"
#include "game/character_debug_shape.hpp"
#include "game/character_driver.hpp"
#include "game/character_input.hpp"
#include "game/character_properties.hpp"
#include "game/character_state.hpp"

#include "erhe_physics/icharacter.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/node_system.hpp"
#include "erhe_scene/transform_observer.hpp"
#include "erhe_scene/trs_transform.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace editor {

class App_context;
class Scene_root;

// One character item of the scene and, while playing, its controller (doc/editor/character_controller.md "Scene").
class Character_entry
{
public:
    erhe::scene::Node*                        node{nullptr};
    Character_kind                            kind{Character_kind::none};
    float                                     radius{0.3f}; // resolved, for the visualization without play
    float                                     height{1.8f};
    std::unique_ptr<Character_controller>     controller;
    std::unique_ptr<Character_driver>         driver;
    Character_input                           input{};
    std::optional<erhe::scene::Trs_transform> start_world_from_node{}; // recorded once per play
    erhe::scene::Transform_observer_token     transform_observer;
    std::optional<std::size_t>                ground_node_id{};
    glm::vec3                                 written_position{0.0f}; // the pose the system last gave the node
    float                                     written_yaw     {0.0f};
    bool                                      written         {false};
    bool                                      stepped         {false}; // a fixed step ran since the last node write
    bool                                      teleport_pending{false};
    uint64_t                                  teleport_count  {0};     // since play
};

// What get_character_state reports of one character.
class Character_report
{
public:
    std::size_t                node_id   {0};
    std::string                node_name;
    Character_kind             kind      {Character_kind::none};
    bool                       has_controller{false};
    bool                       scripted  {false};
    Character_state            state     {};
    Character_settings         settings  {}; // the controller's while playing, else resolved from the node
    std::array<bool, Character::setting_count> overridden{}; // per Character::get_setting_properties() entry
    std::optional<std::size_t> ground_node_id{};
    uint64_t                   step_count{0};
    uint64_t                   teleport_count{0};
};

enum class Character_input_result : unsigned int {
    applied = 0,
    no_character,
    not_playing,
    not_scripted
};

// The Character group's node system and the scene's play state (doc/editor/character_controller.md "Scene", "Play").
class Scene_characters : public erhe::scene::INode_system
{
public:
    explicit Scene_characters(Scene_root& scene_root);
    ~Scene_characters() noexcept override;

    // Implements INode_system
    void on_node_registered    (erhe::scene::Node& node) override;
    void on_node_unregistered  (erhe::scene::Node& node) override;
    void on_values_changed     (erhe::scene::Node& node, const erhe::property::Dependency_property& property) override;
    void on_node_active_changed(erhe::scene::Node& node) override;

    // Main thread, prepare phase. play() needs the scene's physics world; false without one.
    [[nodiscard]] auto play() -> bool;
    void stop();
    // Ends play without writing any node: the scene is being destroyed.
    void abandon_play();
    // Scene_root::on_export_settings_changed(): the navigation agent defaults may have changed.
    void on_navigation_settings_changed();
    // Whether play_scene_characters() turned the editor's simulation on for this scene's play.
    void set_turned_simulation_on(bool turned_on);
    [[nodiscard]] auto get_turned_simulation_on() const -> bool;
    [[nodiscard]] auto is_playing         () const -> bool;
    [[nodiscard]] auto get_character_count() const -> std::size_t;
    [[nodiscard]] auto get_playing_count  () const -> std::size_t;
    [[nodiscard]] auto get_step_count     () const -> uint64_t;

    // The physics step mutex is held by the caller for these two (Scene_root).
    void apply_pending_teleports();
    void update_fixed_step      (float dt);

    // Prepare phase, after the steps: the controllers' poses to their nodes.
    void write_node_transforms();

    [[nodiscard]] auto set_scripted_input(std::size_t node_id, const Character_input& input) -> Character_input_result;
    [[nodiscard]] auto get_report        (std::size_t node_id, Character_report& out_report) const -> bool;

    // The node's driver while playing; false when the node has no controller.
    [[nodiscard]] auto set_driver(const erhe::scene::Node& node, std::unique_ptr<Character_driver> driver) -> bool;

    // Clears and fills; the render phase calls it under the physics step mutex.
    void collect_debug_shapes(std::vector<Character_debug_shape>& out_shapes) const;

private:
    [[nodiscard]] auto find      (const erhe::scene::Node& node) const -> Character_entry*;
    [[nodiscard]] auto find_by_id(std::size_t node_id) const -> Character_entry*;
    void add_entry   (erhe::scene::Node& node);
    void remove_entry(erhe::scene::Node& node);
    void record_start     (Character_entry& entry);
    void restore_start    (Character_entry& entry);
    void start_controller (Character_entry& entry);
    void drop_controller  (Character_entry& entry);
    void refresh_shape    (Character_entry& entry);

    Scene_root&                                   m_scene_root;
    mutable ERHE_PROFILE_MUTEX(std::mutex,        m_mutex);
    // Registration order, so the steps visit the characters in the same order on every run.
    std::vector<std::unique_ptr<Character_entry>> m_entries;
    bool                                          m_playing       {false};
    bool                                          m_writing_nodes {false};
    bool                                          m_turned_simulation_on{false};
    uint64_t                                      m_step_count    {0};
};

// The result of play_scene_characters().
class Scene_play_result
{
public:
    bool        started           {false};
    bool        simulation_enabled{false}; // play turned the scene's physics simulation on
    std::string refusal;
};

// Starts play in `scene_root`, turning its physics simulation on when it is off.
[[nodiscard]] auto play_scene_characters(App_context& context, Scene_root& scene_root) -> Scene_play_result;

class Scene_stop_result
{
public:
    bool        stopped            {false}; // the scene was playing
    bool        simulation_restored{false}; // the simulation play turned on is off again
    std::string refusal;
};

// Stops play in `scene_root`; refused while a save, Export or navigation build reads the scene.
[[nodiscard]] auto stop_scene_characters(App_context& context, Scene_root& scene_root) -> Scene_stop_result;

} // namespace editor
