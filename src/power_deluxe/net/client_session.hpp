#pragma once

#include "program_clock.hpp"
#include "session.hpp"

#include "erhe_net/client.hpp"
#include "erhe_net/local_address.hpp"
#include "erhe_net/shared_key.hpp"

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace power_deluxe {

class Tiles;

enum class Session_end : unsigned int {
    none = 0,       // not ended
    closed_by_user,
    connect_failed,
    refused,        // get_refusal() tells why
    closed_by_host,
    connection_lost,
    bad_host,       // the host sent something that is not valid
    bad_definitions // no game can be played with the definitions of the host; get_end_text() tells why
};

[[nodiscard]] auto c_str(Session_end end) -> const char*;

// A player at another computer than the host
class Client_session : public Session
{
public:
    using Start_handler = std::function<void()>;
    using End_handler   = std::function<void(Session_end end)>;

    Client_session(std::shared_ptr<const Tiles> tiles, const Program_clock& clock); // the own definitions; a game of a host with others is played with those
    ~Client_session() noexcept override;

    // Connects and joins as soon as poll() has connected; false when the name can not be used or the address is not found.
    // With a key the connection is encrypted, and fails when the host does not have the same one.
    void set_player_naming(Player_naming naming); // by_color: the names of every host are told as colors
    [[nodiscard]] auto connect(
        const std::string& address,
        int                port,
        const std::string& player_name,
        Seat_kind          kind = Seat_kind::human,
        const std::optional<erhe::net::Shared_key>& key = std::nullopt
    ) -> bool;

    // How a bot plays, for the lobby and the recording; before connect(). False when is_valid_style() is false.
    auto set_style(const std::string& style, Style_display display) -> bool;

    [[nodiscard]] auto get_player_name() const -> const std::string&; // of the last connect()

    // The same, to come back to a running game with the token of get_token(). Commands sent before have no result:
    // the view tells what they did.
    [[nodiscard]] auto rejoin(
        const std::string& address,
        int                port,
        const std::string& token,
        const std::optional<erhe::net::Shared_key>& key = std::nullopt
    ) -> bool;

    // For the recording of the host; no player gets it. False when no game runs, when is_valid_note() is false for the
    // text or when the queue is full. Also after the game is over.
    [[nodiscard]] auto send_note(const std::string& text) -> bool;

    // Called when the game starts or the player is back in it, before the first view; get_token() has the place in it
    void set_start_handler(Start_handler handler);

    // Not called for close()
    void set_end_handler(End_handler handler);

    void set_alive_timing(const Alive_timing& timing);

    // Implements Session
    void poll (int timeout_ms) override;
    void close() override;
    [[nodiscard]] auto send_command(const Game_command& command) -> uint32_t override;
    [[nodiscard]] auto send_message(int receiver, const std::string& text) -> uint32_t override;
    [[nodiscard]] auto get_view    () const -> const Player_view* override;

    // Why the session is closed
    [[nodiscard]] auto get_end    () const -> Session_end;
    [[nodiscard]] auto get_refusal() const -> Refusal_reason;
    [[nodiscard]] auto get_free_names() const -> std::span<const std::string>; // of the seats that a refusal tells of (Refusal_message)
    [[nodiscard]] auto get_end_text() const -> const char*; // of the three the one that tells the most

    // Seconds left of the turn of this player, counted down from what the host told when the turn began; empty when it is
    // not the player's turn, when the seat has no limit or before the host told
    [[nodiscard]] auto get_turn_seconds_left() const -> std::optional<int> override;

    // Gives the place in the game to anyone who has it; empty before the host let the player in
    [[nodiscard]] auto has_host_answered() const -> bool; // with any message, since the last connect() or rejoin()
    [[nodiscard]] auto get_token  () const -> const std::string&;

private:
    void apply_player_names();
    enum class Entry : unsigned int {
        join = 0,
        rejoin
    };

    [[nodiscard]] auto open(const std::string& address, int port, Entry entry, const std::optional<erhe::net::Shared_key>& key) -> bool;

    void on_connected   ();
    void on_message     (std::span<const std::byte> message);
    void on_disconnected(erhe::net::Disconnect_reason reason);
    void end            (Session_end end);
    void keep_alive     ();

    // These return false when the message is not valid now
    [[nodiscard]] auto handle(const Definitions_message& message) -> bool;
    [[nodiscard]] auto handle(const Welcome_message&    message) -> bool;
    [[nodiscard]] auto handle(const Lobby_message&      message) -> bool;
    [[nodiscard]] auto handle(const Game_start_message& message) -> bool;
    [[nodiscard]] auto handle(const View_message&       message) -> bool;
    [[nodiscard]] auto handle(const Away_message&       message) -> bool;
    [[nodiscard]] auto handle(const Alive_message&      message) -> bool;
    [[nodiscard]] auto handle(const Turn_limit_message& message) -> bool;
    [[nodiscard]] auto handle(const Result_message&     message) -> bool;
    [[nodiscard]] auto handle(const Refusal_message&    message) -> bool;
    [[nodiscard]] auto handle(const Player_messages_message& message) -> bool;
    [[nodiscard]] auto handle(const Message_result_message&  message) -> bool;
    [[nodiscard]] auto has_next_numbers(std::span<const Player_message> messages) const -> bool;

    const Program_clock&  m_clock;
    erhe::net::Client     m_client;
    Player_naming         m_player_naming{Player_naming::chosen};
    std::string           m_player_name;
    Seat_kind             m_kind{Seat_kind::human};
    std::string           m_style;
    Style_display         m_style_display{Style_display::shown};
    std::string           m_token;
    Player_view           m_view;
    std::vector<uint32_t> m_pending_requests;
    std::vector<uint32_t> m_pending_messages;
    Entry                 m_entry  {Entry::join};
    Session_end           m_end    {Session_end::none};
    std::string           m_address; // of the host
    erhe::net::Network_state m_network_state{erhe::net::Network_state::possible}; // when the connection failed or was lost
    Refusal_reason        m_refusal{Refusal_reason::unknown};
    std::vector<std::string> m_free_names;
    std::string           m_definition_error;
    bool                  m_has_key          {false}; // the connection is encrypted
    bool                  m_has_host_answered{false}; // with any message
    bool                  m_is_unanswered    {false}; // the host closed a connection without a key before it sent anything
    Start_handler         m_start_handler;
    End_handler           m_end_handler;
    Alive_timing          m_alive_timing;

    int                                   m_turn_seconds_left{no_turn_limit}; // as told at m_turn_limit_told
    Program_clock::Time_point             m_turn_limit_told;

    std::optional<Program_clock::Time_point> m_last_heard; // empty until connected
    Program_clock::Time_point                m_next_alive; // of get_time_of_others()
};

} // namespace power_deluxe
