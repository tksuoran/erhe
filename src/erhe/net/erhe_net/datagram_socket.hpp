#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::net {

class Datagram
{
public:
    std::string address; // of the sender, numeric
    int         port{0};
    std::string data;
};

// A UDP socket for IPv4 that never waits; it can send to broadcast addresses (doc/erhe/net.md "Datagrams")
class Datagram_socket
{
public:
    static constexpr std::size_t max_size = 1200; // of the data; a longer datagram is dropped

    Datagram_socket() = default;
    ~Datagram_socket() noexcept;
    Datagram_socket(const Datagram_socket&) = delete;
    auto operator=(const Datagram_socket&) -> Datagram_socket& = delete;

    [[nodiscard]] auto open   (const std::string& address, int port) -> bool; // port 0: any free one. False when another program has the port
    void               close  ();
    [[nodiscard]] auto is_open() const -> bool;

    // False when it can not be sent now; a datagram can be lost without a sign
    auto send(const std::string& address, int port, std::string_view data) -> bool;

    // False when nothing has arrived
    [[nodiscard]] auto receive(Datagram& out_datagram) -> bool;

private:
    std::intptr_t m_socket{-1}; // a SOCKET of net_os.hpp
};

// Of each IPv4 network that this computer is in; asks the system at each call
[[nodiscard]] auto get_broadcast_addresses() -> std::vector<std::string>;

} // namespace erhe::net
