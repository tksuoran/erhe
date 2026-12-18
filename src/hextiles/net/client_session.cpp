#include "client_session.hpp"

#include "session_log.hpp"

#include <algorithm>
#include <optional>
#include <utility>
#include <variant>

namespace hextiles {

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
        default:                           return "?";
    }
}

Client_session::Client_session(const Tiles& tiles)
    : m_tiles{tiles}
{
}

Client_session::~Client_session() noexcept = default;

auto Client_session::connect(const std::string& address, const int port, const std::string& player_name) -> bool
{
    if (!is_valid_player_name(player_name)) {
        return false;
    }
    // A new client, so that no event of an earlier connection arrives in this one
    m_client = erhe::net::Client{};
    m_client.set_connected_handler   ([this]() -> void { on_connected(); });
    m_client.set_receive_handler     ([this](const std::span<const std::byte> message) -> void { on_message(message); });
    m_client.set_disconnected_handler([this](const erhe::net::Disconnect_reason reason) -> void { on_disconnected(reason); });
    m_player_name   = player_name;
    m_player        = no_player;
    m_lobby         = Lobby_state{};
    m_end           = Session_end::none;
    m_refusal       = Refusal_reason::unknown;
    m_session_state = Session_state::connecting;
    m_token.clear();
    m_pending_requests.clear();
    if (!m_client.connect(address.c_str(), port)) {
        end(Session_end::connect_failed);
        return false;
    }
    return true;
}

void Client_session::poll(const int timeout_ms)
{
    m_client.poll(timeout_ms);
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

auto Client_session::get_view() const -> const Player_view*
{
    return (m_session_state == Session_state::playing) ? &m_view : nullptr;
}

auto Client_session::get_end() const -> Session_end
{
    return m_end;
}

auto Client_session::get_refusal() const -> Refusal_reason
{
    return m_refusal;
}

void Client_session::on_connected()
{
    m_client.send(encode(Join_message{.name = m_player_name}));
}

void Client_session::on_message(const std::span<const std::byte> message)
{
    const std::optional<Host_message> host_message = decode_host_message(erhe::net::to_string_view(message));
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
    m_pending_requests.clear();
    m_client.disconnect();
    log_session->info("{}", (end == Session_end::refused) ? c_str(m_refusal) : c_str(end));
}

auto Client_session::handle(const Welcome_message& message) -> bool
{
    if ((m_session_state != Session_state::connecting) || message.token.empty()) {
        return false;
    }
    m_token = message.token;
    return true;
}

auto Client_session::handle(const Lobby_message& message) -> bool
{
    const bool is_welcome = (m_session_state == Session_state::connecting) && !m_token.empty();
    if (!is_welcome && (m_session_state != Session_state::lobby)) {
        return false;
    }
    m_lobby         = message.lobby;
    m_player        = message.player;
    m_session_state = Session_state::lobby;
    report_lobby();
    return true;
}

auto Client_session::handle(const Game_start_message& message) -> bool
{
    if (m_session_state != Session_state::lobby) {
        return false;
    }
    m_view          = make_empty_view(message.player, message.map_width, message.map_height, message.parameters, message.player_names);
    m_player        = message.player;
    m_session_state = Session_state::playing;
    return true;
}

auto Client_session::handle(const View_message& message) -> bool
{
    if ((m_session_state != Session_state::playing) || (apply_view_update(m_tiles, message.update, m_view) != View_update_result::ok)) {
        return false;
    }
    report_view(m_view);
    return true;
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

auto Client_session::handle(const Refusal_message& message) -> bool
{
    m_refusal = message.reason;
    end(Session_end::refused);
    return true;
}

} // namespace hextiles
