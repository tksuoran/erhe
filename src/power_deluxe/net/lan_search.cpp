#include "lan_search.hpp"

#include "host_session.hpp"
#include "listen_address.hpp"
#include "protocol.hpp"

#include "erhe_net/local_address.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <random>

namespace power_deluxe {

namespace {

constexpr const char*          c_loopback      = "127.0.0.1";
constexpr std::string_view     c_question      = "power_deluxe: who has an open lobby?";
constexpr std::chrono::seconds question_interval{2};
constexpr std::chrono::seconds silence_limit    {7}; // three questions
constexpr std::size_t          max_lobby_count  = 16;
constexpr int                  max_poll_count   = 32; // datagrams in one poll()

[[nodiscard]] auto get_int(const nlohmann::json& json, const char* const name, const int64_t minimum, const int64_t maximum) -> std::optional<int>
{
    const nlohmann::json::const_iterator i = json.find(name);
    if ((i == json.end()) || !i->is_number_integer()) {
        return std::nullopt;
    }
    const int64_t value = i->get<int64_t>();
    return ((value >= minimum) && (value <= maximum)) ? std::optional<int>{static_cast<int>(value)} : std::nullopt;
}

}

auto make_search_port(const char* const search_port) -> int
{
    if (search_port == nullptr) {
        return default_search_port;
    }
    const std::string_view       text{search_port};
    int                          port   = 0;
    const std::from_chars_result result = std::from_chars(text.data(), text.data() + text.size(), port);
    const bool                   is_ok  = (result.ec == std::errc{}) && (result.ptr == (text.data() + text.size())) && (port > 0) && (port <= 65535);
    return is_ok ? port : 0;
}

auto make_search_port() -> int
{
    return make_search_port(std::getenv("ERHE_POWER_DELUXE_SEARCH_PORT"));
}

auto encode_lobby_notice(const Lobby_notice& notice) -> std::string
{
    return nlohmann::json{
        {"power_deluxe_lobby", notice.id}, {"version", notice.version}, {"port", notice.port}, {"name", notice.name},
        {"players", notice.player_count}, {"limit", notice.player_limit}, {"turn", notice.turn}
    }.dump();
}

auto decode_lobby_notice(const std::string_view text) -> std::optional<Lobby_notice>
{
    const nlohmann::json json = nlohmann::json::parse(text, nullptr, false);
    if (!json.is_object()) {
        return std::nullopt;
    }
    const nlohmann::json::const_iterator id      = json.find("power_deluxe_lobby");
    const nlohmann::json::const_iterator name    = json.find("name");
    const std::optional<int>             version = get_int(json, "version", 1, 1'000'000);
    const std::optional<int>             port    = get_int(json, "port",    1, 65535);
    const std::optional<int>             players = get_int(json, "players", 0, max_player_count);
    const std::optional<int>             limit   = get_int(json, "limit",   1, max_player_count);
    const std::optional<int>             turn    = get_int(json, "turn",    0, 1'000'000);
    if (
        (id == json.end()) || !id->is_number_unsigned() || (name == json.end()) || !name->is_string() ||
        !version.has_value() || !port.has_value() || !players.has_value() || !limit.has_value() || !turn.has_value()
    ) {
        return std::nullopt;
    }
    Lobby_notice notice{
        .id           = id->get<uint64_t>(),
        .version      = version.value(),
        .port         = port.value(),
        .name         = name->get<std::string>(),
        .player_count = players.value(),
        .player_limit = limit.value(),
        .turn         = turn.value()
    };
    return (notice.name.empty() || is_valid_player_name(notice.name)) ? std::optional<Lobby_notice>{std::move(notice)} : std::nullopt;
}

void Lan_beacon::open(const std::string& listen_address, const int search_port)
{
    close();
    if ((search_port == 0) || (!is_all_interfaces(listen_address) && (listen_address != c_loopback)) || !m_socket.open(listen_address, search_port)) {
        return;
    }
    std::random_device random;
    m_id = (static_cast<uint64_t>(random()) << 32u) | random();
}

void Lan_beacon::close()
{
    m_socket.close();
}

auto Lan_beacon::is_open() const -> bool
{
    return m_socket.is_open();
}

void Lan_beacon::poll(const Host_session& session, const int port)
{
    if (!m_socket.is_open()) {
        return;
    }
    for (int i = 0; (i < max_poll_count) && m_socket.receive(m_datagram); ++i) {
        if ((m_datagram.data != c_question) || (erhe::net::get_ipv4_scope(m_datagram.address) != erhe::net::Ipv4_scope::local)) {
            continue;
        }
        const Lobby_state& lobby      = session.get_lobby();
        const bool         has_seats  = !lobby.seat_states.empty(); // a game that goes on: its names are there before the players
        const int          open_count = static_cast<int>(std::count(lobby.seat_states.begin(), lobby.seat_states.end(), Seat_state::open));
        const int          name_count = static_cast<int>(lobby.player_names.size());
        const Lobby_notice notice{
            .id           = m_id,
            .version      = protocol_version,
            .port         = port,
            .name         = lobby.player_names.empty() ? std::string{} : lobby.player_names.front(),
            .player_count = has_seats ? (name_count - open_count) : name_count,
            .player_limit = has_seats ? name_count : lobby.max_player_count,
            .turn         = lobby.turn
        };
        static_cast<void>(m_socket.send(m_datagram.address, m_datagram.port, encode_lobby_notice(notice))); // a lost one is asked for again
    }
}

void Lan_search::start(const std::string& listen_address, const int search_port)
{
    stop();
    m_is_active   = true;
    m_is_loopback = listen_address == c_loopback;
    m_search_port = search_port;
    if (search_port != 0) {
        m_has_network = m_socket.open(m_is_loopback ? c_loopback : c_all_ipv4_interfaces, 0); // without it nothing is found
    }
}

void Lan_search::stop()
{
    m_is_active = false;
    m_socket.close();
    m_lobbies.clear();
    m_has_network   = true;
    m_next_question = {};
}

auto Lan_search::is_active() const -> bool
{
    return m_is_active;
}

void Lan_search::ask()
{
    static_cast<void>(m_socket.send(c_loopback, m_search_port, c_question)); // another program of this computer
    if (m_is_loopback) {
        return;
    }
    const std::vector<std::string> addresses = erhe::net::get_broadcast_addresses(); // the network can be another one than 2 s ago
    m_has_network = !addresses.empty();
    for (const std::string& address : addresses) {
        static_cast<void>(m_socket.send(address, m_search_port, c_question));
    }
}

auto Lan_search::take(const erhe::net::Datagram& datagram, const Program_clock::Time_point arrival_time) -> bool
{
    std::optional<Lobby_notice> notice = decode_lobby_notice(datagram.data);
    if (!notice.has_value() || (datagram.port != m_search_port)) {
        return false;
    }
    const std::vector<Found_lobby>::iterator i = std::find_if(
        m_lobbies.begin(), m_lobbies.end(), [&notice](const Found_lobby& lobby) -> bool { return lobby.notice.id == notice.value().id; }
    );
    if (i == m_lobbies.end()) {
        if (m_lobbies.size() >= max_lobby_count) {
            return false;
        }
        m_lobbies.push_back(Found_lobby{.notice = std::move(notice.value()), .address = datagram.address, .last_heard = arrival_time});
        return true;
    }
    if (i->address != datagram.address) {
        return false; // another address of the host, or somebody else who knows the id
    }
    const bool has_changed = i->notice != notice.value();
    i->notice     = std::move(notice.value());
    i->last_heard = arrival_time;
    return has_changed;
}

auto Lan_search::poll(const Program_clock& clock) -> bool
{
    if (!m_socket.is_open()) {
        return false;
    }
    const bool                      had_network = m_has_network;
    const Program_clock::Time_point now         = clock.get_time();
    if (now >= m_next_question) {
        m_next_question = now + question_interval;
        ask();
    }
    bool has_changed = had_network != m_has_network;
    for (int i = 0; (i < max_poll_count) && m_socket.receive(m_datagram); ++i) {
        has_changed = take(m_datagram, clock.get_arrival_time()) || has_changed;
    }
    const Program_clock::Time_point limit_time   = clock.get_limit_time();
    const std::size_t               silent_count = std::erase_if(m_lobbies, [limit_time](const Found_lobby& lobby) -> bool { return limit_time > (lobby.last_heard + silence_limit); });
    return has_changed || (silent_count > 0);
}

auto Lan_search::get_lobbies() const -> std::span<const Found_lobby>
{
    return m_lobbies;
}

auto Lan_search::has_network() const -> bool
{
    return m_has_network;
}

} // namespace power_deluxe
