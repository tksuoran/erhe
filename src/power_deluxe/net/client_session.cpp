#include "client_session.hpp"

#include "definition_hash.hpp"
#include "name_text.hpp"
#include "session_log.hpp"
#include "tiles.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <optional>
#include <utility>
#include <variant>

namespace power_deluxe {

auto c_str(const Session_end end) -> const char*
{
    switch (end) {
        case Session_end::none:            return "The session has not ended";
        case Session_end::closed_by_user:  return "The session was closed";
        case Session_end::connect_failed:  return "The host was not found";
        case Session_end::refused:         return "The host refused the connection";
        case Session_end::closed_by_host:  return "The host closed the connection";
        case Session_end::connection_lost: return "The connection to the host was lost";
        case Session_end::bad_host:        return "The host sent something that is not valid";
        case Session_end::bad_definitions: return "The unit and terrain definitions of the host cannot be used";
        default:                           return "?";
    }
}

Client_session::Client_session(std::shared_ptr<const Tiles> tiles, const Program_clock& clock)
    : Session{std::move(tiles)}
    , m_clock{clock}
{
    m_client.set_clock(clock.get_limit_clock());
}

Client_session::~Client_session() noexcept = default;

auto Client_session::connect(
    const std::string& address,
    const int          port,
    const std::string& player_name,
    const Seat_kind    kind,
    const std::optional<erhe::net::Shared_key>& key
) -> bool
{
    if (!is_valid_player_name(player_name)) {
        return false;
    }
    m_player_name = player_name;
    m_kind        = kind;
    m_token.clear();
    reset_tiles();
    return open(address, port, Entry::join, key);
}

auto Client_session::get_player_name() const -> const std::string&
{
    return m_player_name;
}

auto Client_session::set_style(const std::string& style, const Style_display display) -> bool
{
    if (!is_valid_style(style)) {
        return false;
    }
    m_style         = style;
    m_style_display = display;
    return true;
}

auto Client_session::rejoin(const std::string& address, const int port, const std::string& token, const std::optional<erhe::net::Shared_key>& key) -> bool
{
    m_token = token;
    return open(address, port, Entry::rejoin, key);
}

auto Client_session::open(const std::string& address, const int port, const Entry entry, const std::optional<erhe::net::Shared_key>& key) -> bool
{
    // A new client, so that no event of an earlier connection arrives in this one
    m_client = erhe::net::Client{};
    m_client.set_connected_handler   ([this]() -> void { on_connected(); });
    m_client.set_receive_handler     ([this](const std::span<const std::byte> message) -> void { on_message(message); });
    m_client.set_disconnected_handler([this](const erhe::net::Disconnect_reason reason) -> void { on_disconnected(reason); });
    m_entry         = entry;
    m_player        = no_player;
    m_lobby         = Lobby_state{};
    m_view          = Player_view{};
    m_turn_seconds_left = no_turn_limit;
    m_end           = Session_end::none;
    m_address       = address;
    m_network_state = erhe::net::Network_state::possible;
    m_refusal       = Refusal_reason::unknown;
    m_free_names.clear();
    m_definition_error.clear();
    m_has_key           = key.has_value();
    m_has_host_answered = false;
    m_is_unanswered     = false;
    m_session_state = Session_state::connecting;
    m_pending_requests.clear();
    m_pending_messages.clear();
    m_messages.clear();
    m_away_players.clear();
    m_last_heard.reset();
    const bool is_connecting = key.has_value() ? m_client.connect(address.c_str(), port, key.value()) : m_client.connect(address.c_str(), port);
    if (!is_connecting) {
        end(Session_end::connect_failed);
        return false;
    }
    return true;
}

void Client_session::poll(const int timeout_ms)
{
    m_client.poll(timeout_ms);
    keep_alive();
}

void Client_session::keep_alive()
{
    if ((m_session_state == Session_state::closed) || !m_last_heard.has_value()) {
        return;
    }
    if (m_clock.get_limit_time() > (m_last_heard.value() + m_alive_timing.silence_limit)) {
        log_session->warn("The host was silent for too long");
        end(Session_end::connection_lost);
        m_client.disconnect(); // the second call drops what can not be sent
        return;
    }
    const Program_clock::Time_point now = m_clock.get_time_of_others();
    if (now >= m_next_alive) {
        m_next_alive = now + m_alive_timing.interval;
        static_cast<void>(m_client.send(encode(Alive_message{}))); // a full queue is full of other signs of life
    }
}

void Client_session::close()
{
    end(Session_end::closed_by_user);
}

auto Client_session::send_command(const Game_command& command) -> uint32_t
{
    if ((m_session_state != Session_state::playing) || (m_pending_requests.size() >= static_cast<std::size_t>(max_pending_commands))) {
        return no_request;
    }
    const uint32_t request = m_last_request + 1;
    if (m_client.send(encode(Command_message{.request = request, .command = command})) != erhe::net::Send_result::queued) {
        return no_request;
    }
    m_last_request = request;
    m_pending_requests.push_back(request);
    return request;
}

auto Client_session::send_note(const std::string& text) -> bool
{
    return
        (m_session_state == Session_state::playing) &&
        is_valid_note(text) &&
        (m_client.send(encode(Note_message{.text = text})) == erhe::net::Send_result::queued);
}

auto Client_session::send_message(const int receiver, const std::string& text) -> uint32_t
{
    const bool can_send = (m_session_state == Session_state::playing) && (m_pending_messages.size() < static_cast<std::size_t>(max_pending_commands));
    if (!can_send || !is_valid_player_message(text)) {
        return no_request;
    }
    const uint32_t request = m_last_request + 1;
    if (m_client.send(encode(Send_message_message{.request = request, .receiver = receiver, .text = text})) != erhe::net::Send_result::queued) {
        return no_request;
    }
    m_last_request = request;
    m_pending_messages.push_back(request);
    return request;
}

auto Client_session::get_view() const -> const Player_view*
{
    return m_view.players.empty() ? nullptr : &m_view;
}

auto Client_session::get_end() const -> Session_end
{
    return m_end;
}

auto Client_session::get_refusal() const -> Refusal_reason
{
    return m_refusal;
}

auto Client_session::get_free_names() const -> std::span<const std::string>
{
    return m_free_names;
}

auto Client_session::get_end_text() const -> const char*
{
    if (m_end == Session_end::bad_definitions) {
        return m_definition_error.c_str();
    }
    if (m_network_state == erhe::net::Network_state::no_network) {
        return "This device has no network connection. Check its Wi-Fi, then try again.";
    }
    if (m_network_state == erhe::net::Network_state::other_network) {
        return (m_end == Session_end::connection_lost)
            ? "The connection to the host was lost: this device is no longer in the same network. Check its Wi-Fi."
            : "The host was not found. This device is in another network than that address. Check its Wi-Fi, the address and the port.";
    }
    if (m_has_key && (m_end == Session_end::connect_failed)) {
        return "No connection to the host: the address, the port or the key can be wrong, or the host has no game open";
    }
    if (m_is_unanswered) {
        return "The host closed the connection without an answer: it can require an invitation";
    }
    return (m_end == Session_end::refused) ? c_str(m_refusal) : c_str(m_end);
}

auto Client_session::has_host_answered() const -> bool
{
    return m_has_host_answered;
}

auto Client_session::get_token() const -> const std::string&
{
    return m_token;
}

void Client_session::set_start_handler(Start_handler handler)
{
    m_start_handler = std::move(handler);
}

void Client_session::set_end_handler(End_handler handler)
{
    m_end_handler = std::move(handler);
}

void Client_session::set_alive_timing(const Alive_timing& timing)
{
    m_alive_timing = timing;
}

void Client_session::on_connected()
{
    const uint64_t definition_hash = get_definition_hash(*get_tiles());
    m_last_heard = m_clock.get_limit_time();
    m_next_alive = m_clock.get_time_of_others() + m_alive_timing.interval;
    m_client.send(
        (m_entry == Entry::rejoin)
            ? encode(Rejoin_message{.definition_hash = definition_hash, .token = m_token})
            : encode(Join_message  {.definition_hash = definition_hash, .name = m_player_name, .kind = m_kind, .style = m_style, .style_display = m_style_display})
    );
}

void Client_session::on_message(const std::span<const std::byte> message)
{
    m_has_host_answered = true;
    const std::optional<Host_message> host_message = decode_host_message(erhe::net::to_string_view(message));
    const bool is_sign_of_life = host_message.has_value() && std::holds_alternative<Alive_message>(host_message.value());
    if (!is_sign_of_life || m_clock.counts_signs_of_life()) {
        m_last_heard = std::max(m_last_heard, std::optional<Program_clock::Time_point>{m_clock.get_arrival_time()});
    }
    if (host_message.has_value() && !is_sign_of_life) {
        report_change();
    }
    const bool is_ok = host_message.has_value() && std::visit(
        [this](const auto& concrete_message) -> bool { return handle(concrete_message); },
        host_message.value()
    );
    if (!is_ok) {
        log_session->warn("The host sent a message that is not valid ({} bytes)", message.size());
        end(Session_end::bad_host);
    }
}

void Client_session::on_disconnected(const erhe::net::Disconnect_reason reason)
{
    const bool is_closed_by_host = (reason != erhe::net::Disconnect_reason::local_request) && (reason != erhe::net::Disconnect_reason::connect_failed);
    if (m_session_state != Session_state::closed) {
        m_is_unanswered = is_closed_by_host && !m_has_key && !m_has_host_answered;
    }
    switch (reason) {
        case erhe::net::Disconnect_reason::local_request:  end(Session_end::closed_by_user);  break;
        case erhe::net::Disconnect_reason::peer_closed:    end(Session_end::closed_by_host);  break;
        case erhe::net::Disconnect_reason::connect_failed: end(Session_end::connect_failed);  break;
        case erhe::net::Disconnect_reason::protocol_error: end(Session_end::bad_host);        break;
        default:                                           end(Session_end::connection_lost); break;
    }
}

// The first reason stays: the events of the closing connection follow it
void Client_session::end(const Session_end end)
{
    if (m_session_state == Session_state::closed) {
        return;
    }
    m_session_state = Session_state::closed;
    m_end           = end;
    if ((end == Session_end::connect_failed) || (end == Session_end::connection_lost)) {
        m_network_state = erhe::net::get_network_state(m_address);
    }
    m_pending_requests.clear();
    m_pending_messages.clear();
    m_client.disconnect();
    log_session->info("{}", get_end_text());
    report_change();
    if (m_end_handler && (end != Session_end::closed_by_user)) {
        m_end_handler(end);
    }
}

// The host has the game, so its definitions count; the ones of this program stay as they are
void Client_session::set_player_naming(const Player_naming naming)
{
    m_player_naming = naming;
}

// m_player_name stays the name of the host, which a rejoin asks for
void Client_session::apply_player_names()
{
    if ((m_player >= 0) && (static_cast<std::size_t>(m_player) < m_lobby.player_names.size())) {
        m_player_name = m_lobby.player_names[static_cast<std::size_t>(m_player)];
    }
    if (m_player_naming == Player_naming::by_color) {
        for (std::size_t i = 0; i < m_lobby.player_names.size(); ++i) {
            m_lobby.player_names[i] = get_color_name(static_cast<int>(i));
        }
    }
}

auto Client_session::handle(const Definitions_message& message) -> bool
{
    if ((m_session_state != Session_state::connecting) || ((m_entry == Entry::join) && !m_token.empty())) {
        return false;
    }
    std::string                  error;
    std::shared_ptr<const Tiles> tiles = make_tiles(message.texts, error);
    if (tiles && (get_definition_hash(*tiles) != message.definition_hash)) {
        error = "they are not those that it announced";
        tiles.reset();
    }
    if (!tiles) {
        m_definition_error = fmt::format("{}: {}", c_str(Session_end::bad_definitions), error);
        end(Session_end::bad_definitions);
        return true;
    }
    set_tiles(std::move(tiles));
    return true;
}

auto Client_session::handle(const Welcome_message& message) -> bool
{
    if ((m_session_state != Session_state::connecting) || (m_entry != Entry::join) || message.token.empty()) {
        return false;
    }
    m_token = message.token;
    return true;
}

auto Client_session::handle(const Lobby_message& message) -> bool
{
    const bool is_welcome = (m_session_state == Session_state::connecting) && (m_entry == Entry::join) && !m_token.empty();
    if (!is_welcome && (m_session_state != Session_state::lobby)) {
        return false;
    }
    m_lobby         = message.lobby;
    m_player        = message.player;
    m_session_state = Session_state::lobby;
    apply_player_names();
    report_lobby();
    return true;
}

auto Client_session::handle(const Game_start_message& message) -> bool
{
    const bool is_back = (m_session_state == Session_state::connecting) && (m_entry == Entry::rejoin);
    if (!is_back && (m_session_state != Session_state::lobby)) {
        return false;
    }
    m_player        = message.player;
    m_lobby.player_names = message.player_names;
    apply_player_names();
    m_view          = make_empty_view(message.player, message.map_width, message.map_height, message.parameters, m_lobby.player_names);
    m_turn_seconds_left = no_turn_limit;
    m_session_state = Session_state::playing;
    m_lobby.player_kinds = message.player_kinds;
    m_lobby.host_role    = message.host_role;
    if (m_start_handler) {
        m_start_handler();
    }
    return true;
}

auto Client_session::handle(const View_message& message) -> bool
{
    if ((m_session_state != Session_state::playing) || (apply_view_update(*get_tiles(), message.update, m_view) != View_update_result::ok)) {
        return false;
    }
    report_view(m_view);
    return true;
}

auto Client_session::handle(const Away_message& message) -> bool
{
    const bool are_players = std::all_of(
        message.away_players.begin(),
        message.away_players.end(),
        [this](const int player) -> bool { return player < static_cast<int>(m_view.players.size()); }
    );
    if ((m_session_state != Session_state::playing) || !are_players) {
        return false;
    }
    m_away_players = message.away_players;
    report_away();
    return true;
}

auto Client_session::handle(const Alive_message&) -> bool
{
    return true;
}

auto Client_session::handle(const Turn_limit_message& message) -> bool
{
    if (m_session_state != Session_state::playing) {
        return false;
    }
    m_turn_seconds_left = message.seconds_left;
    m_turn_limit_told   = m_clock.get_arrival_time();
    return true;
}

auto Client_session::get_turn_seconds_left() const -> std::optional<int>
{
    const bool is_my_turn = (m_session_state == Session_state::playing) && (m_view.winner == no_player) && (m_view.current_player == m_player);
    if (!is_my_turn || (m_turn_seconds_left == no_turn_limit)) {
        return std::nullopt;
    }
    const std::chrono::seconds passed = std::chrono::duration_cast<std::chrono::seconds>(m_clock.get_limit_time() - m_turn_limit_told);
    return std::max(0, m_turn_seconds_left - static_cast<int>(passed.count()));
}

auto Client_session::handle(const Result_message& message) -> bool
{
    const std::vector<uint32_t>::const_iterator i = std::find(m_pending_requests.begin(), m_pending_requests.end(), message.request);
    if (i == m_pending_requests.end()) {
        return false;
    }
    m_pending_requests.erase(i);
    report_result(message.request, message.result);
    return true;
}

// Rising, so that m_messages never has more than all players can send in a game
auto Client_session::has_next_numbers(const std::span<const Player_message> messages) const -> bool
{
    const int highest_number = max_game_message_count * static_cast<int>(m_view.players.size());
    int       last_number    = m_messages.empty() ? 0 : m_messages.back().number;
    for (const Player_message& entry : messages) {
        if ((entry.number <= last_number) || (entry.number > highest_number)) {
            return false;
        }
        last_number = entry.number;
    }
    return true;
}

auto Client_session::handle(const Player_messages_message& message) -> bool
{
    const int  player_count = static_cast<int>(m_view.players.size());
    const bool are_valid    = std::all_of(
        message.messages.begin(),
        message.messages.end(),
        [this, player_count](const Player_message& entry) -> bool {
            const bool is_mine = (entry.sender == m_player) || (entry.receiver == m_player) || (entry.receiver == no_player);
            return (entry.sender < player_count) && (entry.receiver < player_count) && is_mine;
        }
    );
    if ((m_session_state != Session_state::playing) || !are_valid || !has_next_numbers(message.messages)) {
        return false;
    }
    for (const Player_message& entry : message.messages) {
        add_message(entry);
    }
    return true;
}

auto Client_session::handle(const Message_result_message& message) -> bool
{
    const std::vector<uint32_t>::const_iterator i = std::find(m_pending_messages.begin(), m_pending_messages.end(), message.request);
    if (i == m_pending_messages.end()) {
        return false;
    }
    m_pending_messages.erase(i);
    report_message_result(message.request, message.result);
    return true;
}

auto Client_session::handle(const Refusal_message& message) -> bool
{
    m_refusal    = message.reason;
    m_free_names = message.free_names;
    end(Session_end::refused);
    return true;
}

} // namespace power_deluxe
