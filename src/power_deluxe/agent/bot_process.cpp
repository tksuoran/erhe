#include "bot_process.hpp"

#include "agent_log.hpp"

#include <utility>

namespace power_deluxe {

Bot_process::Bot_process(std::shared_ptr<const Tiles> tiles, const Program_clock& clock, const Agent_settings& settings, const uint64_t seed)
    : m_clock   {clock}
    , m_settings{settings}
    , m_bot     {std::move(tiles), clock, seed}
    , m_silence {clock, settings.host_silence_limit}
{
}

void Bot_process::start()
{
    m_silence.on_answer(); // the time counts from here
    attempt(Entry_kind::join);
}

void Bot_process::fail(const std::string& reason)
{
    log_agent->error("{}: no more tries", reason);
    m_error       = reason;
    m_is_finished = true;
}

void Bot_process::attempt(const Entry_kind entry)
{
    const bool is_rejoin = entry == Entry_kind::rejoin;
    m_retry.reset();
    m_entry = entry;
    ++m_attempt_count;
    log_agent->info("{} {}:{} as {} (try {})", is_rejoin ? "Rejoining" : "Joining", m_settings.address, m_settings.port, m_settings.name, m_attempt_count);
    if (is_rejoin) {
        static_cast<void>(m_bot.rejoin(m_settings.address, m_settings.port, m_token));
    } else if (!m_bot.connect(m_settings.address, m_settings.port, m_settings.name)) {
        if (m_bot.get_session().get_end() == Session_end::none) {
            fail("The name cannot be used");
        }
    }
}

void Bot_process::poll(const int timeout_ms)
{
    if (m_is_finished) {
        return;
    }
    m_bot.poll(timeout_ms);
    const Client_session& session = m_bot.get_session();
    if (m_token.empty() && !session.get_token().empty()) {
        m_token = session.get_token();
    }
    const Player_view* const view = session.get_view();
    if ((view != nullptr) && (view->winner != no_player)) { // also when the host has closed the game already
        log_agent->info("The game is over");
        m_is_finished = true;
        return;
    }
    if ((session.get_session_state() == Session_state::lobby) || (session.get_session_state() == Session_state::playing) || (session.get_end() == Session_end::refused)) {
        m_silence.on_answer();
    } else if (m_silence.is_over_limit()) {
        fail(m_silence.get_text());
        return;
    }
    if (m_retry.has_value()) {
        if (m_clock.get_time() >= m_retry_at) {
            attempt(m_retry.value());
        }
    } else if ((session.get_session_state() == Session_state::closed) && (session.get_end() != Session_end::none)) {
        decide();
    }
}

void Bot_process::decide()
{
    const Client_session& session = m_bot.get_session();
    const bool is_in_game = (session.get_view() != nullptr) && !m_token.empty();
    const Next_step step = decide_next_step(is_in_game ? Game_phase::running : Game_phase::not_started, m_entry, session.get_end(), session.get_refusal());
    log_agent->info("{}", session.get_end_text());
    switch (step) {
        case Next_step::retry_same:
        case Next_step::rejoin:
            m_retry    = ((step == Next_step::rejoin) && !m_token.empty()) ? Entry_kind::rejoin : Entry_kind::join;
            m_retry_at = m_clock.get_time() + get_retry_delay(m_attempt_count);
            break;
        case Next_step::join_new:
            m_token.clear();
            m_attempt_count = 0;
            attempt(Entry_kind::join);
            break;
        case Next_step::stop:
            fail(session.get_end_text());
            break;
    }
}

void Bot_process::close()
{
    m_bot.close();
}

auto Bot_process::is_finished() const -> bool
{
    return m_is_finished;
}

auto Bot_process::get_error() const -> const std::string&
{
    return m_error;
}

} // namespace power_deluxe
