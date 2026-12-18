#include "session.hpp"

#include <algorithm>
#include <utility>

namespace hextiles {

auto c_str(const Session_state state) -> const char*
{
    switch (state) {
        case Session_state::closed:     return "closed";
        case Session_state::connecting: return "connecting";
        case Session_state::lobby:      return "lobby";
        case Session_state::playing:    return "playing";
        default:                        return "?";
    }
}

Session::Session() = default;

Session::~Session() noexcept = default;

void Session::set_view_handler(View_handler handler)
{
    m_view_handler = std::move(handler);
}

void Session::set_result_handler(Result_handler handler)
{
    m_result_handler = std::move(handler);
}

void Session::set_lobby_handler(Lobby_handler handler)
{
    m_lobby_handler = std::move(handler);
}

void Session::set_away_handler(Away_handler handler)
{
    m_away_handler = std::move(handler);
}

auto Session::get_session_state() const -> Session_state
{
    return m_session_state;
}

auto Session::get_lobby() const -> const Lobby_state&
{
    return m_lobby;
}

auto Session::get_player() const -> int
{
    return m_player;
}

auto Session::get_away_players() const -> std::span<const int>
{
    return m_away_players;
}

auto Session::get_turn_seconds_left() const -> std::optional<int>
{
    return std::nullopt;
}

auto Session::is_away(const int player) const -> bool
{
    return std::find(m_away_players.begin(), m_away_players.end(), player) != m_away_players.end();
}

void Session::report_view(const Player_view& view) const
{
    if (m_view_handler) {
        m_view_handler(view);
    }
}

void Session::report_result(const uint32_t request, const Command_result result) const
{
    if (m_result_handler) {
        m_result_handler(request, result);
    }
}

void Session::report_lobby() const
{
    if (m_lobby_handler) {
        m_lobby_handler(m_lobby);
    }
}

void Session::report_away() const
{
    if (m_away_handler) {
        m_away_handler(m_away_players);
    }
}

} // namespace hextiles
