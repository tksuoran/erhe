#include "erhe_net/socket.hpp"
#include "erhe_net/net_os.hpp"
#include "erhe_net/net_log.hpp"
#include "erhe_net/poll_sockets.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <array>
#include <utility>

namespace erhe::net {

//                                            E  r  h  e
constexpr uint32_t    erhe_header_magic_u32  = 0x45'72'68'65u;
constexpr std::size_t initial_queue_capacity = 64 * 1024;
constexpr std::size_t max_queue_capacity     = 4 * 1024 * 1024;
constexpr std::size_t max_receive_per_poll   = 4 * 1024 * 1024; // one fast sender must not hold the caller

class Packet_header
{
public:
    Packet_header();
    explicit Packet_header(uint32_t length);

    uint32_t magic {0};
    uint32_t length{0};
};

constexpr std::size_t max_message_byte_count = max_queue_capacity - sizeof(Packet_header);

Packet_header::Packet_header() = default;

Packet_header::Packet_header(const uint32_t length)
    : magic {erhe_header_magic_u32}
    , length{length}
{
}

Socket::Socket()
{
    log_socket->trace("Socket default constructor");
}

Socket::Socket(const SOCKET& socket, const sockaddr_in& address_in)
    : m_socket    {socket}
    , m_address_in{address_in}
{
    log_socket->trace("Socket (for client in server) constructor");
    set_state(Connection_state::connected);
    char ipv4_address_string[INET_ADDRSTRLEN]{0};
    PCSTR res = inet_ntop(
        AF_INET,
        (const void*)(&address_in.sin_addr),
        ipv4_address_string,
        INET_ADDRSTRLEN
    );
    if (res == nullptr) {
        log_socket->warn("inet_ntop() failed to get address");
        return;
    }
    m_address = std::string{ipv4_address_string};
    log_socket->info("socket address: {}", m_address);
}

Socket::~Socket() noexcept
{
    log_socket->trace("Socket destructor");
    close(Disconnect_reason::local_request);
}

Socket::Socket(Socket&& other) noexcept
    : m_socket         {other.m_socket}
    , m_address_in     {other.m_address_in}
    , m_addr_info      {other.m_addr_info}
    , m_address        {std::move(other.m_address)}
    , m_state          {other.m_state}
    , m_send_buffer    {std::move(other.m_send_buffer)}
    , m_receive_buffer {std::move(other.m_receive_buffer)}
    , m_receive_handler{std::move(other.m_receive_handler)}
    , m_disconnect_reason{other.m_disconnect_reason}
{
    log_socket->trace("Socket move constructor");
    other.m_socket    = INVALID_SOCKET;
    other.m_state     = Connection_state::closed;
    other.m_addr_info = nullptr;
}

auto Socket::operator=(Socket&& other) noexcept -> Socket&
{
    log_socket->trace("Socket move assignment");
    if (this == &other) {
        return *this;
    }
    close(Disconnect_reason::local_request);
    m_socket          = other.m_socket;
    m_address_in      = other.m_address_in;
    m_addr_info       = other.m_addr_info;
    m_address         = std::move(other.m_address);
    m_state           = other.m_state;
    m_send_buffer     = std::move(other.m_send_buffer);
    m_receive_buffer  = std::move(other.m_receive_buffer);
    m_receive_handler = std::move(other.m_receive_handler);
    m_disconnect_reason = other.m_disconnect_reason;
    other.m_socket    = INVALID_SOCKET;
    other.m_state     = Connection_state::closed;
    other.m_addr_info = nullptr;
    return *this;
}

auto Socket::take_disconnect_reason() -> std::optional<Disconnect_reason>
{
    return std::exchange(m_disconnect_reason, std::nullopt);
}

void Socket::close(const Disconnect_reason reason)
{
    if (m_state != Connection_state::closed) {
        m_disconnect_reason = reason;
    }
    set_state(Connection_state::closed);
    if (m_addr_info != nullptr) {
        freeaddrinfo(m_addr_info);
        m_addr_info = nullptr;
    }
    m_send_buffer.reset();
    m_receive_buffer.reset();
    if (is_socket_good(m_socket)) {
        log_socket->info("Closing socket");
        shutdown   (m_socket, SD_BOTH);
        closesocket(m_socket);
        m_socket = INVALID_SOCKET;
    }
}

void Socket::disconnect()
{
    if (m_state == Connection_state::connected) {
        if (!send_pending()) {
            return;
        }
        // Closing with unread input resets the connection, which drops data the peer has not read
        if (!discard_received()) {
            return;
        }
        if (has_pending_writes()) {
            set_state(Connection_state::closing);
            return;
        }
    }
    close(Disconnect_reason::local_request);
}

// Initiate client connecting to server
// Returns false in case of error, true in case of ok
auto Socket::connect(const char* const address, const int port) -> bool
{
    close(Disconnect_reason::local_request);

    const addrinfo    hints       = get_net_hints(0, AF_INET, SOCK_STREAM, IPPROTO_TCP);
    const std::string port_string = fmt::format("{}", port);
    if (m_addr_info != nullptr) {
        freeaddrinfo(m_addr_info);
    }
    m_addr_info = nullptr;
    const int getaddrinfo_res = getaddrinfo(address, port_string.c_str(), &hints, &m_addr_info);
    if (getaddrinfo_res != 0) {
        log_socket->error(
            "getaddrinfo('{}', '{}') failed with error {}",
            address,
            port_string,
            get_net_last_error_message()
        );
        return false;
    }
    if (m_addr_info == nullptr) {
        log_socket->error("getaddrinfo('{}', '{}') returned nullptr", address, port_string);
        return false;
    }

    // Create a SOCKET for connecting to server
    m_socket = socket(hints.ai_family, hints.ai_socktype, hints.ai_protocol);
    if (!is_socket_good(m_socket)) {
        log_socket->error("socket() failed with error {}", get_net_last_error_message());
        return false;
    }

    if (!prepare_socket(m_socket)) {
        close(Disconnect_reason::connect_failed);
        return false;
    }

    log_socket->info("Connecting to {} port {}", address, port);
    set_state(Connection_state::connecting);
    static_cast<void>(connect());
    return true;
}

// Initiate server to start listening
// Returns false in case of error, true in case of ok
auto Socket::bind(const char* const address, const int port) -> bool
{
    ERHE_VERIFY(m_state == Connection_state::closed);
    if (address == nullptr) {
        log_socket->error("nullptr address is rejected");
        return false;
    }

    const addrinfo    hints       = get_net_hints(AI_PASSIVE, AF_INET, SOCK_STREAM, IPPROTO_TCP);
    const std::string port_string = fmt::format("{}", port);
    if (m_addr_info != nullptr)
    {
        freeaddrinfo(m_addr_info);
    }
    m_addr_info = nullptr;
    const int getaddrinfo_res = getaddrinfo(address, port_string.c_str(), &hints, &m_addr_info);
    if (getaddrinfo_res != 0) {
        log_socket->error(
            "getaddrinfo('{}', '{}') failed with error {}",
            address,
            port_string,
            get_net_last_error_message()
        );
        return false;
    }

    m_socket = socket(m_addr_info->ai_family, m_addr_info->ai_socktype, m_addr_info->ai_protocol);
    if (!is_socket_good(m_socket)) {
        log_socket->error("socket() failed with error {}", get_net_last_error_message());
        return false;
    }

    const int enable = 1;
    const int reuse_res = setsockopt(m_socket, SOL_SOCKET, SO_REUSEADDR, (char*)&enable, sizeof(enable));
    if (reuse_res == SOCKET_ERROR) {
        log_socket->error("setsockopt(SO_REUSEADDR) failed with error {}", get_net_last_error_message());
        close(Disconnect_reason::connect_failed);
        return false;
    }

    const int bind_res = ::bind(m_socket, m_addr_info->ai_addr, static_cast<int>(m_addr_info->ai_addrlen));
    if (bind_res == SOCKET_ERROR) {
        log_socket->error("bind() failed with error {}", get_net_last_error_message());
        close(Disconnect_reason::connect_failed);
        return false;
    }

    if (!prepare_socket(m_socket)) {
        close(Disconnect_reason::connect_failed);
        return false;
    }

    const int backlog = 8;
    const int listen_res = listen(m_socket, backlog);
    if (listen_res == SOCKET_ERROR) {
        log_socket->error("listen() failed with error {}", get_net_last_error_message());
        close(Disconnect_reason::connect_failed);
        return false;
    }

    log_socket->info("Listening at {} port {}", address, port);
    set_state(Connection_state::listening);
    return true;
}

// Sends queued data until the queue is empty or the socket takes no more.
// Returns false when the connection is lost.
auto Socket::send_pending() -> bool
{
    ERHE_VERIFY((m_state == Connection_state::connected) || (m_state == Connection_state::closing));
    ERHE_VERIFY(m_send_buffer);

    while (!m_send_buffer->empty()) {
        std::size_t            byte_count_before_wrap{0};
        std::size_t            byte_count_after_wrap {0};
        const uint8_t* const   read_pointer = m_send_buffer->begin_consume(byte_count_before_wrap, byte_count_after_wrap);
        const Socket_io_result send_result  = ::send(
            m_socket,
            reinterpret_cast<const char*>(read_pointer),
            static_cast<int>(byte_count_before_wrap),
            ERHE_NET_SEND_FLAGS
        );
        if (send_result < 0) {
            const int error_code = get_net_last_error();
            if (is_error_fatal(error_code)) {
                log_socket->error("send({} bytes) failed with error {}", byte_count_before_wrap, get_net_error_message(error_code));
                close(Disconnect_reason::connection_lost);
                return false;
            }
            return true;
        }
        m_send_buffer->end_consume(static_cast<std::size_t>(send_result));
    }
    return true;
}

auto Socket::send(const std::span<const std::byte> message) -> Send_result
{
    if (m_state != Connection_state::connected) {
        return Send_result::not_connected;
    }
    if (message.size() > max_message_byte_count) {
        return Send_result::too_large;
    }

    const std::size_t payload_byte_count = message.size();
    const std::size_t packet_byte_count  = sizeof(Packet_header) + payload_byte_count;
    if (m_send_buffer->size_available_for_write() < packet_byte_count) {
        if (!send_pending()) {
            return Send_result::connection_lost;
        }
        if (!m_send_buffer->reserve(packet_byte_count)) {
            return Send_result::queue_full;
        }
    }

    const Packet_header header{static_cast<uint32_t>(payload_byte_count)};
    const std::size_t   header_write_count  = m_send_buffer->write(reinterpret_cast<const uint8_t*>(&header), sizeof(Packet_header));
    const std::size_t   payload_write_count = m_send_buffer->write(reinterpret_cast<const uint8_t*>(message.data()), payload_byte_count);
    ERHE_VERIFY(header_write_count  == sizeof(Packet_header));
    ERHE_VERIFY(payload_write_count == payload_byte_count);

    return send_pending() ? Send_result::queued : Send_result::connection_lost;
}

// Passes every complete message to the receive handler.
// Returns false when the connection ended, by bad input or by the handler.
auto Socket::process_received() -> bool
{
    for (;;) {
        Packet_header header;
        if (m_receive_buffer->peek(reinterpret_cast<uint8_t*>(&header), sizeof(Packet_header)) < sizeof(Packet_header)) {
            return true;
        }
        if ((header.magic != erhe_header_magic_u32) || (header.length > max_message_byte_count)) {
            log_socket->warn("Invalid packet header from {} (magic {:08x}, length {}), closing connection", m_address, header.magic, header.length);
            close(Disconnect_reason::protocol_error);
            return false;
        }
        const std::size_t packet_byte_count = sizeof(Packet_header) + header.length;
        if (m_receive_buffer->size() < packet_byte_count) {
            return true;
        }

        std::size_t    byte_count_before_wrap{0};
        std::size_t    byte_count_after_wrap {0};
        const uint8_t* read_pointer = m_receive_buffer->begin_consume(byte_count_before_wrap, byte_count_after_wrap);
        if (byte_count_before_wrap < packet_byte_count) {
            m_receive_buffer->make_contiguous();
            read_pointer = m_receive_buffer->begin_consume(byte_count_before_wrap, byte_count_after_wrap);
        }
        ERHE_VERIFY(byte_count_before_wrap >= packet_byte_count);

        // The handler may close or reconnect this socket: keep the message alive until it returns
        std::unique_ptr<Ring_buffer> buffer = std::move(m_receive_buffer);
        if (m_receive_handler) {
            m_receive_handler(std::as_bytes(std::span{read_pointer + sizeof(Packet_header), header.length}));
        } else {
            log_socket->warn("no receive handler set, message discarded");
        }
        if ((m_state != Connection_state::connected) || m_receive_buffer) {
            return false;
        }
        buffer->end_consume(packet_byte_count);
        m_receive_buffer = std::move(buffer);
    }
}

// returns false when the connection ended
auto Socket::recv() -> bool
{
    ERHE_VERIFY(m_state == Connection_state::connected);
    ERHE_VERIFY(m_receive_buffer);

    std::size_t total_byte_count = 0;
    while (total_byte_count < max_receive_per_poll) {
        // A full buffer holds the start of one message that is within the limit
        const bool has_room = m_receive_buffer->reserve(1);
        ERHE_VERIFY(has_room);

        std::size_t            byte_count_before_wrap{0};
        std::size_t            byte_count_after_wrap {0};
        uint8_t* const         write_pointer = m_receive_buffer->begin_produce(byte_count_before_wrap, byte_count_after_wrap);
        const Socket_io_result recv_result   = ::recv(m_socket, reinterpret_cast<char*>(write_pointer), static_cast<int>(byte_count_before_wrap), 0);
        if (recv_result < 0) {
            const int error_code = get_net_last_error();
            if (is_error_fatal(error_code)) {
                log_socket->error("recv() failed with error {}", get_net_error_message(error_code));
                close(Disconnect_reason::connection_lost);
                return false;
            }
            return true;
        }
        if (recv_result == 0) {
            log_socket->info("connection close detected");
            close(Disconnect_reason::peer_closed);
            return false;
        }
        const std::size_t received_byte_count = static_cast<std::size_t>(recv_result);
        m_receive_buffer->end_produce(received_byte_count);
        total_byte_count += received_byte_count;
        if (!process_received()) {
            return false;
        }
        if (received_byte_count < byte_count_before_wrap) {
            break;
        }
    }
    return true;
}

// Reads and drops input. Returns false when the connection ended.
auto Socket::discard_received() -> bool
{
    std::array<char, 16 * 1024> buffer;
    std::size_t                 total_byte_count = 0;
    while (total_byte_count < max_receive_per_poll) {
        const Socket_io_result recv_result = ::recv(m_socket, buffer.data(), static_cast<int>(buffer.size()), 0);
        if (recv_result == 0) {
            close(Disconnect_reason::peer_closed);
            return false;
        }
        if (recv_result < 0) {
            if (is_error_fatal(get_net_last_error())) {
                close(Disconnect_reason::connection_lost);
                return false;
            }
            break;
        }
        total_byte_count += static_cast<std::size_t>(recv_result);
    }
    return true;
}

void Socket::pre_poll(Poll_sockets& poll_sockets)
{
    switch (m_state) {
        case Connection_state::closed: {
            return;
        }

        case Connection_state::connecting: {
            poll_sockets.add(m_socket, Poll_interest::write);
            return;
        }

        case Connection_state::listening: {
            poll_sockets.add(m_socket, Poll_interest::read);
            return;
        }

        default: {
            poll_sockets.add(m_socket, has_pending_writes() ? Poll_interest::read_and_write : Poll_interest::read);
        }
    }
}

// returns false in case of error, true if ok
auto Socket::post_poll_send_recv(const Poll_events& events) -> bool
{
    // A receive handler of another client may have closed this socket after the poll
    if ((m_state != Connection_state::connected) && (m_state != Connection_state::closing)) {
        return true;
    }
    if (events.writable) {
        const bool send_ok = send_pending();
        if (!send_ok) {
            return false;
        }
    }
    if (m_state == Connection_state::closing) {
        if ((!events.readable || discard_received()) && !has_pending_writes()) {
            close(Disconnect_reason::local_request);
        }
        return true;
    }
    if (events.readable) {
        const bool recv_ok = recv();
        if (!recv_ok) {
            return false;
        }
    }
    return true;
}

void Socket::set_state(const Connection_state new_state)
{
    const Connection_state old_state = m_state;
    if (m_state == new_state) {
        return;
    }
    m_state = new_state;
    on_state_changed(old_state, new_state);
}

void Socket::on_state_changed(const Connection_state old_state, const Connection_state new_state)
{
    log_socket->info("Socket state changed {} -> {}", c_str(old_state), c_str(new_state));
    if (new_state == Connection_state::connected) {
        m_send_buffer    = std::make_unique<Ring_buffer>(initial_queue_capacity, max_queue_capacity);
        m_receive_buffer = std::make_unique<Ring_buffer>(initial_queue_capacity, max_queue_capacity);
    }
}

auto Socket::connect() -> bool
{
    log_socket->info("Client calling connect()");
    const int connect_res = ::connect(m_socket, m_addr_info->ai_addr, static_cast<int>(m_addr_info->ai_addrlen));
    if (connect_res == SOCKET_ERROR) {
        const int error_code = get_net_last_error();
        if (error_code == ERHE_NET_ERROR_CODE_CONNECTED) {
            log_socket->info("Client connected ({})", get_net_error_message(error_code));
            set_state(Connection_state::connected);
        } else if (is_error_busy(error_code)) {
            log_socket->trace("Client connect - busy / connect in progress ({})", get_net_error_message(error_code));
            return true;
        } else if (is_error_fatal(error_code)) {
            log_socket->error("Client could not connect, error {}", get_net_error_message(error_code));
            close(Disconnect_reason::connect_failed);
            return false;
        } else {
            log_socket->warn("Client could not connect, error {}", get_net_error_message(error_code));
            return false;
        }
    } else if (connect_res == 0) {
        log_socket->info("Client connected (connect() returned 0)");
        set_state(Connection_state::connected);
    }
    return true;
}

// returns false in case of error, true if ok
auto Socket::post_poll_connect(const Poll_events& events) -> bool
{
    if (!events.writable && !events.failed) {
        return true; // still connecting
    }

    // SO_ERROR tells whether connect() completed, man connect "EINPROGRESS"
    const std::optional<int> so_error = get_socket_option(m_socket, Socket_option::Error);
    if (!so_error.has_value()) {
        log_socket->error("Client connect finished, getting socket error failed");
        close(Disconnect_reason::connect_failed);
        return false;
    }
    if (so_error.value() != 0) {
        log_socket->error("Client could not connect to server, error {}", get_net_error_message(so_error.value()));
        close(Disconnect_reason::connect_failed);
        return false;
    }
    if (!events.writable) {
        log_socket->error("Client could not connect to server, connection was hung up");
        close(Disconnect_reason::connect_failed);
        return false;
    }
    log_socket->info("Client connected to server");
    set_state(Connection_state::connected);
    return true;
}

auto Socket::post_poll_listen(const Poll_events& events) -> std::optional<Socket>
{
    if (events.readable) {
        log_socket->info("Server post_poll_listen() has readable socket");

        sockaddr_in  address{};
        socklen_t    len        = sizeof(address);
        const SOCKET accept_res = ::accept(m_socket, reinterpret_cast<sockaddr*>(&address), &len);
        if (!is_socket_good(accept_res)) {
            const int error_code = get_net_last_error();
            if (!is_error_busy(error_code)) {
                log_socket->warn("Server accept() failed with error {}", get_net_error_message(error_code));
                return {};
            }
        } else {
            if (!prepare_socket(accept_res)) {
                closesocket(accept_res);
                return {};
            }
            // TODO check if already added
            // TODO set buffer sizes
            log_socket->info("Server accept(): new connection");
            return Socket{accept_res, address};
        }
    }
    return {};
}

} // namespace erhe::net
