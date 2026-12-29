#include "agent_connection.hpp"

#include "agent_format.hpp"
#include "agent_log.hpp"
#include "agent_tools.hpp"
#include "protocol.hpp"
#include "report.hpp"
#include "tiles.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <utility>

namespace power_deluxe {

namespace {

constexpr std::chrono::milliseconds first_retry_delay{500};
constexpr std::chrono::milliseconds longest_retry_delay{10000};

// Why a session ended, for a text that an agent reads
[[nodiscard]] auto describe_end(const Client_session& session) -> std::string
{
    std::string text = session.get_end_text();
    std::string names;
    for (const std::string& name : session.get_free_names()) {
        names += (names.empty() ? "" : ", ") + quote_name(name);
    }
    return names.empty() ? text : fmt::format("{}; free are {}", text, names);
}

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
    const Game_phase     phase,
    const Entry_kind     entry,
    const Session_end    end,
    const Refusal_reason refusal
) -> Next_step
{
    const bool was_rejoin = entry == Entry_kind::rejoin;
    switch (end) {
        case Session_end::connect_failed:
        case Session_end::connection_lost:
        case Session_end::closed_by_host: // also what a host that stopped looks like; a host that ends the game says so with a refusal
            if (phase == Game_phase::over) {
                return Next_step::stop;
            }
            return ((phase == Game_phase::running) || was_rejoin) ? Next_step::rejoin : Next_step::retry_same;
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
                    return (was_rejoin && (phase == Game_phase::not_started)) ? Next_step::join_new : Next_step::stop;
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
    Slot(std::shared_ptr<const Tiles> tiles, const Program_clock& clock) : session{std::move(tiles), clock} {}

    Client_session             session;
    Entry_kind                 entry     {Entry_kind::join};
    bool                       is_started{false}; // the game has started in this session
    std::optional<Session_end> end;               // not yet decided on
};

Agent_connection::Agent_connection(std::shared_ptr<const Tiles> tiles, const Program_clock& clock, Agent_tools& tools, const Agent_settings& settings)
    : m_tiles   {std::move(tiles)}
    , m_clock   {clock}
    , m_tools   {tools}
    , m_settings{settings}
    , m_store   {settings.state_directory}
    , m_outcome {settings.state_directory}
    , m_silence {clock, settings.host_silence_limit}
{
}

Agent_connection::~Agent_connection() noexcept
{
    m_tools.set_session(nullptr); // before the session goes
}

auto Agent_connection::make_slot(const Entry_kind entry) -> std::unique_ptr<Slot>
{
    // With the definitions of the game that it comes back to, the tools keep what they know of it
    const bool            is_back = (entry == Entry_kind::rejoin) && m_active;
    std::unique_ptr<Slot> slot    = std::make_unique<Slot>(is_back ? m_active->session.get_tiles() : m_tiles, m_clock);
    Slot* const           raw  = slot.get();
    slot->session.set_start_handler([this, raw]() -> void { on_session_start(*raw); });
    slot->session.set_end_handler([this, raw](const Session_end end) -> void { on_session_end(*raw, end); });
    return slot;
}

void Agent_connection::start()
{
    if (!is_valid_player_name(m_settings.name)) {
        stop(fmt::format("The name cannot be used: 1 to {} bytes of text without control characters, and no space at either end", max_name_length));
        return;
    }
    m_store.load();
    for (const Rejoin_ticket& ticket : m_store.get_tickets()) {
        if ((ticket.address == m_settings.address) && (ticket.port == m_settings.port) && (ticket.player_name == m_settings.name)) {
            m_ticket = ticket;
            break;
        }
    }
    m_silence.on_answer(); // the time counts from here
    if (m_ticket.has_value()) {
        m_outcome.set(Agent_outcome::in_game, "coming back to the game");
        begin_attempt(Entry_kind::rejoin);
    } else {
        m_outcome.set(Agent_outcome::waiting, "no game has started");
        begin_attempt(Entry_kind::join);
    }
}

void Agent_connection::begin_attempt(const Entry_kind entry)
{
    const bool is_rejoin = entry == Entry_kind::rejoin;
    m_retry.reset();
    m_pending = make_slot(entry);
    m_pending->entry = entry;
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
    if (slot.entry == Entry_kind::join) {
        m_tools.forget_game();
    }
    m_tools.set_session(&slot.session);
    m_outcome.set(Agent_outcome::in_game, "the game runs");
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

void Agent_connection::schedule_retry(const Entry_kind entry)
{
    m_retry    = entry;
    m_retry_at = m_clock.get_time() + get_retry_delay(m_attempt_count);
}

// Nothing more is tried; how a game that the agent has finished ended stays
void Agent_connection::stop(const std::string& reason)
{
    m_ended_text = reason;
    m_retry.reset();
    log_agent->info("{}: no more tries", reason);
    const std::optional<Agent_outcome> outcome = m_outcome.get();
    if ((outcome != Agent_outcome::game_over) && (outcome != Agent_outcome::out)) {
        m_outcome.set(Agent_outcome::ended, reason);
    }
}

void Agent_connection::follow_game(const Player_view& view)
{
    if (view.winner != no_player) {
        drop_ticket(); // the game is over: nothing to come back to
        if (m_outcome.get() != Agent_outcome::game_over) {
            m_outcome.set(Agent_outcome::game_over, fmt::format("{} has won {}", view.players[static_cast<std::size_t>(view.winner)].name, describe_win_reason(get_win_reason(view))));
        }
    } else if (view.players[static_cast<std::size_t>(view.player)].eliminated && (m_outcome.get() != Agent_outcome::out)) {
        m_outcome.set(Agent_outcome::out, "the player is out and the game goes on");
    }
}

auto Agent_connection::is_host_there() const -> bool
{
    const auto is_answered = [](const std::unique_ptr<Slot>& slot) -> bool {
        return slot && ((slot->session.get_session_state() == Session_state::lobby) || (slot->session.get_session_state() == Session_state::playing));
    };
    return is_answered(m_active) || is_answered(m_pending);
}

// A session that ended: what comes next
void Agent_connection::decide(Slot& slot)
{
    const Session_end end = slot.end.value();
    const Player_view* const view    = slot.session.get_view();
    const bool               is_over = (view != nullptr) && (view->winner != no_player);
    const Game_phase         phase   = !slot.is_started ? Game_phase::not_started : (is_over ? Game_phase::over : Game_phase::running);
    const Next_step          step    = decide_next_step(phase, slot.entry, end, slot.session.get_refusal());
    log_agent->info("{}", slot.session.get_end_text());
    if (end == Session_end::refused) {
        m_silence.on_answer();
    }
    switch (step) {
        case Next_step::retry_same: schedule_retry(Entry_kind::join); break;
        case Next_step::rejoin:     schedule_retry(m_ticket.has_value() ? Entry_kind::rejoin : Entry_kind::join); break;
        case Next_step::join_new:
            drop_ticket();
            m_outcome.set(Agent_outcome::waiting, "the game before has ended, and no other has started");
            m_attempt_count = 0;
            begin_attempt(Entry_kind::join);
            break;
        case Next_step::stop:
            if ((end == Session_end::refused) && ((slot.session.get_refusal() == Refusal_reason::game_ended) || (slot.session.get_refusal() == Refusal_reason::bad_token))) {
                drop_ticket(); // nothing to come back to
            }
            stop(describe_end(slot.session));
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
    // Not the last view of a lost session, whose game can be another one than the next
    if (m_active && ((m_active->session.get_session_state() == Session_state::playing) || m_active->end.has_value())) {
        const Player_view* const view = m_active->session.get_view();
        if (view != nullptr) {
            follow_game(*view);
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
    if (m_ended_text.has_value()) {
        return;
    }
    if (is_host_there()) {
        m_silence.on_answer();
    } else if (m_silence.is_over_limit()) {
        m_pending.reset();
        stop(m_silence.get_text()); // the ticket stays: the host can be back when the program is started again
        return;
    }
    if (m_retry.has_value() && !m_pending && (m_clock.get_time() >= m_retry_at)) {
        begin_attempt(m_retry.value());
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
    const Program_clock::Time_point now = m_clock.get_time();
    const long long seconds = m_retry.has_value()
        ? std::max<long long>(0, std::chrono::duration_cast<std::chrono::seconds>(m_retry_at - now).count()) + 1
        : 0;
    switch (get_state()) {
        case Connection_state::ended:
            return fmt::format("NO CONNECTION: {}. This program makes no more tries.\n", m_ended_text.value());
        case Connection_state::lost:
            return fmt::format(
                "The connection to {} is lost. The program rejoins by itself (try {}{}); call wait.\n",
                host, m_attempt_count + 1, m_retry.has_value() ? fmt::format(", next in {} s", seconds) : std::string{}
            );
        case Connection_state::lobby: {
            const Lobby_state& lobby = m_pending->session.get_lobby();
            std::string        names;
            for (const std::string& name : lobby.player_names) {
                names += (names.empty() ? "" : ", ") + quote_name(name);
            }
            if (lobby.turn > 0) {
                const std::ptrdiff_t open_count = std::count(lobby.seat_states.begin(), lobby.seat_states.end(), Seat_state::open);
                return fmt::format(
                    "The game goes on in turn {} from where it was stopped, when its players are back. You are in the lobby of {}; its players are {}, {} missing. Call wait.\n",
                    lobby.turn, host, names, open_count
                );
            }
            return fmt::format(
                "The game has not started. You are in the lobby of {} with {} ({} of {} places); the host starts it. Call wait.\n",
                host, names, lobby.player_names.size(), lobby.max_player_count
            );
        }
        case Connection_state::connecting:
            return m_retry.has_value()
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

} // namespace power_deluxe
