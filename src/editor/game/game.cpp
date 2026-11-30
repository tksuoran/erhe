#include "game/game.hpp"
#include "game/bot_driver.hpp"

#include <algorithm>
#include <limits>
#include <optional>

namespace editor {

auto c_str(const Round_state state) -> const char*
{
    switch (state) {
        case Round_state::none:    return "none";
        case Round_state::playing: return "playing";
        case Round_state::won:     return "won";
        default:                   return "?";
    }
}

void Game::start(const std::size_t pickup_count, const glm::vec3& start_position, const float start_yaw)
{
    m_state          = Round_state::playing;
    m_pickup_count   = pickup_count;
    m_score          = 0;
    m_caught_count   = 0;
    m_start_position = start_position;
    m_start_yaw      = start_yaw;
}

void Game::stop()
{
    m_state        = Round_state::none;
    m_pickup_count = 0;
    m_score        = 0;
    m_caught_count = 0;
}

auto Game::collect_pickup() -> bool
{
    if ((m_state != Round_state::playing) || (m_score >= m_pickup_count)) {
        return false;
    }
    ++m_score;
    if (m_score == m_pickup_count) {
        m_state = Round_state::won;
    }
    return true;
}

void Game::drop_pickup()
{
    if ((m_state != Round_state::playing) || (m_pickup_count <= m_score)) {
        return;
    }
    --m_pickup_count;
    // The pickups left may all be collected now.
    if ((m_pickup_count > 0) && (m_score == m_pickup_count)) {
        m_state = Round_state::won;
    }
}

auto Game::catch_player() -> bool
{
    if (m_state != Round_state::playing) {
        return false;
    }
    ++m_caught_count;
    return true;
}

void Game::apply_step(const std::span<const Round_event> events, Round_step_result& out_result)
{
    out_result = Round_step_result{};
    for (const Round_event& event : events) {
        if ((event.kind == Round_event_kind::pickup) && collect_pickup()) {
            ++out_result.collected_count;
        }
    }
    for (const Round_event& event : events) {
        if (event.kind == Round_event_kind::touch) {
            out_result.caught = catch_player();
            break;
        }
    }
}

auto Game::get_state() const -> Round_state
{
    return m_state;
}

auto Game::is_playing() const -> bool
{
    return m_state == Round_state::playing;
}

auto Game::get_score() const -> std::size_t
{
    return m_score;
}

auto Game::get_pickup_count() const -> std::size_t
{
    return m_pickup_count;
}

auto Game::get_pickups_left() const -> std::size_t
{
    return m_pickup_count - m_score;
}

auto Game::get_caught_count() const -> uint64_t
{
    return m_caught_count;
}

auto Game::get_start_position() const -> glm::vec3
{
    return m_start_position;
}

auto Game::get_start_yaw() const -> float
{
    return m_start_yaw;
}

auto Game::should_retarget(const Retarget_event event, const float goal_shift, const float remaining_length, const float arrival_radius) -> bool
{
    if (event == Retarget_event::bot_stuck) {
        return true;
    }
    return goal_shift > std::max(arrival_radius, c_retarget_remaining_fraction * remaining_length);
}

auto Game::should_retarget_bot(
    const Retarget_event    event,
    const glm::vec3&        player_position,
    const glm::vec3&        bot_position,
    const Bot_driver* const bot_driver
) -> bool
{
    if (bot_driver == nullptr) {
        return true;
    }
    const std::optional<glm::vec3> goal = bot_driver->get_goal();
    if (!goal.has_value()) {
        return true;
    }
    return should_retarget(event, glm::distance(player_position, goal.value()), bot_driver->get_remaining_length(bot_position), bot_driver->get_arrival_radius());
}

} // namespace editor
