#include "erhe_net/socket.hpp"
#include "erhe_net/net_os.hpp"
#include "erhe_net/net_log.hpp"
#include "erhe_net/poll_sockets.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <array>
#include <cstring>
#include <utility>

namespace erhe::net {

//                                            E  r  h  e
constexpr uint32_t    erhe_header_magic_u32  = 0x45'72'68'65u;
constexpr std::size_t initial_queue_capacity = 64 * 1024;
constexpr std::size_t max_packet_byte_count  = 4 * 1024 * 1024;
constexpr std::size_t max_receive_capacity   = max_packet_byte_count;
constexpr std::size_t max_send_capacity      = max_packet_byte_count + (64 * 1024); // room for the TLS overhead
constexpr std::size_t max_unsent_tls_output  = 64 * 1024;
constexpr std::size_t max_receive_per_poll   = 4 * 1024 * 1024; // one fast sender must not hold the caller

class Packet_header
{
public:
    Packet_header();
    explicit Packet_header(uint32_t length);

    uint32_t magic {0};
    uint32_t length{0};
};

constexpr std::size_t max_message_byte_count = max_packet_byte_count - sizeof(Packet_header);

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

namespace {

[[nodiscard]] auto to_address_string(const sockaddr* const address, const socklen_t length) -> std::string
{
    std::array<char, NI_MAXHOST> host{};
    if (getnameinfo(address, length, host.data(), static_cast<socklen_t>(host.size()), nullptr, 0, NI_NUMERICHOST) != 0) {
        return "unknown address";
    }
    // A socket that listens to both families reports an IPv4 client as ::ffff:127.0.0.1
    const std::string     result{host.data()};
    constexpr const char* mapped_prefix = "::ffff:";
    return (result.starts_with(mapped_prefix) && (result.find('.') != std::string::npos))
        ? result.substr(std::strlen(mapped_prefix))
        : result;
}

[[nodiscard]] auto resolve(const char* const address, const int port, const int flags) -> addrinfo*
{
    const addrinfo    hints       = get_net_hints(flags, AF_UNSPEC, SOCK_STREAM, IPPROTO_TCP);
    const std::string port_string = fmt::format("{}", port);
    addrinfo*         result      = nullptr;
    const int         error_code  = getaddrinfo(address, port_string.c_str(), &hints, &result);
    if (error_code != 0) {
        log_socket->error("Address '{}' port {} was not found: {}", address, port, get_address_error_message(error_code));
        return nullptr;
    }
    return result;
}

}

Socket::Socket(
    const SOCKET                        socket,
    const std::string&                  address,
    const std::shared_ptr<Tls_context>& tls_context,
    const int                           connect_timeout_ms,
    const erhe::time::Clock&            clock
)
    : m_socket            {socket}
    , m_address           {address}
    , m_tls_context       {tls_context}
    , m_connect_timeout_ms{connect_timeout_ms}
    , m_clock             {&clock}
{
    set_state(Connection_state::connecting);
    start_session();
}

Socket::~Socket() noexcept
{
    log_socket->trace("Socket destructor");
    close(Disconnect_reason::local_request);
}

Socket::Socket(Socket&& other) noexcept
    : m_socket         {other.m_socket}
    , m_addr_info      {other.m_addr_info}
    , m_next_address   {other.m_next_address}
    , m_address        {std::move(other.m_address)}
    , m_state          {other.m_state}
    , m_send_buffer    {std::move(other.m_send_buffer)}
    , m_receive_buffer {std::move(other.m_receive_buffer)}
    , m_receive_handler{std::move(other.m_receive_handler)}
    , m_tls_context    {std::move(other.m_tls_context)}
    , m_tls            {std::move(other.m_tls)}
    , m_is_handshaking    {other.m_is_handshaking}
    , m_is_sending_over   {other.m_is_sending_over}
    , m_connect_timeout_ms{other.m_connect_timeout_ms}
    , m_clock             {other.m_clock}
    , m_deadline          {other.m_deadline}
    , m_disconnect_reason {other.m_disconnect_reason}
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
    m_addr_info       = other.m_addr_info;
    m_next_address    = other.m_next_address;
    m_address         = std::move(other.m_address);
    m_state           = other.m_state;
    m_send_buffer     = std::move(other.m_send_buffer);
    m_receive_buffer  = std::move(other.m_receive_buffer);
    m_receive_handler = std::move(other.m_receive_handler);
    m_tls_context     = std::move(other.m_tls_context);
    m_tls             = std::move(other.m_tls);
    m_is_handshaking     = other.m_is_handshaking;
    m_is_sending_over    = other.m_is_sending_over;
    m_connect_timeout_ms = other.m_connect_timeout_ms;
    m_clock              = other.m_clock;
    m_deadline           = other.m_deadline;
    m_disconnect_reason  = other.m_disconnect_reason;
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
        // Whatever ended an attempt, it did not become a connection
        const bool is_failed_attempt = (m_state == Connection_state::connecting) && (reason != Disconnect_reason::local_request);
        m_disconnect_reason = is_failed_attempt ? Disconnect_reason::connect_failed : reason;
    }
    set_state(Connection_state::closed);
    if (m_addr_info != nullptr) {
        freeaddrinfo(m_addr_info);
        m_addr_info = nullptr;
    }
    m_next_address    = nullptr;
    m_is_handshaking  = false;
    m_is_sending_over = false;
    m_tls.reset();
    m_send_buffer.reset();
    m_receive_buffer.reset();
    close_descriptor();
}

void Socket::close_descriptor()
{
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
        if (m_tls) {
            m_tls->shutdown(); // tells the peer that nothing is missing
        }
        if (!send_pending()) {
            return;
        }
        if (!discard_received()) {
            return;
        }
        set_state(Connection_state::closing);
        restart_timeout(); // once for all of closing: a peer that reads slowly does not move the deadline
        if (!has_pending_writes()) {
            finish_sending();
        }
        return;
    }
    close(Disconnect_reason::local_request);
}

// Closing while the peer still sends resets the connection, and Windows then drops what the peer has not read:
// the socket stays open for reading until the peer has closed too.
void Socket::finish_sending()
{
    m_is_sending_over = true;
    shutdown(m_socket, SD_SEND);
}

// Starts connecting. Returns false when the address is not found.
auto Socket::connect(const char* const address, const int port, const std::shared_ptr<Tls_context>& tls_context) -> bool
{
    close(Disconnect_reason::local_request);
    if (address == nullptr) {
        log_socket->error("nullptr address is rejected");
        return false;
    }
    m_addr_info = resolve(address, port, 0);
    if (m_addr_info == nullptr) {
        return false;
    }
    m_next_address = m_addr_info;
    m_tls_context  = tls_context;
    set_state(Connection_state::connecting);
    connect_next_address();
    return true;
}

// Tries the addresses in the order of the system until one starts to connect.
// Closes the socket and returns false when none is left.
auto Socket::connect_next_address() -> bool
{
    while (m_next_address != nullptr) {
        const addrinfo& info = *m_next_address;
        m_next_address = info.ai_next;
        close_descriptor();
        m_address = to_address_string(info.ai_addr, static_cast<socklen_t>(info.ai_addrlen));
        m_socket  = socket(info.ai_family, info.ai_socktype, info.ai_protocol);
        if (!is_socket_good(m_socket)) {
            log_socket->warn("socket() for {} failed with error {}", m_address, get_net_last_error_message());
            continue;
        }
        if (!prepare_socket(m_socket)) {
            continue;
        }
        log_socket->info("Connecting to {}", m_address);
        restart_timeout();
        if (::connect(m_socket, info.ai_addr, static_cast<socklen_t>(info.ai_addrlen)) != SOCKET_ERROR) {
            return start_session();
        }
        const int error_code = get_net_last_error();
        if (is_error_busy(error_code)) {
            return true;
        }
        log_socket->warn("Could not connect to {}, error {}", m_address, get_net_error_message(error_code));
    }
    close(Disconnect_reason::connect_failed);
    return false;
}

void Socket::restart_timeout()
{
    m_deadline = m_clock->now() + std::chrono::milliseconds{m_connect_timeout_ms};
}

void Socket::check_timeout()
{
    const bool has_deadline = (m_state == Connection_state::connecting) || (m_state == Connection_state::closing);
    if (!has_deadline || (m_clock->now() < m_deadline)) {
        return;
    }
    if (m_state == Connection_state::closing) {
        log_socket->info("{} did not {} in time", m_address, m_is_sending_over ? "close" : "read what was queued");
        close(Disconnect_reason::local_request);
        return;
    }
    if (m_is_handshaking) {
        log_socket->warn("TLS handshake with {} timed out", m_address);
        close(Disconnect_reason::connect_failed);
    } else {
        log_socket->warn("Connecting to {} timed out", m_address);
        connect_next_address();
    }
}

// The TCP connection is made: it is the connection, or the TLS handshake starts.
// Returns false when the connection ended.
auto Socket::start_session() -> bool
{
    m_send_buffer    = std::make_unique<Ring_buffer>(initial_queue_capacity, max_send_capacity);
    m_receive_buffer = std::make_unique<Ring_buffer>(initial_queue_capacity, max_receive_capacity);
    if (!m_tls_context) {
        set_state(Connection_state::connected);
        return true;
    }
    m_tls            = std::make_unique<Tls_connection>(m_tls_context);
    m_is_handshaking = true;
    restart_timeout();
    return continue_handshake();
}

auto Socket::continue_handshake() -> bool
{
    const Tls_result result = m_tls->handshake();
    // After a failure this sends the alert that tells the peer why
    if (!send_pending()) {
        return false;
    }
    if (result == Tls_result::want_input) {
        return true;
    }
    if (result != Tls_result::ok) {
        log_socket->warn("TLS handshake with {} failed", m_address);
        close(Disconnect_reason::connect_failed);
        return false;
    }
    m_is_handshaking = false;
    set_state(Connection_state::connected);
    return true;
}

// Starts listening at the first address of the name that can be used.
// "::" takes IPv6 and IPv4 clients, "0.0.0.0" IPv4 clients only.
auto Socket::bind(const char* const address, const int port, const std::shared_ptr<Tls_context>& tls_context) -> bool
{
    ERHE_VERIFY(m_state == Connection_state::closed);
    if (address == nullptr) {
        log_socket->error("nullptr address is rejected");
        return false;
    }
    m_addr_info = resolve(address, port, AI_PASSIVE);
    for (const addrinfo* info = m_addr_info; info != nullptr; info = info->ai_next) {
        close_descriptor();
        m_address = to_address_string(info->ai_addr, static_cast<socklen_t>(info->ai_addrlen));
        m_socket  = socket(info->ai_family, info->ai_socktype, info->ai_protocol);
        if (!is_socket_good(m_socket)) {
            log_socket->warn("socket() for {} failed with error {}", m_address, get_net_last_error_message());
            continue;
        }

#if defined(ERHE_OS_WINDOWS)
        // SO_REUSEADDR of Windows lets bind() take a port that another socket listens on
        constexpr int address_option = SO_EXCLUSIVEADDRUSE;
#else
        constexpr int address_option = SO_REUSEADDR;
#endif
        const int   enable       = 1;
        const int   ipv6_only    = 0; // the default depends on the system
        const int   backlog      = SOMAXCONN; // clients that arrive between two calls of poll(); the system refuses more
        const char* failed_call  = nullptr;
        if (setsockopt(m_socket, SOL_SOCKET, address_option, reinterpret_cast<const char*>(&enable), sizeof(enable)) == SOCKET_ERROR) {
            failed_call = "setsockopt(address option)";
        } else if (
            (info->ai_family == AF_INET6) &&
            (setsockopt(m_socket, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&ipv6_only), sizeof(ipv6_only)) == SOCKET_ERROR)
        ) {
            failed_call = "setsockopt(IPV6_V6ONLY)";
        } else if (::bind(m_socket, info->ai_addr, static_cast<socklen_t>(info->ai_addrlen)) == SOCKET_ERROR) {
            failed_call = "bind()";
        } else if (!prepare_socket(m_socket)) {
            continue;
        } else if (listen(m_socket, backlog) == SOCKET_ERROR) {
            failed_call = "listen()";
        }
        if (failed_call != nullptr) {
            log_socket->error("{} for {} port {} failed with error {}", failed_call, m_address, port, get_net_last_error_message());
            continue;
        }

        log_socket->info("Listening at {} port {}{}", m_address, port, tls_context ? " with TLS" : "");
        m_tls_context = tls_context;
        set_state(Connection_state::listening);
        return true;
    }
    close(Disconnect_reason::connect_failed);
    return false;
}

auto Socket::has_pending_writes() const -> bool
{
    return (m_send_buffer && !m_send_buffer->empty()) || (m_tls && (m_tls->get_output_size() > 0));
}

// Moves encrypted bytes to the send queue, as far as they fit
void Socket::queue_tls_output()
{
    while (m_tls && (m_tls->get_output_size() > 0) && m_send_buffer->reserve(1)) {
        std::size_t    byte_count_before_wrap{0};
        std::size_t    byte_count_after_wrap {0};
        uint8_t* const write_pointer = m_send_buffer->begin_produce(byte_count_before_wrap, byte_count_after_wrap);
        m_send_buffer->end_produce(m_tls->take_output({write_pointer, byte_count_before_wrap}));
    }
}

// Sends queued data until the queue is empty or the socket takes no more.
// Returns false when the connection is lost.
auto Socket::send_pending() -> bool
{
    ERHE_VERIFY(m_send_buffer);

    for (;;) {
        queue_tls_output();
        if (m_send_buffer->empty()) {
            return true;
        }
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
    const std::size_t queue_byte_count   = m_tls
        ? Tls_connection::get_encrypted_size_bound(packet_byte_count) + m_tls->get_output_size()
        : packet_byte_count;
    if (m_send_buffer->size_available_for_write() < queue_byte_count) {
        if (!send_pending()) {
            return Send_result::connection_lost;
        }
        if (!m_send_buffer->reserve(queue_byte_count)) {
            return Send_result::queue_full;
        }
    }

    const Packet_header header{static_cast<uint32_t>(payload_byte_count)};
    if (m_tls) {
        if (!m_tls->write(std::as_bytes(std::span{&header, 1})) || !m_tls->write(message)) {
            close(Disconnect_reason::connection_lost);
            return Send_result::connection_lost;
        }
        return send_pending() ? Send_result::queued : Send_result::connection_lost;
    }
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

// Passes on the messages in the encrypted input. Returns false when the connection ended.
auto Socket::read_decrypted() -> bool
{
    for (;;) {
        const bool has_room = m_receive_buffer->reserve(1); // as in recv()
        ERHE_VERIFY(has_room);

        std::size_t      byte_count_before_wrap{0};
        std::size_t      byte_count_after_wrap {0};
        std::size_t      read_byte_count       {0};
        uint8_t* const   write_pointer = m_receive_buffer->begin_produce(byte_count_before_wrap, byte_count_after_wrap);
        const Tls_result result        = m_tls->read({write_pointer, byte_count_before_wrap}, read_byte_count);
        switch (result) {
            case Tls_result::ok: {
                m_receive_buffer->end_produce(read_byte_count);
                if (!process_received()) {
                    return false;
                }
                break;
            }
            case Tls_result::want_input: {
                // Reading can produce output too, such as the answer to a key update
                if (!send_pending()) {
                    return false;
                }
                if (m_tls->get_output_size() > max_unsent_tls_output) {
                    log_socket->warn("{} does not read what it asks for, closing connection", m_address);
                    close(Disconnect_reason::connection_lost);
                    return false;
                }
                return true;
            }
            case Tls_result::closed: {
                log_socket->info("connection close detected");
                close(Disconnect_reason::peer_closed);
                return false;
            }
            default: {
                send_pending(); // the alert
                close(Disconnect_reason::protocol_error);
                return false;
            }
        }
    }
}

// returns false when the connection ended
auto Socket::recv() -> bool
{
    if (m_state != Connection_state::connected) {
        return false;
    }
    ERHE_VERIFY(m_receive_buffer);

    std::size_t total_byte_count = 0;
    if (m_tls) {
        // The end of the handshake may have brought messages along
        if (!read_decrypted()) {
            return false;
        }
        std::array<uint8_t, 16 * 1024> input;
        while (total_byte_count < max_receive_per_poll) {
            const Socket_io_result recv_result = ::recv(m_socket, reinterpret_cast<char*>(input.data()), static_cast<int>(input.size()), 0);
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
                // An orderly end is announced inside TLS: anyone on the way can cut the connection
                log_socket->warn("connection to {} was cut", m_address);
                close(Disconnect_reason::connection_lost);
                return false;
            }
            const std::size_t received_byte_count = static_cast<std::size_t>(recv_result);
            total_byte_count += received_byte_count;
            if (!m_tls->add_input({input.data(), received_byte_count})) {
                close(Disconnect_reason::connection_lost);
                return false;
            }
            if (!read_decrypted()) {
                return false;
            }
        }
        return true;
    }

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
            close(m_is_sending_over ? Disconnect_reason::local_request : Disconnect_reason::peer_closed);
            return false;
        }
        if (recv_result < 0) {
            if (is_error_fatal(get_net_last_error())) {
                close(m_is_sending_over ? Disconnect_reason::local_request : Disconnect_reason::connection_lost);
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
            if (m_is_handshaking) {
                break;
            }
            poll_sockets.add(m_socket, Poll_interest::write);
            return;
        }

        case Connection_state::listening: {
            poll_sockets.add(m_socket, Poll_interest::read);
            return;
        }

        default: {
            break;
        }
    }
    poll_sockets.add(m_socket, has_pending_writes() ? Poll_interest::read_and_write : Poll_interest::read);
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
        if ((!events.readable || discard_received()) && !m_is_sending_over && !has_pending_writes()) {
            finish_sending();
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
}

// Returns false when the attempt ended
auto Socket::post_poll_connect(const Poll_events& events) -> bool
{
    if (m_state != Connection_state::connecting) {
        return true;
    }
    if (m_is_handshaking) {
        return post_poll_handshake(events);
    }
    if (!events.writable && !events.failed) {
        return true; // still connecting
    }

    // SO_ERROR tells whether connect() completed, man connect "EINPROGRESS"
    const std::optional<int> so_error = get_socket_option(m_socket, Socket_option::Error);
    if (!so_error.has_value() || (so_error.value() != 0) || !events.writable) {
        log_socket->warn(
            "Could not connect to {}, error {}",
            m_address,
            (so_error.value_or(0) != 0) ? get_net_error_message(so_error.value()) : "connection was hung up"
        );
        return connect_next_address();
    }
    return start_session();
}

auto Socket::post_poll_handshake(const Poll_events& events) -> bool
{
    if (events.writable && !send_pending()) {
        return false;
    }
    if (!events.readable) {
        return true;
    }
    std::array<uint8_t, 16 * 1024> input;
    const Socket_io_result recv_result = ::recv(m_socket, reinterpret_cast<char*>(input.data()), static_cast<int>(input.size()), 0);
    if ((recv_result < 0) && !is_error_fatal(get_net_last_error())) {
        return true;
    }
    if ((recv_result <= 0) || !m_tls->add_input({input.data(), static_cast<std::size_t>(recv_result)})) {
        log_socket->warn("{} ended the connection during the TLS handshake", m_address);
        close(Disconnect_reason::connect_failed);
        return false;
    }
    return continue_handshake();
}

auto Socket::post_poll_listen(const Poll_events& events) -> std::optional<Socket>
{
    if (!events.readable) {
        return {};
    }
    sockaddr_storage address{};
    socklen_t        length     = sizeof(address);
    const SOCKET     accept_res = ::accept(m_socket, reinterpret_cast<sockaddr*>(&address), &length);
    if (!is_socket_good(accept_res)) {
        const int error_code = get_net_last_error();
        if (!is_error_busy(error_code)) {
            log_socket->warn("Server accept() failed with error {}", get_net_error_message(error_code));
        }
        return {};
    }
    if (!prepare_socket(accept_res)) {
        closesocket(accept_res);
        return {};
    }
    const std::string address_string = to_address_string(reinterpret_cast<const sockaddr*>(&address), length);
    log_socket->info("Accepted a connection from {}", address_string);
    return std::make_optional<Socket>(accept_res, address_string, m_tls_context, m_connect_timeout_ms, *m_clock);
}

} // namespace erhe::net
