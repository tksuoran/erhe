#pragma once

#if defined(ERHE_OS_WINDOWS)
#   define WIN32_LEAN_AND_MEAN
#   include <windows.h>
#   include <winsock2.h>
#   include <ws2tcpip.h>
using socklen_t = int;
using Socket_io_result = int; // send() / recv() return type

static constexpr int ERHE_NET_ERROR_CODE_CONNECTED = WSAEISCONN;
static constexpr int ERHE_NET_SEND_FLAGS           = 0;
inline auto poll_descriptors(pollfd* const entries, const size_t count, const int timeout_ms) -> int
{
    return WSAPoll(entries, static_cast<ULONG>(count), timeout_ms);
}
#endif

#if defined(ERHE_OS_LINUX) || defined(ERHE_OS_MACOS) || defined(ERHE_OS_ANDROID)
#   include <arpa/inet.h>
#   include <errno.h>
#   include <fcntl.h>
#   include <netdb.h>
#   include <netinet/in.h>
#   include <netinet/tcp.h>
#   include <poll.h>
#   include <sys/socket.h>
#   include <sys/types.h>
#   include <unistd.h>

// For now, pretent Windows like API... TODO fix
using SOCKET = int;          // windows uses unsigned
using PCSTR  = const char*;
using Socket_io_result = ssize_t; // send() / recv() return type
static constexpr int    ERHE_NET_ERROR_CODE_CONNECTED = EISCONN;
static constexpr SOCKET INVALID_SOCKET = -1;
static constexpr int    SOCKET_ERROR   = -1;
static constexpr int    SD_BOTH        = SHUT_RDWR;
static constexpr int    SD_SEND        = SHUT_WR;
#   if defined(ERHE_OS_MACOS)
static constexpr int    ERHE_NET_SEND_FLAGS = 0; // prepare_socket() sets SO_NOSIGPIPE
#   else
static constexpr int    ERHE_NET_SEND_FLAGS = MSG_NOSIGNAL;
#   endif
inline auto closesocket(const SOCKET s) -> int { return close(s); }
inline auto poll_descriptors(pollfd* const entries, const size_t count, const int timeout_ms) -> int
{
    return ::poll(entries, static_cast<nfds_t>(count), timeout_ms);
}
#endif

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>

namespace erhe::net {

class Local_address;
enum class Network_state : unsigned int;

// Of an interface; in host byte order
class Ipv4_network
{
public:
    uint32_t address      {0};
    int      prefix_length{0};
};

auto get_net_last_error          () -> int;
auto get_net_error_code_string   (const int error_code) -> std::string;
auto get_net_error_message_string(const int error_code) -> std::string;
auto get_net_error_message       (const int error_code) -> std::string;
auto get_net_last_error_message  () -> std::string;
auto get_address_error_message   (int error_code) -> std::string; // of getaddrinfo()
auto get_net_hints               (int flags, int family, int socktype, int protocol) -> addrinfo;
auto is_error_fatal              (int error_code) -> bool;
auto is_error_busy               (int error_code) -> bool;
auto is_socket_good              (SOCKET socket) -> bool;

// Every created or accepted socket goes through this: non-blocking, no send delay, no SIGPIPE.
auto prepare_socket              (SOCKET socket) -> bool;

// Every address of the interfaces that are up, loopback included
void for_each_interface_address  (const std::function<void(const sockaddr& address, int prefix_length)>& callback); // the length is 0 when it is not IPv4

// Empty when other computers can not use the address: loopback, link-local, or neither IPv4 nor IPv6
auto get_reachable_address       (const sockaddr& address) -> std::optional<Local_address>;
auto get_network_state           (const std::string& host_address, std::span<const Ipv4_network> networks, bool has_ipv6) -> Network_state; // networks without loopback

// Whether the address can be one of the Internet: not private (also 100.64.0.0/10, which providers share), loopback,
// link-local, multicast or reserved
auto is_public_address           (const in_addr& address) -> bool;

enum class Socket_option : unsigned int {
    Error             = 0,
    NonBlocking       = 1,
    ReceiveBufferSize = 2,
    SendBufferSize    = 3,
    ReuseAddress      = 4,
    ReceiveTimeout    = 5, // milliseconds
    SendTimeout       = 6, // milliseconds
    NoDelay           = 8,
    Broadcast         = 9
};

auto c_str(Socket_option) -> const char*;
auto set_socket_option(SOCKET socket, Socket_option option, int value) -> bool;
auto get_socket_option(SOCKET socket, Socket_option option) -> std::optional<int>;

} // namespace erhe::net
