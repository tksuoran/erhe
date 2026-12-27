#include "erhe_net/datagram_socket.hpp"
#include "erhe_net/connection.hpp"
#include "erhe_net/local_address.hpp"
#include "erhe_net/net_log.hpp"
#include "erhe_net/net_os.hpp"

#include <algorithm>
#include <array>
#include <optional>

namespace erhe::net {

namespace {

constexpr int max_dropped_count = 16; // in one receive(): too long, or an error that an earlier send() left

[[nodiscard]] auto make_ipv4_address(const std::string& address, const int port) -> std::optional<sockaddr_in>
{
    sockaddr_in socket_address{};
    socket_address.sin_family = AF_INET;
    socket_address.sin_port   = htons(static_cast<uint16_t>(port));
    if (inet_pton(AF_INET, address.c_str(), &socket_address.sin_addr) != 1) {
        return std::nullopt;
    }
    return socket_address;
}

[[nodiscard]] auto make_text(const in_addr& address) -> std::string
{
    std::array<char, INET_ADDRSTRLEN> text{};
    return (inet_ntop(AF_INET, &address, text.data(), static_cast<socklen_t>(text.size())) != nullptr) ? std::string{text.data()} : std::string{};
}

}

Datagram_socket::~Datagram_socket() noexcept
{
    close();
}

auto Datagram_socket::open(const std::string& address, const int port) -> bool
{
    close();
    const std::optional<sockaddr_in> own = make_ipv4_address(address, port);
    if (!own.has_value() || !initialize_net()) {
        return false;
    }
    const SOCKET socket = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (!is_socket_good(socket)) {
        log_net->error("A datagram socket was not created: {}", get_net_last_error_message());
        return false;
    }
    m_socket = static_cast<std::intptr_t>(socket);
    if (!set_socket_option(socket, Socket_option::NonBlocking, 1) || !set_socket_option(socket, Socket_option::Broadcast, 1)) {
        close();
        return false;
    }
    if (::bind(socket, reinterpret_cast<const sockaddr*>(&own.value()), sizeof(sockaddr_in)) != 0) {
        log_net->info("Datagrams at {} port {} are not received: {}", address, port, get_net_last_error_message());
        close();
        return false;
    }
    return true;
}

void Datagram_socket::close()
{
    if (is_open()) {
        closesocket(static_cast<SOCKET>(m_socket));
        m_socket = -1;
    }
}

auto Datagram_socket::is_open() const -> bool
{
    return m_socket != -1;
}

auto Datagram_socket::send(const std::string& address, const int port, const std::string_view data) -> bool
{
    const std::optional<sockaddr_in> to = make_ipv4_address(address, port);
    if (!is_open() || !to.has_value() || (data.size() > max_size)) {
        return false;
    }
    const Socket_io_result sent = ::sendto(
        static_cast<SOCKET>(m_socket), data.data(), static_cast<int>(data.size()), ERHE_NET_SEND_FLAGS,
        reinterpret_cast<const sockaddr*>(&to.value()), sizeof(sockaddr_in)
    );
    return sent == static_cast<Socket_io_result>(data.size());
}

auto Datagram_socket::receive(Datagram& out_datagram) -> bool
{
    if (!is_open()) {
        return false;
    }
    std::array<char, max_size + 1> buffer;
    for (int i = 0; i < max_dropped_count; ++i) {
        sockaddr_in            from{};
        socklen_t              from_length = sizeof(from);
        const Socket_io_result received    = ::recvfrom(
            static_cast<SOCKET>(m_socket), buffer.data(), static_cast<int>(buffer.size()), 0, reinterpret_cast<sockaddr*>(&from), &from_length
        );
        if (received < 0) {
            if (is_error_busy(get_net_last_error())) {
                return false;
            }
            continue;
        }
        if ((static_cast<std::size_t>(received) > max_size) || (from.sin_family != AF_INET)) {
            continue;
        }
        out_datagram.address = make_text(from.sin_addr);
        out_datagram.port    = ntohs(from.sin_port);
        out_datagram.data.assign(buffer.data(), static_cast<std::size_t>(received));
        return true;
    }
    return false;
}

auto get_broadcast_addresses() -> std::vector<std::string>
{
    std::vector<std::string> addresses;
    for_each_interface_address(
        [&addresses](const sockaddr& interface_address, const int prefix_length) -> void {
            if ((interface_address.sa_family != AF_INET) || !get_reachable_address(interface_address).has_value() || (prefix_length < 1) || (prefix_length > 30)) {
                return; // a network of one or two addresses has no broadcast
            }
            in_addr address = reinterpret_cast<const sockaddr_in&>(interface_address).sin_addr;
            address.s_addr |= htonl(0xffffffffu >> static_cast<unsigned int>(prefix_length));
            const std::string text = make_text(address);
            if (std::find(addresses.begin(), addresses.end(), text) == addresses.end()) {
                addresses.push_back(text);
            }
        }
    );
    return addresses;
}

} // namespace erhe::net
