#include "erhe_net/server.hpp"
#include "erhe_net/net_log.hpp"

#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>

namespace erhe::net {

Server::Server() = default;

Server::~Server() noexcept
{
    log_server->trace("Server destructor");
}

Server::Server(Server&& other) noexcept
    : m_listen_socket  {std::move(other.m_listen_socket)}
    , m_receive_handler{std::move(other.m_receive_handler)}
    , m_clients        {std::move(other.m_clients)}
{
    log_server->trace("Server move constructor");
}

auto Server::operator=(Server&& other) noexcept -> Server&
{
    log_server->trace("Server move assignment");
    m_listen_socket   = std::move(other.m_listen_socket);
    m_receive_handler = std::move(other.m_receive_handler);
    m_clients         = std::move(other.m_clients);
    return *this;
}

auto Server::listen(const char* address, const int port) -> bool
{
    for (Socket& client : m_clients) {
        client.close();
    }
    return m_listen_socket.bind(address, port);
}

auto Server::poll(const int timeout_ms) -> bool
{
    // Only poll() removes clients, so receive handlers may close any of them
    remove_closed_clients();

    // After disconnect() the remaining clients are sending their queued data
    const bool is_listening = (m_listen_socket.get_state() != Socket::State::CLOSED);
    if (!is_listening && m_clients.empty()) {
        return true; // NOP
    }

    m_poll_sockets.clear();
    m_listen_socket.pre_poll(m_poll_sockets);
    for (Socket& client : m_clients) {
        client.pre_poll(m_poll_sockets);
    }

    const int poll_res = m_poll_sockets.poll(timeout_ms);
    if (poll_res == SOCKET_ERROR) {
        log_net->trace("server poll() returned error {}", get_net_last_error_message());
        return false; // TODO
    }
    if (poll_res == 0) {
        return true; // NOP
    }

    // The listen socket is entry 0 when it is open, the clients follow in order
    const std::size_t first_client = is_listening ? 1 : 0;
    for (std::size_t i = 0; i < m_clients.size(); ++i) {
        m_clients[i].post_poll_send_recv(m_poll_sockets.get_events(first_client + i));
    }
    remove_closed_clients();

    // A receive handler may have called disconnect()
    if (!is_listening || (m_listen_socket.get_state() == Socket::State::CLOSED)) {
        return true;
    }

    // Check for new clients
    std::optional<Socket> new_socket = m_listen_socket.post_poll_listen(m_poll_sockets.get_events(0));
    if (new_socket.has_value()) {
        log_net->info("new client is connecting to server");
        new_socket.value().set_receive_handler(m_receive_handler);
        m_clients.push_back(std::move(new_socket.value()));
    }

    return true;
}

void Server::remove_closed_clients()
{
    std::erase_if(
        m_clients,
        [](const Socket& client) {
            return client.get_state() == Socket::State::CLOSED;
        }
    );
}

auto Server::broadcast(const std::string& message) -> bool
{
    std::size_t error_count = 0;
    for (auto& client : m_clients) {
        // Closed and closing sockets stay in the list until poll() removes them
        if (client.get_state() != Socket::State::CONNECTED) {
            continue;
        }
        if (!client.send(message.data(), static_cast<int>(message.length()))) {
            ++error_count;
        }
    }
    return error_count == 0;
}

void Server::set_receive_handler(Receive_handler receive_handler)
{
    m_receive_handler = receive_handler;
}

void Server::disconnect()
{
    m_listen_socket.close();
    for (Socket& client : m_clients) {
        client.disconnect();
    }
}

auto Server::get_state() const -> Socket::State
{
    if (m_listen_socket.get_state() != Socket::State::CLOSED) {
        return m_listen_socket.get_state();
    }
    const bool is_closing = std::any_of(
        m_clients.begin(),
        m_clients.end(),
        [](const Socket& client) {
            return client.get_state() != Socket::State::CLOSED;
        }
    );
    return is_closing ? Socket::State::CLOSING : Socket::State::CLOSED;
}

auto Server::get_client_count() const -> std::size_t
{
    return static_cast<std::size_t>(
        std::count_if(
            m_clients.begin(),
            m_clients.end(),
            [](const Socket& client) {
                return client.get_state() == Socket::State::CONNECTED;
            }
        )
    );
}

} // namespace erhe::net
