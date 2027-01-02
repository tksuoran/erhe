#include "host_session.hpp"

#include "continued_game.hpp"
#include "definition_hash.hpp"
#include "name_text.hpp"
#include "session_log.hpp"
#include "tiles.hpp"

#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <random>
#include <utility>
#include <variant>

namespace power_deluxe {

namespace {

constexpr int         host_player          = 0;   // in the player role
constexpr std::size_t token_word_count     = token_length / 8; // of 32 bits
constexpr int         max_messages_in_poll = 2 * max_pending_commands;

// Not from the generator of the game, whose numbers players see as results
[[nodiscard]] auto make_token() -> std::string
{
    std::random_device random_device;
    std::string        token;
    for (std::size_t i = 0; i < token_word_count; ++i) {
        token += fmt::format("{:08x}", static_cast<uint32_t>(random_device()));
    }
    return token;
}

// Takes the same time wherever the first difference is
[[nodiscard]] auto is_same_token(const std::string& a, const std::string& b) -> bool
{
    if (a.size() != b.size()) {
        return false;
    }
    unsigned int difference = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        difference |= static_cast<unsigned int>(static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b[i]));
    }
    return difference == 0;
}

}

auto c_str(const Host_result result) -> const char*
{
    switch (result) {
        case Host_result::ok:               return "OK";
        case Host_result::bad_player_name:  return "The name cannot be used";
        case Host_result::bad_player_count: return "The number of players is not supported";
        case Host_result::listen_failed:    return "The port cannot be used";
        case Host_result::not_in_lobby:     return "The lobby is not open";
        case Host_result::no_map:           return "No map was chosen";
        case Host_result::setup_failed:     return "The game cannot be set up";
        case Host_result::not_playing:      return "The game does not run";
        case Host_result::player_not_away:  return "The player is not away";
        case Host_result::player_is_out:    return "The player is out of the game";
        case Host_result::game_goes_on:     return "The map and the parameters are those of the recording";
        case Host_result::seats_are_open:   return "The game waits for a player; take all seats or drop them";
        case Host_result::nobody_is_there:  return "No player is there";
        case Host_result::seat_not_open:    return "The game does not wait for this player";
        case Host_result::no_key:           return "The computer could not make a key for the invitation";
        case Host_result::bad_public_address: return "The public address is no name or IPv4 address";
        default:                            return "?";
    }
}

Host_session::Host_session(std::shared_ptr<const Tiles> tiles, const Program_clock& clock)
    : Session{std::move(tiles)}
    , m_clock{clock}
{
    m_server.set_clock(clock.get_limit_clock());
}

Host_session::~Host_session() noexcept = default;

auto Host_session::open(const Host_settings& settings) -> Host_result
{
    const bool is_continued = settings.continued_game != nullptr;
    if (!is_continued && (settings.role == Host_role::player) && !is_valid_player_name(settings.player_name)) {
        return Host_result::bad_player_name;
    }
    if (!is_continued && ((settings.player_limit < 2) || (settings.player_limit > max_player_count))) {
        return Host_result::bad_player_count;
    }

    // A new server, so that no event of an earlier one arrives in this one
    m_server = erhe::net::Server{};
    m_server.set_connected_handler(
        [this](const erhe::net::Connection_id connection, const std::string& address) -> void { on_connected(connection, address); }
    );
    m_server.set_receive_handler(
        [this](const erhe::net::Connection_id connection, const std::span<const std::byte> message) -> void { on_message(connection, message); }
    );
    m_server.set_disconnected_handler(
        [this](const erhe::net::Connection_id connection, const erhe::net::Disconnect_reason reason) -> void { on_disconnected(connection, reason); }
    );
    m_session_state = Session_state::closed;
    m_settings      = settings;
    m_is_continued  = is_continued;
    reset_tiles();
    if (is_continued) {
        set_tiles(settings.continued_game->tiles);
        m_settings.role         = settings.continued_game->host_role;
        m_settings.player_limit = static_cast<int>(settings.continued_game->recording.header.players.size());
    }
    m_definition_hash = get_definition_hash(*get_tiles());
    m_lobby         = Lobby_state{};
    m_state         = Game_state{};
    m_player        = (m_settings.role == Host_role::player) ? host_player : no_player;
    m_recording.reset();
    m_recording_writer.reset();
    m_recording_error.clear();
    m_recording_path.clear();
    m_map.reset();
    m_seats.clear();
    m_peers.clear();
    m_messages.clear();
    m_local_commands.clear();
    m_local_messages.clear();
    m_resigned_players.clear();
    m_away_players.clear();
    m_clock_player = no_player;
    m_next_alive = m_clock.get_time_of_others() + settings.alive_timing.interval;
    m_key.reset();
    if (settings.access == Host_access::by_invitation) {
        m_key = settings.key.has_value() ? settings.key : erhe::net::Shared_key::make_random();
        if (!m_key.has_value()) {
            return Host_result::no_key;
        }
    }
    // Each player and each place to wait twice: a connection that ends, or that the player lost, stays for a moment.
    // All of them can start their handshake at once, as the agents and observers that one script starts.
    const std::size_t connection_limit             = 2 * (m_settings.player_limit + m_settings.waiting_limit);
    const std::size_t connection_limit_per_address = 2 * (m_settings.player_limit + m_settings.waiting_limit_per_address);
    m_server.set_connection_limits(
        erhe::net::Connection_limits{
            .handshakes              = connection_limit,
            .handshakes_per_address  = connection_limit_per_address,
            .connections             = connection_limit,
            .connections_per_address = connection_limit_per_address
        }
    );
    const bool is_listening = m_key.has_value()
        ? m_server.listen(settings.address.c_str(), settings.port, m_key.value())
        : m_server.listen(settings.address.c_str(), settings.port);
    if (!is_listening) {
        return Host_result::listen_failed;
    }
    if (is_continued) {
        add_continued_seats();
    } else if (settings.role == Host_role::player) {
        m_seats.emplace_back().name = settings.player_name;
    }
    m_lobby.host_role        = m_settings.role;
    m_lobby.max_player_count = m_settings.player_limit;
    m_session_state          = Session_state::lobby;
    send_lobby();
    log_session->info("Hosting a game at {} port {}{}", settings.address, settings.port, m_key.has_value() ? " for invited players" : "");
    return Host_result::ok;
}

void Host_session::add_continued_seats()
{
    const Continued_game&   game  = *m_settings.continued_game;
    const Recording_header& header = game.recording.header;
    for (std::size_t player = 0; player < header.players.size(); ++player) {
        Seat& seat = m_seats.emplace_back();
        seat.name          = header.players[player].name;
        seat.kind          = header.players[player].kind;
        seat.recorded_kind = seat.kind;
        seat.style         = header.players[player].style;
        seat.style_display = header.players[player].style_display;
        seat.is_dropped    = game.state.players[player].eliminated;
        // The limits of a whole game go on, those of a turn start again
        for (const Recorded_note& note : game.recording.notes) {
            seat.note_count += (note.player == static_cast<int>(player)) ? 1 : 0;
        }
        for (const Recorded_message& message : game.recording.messages) {
            seat.message_count  += (message.player == static_cast<int>(player)) ? 1 : 0;
            seat.message_number += is_message_of(message, static_cast<int>(player)) ? 1 : 0;
        }
    }
    m_lobby.turn       = game.state.turn;
    m_lobby.map_width  = game.state.map.width();
    m_lobby.map_height = game.state.map.height();
    m_lobby.parameters = get_public_parameters(game.state.parameters);
}

auto Host_session::get_key() const -> const std::optional<erhe::net::Shared_key>&
{
    return m_key;
}

auto Host_session::is_continued() const -> bool
{
    return m_is_continued;
}

auto Host_session::get_connection_count() const -> std::size_t
{
    return m_server.get_client_count();
}

auto Host_session::has_waiting_update(const int player) const -> bool
{
    return !is_away(player) && m_seats[player].update_pending;
}

auto Host_session::get_seat_state(const int player) const -> Seat_state
{
    const Seat& seat = m_seats[player];
    if (is_local(player) || (seat.connection != erhe::net::Connection_id::none)) {
        return Seat_state::taken;
    }
    return seat.is_dropped ? Seat_state::dropped : Seat_state::open;
}

auto Host_session::drop_seat(const int player) -> Host_result
{
    if ((m_session_state != Session_state::lobby) || !m_is_continued) {
        return Host_result::not_in_lobby;
    }
    if (get_seat_state(player) != Seat_state::open) {
        return Host_result::seat_not_open;
    }
    m_seats[player].is_dropped = true;
    send_lobby();
    return Host_result::ok;
}

auto Host_session::set_game(const Map& map, const Game_parameters& parameters) -> Host_result
{
    if (m_session_state != Session_state::lobby) {
        return Host_result::not_in_lobby;
    }
    if (m_is_continued) {
        return Host_result::game_goes_on;
    }
    if (!are_in_range(get_public_parameters(parameters))) { // no client takes a lobby with them
        m_setup_result = Setup_result::bad_parameters;
        return Host_result::setup_failed;
    }
    m_map              = map;
    m_parameters       = parameters;
    m_lobby.map_width  = map.width();
    m_lobby.map_height = map.height();
    m_lobby.parameters = get_public_parameters(parameters);
    send_lobby();
    return Host_result::ok;
}

auto Host_session::start_game() -> Host_result
{
    if (m_session_state != Session_state::lobby) {
        return Host_result::not_in_lobby;
    }
    if (m_is_continued) {
        int taken_count = 0;
        for (int player = 0; player < get_player_count(); ++player) {
            const Seat_state seat_state = get_seat_state(player);
            if (seat_state == Seat_state::open) {
                return Host_result::seats_are_open;
            }
            taken_count += (seat_state == Seat_state::taken) ? 1 : 0;
        }
        if (taken_count == 0) {
            return Host_result::nobody_is_there;
        }
        start_continued();
        begin_game();
        return Host_result::ok;
    }
    if (!m_map.has_value()) {
        return Host_result::no_map;
    }
    m_setup_result = create_game(*get_tiles(), m_map.value(), m_parameters, m_lobby.player_names, m_state);
    if (m_setup_result != Setup_result::ok) {
        return Host_result::setup_failed;
    }
    std::vector<Recorded_player> recorded_players;
    for (const Seat& seat : m_seats) {
        recorded_players.push_back(Recorded_player{.name = seat.name, .kind = seat.kind, .style = seat.style, .style_display = seat.style_display});
    }
    m_recording = std::make_shared<Game_recording>();
    m_recording->header           = make_recording_header(*get_tiles(), m_map.value(), m_parameters, recorded_players);
    m_recording->header.host_role = m_settings.role;
    open_recording_file({});
    begin_game();
    return Host_result::ok;
}

// The old recording is the beginning of the new one, and its last state goes on
void Host_session::start_continued()
{
    const std::shared_ptr<const Continued_game> game = std::move(m_settings.continued_game); // not needed after this
    m_settings.continued_game.reset();
    m_setup_result = Setup_result::ok;
    m_state        = game->state;
    m_recording    = std::make_shared<Game_recording>(game->recording);
    m_recording->header.host_role = m_settings.role;
    for (int player = 0; player < get_player_count(); ++player) {
        Recorded_player& recorded = m_recording->header.players[static_cast<std::size_t>(player)];
        recorded.kind  = m_seats[player].kind;
        recorded.style = m_seats[player].style;
        recorded.style_display = m_seats[player].style_display;
        if (get_seat_state(player) == Seat_state::dropped) {
            m_away_players.push_back(player);
        }
    }
    open_recording_file(game->lines);
}

void Host_session::open_recording_file(const std::string_view old_lines)
{
    m_recording_writer.reset();
    m_recording_error.clear();
    m_recording_path.clear();
    if (m_settings.recording_directory.empty()) {
        return;
    }
    m_recording_writer = std::make_unique<Recording_writer>();
    const std::vector<Definition_text> definitions = get_tiles()->get_definition_texts();
    const std::chrono::sys_seconds     now         = std::chrono::time_point_cast<std::chrono::seconds>(std::chrono::system_clock::now());
    const std::int64_t                 started     = m_settings.start_time.value_or(now).time_since_epoch().count();
    if (m_recording_writer->open(m_settings.recording_directory, m_recording->header, definitions, started)) {
        m_recording_path = m_recording_writer->get_path();
        log_session->info("Recording the game to {}", m_recording_path.string());
        m_recording_writer->write_lines(old_lines);
    }
    check_recording_writer();
}

void Host_session::begin_game()
{
    m_session_state = Session_state::playing;
    for (int player = 0; player < get_player_count(); ++player) {
        send_start(player);
        resend_messages(player);
        if (!m_away_players.empty() && !is_local(player) && !is_away(player)) {
            send(m_seats[player].connection, encode(Away_message{.away_players = m_away_players}));
        }
    }
    if (!m_away_players.empty()) {
        report_away();
    }
    m_clock_player = no_player;
    on_turn_changed();
}

void Host_session::send_start(const int player)
{
    const Game_start_message message{
        .player       = player,
        .map_width    = m_state.map.width(),
        .map_height   = m_state.map.height(),
        .parameters   = get_public_parameters(m_state.parameters),
        .player_names = m_lobby.player_names,
        .player_kinds = m_lobby.player_kinds,
        .host_role    = m_lobby.host_role
    };
    Seat& seat = m_seats[player];
    seat.view           = make_empty_view(player, message.map_width, message.map_height, message.parameters, message.player_names);
    seat.update_pending = true; // sent by poll()
    if (!is_local(player) && !is_away(player)) {
        send(seat.connection, encode(message));
    }
}

auto Host_session::get_live_recording() const -> std::shared_ptr<const Game_recording>
{
    const bool has_human = std::any_of(m_seats.begin(), m_seats.end(), [](const Seat& seat) -> bool { return seat.kind == Seat_kind::human; });
    const bool is_open   = (m_session_state == Session_state::playing) && (m_settings.role == Host_role::observer) && !has_human;
    return is_open ? m_recording : nullptr;
}

void Host_session::set_recording_handler(std::function<void()> handler)
{
    m_recording_handler = std::move(handler);
}

auto Host_session::get_recording_error() const -> const std::string&
{
    return m_recording_error;
}

auto Host_session::get_recording_path() const -> const std::filesystem::path&
{
    return m_recording_path;
}

// A failed write is logged once; the writer then writes nothing more and the game goes on
void Host_session::check_recording_writer()
{
    if (m_recording_writer && m_recording_writer->has_failed() && m_recording_error.empty()) {
        m_recording_error = m_recording_writer->get_error();
        log_session->error("The recording is not written: {}", m_recording_error);
    }
}

auto Host_session::get_public_status() const -> Public_status
{
    Public_status status;
    if (m_state.players.empty()) {
        return status;
    }
    status.turn           = m_state.turn;
    status.current_player = m_state.current_player;
    status.winner         = m_state.winner;
    status.win_reason     = get_win_reason(m_state);
    if (m_state.winner != no_player) {
        count_players(*get_tiles(), m_state, status.player_counts);
    }
    for (std::size_t player = 0; player < m_state.players.size(); ++player) {
        status.eliminated[player] = m_state.players[player].eliminated;
    }
    return status;
}

auto Host_session::resign_away_player(const int player) -> Host_result
{
    if (m_session_state != Session_state::playing) {
        return Host_result::not_playing;
    }
    if (!is_away(player)) {
        return Host_result::player_not_away;
    }
    if ((m_state.winner != no_player) || m_state.players[player].eliminated) {
        return Host_result::player_is_out;
    }
    m_resigned_players.push_back(player);
    return Host_result::ok;
}

// Nobody can come back between resign_away_player() and here, since only m_server.poll() lets them in
void Host_session::run_resignations()
{
    for (const int player : m_resigned_players) {
        const Command_result result = run_command(player, Command_issuer::host, Resign_command{});
        log_session->info("The host resigned {}: {}", m_seats[player].name, c_str(result));
    }
    m_resigned_players.clear();
}

auto Host_session::get_setup_result() const -> Setup_result
{
    return m_setup_result;
}

void Host_session::poll(const int timeout_ms)
{
    for (Peer& peer : m_peers) {
        peer.message_count = 0;
    }
    run_resignations();
    run_local_commands();
    run_local_messages();
    m_server.poll(timeout_ms);
    refuse_late_peers();
    keep_alive();
    if (m_session_state != Session_state::playing) {
        return;
    }
    run_turn_limit();
    for (int player = 0; player < get_player_count(); ++player) {
        if (m_seats[player].update_pending) {
            update_view(player);
        }
        send_results(player);
    }
}

void Host_session::close()
{
    if (m_session_state == Session_state::closed) {
        return;
    }
    m_session_state = Session_state::closed;
    m_local_commands.clear();
    m_local_messages.clear();
    m_resigned_players.clear();
    const std::string message = encode(Refusal_message{.reason = Refusal_reason::game_ended});
    for (const Peer& peer : m_peers) {
        if (!peer.is_refused) {
            static_cast<void>(m_server.send(peer.connection, message)); // one whose queue is full sees a lost connection
        }
    }
    m_server.disconnect();
    m_recording_writer.reset(); // the file can be opened from now on
    log_session->info("The host session was closed");
}

auto Host_session::send_command(const Game_command& command) -> uint32_t
{
    if ((m_session_state != Session_state::playing) || (m_player == no_player) || (m_local_commands.size() >= static_cast<std::size_t>(max_pending_commands))) {
        return no_request;
    }
    ++m_last_request;
    m_local_commands.push_back(Command_message{.request = m_last_request, .command = command});
    return m_last_request;
}

auto Host_session::send_message(const int receiver, const std::string& text) -> uint32_t
{
    const bool can_send = (m_session_state == Session_state::playing) && (m_player != no_player) && (m_local_messages.size() < static_cast<std::size_t>(max_pending_commands));
    if (!can_send || !is_valid_player_message(text)) {
        return no_request;
    }
    ++m_last_request;
    m_local_messages.push_back(Send_message_message{.request = m_last_request, .receiver = receiver, .text = text});
    return m_last_request;
}

auto Host_session::get_view() const -> const Player_view*
{
    return (m_state.players.empty() || (m_player == no_player)) ? nullptr : &m_seats[m_player].view;
}

void Host_session::on_connected(const erhe::net::Connection_id connection, const std::string& address)
{
    int waiting_count         = 0;
    int waiting_address_count = 0;
    for (const Peer& peer : m_peers) {
        if (!peer.has_joined) {
            ++waiting_count;
            waiting_address_count += (peer.address == address) ? 1 : 0;
        }
    }
    log_session->info("Connection from {}", address);
    Peer& peer = m_peers.emplace_back();
    peer.connection    = connection;
    peer.address       = address;
    peer.last_heard    = m_clock.get_limit_time();
    peer.join_deadline = peer.last_heard + m_settings.join_timeout;
    if ((waiting_count >= m_settings.waiting_limit) || (waiting_address_count >= m_settings.waiting_limit_per_address)) {
        refuse(peer, Refusal_reason::too_many_connections);
    }
}

void Host_session::on_message(const erhe::net::Connection_id connection, const std::span<const std::byte> message)
{
    Peer* const peer = find_peer(connection);
    if ((peer == nullptr) || peer->is_refused || (m_session_state == Session_state::closed)) {
        return;
    }
    ++peer->message_count;
    if (peer->message_count > max_messages_in_poll) {
        refuse(*peer, Refusal_reason::too_many_messages);
        return;
    }
    const std::optional<Client_message> client_message = (message.size() <= max_client_message_size)
        ? decode_client_message(erhe::net::to_string_view(message))
        : std::nullopt;
    if (!client_message.has_value()) {
        refuse(*peer, Refusal_reason::bad_message);
        return;
    }
    if (m_clock.counts_signs_of_life() || !std::holds_alternative<Alive_message>(client_message.value())) {
        peer->last_heard = std::max(peer->last_heard, m_clock.get_arrival_time());
    }
    std::visit([this, peer](const auto& concrete_message) -> void { handle(*peer, concrete_message); }, client_message.value());
}

void Host_session::on_disconnected(const erhe::net::Connection_id connection, const erhe::net::Disconnect_reason reason)
{
    std::erase_if(m_peers, [connection](const Peer& peer) -> bool { return peer.connection == connection; });
    const std::optional<int> player = find_seat(connection);
    if (!player.has_value()) {
        return;
    }
    Seat& seat = m_seats[player.value()];
    log_session->info("{} has left: {}", seat.name, erhe::net::c_str(reason));
    if ((m_session_state == Session_state::lobby) && m_is_continued) {
        seat.connection = erhe::net::Connection_id::none; // the seat waits again
        seat.kind       = seat.recorded_kind;
        seat.token.clear();
        send_lobby();
    } else if (m_session_state == Session_state::lobby) {
        m_seats.erase(m_seats.begin() + player.value());
        send_lobby();
    } else {
        set_connection(player.value(), erhe::net::Connection_id::none);
    }
}

void Host_session::set_connection(const int player, const erhe::net::Connection_id connection)
{
    m_seats[player].connection = connection;
    m_seats[player].waiting_results.clear();
    std::vector<int> away_players;
    for (int other = 0; other < get_player_count(); ++other) {
        if (!is_local(other) && (m_seats[other].connection == erhe::net::Connection_id::none)) {
            away_players.push_back(other);
        }
    }
    if (away_players == m_away_players) {
        return;
    }
    m_away_players = std::move(away_players);
    for (int other = 0; other < get_player_count(); ++other) {
        if (!is_local(other) && (other != player) && !is_away(other)) {
            send(m_seats[other].connection, encode(Away_message{.away_players = m_away_players}));
        }
    }
    report_away();
}

auto Host_session::find_refusal(const Peer& peer, const int version) const -> std::optional<Refusal_reason>
{
    if (peer.has_joined) {
        return Refusal_reason::already_joined;
    }
    if (version != protocol_version) {
        return Refusal_reason::wrong_version;
    }
    return std::nullopt;
}

void Host_session::handle(Peer& peer, const Join_message& message)
{
    const std::optional<Refusal_reason> refusal = find_refusal(peer, message.version);
    if (refusal.has_value()) {
        refuse(peer, refusal.value());
        return;
    }
    if (m_is_continued && (m_session_state != Session_state::closed)) {
        take_seat(peer, message);
        return;
    }
    if (m_session_state != Session_state::lobby) {
        refuse(peer, Refusal_reason::game_running);
        return;
    }
    if (!is_valid_player_name(message.name)) {
        refuse(peer, Refusal_reason::bad_name);
        return;
    }
    if (get_player_count() >= m_settings.player_limit) {
        refuse(peer, Refusal_reason::game_full);
        return;
    }
    const bool is_taken = std::any_of(
        m_seats.begin(),
        m_seats.end(),
        [&message](const Seat& seat) -> bool { return seat.name == message.name; }
    );
    if (is_taken) {
        refuse(peer, Refusal_reason::name_taken);
        return;
    }
    peer.has_joined = true;
    Seat& seat = m_seats.emplace_back();
    seat.name       = message.name;
    seat.kind       = message.kind;
    seat.style      = message.style;
    seat.style_display = message.style_display;
    seat.connection = peer.connection;
    seat.token      = make_token();
    log_session->info("{} has joined", seat.name);
    send_definitions(seat.connection, message.definition_hash);
    send(seat.connection, encode(Welcome_message{.token = seat.token}));
    send_lobby();
}

// A bot takes the seat of a bot and everyone else that of a human or an agent. While the game runs only a seat that nobody has
// taken since it goes on is free, and not for a human in the place of an agent: the host can be watching the game.
auto Host_session::is_free_for(const int player, const Seat_kind kind) const -> bool
{
    const Seat& seat        = m_seats[player];
    const bool  is_fitting  = (kind == Seat_kind::bot) == (seat.recorded_kind == Seat_kind::bot);
    const bool  is_possible = (m_session_state == Session_state::lobby) || (seat.token.empty() && ((kind != Seat_kind::human) || (seat.kind == Seat_kind::human)));
    return is_fitting && is_possible && (get_seat_state(player) != Seat_state::taken);
}

auto Host_session::get_free_names(const Seat_kind kind) const -> std::vector<std::string>
{
    std::vector<std::string> names;
    for (int player = 0; player < get_player_count(); ++player) {
        if (is_free_for(player, kind)) {
            names.push_back(m_seats[player].name);
        }
    }
    return names;
}

void Host_session::take_seat(Peer& peer, const Join_message& message)
{
    for (int player = 0; player < get_player_count(); ++player) {
        Seat& seat = m_seats[player];
        if (!is_free_for(player, message.kind) || (seat.name != message.name)) {
            continue;
        }
        peer.has_joined = true;
        seat.token      = make_token();
        // The observing gate stays closed for the moves that a human has made or will make
        seat.kind       = (seat.recorded_kind == Seat_kind::human) ? Seat_kind::human : message.kind;
        if (!message.style.empty()) {
            seat.style         = message.style;
            seat.style_display = message.style_display;
        }
        log_session->info("{} is back in the game that goes on", seat.name);
        send_definitions(peer.connection, message.definition_hash);
        send(peer.connection, encode(Welcome_message{.token = seat.token}));
        if (m_session_state == Session_state::lobby) {
            seat.connection = peer.connection;
            send_lobby();
        } else {
            send(peer.connection, encode(Lobby_message{.player = player, .lobby = m_lobby})); // a client expects it before the start
            enter_game(player, peer.connection);
        }
        return;
    }
    if (m_session_state == Session_state::lobby) {
        refuse(peer, Refusal_reason::no_seat, get_free_names(message.kind));
    } else {
        refuse(peer, Refusal_reason::game_running);
    }
}

void Host_session::enter_game(const int player, const erhe::net::Connection_id connection)
{
    set_connection(player, connection);
    if ((m_seats[player].kind == Seat_kind::bot) && (m_state.current_player == player)) {
        m_turn_began = m_clock.get_limit_time(); // the whole time of the turn, from its return
    }
    send_start(player);
    send(connection, encode(Away_message{.away_players = m_away_players}));
    if (m_state.current_player == player) {
        send_turn_limit(player);
    }
    resend_messages(player);
}

void Host_session::handle(Peer& peer, const Rejoin_message& message)
{
    const std::optional<Refusal_reason> refusal = find_refusal(peer, message.version);
    if (refusal.has_value()) {
        refuse(peer, refusal.value());
        return;
    }
    const std::optional<int> player = (m_session_state == Session_state::playing) ? find_seat(message.token) : std::nullopt;
    if (!player.has_value()) {
        // The tokens are not in the recording: one who has the token of the game before can come back with the name
        refuse(peer, Refusal_reason::bad_token, m_is_continued ? get_free_names(Seat_kind::human) : std::vector<std::string>{});
        return;
    }
    // The old connection can look open long after the player lost it
    Peer* const old_peer = find_peer(m_seats[player.value()].connection);
    if (old_peer != nullptr) {
        refuse(*old_peer, Refusal_reason::replaced);
    }
    peer.has_joined = true;
    log_session->info("{} is back", m_seats[player.value()].name);
    send_definitions(peer.connection, message.definition_hash);
    enter_game(player.value(), peer.connection);
}

void Host_session::handle(Peer& peer, const Alive_message&)
{
    if (!peer.has_joined) {
        refuse(peer, Refusal_reason::not_joined);
    }
}

void Host_session::handle(Peer& peer, const Command_message& message)
{
    const std::optional<int> player = find_seat(peer.connection);
    if (!player.has_value()) {
        refuse(peer, Refusal_reason::not_joined);
        return;
    }
    if (m_session_state != Session_state::playing) {
        refuse(peer, Refusal_reason::game_not_running);
        return;
    }
    if (m_seats[player.value()].waiting_results.size() >= static_cast<std::size_t>(max_pending_commands)) {
        refuse(peer, Refusal_reason::too_many_messages); // a Client_session does not send so many
        return;
    }
    m_seats[player.value()].sent_command        = true; // also a refused one is a sign
    m_seats[player.value()].silent_cutoff_count = 0;
    execute_command(player.value(), message.request, message.command);
}

void Host_session::handle(Peer& peer, const Note_message& message)
{
    const std::optional<int> player = find_seat(peer.connection);
    if (!player.has_value()) {
        refuse(peer, Refusal_reason::not_joined);
        return;
    }
    if (m_session_state != Session_state::playing) {
        refuse(peer, Refusal_reason::game_not_running);
        return;
    }
    Seat& seat = m_seats[player.value()];
    if (seat.note_count >= max_note_count) {
        return;
    }
    m_recording->notes.push_back(Recorded_note{.player = player.value(), .position = m_recording->commands.size(), .text = message.text});
    if (m_recording_writer) {
        m_recording_writer->write_note(m_recording->notes.back());
        check_recording_writer();
    }
    if (m_recording_handler) {
        m_recording_handler();
    }
    ++seat.note_count;
    if (seat.note_count == max_note_count) {
        log_session->warn("{} has written {} notes; the rest is dropped", seat.name, max_note_count);
    }
}

void Host_session::handle(Peer& peer, const Send_message_message& message)
{
    const std::optional<int> player = find_seat(peer.connection);
    if (!player.has_value()) {
        refuse(peer, Refusal_reason::not_joined);
        return;
    }
    if (m_session_state != Session_state::playing) {
        refuse(peer, Refusal_reason::game_not_running);
        return;
    }
    const Message_result result = take_message(player.value(), message);
    send(peer.connection, encode(Message_result_message{.request = message.request, .result = result}));
}

auto Host_session::take_message(const int player, const Send_message_message& message) -> Message_result
{
    Seat& seat = m_seats[player];
    if (!is_valid_player_message(message.text)) {
        return Message_result::bad_text;
    }
    if ((message.receiver < no_player) || (message.receiver >= get_player_count()) || (message.receiver == player)) {
        return Message_result::bad_receiver;
    }
    if (seat.message_count >= max_game_message_count) {
        return Message_result::game_limit;
    }
    if (seat.turn_message_count >= max_turn_message_count) {
        return Message_result::turn_limit;
    }
    ++seat.message_count;
    ++seat.turn_message_count;
    const Recorded_message recorded{.player = player, .receiver = message.receiver, .position = m_recording->commands.size(), .text = message.text};
    m_recording->messages.push_back(recorded);
    if (m_recording_writer) {
        m_recording_writer->write_message(recorded);
        check_recording_writer();
    }
    if (m_recording_handler) {
        m_recording_handler();
    }
    for (int other = 0; other < get_player_count(); ++other) {
        if (is_message_of(recorded, other)) {
            deliver_message(other, recorded);
        }
    }
    return Message_result::ok;
}

// One who is away gets it with resend_messages()
void Host_session::deliver_message(const int player, const Recorded_message& message)
{
    Seat& seat = m_seats[player];
    const Player_message delivered{
        .number = ++seat.message_number, .sender = message.player, .receiver = message.receiver, .turn = m_state.turn, .text = message.text
    };
    if (is_local(player)) {
        add_message(delivered);
    } else if (seat.connection != erhe::net::Connection_id::none) {
        send(seat.connection, encode(Player_messages_message{.messages = {delivered}}));
    }
}

void Host_session::resend_messages(const int player)
{
    if (is_away(player)) {
        return;
    }
    Player_messages_message message;
    std::size_t             command = 0;
    int                     turn    = 1;
    int                     number  = 0;
    for (const Recorded_message& recorded : m_recording->messages) {
        for (; command < recorded.position; ++command) {
            turn += m_recording->commands[command].state_hash.has_value() ? 1 : 0; // it ended a turn
        }
        if (is_message_of(recorded, player)) {
            message.messages.push_back(
                Player_message{.number = ++number, .sender = recorded.player, .receiver = recorded.receiver, .turn = std::min(turn, m_state.turn), .text = recorded.text}
            );
        }
    }
    if (message.messages.empty()) {
        return;
    }
    if (message.messages.size() > max_resent_messages) {
        message.messages.erase(message.messages.begin(), message.messages.end() - static_cast<std::ptrdiff_t>(max_resent_messages));
    }
    if (is_local(player)) {
        for (const Player_message& entry : message.messages) {
            add_message(entry);
        }
        return;
    }
    send(m_seats[player].connection, encode(message));
}

void Host_session::run_local_messages()
{
    const std::size_t count = m_local_messages.size();
    for (std::size_t i = 0; i < count; ++i) {
        const Send_message_message message = std::move(m_local_messages.front());
        m_local_messages.pop_front();
        report_message_result(message.request, take_message(m_player, message));
    }
}

void Host_session::refuse(Peer& peer, const Refusal_reason reason, const std::vector<std::string>& free_names)
{
    log_session->warn("Refused a connection: {}", c_str(reason));
    peer.is_refused = true;
    send(peer.connection, encode(Refusal_message{.reason = reason, .free_names = free_names}));
    m_server.disconnect(peer.connection);
}

// The seat and the peer stay until the server reports the end of the connection
void Host_session::send(const erhe::net::Connection_id connection, const std::string_view message)
{
    const erhe::net::Send_result result = m_server.send(connection, message);
    if ((result == erhe::net::Send_result::queue_full) || (result == erhe::net::Send_result::too_large)) {
        log_session->warn("Dropped a connection: {}", erhe::net::c_str(result));
        m_server.disconnect(connection);
        m_server.disconnect(connection); // the second call drops what the peer does not read
    }
}

void Host_session::send_definitions(const erhe::net::Connection_id connection, const uint64_t definition_hash)
{
    if (definition_hash != m_definition_hash) {
        send(connection, encode(Definitions_message{.definition_hash = m_definition_hash, .texts = get_tiles()->get_definition_texts()}));
    }
}

void Host_session::send_lobby()
{
    m_lobby.player_names.clear();
    m_lobby.player_kinds.clear();
    m_lobby.player_styles.clear();
    m_lobby.seat_states .clear();
    for (int player = 0; player < get_player_count(); ++player) {
        if ((m_settings.naming == Player_naming::by_color) && !m_is_continued) { // a recording keeps its names
            m_seats[player].name = get_color_name(player);
        }
        m_lobby.player_names.push_back(m_seats[player].name);
        m_lobby.player_kinds.push_back(m_seats[player].kind);
        m_lobby.player_styles.push_back((m_seats[player].style_display == Style_display::by_seed) ? std::string{c_style_by_seed} : m_seats[player].style);
        if (m_is_continued) {
            m_lobby.seat_states.push_back(get_seat_state(player));
        }
    }
    for (int player = 0; player < get_player_count(); ++player) {
        if (!is_local(player) && (m_seats[player].connection != erhe::net::Connection_id::none)) {
            send(m_seats[player].connection, encode(Lobby_message{.player = player, .lobby = m_lobby}));
        }
    }
    report_lobby();
}

void Host_session::run_local_commands()
{
    // A handler may send more commands; these wait for the next poll
    const std::size_t count = m_local_commands.size();
    for (std::size_t i = 0; i < count; ++i) {
        const Command_message message = std::move(m_local_commands.front());
        m_local_commands.pop_front();
        execute_command(m_player, message.request, message.command);
    }
}

auto Host_session::run_command(const int player, const Command_issuer issuer, const Game_command& command) -> Command_result
{
    const Command_result result = hide_foreign_unit(
        execute_and_record(*get_tiles(), m_state, player, issuer, command, *m_recording, m_events)
    );
    if (result == Command_result::ok) {
        report_change(); // also for a host without a view
        if (m_recording_writer) {
            m_recording_writer->write_command(*get_tiles(), m_state, m_recording->commands.size(), m_recording->commands.back());
            check_recording_writer();
        }
        if (m_recording_handler) {
            m_recording_handler();
        }
        add_events();
        on_turn_changed(); // before the views: a client knows the time limit when it sees its turn
        for (int other = 0; other < get_player_count(); ++other) {
            update_view(other);
        }
    }
    return result;
}

void Host_session::add_standstill(const Program_clock::Duration duration)
{
    m_turn_began += duration;
    for (Peer& peer : m_peers) { // nobody was heard in that time
        peer.last_heard    += duration;
        peer.join_deadline += duration;
    }
}

auto Host_session::has_limit(const int player) const -> bool
{
    const bool is_away_bot = (m_seats[player].kind == Seat_kind::bot) && is_away(player); // its turn waits for it
    return (m_seats[player].kind != Seat_kind::human) && !is_away_bot && (m_settings.turn_limit.count() > 0);
}

void Host_session::on_turn_changed()
{
    const Game_state& state = m_state;
    if ((state.winner != no_player) || ((state.turn == m_clock_turn) && (state.current_player == m_clock_player))) {
        return;
    }
    m_turn_began = m_clock.get_limit_time();
    m_seats[state.current_player].sent_command = false;
    for (Seat& seat : m_seats) {
        seat.turn_message_count = 0;
        seat.turn_order_count   = 0;
    }
    m_clock_turn   = state.turn;
    m_clock_player = state.current_player;
    send_turn_limit(state.current_player);
}

void Host_session::send_turn_limit(const int player)
{
    if (is_local(player) || (m_seats[player].connection == erhe::net::Connection_id::none)) {
        return;
    }
    int seconds_left = no_turn_limit;
    if (has_limit(player)) {
        const std::chrono::seconds left = std::chrono::duration_cast<std::chrono::seconds>(m_settings.turn_limit - (m_clock.get_limit_time() - m_turn_began));
        seconds_left = std::clamp(static_cast<int>(left.count()), 0, max_turn_limit_seconds);
    }
    send(m_seats[player].connection, encode(Turn_limit_message{.seconds_left = seconds_left}));
}

// Ends the rest of the turn of a seat that used its time, and resigns one that stays silent turn after turn
void Host_session::run_turn_limit()
{
    constexpr int silent_cutoff_limit = 3;
    if ((m_state.winner != no_player) || (m_state.players.empty())) {
        return;
    }
    const int turn   = m_state.turn;
    const int player = m_state.current_player;
    if (!has_limit(player) || ((m_clock.get_limit_time() - m_turn_began) < m_settings.turn_limit)) {
        return;
    }
    Seat&      seat        = m_seats[player];
    const bool had_command = seat.sent_command;
    log_session->info("{} used the time of turn {}; the host ends it", seat.name, turn);
    while ((m_state.winner == no_player) && (m_state.turn == turn) && (m_state.current_player == player)) {
        if (run_command(player, Command_issuer::host, End_round_command{}) != Command_result::ok) {
            return;
        }
    }
    seat.silent_cutoff_count = had_command ? 0 : (seat.silent_cutoff_count + 1);
    if ((seat.silent_cutoff_count >= silent_cutoff_limit) && (m_state.winner == no_player) && !m_state.players[player].eliminated) {
        const Command_result result = run_command(player, Command_issuer::host, Resign_command{});
        log_session->info("The host resigned {} after {} silent turns: {}", seat.name, silent_cutoff_limit, c_str(result));
    }
}

void Host_session::execute_command(const int player, const uint32_t request, const Game_command& command)
{
    Seat&                seat           = m_seats[player];
    const bool           is_counted     = is_free_order(command);
    const bool           is_over_budget = is_counted && (seat.turn_order_count >= max_turn_order_count);
    const Command_result result         = is_over_budget ? Command_result::order_limit_reached : run_command(player, Command_issuer::player, command);
    if (is_counted && (result == Command_result::ok)) {
        ++seat.turn_order_count; // an order never ends the turn
    }
    if (is_local(player)) {
        report_result(request, result);
    } else {
        seat.waiting_results.push_back(Result_message{.request = request, .result = result});
        send_results(player);
    }
}

// When the queue is full, poll() tries again
void Host_session::send_results(const int player)
{
    Seat& seat = m_seats[player];
    while (!seat.update_pending && !seat.waiting_results.empty()) {
        if (m_server.send(seat.connection, encode(seat.waiting_results.front())) != erhe::net::Send_result::queued) {
            return;
        }
        seat.waiting_results.pop_front();
    }
}

// The newest events keep their strikes, as many as one battle can have; the reports do not need them
void Host_session::drop_old_strikes(std::vector<Known_event>& events)
{
    std::size_t strike_count = 0;
    for (std::vector<Known_event>::reverse_iterator event = events.rbegin(); event != events.rend(); ++event) {
        strike_count += event->strikes.size();
        if (strike_count > max_view_strike_count) {
            event->participants.clear();
            event->strikes     .clear();
        }
    }
}

void Host_session::add_events()
{
    for (int player = 0; player < get_player_count(); ++player) {
        std::vector<Known_event>& new_events = m_seats[player].new_events;
        for (const Game_event& event : m_events) {
            const std::optional<Known_event> known_event = reduce_event(event, player);
            if (known_event.has_value()) {
                new_events.push_back(known_event.value());
            }
        }
        if (new_events.size() > max_view_event_count) {
            new_events.erase(new_events.begin(), new_events.end() - static_cast<std::ptrdiff_t>(max_view_event_count));
        }
        drop_old_strikes(new_events);
    }
}

// Sends nothing when nothing changed for the player, so that nobody can count the commands of others.
// When the queue is full, poll() tries again with all changes since the last update sent.
void Host_session::update_view(const int player)
{
    Seat& seat = m_seats[player];
    seat.update_pending = true;
    if (is_away(player)) {
        return;
    }
    make_player_view(*get_tiles(), m_state, player, {}, m_next_view);
    m_next_view.events = seat.new_events;
    if (make_view_update(seat.view, m_next_view, m_update) == View_change::none) {
        seat.update_pending = false;
        return;
    }
    if (!is_local(player) && (m_server.send(seat.connection, encode(m_update)) != erhe::net::Send_result::queued)) {
        return;
    }
    const View_update_result result = apply_view_update(*get_tiles(), m_update, seat.view);
    ERHE_VERIFY(result == View_update_result::ok);
    seat.update_pending = false;
    seat.new_events.clear();
    if (is_local(player)) {
        report_view(seat.view);
    }
}

void Host_session::refuse_late_peers()
{
    const Program_clock::Time_point current = m_clock.get_limit_time();
    for (Peer& peer : m_peers) {
        if (!peer.has_joined && !peer.is_refused && (current > peer.join_deadline)) {
            refuse(peer, Refusal_reason::join_timeout);
        }
    }
}

void Host_session::keep_alive()
{
    const Program_clock::Time_point current = m_clock.get_limit_time();
    for (Peer& peer : m_peers) {
        if (current <= (peer.last_heard + m_settings.alive_timing.silence_limit)) {
            continue;
        }
        if (!peer.is_refused) {
            log_session->warn("Dropped a connection that was silent for too long");
            peer.is_refused = true;
        }
        m_server.disconnect(peer.connection);
        m_server.disconnect(peer.connection); // the second call drops what the peer does not read
    }
    const Program_clock::Time_point time_of_others = m_clock.get_time_of_others();
    if (time_of_others < m_next_alive) {
        return;
    }
    m_next_alive = time_of_others + m_settings.alive_timing.interval;
    const std::string message = encode(Alive_message{});
    for (const Peer& peer : m_peers) {
        if (peer.has_joined && !peer.is_refused) {
            static_cast<void>(m_server.send(peer.connection, message)); // a full queue is full of other signs of life
        }
    }
}

auto Host_session::find_peer(const erhe::net::Connection_id connection) -> Peer*
{
    const std::vector<Peer>::iterator i = std::find_if(
        m_peers.begin(),
        m_peers.end(),
        [connection](const Peer& peer) -> bool { return peer.connection == connection; }
    );
    return (i != m_peers.end()) ? &*i : nullptr;
}

auto Host_session::find_seat(const erhe::net::Connection_id connection) const -> std::optional<int>
{
    for (int player = 0; player < get_player_count(); ++player) {
        if (!is_local(player) && (m_seats[player].connection == connection)) {
            return player;
        }
    }
    return std::nullopt;
}

auto Host_session::find_seat(const std::string& token) const -> std::optional<int>
{
    std::optional<int> result;
    for (int player = 0; player < get_player_count(); ++player) {
        if (!is_local(player) && !m_seats[player].token.empty() && is_same_token(m_seats[player].token, token)) {
            result = player;
        }
    }
    return result;
}

auto Host_session::is_local(const int player) const -> bool
{
    return player == m_player;
}

auto Host_session::get_player_count() const -> int
{
    return static_cast<int>(m_seats.size());
}

} // namespace power_deluxe
