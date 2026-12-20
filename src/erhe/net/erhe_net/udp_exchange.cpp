#include "erhe_net/udp_exchange.hpp"
#include "erhe_net/request_limit.hpp"

#include <algorithm>

namespace erhe::net {

namespace {

constexpr int max_error_count = 8; // a datagram that is too long or was refused is an error on Windows

[[nodiscard]] auto make_socket_address(const in_addr address, const int port) -> sockaddr_in
{
    sockaddr_in socket_address{};
    socket_address.sin_family = AF_INET;
    socket_address.sin_addr   = address;
    socket_address.sin_port   = htons(static_cast<uint16_t>(port));
    return socket_address;
}

}

Udp_exchange::Udp_exchange(const Request_limit& limit, const in_addr router)
    : m_limit {limit}
    , m_router{router}
    , m_socket{::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP)}
{
    if (is_socket_good(m_socket) && !set_socket_option(m_socket, Socket_option::NonBlocking, 1)) {
        closesocket(m_socket);
        m_socket = INVALID_SOCKET;
    }
}

Udp_exchange::~Udp_exchange() noexcept
{
    if (is_socket_good(m_socket)) {
        closesocket(m_socket);
    }
}

auto Udp_exchange::send(const in_addr address, const int port, const std::span<const uint8_t> datagram) -> bool
{
    if (!is_socket_good(m_socket)) {
        return false;
    }
    const sockaddr_in      to   = make_socket_address(address, port);
    const Socket_io_result sent = ::sendto(
        m_socket, reinterpret_cast<const char*>(datagram.data()), static_cast<int>(datagram.size()), ERHE_NET_SEND_FLAGS,
        reinterpret_cast<const sockaddr*>(&to), sizeof(to)
    );
    return sent == static_cast<Socket_io_result>(datagram.size());
}

auto Udp_exchange::receive(const std::chrono::steady_clock::time_point deadline, const std::span<uint8_t> buffer, std::size_t& out_size) -> Receive_result
{
    if (!is_socket_good(m_socket)) {
        return Receive_result::failed;
    }
    for (int error_count = 0; error_count < max_error_count;) {
        const std::chrono::milliseconds rest  = std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        const std::chrono::milliseconds slice = m_limit.get_time(Request_limit::poll_interval);
        if (slice.count() <= 0) {
            return Receive_result::stopped;
        }
        if (rest.count() <= 0) {
            return Receive_result::timed_out;
        }
        pollfd entry{};
        entry.fd     = m_socket;
        entry.events = POLLIN;
        const int ready = poll_descriptors(&entry, 1, static_cast<int>(std::min(rest, slice).count()));
        if (ready == 0) {
            continue;
        }
        sockaddr_in            from{};
        socklen_t              from_length = sizeof(from);
        const Socket_io_result received    = ::recvfrom(
            m_socket, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), 0, reinterpret_cast<sockaddr*>(&from), &from_length
        );
        if (received < 0) {
            if (!is_error_busy(get_net_last_error())) {
                ++error_count;
            }
            continue;
        }
        if ((from.sin_family != AF_INET) || (from.sin_addr.s_addr != m_router.s_addr)) {
            continue;
        }
        out_size = static_cast<std::size_t>(received);
        return Receive_result::received;
    }
    return Receive_result::failed;
}

auto get_address_towards(const in_addr router) -> std::optional<in_addr>
{
    const SOCKET probe = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (!is_socket_good(probe)) {
        return std::nullopt;
    }
    const sockaddr_in to = make_socket_address(router, 9); // any port: connect() of UDP sends nothing
    sockaddr_in       own{};
    socklen_t         own_length = sizeof(own);
    const bool is_known =
        (::connect(probe, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) == 0) &&
        (::getsockname(probe, reinterpret_cast<sockaddr*>(&own), &own_length) == 0);
    closesocket(probe);
    return is_known ? std::optional<in_addr>{own.sin_addr} : std::nullopt;
}

} // namespace erhe::net
