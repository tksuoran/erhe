#include "agent_connection.hpp"

#include "agent_format.hpp"
#include "agent_log.hpp"
#include "agent_tools.hpp"
#include "protocol.hpp"
#include "tiles.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <utility>

namespace hextiles {

namespace {

constexpr std::chrono::milliseconds first_retry_delay{500};
constexpr std::chrono::milliseconds longest_retry_delay{10000};

} // namespace

auto get_retry_delay(const int attempt) -> std::chrono::milliseconds
{
    std::chrono::milliseconds delay = first_retry_delay;
    for (int i = 1; (i < attempt) && (delay < longest_retry_delay); ++i) {
        delay *= 2;
    }
    return std::min(delay, longest_retry_delay);
}

auto decide_next_step(
    const bool           was_in_game,
    const bool           was_rejoin,
    const bool           is_game_over,
    const Session_end    end,
    const Refusal_reason refusal
) -> Next_step
{
    switch (end) {
        case Session_end::connect_failed:
        case Session_end::connection_lost:
        case Session_end::closed_by_host: // also what a host that stopped looks like; a host that ends the game says so with a refusal
            if (is_game_over) {
                return Next_step::stop;
            }
            return (was_in_game || was_rejoin) ? Next_step::rejoin : Next_step::retry_same;
        case Session_end::refused:
            switch (refusal) {
                case Refusal_reason::too_many_connections:
                case Refusal_reason::too_many_messages:
                case Refusal_reason::join_timeout:
                    return was_rejoin ? Next_step::rejoin : Next_step::retry_same;
                case Refusal_reason::bad_token:
                case Refusal_reason::game_ended:
                case Refusal_reason::not_joined:
                case Refusal_reason::game_not_running:
                    return (was_rejoin && !was_in_game) ? Next_step::join_new : Next_step::stop;
                default:
                    return Next_step::stop;
            }
        default:
            return Next_step::stop; // closed by the user, or a host that is not valid
    }
}

class Agent_connection::Slot
{
public:
    explicit Slot(const Tiles& tiles) : session{tiles} {}

    Client_session             session;
    bool                       is_rejoin {false};
    bool                       is_started{false}; // the game has started in this session
    std::optional<Session_end> end;               // not yet decided on
};

Agent_connection::Agent_connection(const Tiles& tiles, Agent_tools& tools, const Agent_settings& settings)
    : m_tiles   {tiles}
    , m_tools   {tools}
    , m_settings{settings}
    , m_store   {settings.state_directory}
{
}

Agent_connection::~Agent_connection() noexcept
{
    m_tools.set_session(nullptr); // before the session goes
}

auto Agent_connection::make_slot() -> std::unique_ptr<Slot>
{
    std::unique_ptr<Slot> slot = std::make_unique<Slot>(m_tiles);
    Slot* const           raw  = slot.get();
    slot->session.set_start_handler([this, raw]() -> void { on_session_start(*raw); });
    slot->session.set_end_handler([this, raw](const Session_end end) -> void { on_session_end(*raw, end); });
    return slot;
}

void Agent_connection::start()
{
    if (!is_valid_player_name(m_settings.name)) {
        m_ended_text = fmt::format("The name can not be used: 1 to {} bytes of text without control characters, and no space at either end.", max_name_length);
        log_agent->error("{}", m_ended_text.value());
        return;
    }
    m_store.load();
    for (const Rejoin_ticket& ticket : m_store.get_tickets()) {
        if ((ticket.address == m_settings.address) && (ticket.port == m_settings.port) && (ticket.player_name == m_settings.name)) {
            m_ticket = ticket;
            break;
        }
    }
    begin_attempt(m_ticket.has_value());
}

void Agent_connection::begin_attempt(const bool is_rejoin)
{
    m_retry_is_rejoin.reset();
    m_pending = make_slot();
    m_pending->is_rejoin = is_rejoin;
    ++m_attempt_count;
    log_agent->info("{} {}:{} as {} (try {})", is_rejoin ? "Rejoining" : "Joining", m_settings.address, m_settings.port, m_settings.name, m_attempt_count);
    if (is_rejoin) {
        static_cast<void>(m_pending->session.rejoin(m_settings.address, m_settings.port, m_ticket.value().token)); // an end is told to the handler
    } else {
        static_cast<void>(m_pending->session.connect(m_settings.address, m_settings.port, m_settings.name, Seat_kind::agent));
    }
}

void Agent_connection::on_session_start(Slot& slot)
{
    slot.is_started = true;
    const std::string& token = slot.session.get_token();
    if (!m_ticket.has_value()) {
        m_ticket = Rejoin_ticket{.address = m_settings.address, .port = m_settings.port, .player_name = m_settings.name};
    }
    m_ticket.value().token = token;
    m_store.save(m_ticket.value());
    m_tools.set_session(&slot.session);
    m_attempt_count = 0;
    log_agent->info("The game has started, player {}", slot.session.get_player());
}

void Agent_connection::on_session_end(Slot& slot, const Session_end end)
{
    slot.end = end; // decided on in poll(): this runs inside the session
}

void Agent_connection::drop_ticket()
{
    if (m_ticket.has_value()) {
        m_store.remove(m_ticket.value());
        m_ticket.reset();
    }
}

void Agent_connection::schedule_retry(const bool is_rejoin)
{
    m_retry_is_rejoin = is_rejoin;
    m_retry_at        = std::chrono::steady_clock::now() + get_retry_delay(m_attempt_count);
}

// A session that ended: what comes next
void Agent_connection::decide(Slot& slot)
{
    const Session_end end       = slot.end.value();
    const Player_view* const view = slot.session.get_view();
    const bool is_game_over = slot.is_started && (view != nullptr) && (view->winner != no_player);
    const Next_step step = decide_next_step(slot.is_started, slot.is_rejoin, is_game_over, end, slot.session.get_refusal());
    log_agent->info("{}: {}", slot.session.get_end_text(), (step == Next_step::stop) ? "no more tries" : "trying again");
    if (is_game_over) {
        drop_ticket();
    }
    switch (step) {
        case Next_step::retry_same: schedule_retry(false); break;
        case Next_step::rejoin:     schedule_retry(m_ticket.has_value()); break;
        case Next_step::join_new:
            drop_ticket();
            m_attempt_count = 0;
            begin_attempt(false);
            break;
        case Next_step::stop:
            if ((end == Session_end::refused) && ((slot.session.get_refusal() == Refusal_reason::game_ended) || (slot.session.get_refusal() == Refusal_reason::bad_token))) {
                drop_ticket(); // nothing to come back to
            }
            m_ended_text = slot.session.get_end_text();
            break;
    }
}

void Agent_connection::poll(const int timeout_ms)
{
    if (m_is_closed) {
        return;
    }
    if (m_active) {
        m_active->session.poll(0);
    }
    if (m_pending) {
        m_pending->session.poll(timeout_ms);
    }
    // The tools use the pending session from its start on; the old one can go now
    if (m_pending && m_pending->is_started) {
        m_active  = std::move(m_pending);
        m_pending.reset();
    }
    if (m_active && !m_active->end.has_value() && m_ticket.has_value()) {
        const Player_view* const view = m_active->session.get_view();
        if ((view != nullptr) && (view->winner != no_player)) {
            drop_ticket(); // the game is over: nothing to come back to
        }
    }
    if (m_active && m_active->end.has_value()) {
        decide(*m_active);
        m_active->end.reset();
        if (m_ended_text.has_value()) {
            m_pending.reset();
        }
    }
    if (m_pending && m_pending->end.has_value()) {
        std::unique_ptr<Slot> ended = std::move(m_pending);
        m_pending.reset();
        decide(*ended); // a new attempt does not need the old session
    }
    if (m_retry_is_rejoin.has_value() && !m_pending && !m_ended_text.has_value() && (std::chrono::steady_clock::now() >= m_retry_at)) {
        begin_attempt(m_retry_is_rejoin.value());
    }
}

void Agent_connection::close()
{
    m_is_closed = true;
    for (std::unique_ptr<Slot>* const slot : {&m_active, &m_pending}) {
        if (*slot) {
            (*slot)->session.close();
            (*slot)->session.poll(0); // sends what is queued
        }
    }
}

auto Agent_connection::get_state() const -> Connection_state
{
    if (m_ended_text.has_value()) {
        return Connection_state::ended;
    }
    if (m_active) {
        return (m_active->session.get_session_state() != Session_state::closed) ? Connection_state::playing : Connection_state::lost;
    }
    return (m_pending && (m_pending->session.get_session_state() == Session_state::lobby)) ? Connection_state::lobby : Connection_state::connecting;
}

auto Agent_connection::get_status_text() const -> std::string
{
    const std::string host = fmt::format("{}:{}", m_settings.address, m_settings.port);
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    const long long seconds = m_retry_is_rejoin.has_value()
        ? std::max<long long>(0, std::chrono::duration_cast<std::chrono::seconds>(m_retry_at - now).count()) + 1
        : 0;
    switch (get_state()) {
        case Connection_state::ended:
            return fmt::format("NO CONNECTION: {}. This program makes no more tries.\n", m_ended_text.value());
        case Connection_state::lost:
            return fmt::format(
                "The connection to {} is lost. The program rejoins by itself (try {}{}); call wait.\n",
                host, m_attempt_count + 1, m_retry_is_rejoin.has_value() ? fmt::format(", next in {} s", seconds) : std::string{}
            );
        case Connection_state::lobby: {
            const Lobby_state& lobby = m_pending->session.get_lobby();
            std::string        names;
            for (const std::string& name : lobby.player_names) {
                names += (names.empty() ? "" : ", ") + quote_name(name);
            }
            return fmt::format(
                "The game has not started. You are in the lobby of {} with {} ({} of {} places); the host starts it. Call wait.\n",
                host, names, lobby.player_names.size(), lobby.max_player_count
            );
        }
        case Connection_state::connecting:
            return m_retry_is_rejoin.has_value()
                ? fmt::format("The game has not started. No host answers at {}; the program tries again in {} s (try {}). Call wait.\n", host, seconds, m_attempt_count + 1)
                : fmt::format("The game has not started. Connecting to {}. Call wait.\n", host);
        case Connection_state::playing:
            return {};
    }
    return {};
}

auto Agent_connection::send_note(const std::string& text) -> bool
{
    return m_active && (m_active->session.get_session_state() == Session_state::playing) && m_active->session.send_note(text);
}

} // namespace hextiles
