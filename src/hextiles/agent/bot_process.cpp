#include "bot_process.hpp"

#include "agent_connection.hpp"
#include "agent_log.hpp"

namespace hextiles {

Bot_process::Bot_process(const Tiles& tiles, const Agent_settings& settings, const uint64_t seed)
    : m_settings{settings}
    , m_bot     {tiles, seed}
{
}

void Bot_process::start()
{
    attempt(false);
}

void Bot_process::attempt(const bool is_rejoin)
{
    m_retry_is_rejoin.reset();
    m_is_rejoin = is_rejoin;
    ++m_attempt_count;
    log_agent->info("{} {}:{} as {} (try {})", is_rejoin ? "Rejoining" : "Joining", m_settings.address, m_settings.port, m_settings.name, m_attempt_count);
    if (is_rejoin) {
        static_cast<void>(m_bot.rejoin(m_settings.address, m_settings.port, m_token));
    } else if (!m_bot.connect(m_settings.address, m_settings.port, m_settings.name)) {
        if (m_bot.get_session().get_end() == Session_end::none) {
            log_agent->error("The name can not be used");
            m_is_finished = true; // no end handler was called for it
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
    if ((session.get_session_state() == Session_state::playing) && (view != nullptr) && (view->winner != no_player)) {
        log_agent->info("The game is over");
        m_is_finished = true;
        return;
    }
    if (m_retry_is_rejoin.has_value()) {
        if (std::chrono::steady_clock::now() >= m_retry_at) {
            attempt(m_retry_is_rejoin.value());
        }
    } else if ((session.get_session_state() == Session_state::closed) && (session.get_end() != Session_end::none)) {
        decide();
    }
}

void Bot_process::decide()
{
    const Client_session& session = m_bot.get_session();
    const bool is_in_game = (session.get_view() != nullptr) && !m_token.empty();
    const Next_step step = decide_next_step(is_in_game, m_is_rejoin, false, session.get_end(), session.get_refusal());
    log_agent->info("{}: {}", session.get_end_text(), (step == Next_step::stop) ? "no more tries" : "trying again");
    switch (step) {
        case Next_step::retry_same:
        case Next_step::rejoin:
            m_retry_is_rejoin = (step == Next_step::rejoin) && !m_token.empty();
            m_retry_at        = std::chrono::steady_clock::now() + get_retry_delay(m_attempt_count);
            break;
        case Next_step::join_new:
            m_token.clear();
            m_attempt_count = 0;
            attempt(false);
            break;
        case Next_step::stop:
            m_is_finished = true;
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

} // namespace hextiles
