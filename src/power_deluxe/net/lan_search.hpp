#pragma once

#include "program_clock.hpp"

#include "erhe_net/datagram_socket.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace power_deluxe {

class Host_session;

// Open lobbies in the local network find each other by UDP (doc/power_deluxe.md "Open games in the local network")

constexpr int default_search_port = 34567; // of UDP; the lobby has the same one of TCP

// The text is that of the environment variable ERHE_POWER_DELUXE_SEARCH_PORT, nullptr when there is none; 0 or no number turns the search off
[[nodiscard]] auto make_search_port(const char* search_port) -> int;
[[nodiscard]] auto make_search_port() -> int; // of this process

class Lobby_notice
{
public:
    uint64_t    id          {0}; // random for each lobby: its answers can come from several addresses
    int         version     {0}; // protocol_version of the host
    int         port        {0};
    std::string name;            // of the first player
    int         player_count{0};
    int         player_limit{0};
    int         turn        {0}; // where the game goes on; 0 for a new one

    auto operator==(const Lobby_notice& other) const -> bool = default;
};

[[nodiscard]] auto encode_lobby_notice(const Lobby_notice& notice) -> std::string;
[[nodiscard]] auto decode_lobby_notice(std::string_view text) -> std::optional<Lobby_notice>; // of an untrusted answer

// Answers those who search, while the lobby is open
class Lan_beacon
{
public:
    // At the address of the lobby; one that is neither all interfaces nor the loopback one is not found
    void open (const std::string& listen_address, int search_port);
    void close();
    [[nodiscard]] auto is_open() const -> bool;
    void poll (const Host_session& session, int port);

private:
    erhe::net::Datagram_socket m_socket;
    erhe::net::Datagram        m_datagram; // scratch
    uint64_t                   m_id{0};
};

class Found_lobby
{
public:
    Lobby_notice notice;
    std::string  address;
    Program_clock::Time_point last_heard;
};

class Lan_search
{
public:
    void start(const std::string& listen_address, int search_port); // with the loopback address only this computer is asked
    void stop ();
    [[nodiscard]] auto is_active() const -> bool;

    // Asks every 2 s, and forgets who has not answered for some time. Returns whether what the next functions tell has changed.
    [[nodiscard]] auto poll(const Program_clock& clock) -> bool;
    [[nodiscard]] auto get_lobbies() const -> std::span<const Found_lobby>;
    [[nodiscard]] auto has_network() const -> bool; // at the last question

private:
    void ask ();
    [[nodiscard]] auto take(const erhe::net::Datagram& datagram, Program_clock::Time_point arrival_time) -> bool; // whether something has changed

    erhe::net::Datagram_socket m_socket;
    erhe::net::Datagram        m_datagram; // scratch
    std::vector<Found_lobby>   m_lobbies;  // in the order in which they were found
    bool                       m_is_active  {false}; // from start() to stop(), also when the socket did not open
    bool                       m_is_loopback{false};
    bool                       m_has_network{true};
    int                        m_search_port{0};
    Program_clock::Time_point  m_next_question;
};

} // namespace power_deluxe
