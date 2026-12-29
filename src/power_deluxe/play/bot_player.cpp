#include "bot_player.hpp"

#include "bot_style.hpp"

#include "erhe_verify/verify.hpp"

#include <utility>

namespace power_deluxe {

Bot_player::Bot_player(std::shared_ptr<const Tiles> tiles, const Program_clock& clock, const uint64_t seed, const Bot_settings& settings)
    : m_seed    {seed}
    , m_settings{settings}
    , m_session {std::move(tiles), clock}
{
    m_session.set_start_handler ([this]() -> void { on_start(); });
    m_session.set_view_handler  ([this](const Player_view& view) -> void { on_view(view); });
    m_session.set_result_handler([this](const uint32_t request, const Command_result result) -> void { on_result(request, result); });
}

Bot_player::Bot_player(std::shared_ptr<const Tiles> tiles, const Program_clock& clock, const uint64_t seed, const Bot_style style, const Style_display display)
    : Bot_player{std::move(tiles), clock, seed, make_style_settings(style)}
{
    ERHE_VERIFY(m_session.set_style(c_str(style), display));
}

auto Bot_player::connect(const std::string& address, const int port, const std::string& player_name, const std::optional<erhe::net::Shared_key>& key) -> bool
{
    m_bot.reset();
    return m_session.connect(address, port, player_name, Seat_kind::bot, key);
}

auto Bot_player::rejoin(const std::string& address, const int port, const std::string& token, const std::optional<erhe::net::Shared_key>& key) -> bool
{
    if (token != m_session.get_token()) {
        m_bot.reset(); // another place, perhaps in another game
    }
    return m_session.rejoin(address, port, token, key);
}

void Bot_player::on_start()
{
    m_pending_request = no_request; // a command from before a rejoin has no result
    if (m_bot_tiles != m_session.get_tiles()) {
        m_bot.reset(); // what it knows is of other types
        m_bot_tiles = m_session.get_tiles();
    }
    if (!m_bot.has_value()) {
        m_bot.emplace(*m_bot_tiles, m_seed, m_session.get_player(), m_settings);
    }
}

void Bot_player::on_view(const Player_view& view)
{
    m_bot.value().on_view(view);
}

void Bot_player::on_result(const uint32_t request, const Command_result result)
{
    if (request == m_pending_request) {
        m_pending_request = no_request;
        m_bot.value().on_result(result);
    }
}

void Bot_player::poll(const int timeout_ms)
{
    m_session.poll(timeout_ms);
    const Player_view* const view = m_session.get_view();
    if ((m_session.get_session_state() != Session_state::playing) || (m_pending_request != no_request) || (view == nullptr)) {
        return;
    }
    // Before the first update the view is an empty one, without units
    const bool is_own_turn = (view->current_player == view->player) && (view->winner == no_player) && !view->own_units.empty();
    if (is_own_turn) {
        m_pending_request = m_session.send_command(m_bot.value().next_command(*view));
    }
}

void Bot_player::close()
{
    m_session.close();
}

auto Bot_player::send_note(const std::string& text) -> bool
{
    return m_session.send_note(text);
}

auto Bot_player::get_session() const -> const Client_session&
{
    return m_session;
}

} // namespace power_deluxe
