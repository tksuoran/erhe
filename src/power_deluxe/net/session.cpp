#include "session.hpp"

#include "definition_hash.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <utility>

namespace power_deluxe {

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

Session::Session(std::shared_ptr<const Tiles> tiles)
    : m_first_tiles{std::move(tiles)}
    , m_tiles      {m_first_tiles}
{
    ERHE_VERIFY(m_first_tiles != nullptr);
}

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

void Session::set_message_handler(Message_handler handler)
{
    m_message_handler = std::move(handler);
}

void Session::set_message_result_handler(Message_result_handler handler)
{
    m_message_result_handler = std::move(handler);
}

void Session::set_change_handler(std::function<void()> handler)
{
    m_change_handler = std::move(handler);
}

auto Session::get_tiles() const -> const std::shared_ptr<const Tiles>&
{
    return m_tiles;
}

auto Session::has_own_definitions() const -> bool
{
    return m_has_own_definitions;
}

void Session::set_tiles(std::shared_ptr<const Tiles> tiles)
{
    m_tiles               = std::move(tiles);
    m_has_own_definitions = get_definition_hash(*m_tiles) != get_definition_hash(*m_first_tiles);
}

void Session::reset_tiles()
{
    m_tiles               = m_first_tiles;
    m_has_own_definitions = false;
}

auto Session::get_messages() const -> std::span<const Player_message>
{
    return m_messages;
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

void Session::report_change() const
{
    if (m_change_handler) {
        m_change_handler();
    }
}

void Session::report_view(const Player_view& view) const
{
    report_change();
    if (m_view_handler) {
        m_view_handler(view);
    }
}

void Session::report_result(const uint32_t request, const Command_result result) const
{
    report_change();
    if (m_result_handler) {
        m_result_handler(request, result);
    }
}

void Session::report_lobby() const
{
    report_change();
    if (m_lobby_handler) {
        m_lobby_handler(m_lobby);
    }
}

void Session::report_away() const
{
    report_change();
    if (m_away_handler) {
        m_away_handler(m_away_players);
    }
}

void Session::add_message(const Player_message& message)
{
    report_change();
    m_messages.push_back(message);
    if (m_message_handler) {
        m_message_handler(message);
    }
}

void Session::report_message_result(const uint32_t request, const Message_result result) const
{
    report_change();
    if (m_message_result_handler) {
        m_message_result_handler(request, result);
    }
}

} // namespace power_deluxe
