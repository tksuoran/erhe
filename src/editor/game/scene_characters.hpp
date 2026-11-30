#pragma once

#include "game/bot_driver.hpp"
#include "game/character_controller.hpp"
#include "game/character_debug_shape.hpp"
#include "game/character_driver.hpp"
#include "game/character_input.hpp"
#include "game/character_properties.hpp"
#include "game/character_state.hpp"
#include "game/game.hpp"
#include "game/pickup_properties.hpp"
#include "game/player_driver.hpp"

#include "erhe_physics/icharacter.hpp"
#include "erhe_physics/iworld.hpp"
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

namespace erhe::physics {
    class ICharacter;
    class IRigid_body;
}

namespace editor {

class App_context;
class Scene_root;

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
    Round_rules        round        {Round_rules::on};
    Player_driver_kind player_driver{Player_driver_kind::input};
};

// One pickup item of the scene and, while a round runs, its sensor (doc/editor/game.md "Pickups").
class Pickup_entry
{
public:
    erhe::scene::Node*                          node{nullptr};
    std::shared_ptr<erhe::physics::IRigid_body> sensor;                    // while the pickup is in a round
    bool                                        collected        {false};
    bool                                        had_local_visible{false}; // the node's visibility before the collect
    bool                                        local_visible    {true};
    uint64_t                                    player_enter_count{0};    // the sensor's enters by the player, this round
    uint64_t                                    other_enter_count {0};    // by another character's body
};

// What the HUD and get_game_state read of the round.
class Round_report
{
public:
    Round_state        state         {Round_state::none};
    std::size_t        score         {0};
    std::size_t        pickup_count  {0};
    std::size_t        pickups_left  {0};
    uint64_t           caught_count  {0};
    glm::vec3          start_position{0.0f};
    Player_driver_kind player_driver {Player_driver_kind::input};
};

class Pickup_report
{
public:
    std::size_t node_id  {0};
    std::string name;
    glm::vec3   position {0.0f};
    bool        in_round {false};
    bool        collected{false};
    uint64_t    player_enter_count{0};
    uint64_t    other_enter_count {0};
};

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
    bool                                      is_player       {false}; // driven by Player_driver while playing
    uint64_t                                  teleport_count  {0};     // since play
};

// A dynamic body's node and motion at play, restored by the stop (doc/editor/game.md "Play and stop").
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

// A character node's world pose at play, written back by the stop.
class Character_start
{
public:
    erhe::scene::Node*         node{nullptr};
    erhe::scene::Trs_transform world_from_node{};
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
    const char*                driver    {"none"}; // the driver's name (Character_driver::describe()), none without one
    std::optional<Bot_report>  bot       {};  // with a bot driver
    std::vector<glm::vec3>     path_corners;  // the path the driver follows
    Bot_settings               bot_settings{}; // resolved from the node
    Character_input            input{};        // what the driver asked for the last fixed step
    bool                       player    {false}; // the play's player
    Character_state            state     {};
    Character_settings         settings  {}; // the controller's while playing, else resolved from the node
    std::array<bool, Character::setting_count> overridden{}; // per Character::get_setting_properties() entry
    std::optional<std::size_t> ground_node_id{};
    uint64_t                   step_count{0};
    uint64_t                   teleport_count{0};
};

// Told about the player of a play (Game_play): calls come on the main thread, outside the system's mutex.
class Play_observer
{
public:
    virtual ~Play_observer() noexcept = default;
    // After the fixed steps' node writeback changed the player's pose.
    virtual void on_player_moved  () = 0;
    // Play ended without a stop: the scene is being destroyed.
    virtual void on_play_abandoned() = 0;
};

enum class Character_input_result : unsigned int {
    applied = 0,
    no_character,
    not_playing,
    not_scripted
};

enum class Bot_goal_result : unsigned int {
    applied = 0,
    no_character,
    not_playing,
    not_bot,   // the node's kind is not bot
    player     // the play's player
};

// A bot's plans on the scene's navigation mesh (doc/editor/character_controller.md "Bots"); main thread.
class Scene_bot_path_source : public Bot_path_source
{
public:
    explicit Scene_bot_path_source(Scene_root& scene_root);

    // Implements Bot_path_source
    [[nodiscard]] auto find_path(const glm::vec3& start, const glm::vec3& goal, Navigation_path_result& out_path) -> bool override;
    [[nodiscard]] auto get_cell_height() const -> float override;

private:
    Scene_root& m_scene_root;
};

// The Character and Pickup groups' node system, the scene's play state and its round (doc/editor/character_controller.md
// "Scene", "Play", doc/editor/game.md "Rules").
class Scene_characters
    : public erhe::scene::INode_system
    , public Bot_listener
{
public:
    explicit Scene_characters(Scene_root& scene_root);
    ~Scene_characters() noexcept override;

    // Implements INode_system
    void on_node_registered    (erhe::scene::Node& node) override;
    void on_node_unregistered  (erhe::scene::Node& node) override;
    void on_values_changed     (erhe::scene::Node& node, const erhe::property::Dependency_property& property) override;
    void on_node_active_changed(erhe::scene::Node& node) override;

    // Implements Bot_listener; inside update_fixed_step(), under the system's mutex.
    void on_bot_stopped(const Bot_driver& driver, Bot_state state) override;

    // Main thread, prepare phase. play() needs the scene's physics world; false without one. The player's
    // character, when given, is driven as options say, and with the round rules on a round starts.
    [[nodiscard]] auto play(const erhe::scene::Node* player = nullptr, const Play_options& options = Play_options{}) -> bool;
    void stop();
    // Ends play without writing any node: the scene is being destroyed.
    void abandon_play();
    // Scene_root::on_export_settings_changed(): the navigation agent defaults may have changed.
    void on_navigation_settings_changed();
    // The observer of the play's player until the play ends (stop() or abandon_play()).
    void set_play_observer(Play_observer* observer);
    [[nodiscard]] auto is_playing         () const -> bool;
    [[nodiscard]] auto get_character_count() const -> std::size_t;
    [[nodiscard]] auto get_playing_count  () const -> std::size_t;
    [[nodiscard]] auto get_step_count     () const -> uint64_t;

    // The physics step mutex is held by the caller for these four (Scene_root).
    void apply_pending_teleports();
    void update_fixed_step      (float dt);
    // The world's trigger callback, inside IWorld::update_fixed_step(): the round keeps the enters for after_world_step().
    void on_trigger_enter       (const erhe::physics::Trigger_event& event);
    // Each fixed step, after the world's step: the round's rules on that step's trigger enters and bot stops.
    void after_world_step       ();

    // Prepare phase, after the steps, outside the physics step mutex: hides the pickups collected since the last call.
    void apply_pickup_visibility();

    // Prepare phase, after the steps: the controllers' poses to their nodes.
    void write_node_transforms();
    // Prepare phase, after the writeback's owner-writes scope: tells the observer when the player's pose changed.
    void notify_player_moved();

    [[nodiscard]] auto set_scripted_input(std::size_t node_id, const Character_input& input) -> Character_input_result;
    // A bot's goal, or none to clear it; the first goal gives the bot a Bot_driver in place of the scripted one.
    [[nodiscard]] auto set_bot_goal(std::size_t node_id, const std::optional<glm::vec3>& goal) -> Bot_goal_result;
    // The scene's navigation mesh changed (Scene_root::on_navigation_mesh_changed()): the bots plan again.
    void on_navigation_mesh_changed();
    [[nodiscard]] auto get_report        (std::size_t node_id, Character_report& out_report) const -> bool;

    // The node's driver while playing; false when the node has no controller.
    [[nodiscard]] auto set_driver(const erhe::scene::Node& node, std::unique_ptr<Character_driver> driver) -> bool;

    // The player's controls, kept for a controller made later in the same play; false without a playing player.
    auto set_player_controls(const Player_controls& controls) -> bool;
    [[nodiscard]] auto get_player_node_id() const -> std::optional<std::size_t>;
    // The playing player's controller state and settings; false without a playing player.
    [[nodiscard]] auto get_player_state(Character_state& out_state, Character_settings& out_settings) const -> bool;
    [[nodiscard]] auto get_round_report() const -> Round_report;
    // Clears and fills; MCP only, it allocates.
    void get_pickup_reports(std::vector<Pickup_report>& out_reports) const;
    // The characters of kind bot, registration order; MCP only, it allocates.
    [[nodiscard]] auto get_bot_node_ids() const -> std::vector<std::size_t>;
    // The first character of kind player in registration order, or nullptr.
    [[nodiscard]] auto get_first_player_node() const -> erhe::scene::Node*;
    // The node of the character with this node id, or nullptr.
    [[nodiscard]] auto find_character_node(std::size_t node_id) const -> erhe::scene::Node*;

    // Clears and fills both; the render phase calls it under the physics step mutex. Debug only: it may allocate.
    void collect_debug_shapes(std::vector<Character_debug_shape>& out_shapes, std::vector<glm::vec3>& out_path_points) const;

private:
    class Bot_stop
    {
    public:
        const Bot_driver* driver{nullptr};
        Bot_state         state {Bot_state::idle};
    };

    // A pickup's visibility to put back at the stop.
    class Pickup_restore
    {
    public:
        std::weak_ptr<erhe::scene::Node> node;
        bool                             had_local_visible{false};
        bool                             local_visible    {true};
    };

    [[nodiscard]] auto find      (const erhe::scene::Node& node) const -> Character_entry*;
    [[nodiscard]] auto find_by_id(std::size_t node_id) const -> Character_entry*;
    [[nodiscard]] auto find_by_character(const erhe::physics::ICharacter* character) const -> Character_entry*;
    [[nodiscard]] auto find_player      () const -> Character_entry*;
    [[nodiscard]] auto find_pickup      (const erhe::scene::Node& node) const -> Pickup_entry*;
    void add_pickup        (erhe::scene::Node& node);
    void remove_pickup     (erhe::scene::Node& node);
    void start_round       (const erhe::scene::Node& player);
    void end_round         (std::vector<Pickup_restore>& out_restores);
    // Outside the system's mutex: the visibility change reaches the scene.
    static void restore_pickups(const std::vector<Pickup_restore>& restores);
    void hide_collected_pickup(Pickup_entry& pickup);
    void clear_bot_goals   ();
    // The round ends while play goes on: the player left it (deleted, deactivated, no longer a character).
    void abort_round       ();
    void respawn_player    (Character_entry& player);
    // The goal of a bot entry, or of the bot-driven player; the first goal gives it a Bot_driver.
    void set_goal          (Character_entry& entry, const std::optional<glm::vec3>& goal);
    void retarget_bot      (Character_entry& bot, Retarget_event event, const glm::vec3& player_position);
    void retarget_bots     (Retarget_event event, const glm::vec3& player_position);
    void add_entry   (erhe::scene::Node& node);
    void remove_entry(erhe::scene::Node& node);
    void record_start     (Character_entry& entry);
    void restore_start    (Character_entry& entry);
    void start_controller (Character_entry& entry);
    void drop_controller  (Character_entry& entry);
    void refresh_shape    (Character_entry& entry);
    void record_bodies    ();
    void restore_bodies   (std::vector<Body_start>& body_starts);

    Scene_root&                                   m_scene_root;
    Scene_bot_path_source                         m_bot_path_source;
    mutable ERHE_PROFILE_MUTEX(std::mutex,        m_mutex);
    // Registration order, so the steps visit the characters in the same order on every run.
    std::vector<std::unique_ptr<Character_entry>> m_entries;
    bool                                          m_playing       {false};
    bool                                          m_writing_nodes {false};
    bool                                          m_player_moved  {false};
    Play_observer*                                m_play_observer {nullptr};
    uint64_t                                      m_step_count    {0};
    std::optional<std::size_t>                    m_player_node_id{};
    Player_controls                               m_player_controls{};
    std::vector<Body_start>                       m_body_starts;
    Play_options                                  m_play_options{};
    Game                                          m_game;
    std::vector<std::unique_ptr<Pickup_entry>>    m_pickups;        // registration order
    // Persistent scratch, cleared at the point of use (capacity kept).
    std::vector<erhe::physics::Trigger_event>     m_trigger_enters; // of the current fixed step
    std::vector<Round_event>                      m_round_events;   // the player's enters of the current fixed step
    std::vector<Bot_stop>                         m_bot_stops;      // of the current fixed step
    std::vector<std::weak_ptr<erhe::scene::Node>> m_pickup_hides;   // collected, not hidden yet
    std::vector<std::weak_ptr<erhe::scene::Node>> m_pickup_hides_applied;
    std::vector<Pickup_restore>                   m_pickup_restores; // collected pickups that left during the round
    std::vector<Pickup_restore>                   m_pickup_restores_applied;
};

// The result of play_scene_characters().
class Scene_play_result
{
public:
    bool        started{false};
    std::string refusal;
};

// Starts play in `scene_root`, which then simulates whatever the editor's simulation setting; `player` is driven as options say.
[[nodiscard]] auto play_scene_characters(App_context& context, Scene_root& scene_root, const erhe::scene::Node* player = nullptr, const Play_options& options = Play_options{}) -> Scene_play_result;

class Scene_stop_result
{
public:
    bool        stopped{false}; // the scene was playing
    std::string refusal;
};

// Stops play in `scene_root`; refused while a save, Export or navigation build reads the scene.
[[nodiscard]] auto stop_scene_characters(App_context& context, Scene_root& scene_root) -> Scene_stop_result;

} // namespace editor
