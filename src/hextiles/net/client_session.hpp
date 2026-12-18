#pragma once

#include "session.hpp"

#include "erhe_net/client.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace hextiles {

class Tiles;

enum class Session_end : unsigned int {
    none = 0,       // not ended
    closed_by_user,
    connect_failed,
    refused,        // get_refusal() tells why
    closed_by_host,
    connection_lost,
    bad_host        // the host sent something that is not valid
};

[[nodiscard]] auto c_str(Session_end end) -> const char*;

// A player at another computer than the host
class Client_session : public Session
{
public:
    explicit Client_session(const Tiles& tiles);
    ~Client_session() noexcept override;

    // Connects and joins as soon as poll() has connected; false when the name can not be used or the address is not found
    [[nodiscard]] auto connect(const std::string& address, int port, const std::string& player_name) -> bool;

    // Implements Session
    void poll (int timeout_ms) override;
    void close() override;
    [[nodiscard]] auto send_command(const Game_command& command) -> uint32_t override;
    [[nodiscard]] auto get_view    () const -> const Player_view* override;

    // Why the session is closed
    [[nodiscard]] auto get_end    () const -> Session_end;
    [[nodiscard]] auto get_refusal() const -> Refusal_reason;

private:
    void on_connected   ();
    void on_message     (std::span<const std::byte> message);
    void on_disconnected(erhe::net::Disconnect_reason reason);
    void end            (Session_end end);

    // These return false when the message is not valid now
    [[nodiscard]] auto handle(const Welcome_message&    message) -> bool;
    [[nodiscard]] auto handle(const Lobby_message&      message) -> bool;
    [[nodiscard]] auto handle(const Game_start_message& message) -> bool;
    [[nodiscard]] auto handle(const View_message&       message) -> bool;
    [[nodiscard]] auto handle(const Result_message&     message) -> bool;
    [[nodiscard]] auto handle(const Refusal_message&    message) -> bool;

    const Tiles&          m_tiles;
    erhe::net::Client     m_client;
    std::string           m_player_name;
    std::string           m_token;
    Player_view           m_view;
    std::vector<uint32_t> m_pending_requests;
    Session_end           m_end    {Session_end::none};
    Refusal_reason        m_refusal{Refusal_reason::unknown};
};

} // namespace hextiles
