#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <span>

namespace editor {

class Bot_driver;

// The round of the collection game (doc/editor/game.md "Rules").
enum class Round_state : unsigned int {
    none = 0, // no round: not playing, or playing without the rules
    playing,
    won       // every pickup of the round collected
};

[[nodiscard]] auto c_str(Round_state state) -> const char*;

// What may make a bot's goal follow the player again.
enum class Retarget_event : unsigned int {
    player_moved = 0,
    bot_arrived,
    bot_no_path,
    bot_stuck
};

// One trigger enter of the player in a fixed step, as the round applies it.
enum class Round_event_kind : unsigned int {
    pickup = 0, // the player entered a pickup not collected before the step (each pickup once per step)
    touch       // a bot's touch sensor reported the player
};

class Round_event
{
public:
    Round_event_kind kind  {Round_event_kind::pickup};
    std::size_t      pickup{0}; // the caller's index of the pickup
};

class Round_step_result
{
public:
    std::size_t collected_count{0}; // every pickup event of the step counts, or none when the round does not play
    bool        caught         {false};
};

// The goal shift over the remaining path length below which a bot keeps its plan (doc/editor/game.md "Rules").
constexpr float c_retarget_remaining_fraction = 0.25f;

// The rules of one round: the score, the player's start point and the result (doc/editor/game.md "Rules"). It knows no
// scene: Scene_characters tells it what the trigger events and the play state changes mean.
class Game
{
public:
    // A new round of pickup_count pickups; the player starts and is sent back to start_position, facing start_yaw.
    void start(std::size_t pickup_count, const glm::vec3& start_position, float start_yaw);
    void stop();

    // The player entered a pickup not collected before: true when it counts (the round is playing).
    auto collect_pickup() -> bool;
    // A pickup not collected leaves the round (deleted during it): it is no longer counted.
    void drop_pickup();
    // A bot touched the player: true when it counts, which sends the player back to the start point.
    auto catch_player() -> bool;
    // One fixed step's enters in a fixed order, whatever order the world reported them in: every pickup first, then
    // at most one catch while the round still plays.
    void apply_step(std::span<const Round_event> events, Round_step_result& out_result);

    [[nodiscard]] auto get_state         () const -> Round_state;
    [[nodiscard]] auto is_playing        () const -> bool;
    [[nodiscard]] auto get_score         () const -> std::size_t; // pickups collected
    [[nodiscard]] auto get_pickup_count  () const -> std::size_t;
    [[nodiscard]] auto get_pickups_left  () const -> std::size_t;
    [[nodiscard]] auto get_caught_count  () const -> uint64_t;
    [[nodiscard]] auto get_start_position() const -> glm::vec3;
    [[nodiscard]] auto get_start_yaw     () const -> float;

    // goal_shift: from the bot's goal to the player. A stuck bot tries again from where it stands; otherwise the goal
    // follows the player only when the shift exceeds both the arrival radius and c_retarget_remaining_fraction of the
    // bot's remaining path.
    [[nodiscard]] static auto should_retarget(Retarget_event event, float goal_shift, float remaining_length, float arrival_radius) -> bool;
    // should_retarget() for a bot driver (none: no goal yet) at bot_position, as Scene_characters asks it.
    [[nodiscard]] static auto should_retarget_bot(
        Retarget_event    event,
        const glm::vec3&  player_position,
        const glm::vec3&  bot_position,
        const Bot_driver* bot_driver
    ) -> bool;

private:
    Round_state m_state         {Round_state::none};
    std::size_t m_pickup_count  {0};
    std::size_t m_score         {0};
    uint64_t    m_caught_count  {0};
    glm::vec3   m_start_position{0.0f};
    float       m_start_yaw     {0.0f};
};

} // namespace editor
