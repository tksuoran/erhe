#include "mcp/mcp_http_server.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <functional>
#include <list>
#include <optional>
#include <system_error>
#include <thread>
#include <utility>

namespace editor {

namespace {

constexpr std::size_t c_max_connection_count = 128; // a further one is closed at once

constexpr std::chrono::milliseconds c_response_write_time{30'000};

// One thread per connection. httplib's own pool can leave a connection waiting behind slow ones in a burst.
class Connection_threads final : public httplib::TaskQueue
{
public:
    auto enqueue(std::function<void()> connection) -> bool override
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        join_ended();
        if (m_threads.size() >= c_max_connection_count) {
            return false;
        }
        const std::list<std::thread>::iterator entry = m_threads.emplace(m_threads.end());
        try {
            *entry = std::thread{[this, entry, connection = std::move(connection)]() {
                connection();
                const std::lock_guard<std::mutex> end_lock{m_mutex};
                m_ended.splice(m_ended.end(), m_threads, entry);
            }};
        } catch (const std::system_error&) { // the system has no thread left: httplib closes the connection
            m_threads.erase(entry);
            return false;
        }
        return true;
    }

    // The accept loop has ended: nothing is added any more.
    void shutdown() override
    {
        std::list<std::thread> threads;
        {
            const std::lock_guard<std::mutex> lock{m_mutex};
            join_ended();
            for (std::thread& thread : m_threads) {
                threads.push_back(std::move(thread));
            }
        }
        for (std::thread& thread : threads) {
            thread.join();
        }
    }

private:
    // Under m_mutex, which an ended thread takes no more.
    void join_ended()
    {
        for (std::thread& thread : m_ended) {
            thread.join();
        }
        m_ended.clear();
    }

    std::mutex             m_mutex;
    std::list<std::thread> m_threads;
    std::list<std::thread> m_ended;
};

[[nodiscard]] auto to_lower(const std::string_view text) -> std::string
{
    std::string lower{text};
    std::transform(lower.begin(), lower.end(), lower.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower;
}

[[nodiscard]] auto trim(std::string_view text) -> std::string_view
{
    while (!text.empty() && ((text.front() == ' ') || (text.front() == '\t'))) {
        text.remove_prefix(1);
    }
    while (!text.empty() && ((text.back() == ' ') || (text.back() == '\t'))) {
        text.remove_suffix(1);
    }
    return text;
}

class Authority
{
public:
    std::string        host; // lower case
    std::optional<int> port;
};

// host[:port] or [address][:port]; nothing when it has another form.
[[nodiscard]] auto parse_authority(const std::string_view text) -> std::optional<Authority>
{
    std::size_t host_end = 0;
    if (!text.empty() && (text.front() == '[')) {
        const std::size_t bracket = text.find(']');
        if (bracket == std::string_view::npos) {
            return std::nullopt;
        }
        host_end = bracket + 1;
    } else {
        host_end = std::min(text.find(':'), text.size());
    }
    Authority result{.host = to_lower(text.substr(0, host_end)), .port = std::nullopt};
    const std::string_view rest = text.substr(host_end);
    if (rest.empty()) {
        return result;
    }
    int                          port  = 0;
    const char* const            first = rest.data() + 1;
    const char* const            last  = rest.data() + rest.size();
    const std::from_chars_result end   = std::from_chars(first, last, port);
    if ((rest.front() != ':') || (end.ec != std::errc{}) || (end.ptr != last) || (port < 1) || (port > 65535)) {
        return std::nullopt;
    }
    result.port = port;
    return result;
}

[[nodiscard]] auto is_loopback_name(const std::string_view host) -> bool
{
    return (host == "127.0.0.1") || (host == "localhost") || (host == "[::1]");
}

// The stream of one connection: it limits the total time of the reads and of the writes of each request.
// set_max_timeout() is not forwarded: httplib would lift the limit after the headers.
class Deadline_stream final : public httplib::Stream
{
public:
    Deadline_stream(
        const socket_t                  sock,
        const time_t                    read_sec,
        const time_t                    read_usec,
        const time_t                    write_sec,
        const time_t                    write_usec,
        const std::chrono::milliseconds request_read_time
    )
        : m_stream           {sock, read_sec, read_usec, write_sec, write_usec}
        , m_request_read_time{request_read_time}
    {
    }

    void start_request()
    {
        m_stream.set_max_timeout(static_cast<time_t>(m_request_read_time.count()));
        m_write_time = std::chrono::steady_clock::duration{0};
    }
    void set_readable_hint() { m_stream.set_readable_hint(); }

    auto is_readable  () const -> bool override { return m_stream.is_readable(); }
    auto wait_readable() const -> bool override { return m_stream.wait_readable(); }
    auto wait_writable() const -> bool override { return m_stream.wait_writable(); }
    auto is_peer_alive() const -> bool override { return m_stream.is_peer_alive(); }
    auto read(char* const data, const std::size_t size) -> ssize_t override
    {
        const ssize_t result = m_stream.read(data, size);
        error_ = m_stream.get_error();
        return result;
    }
    auto write(const char* const data, const std::size_t size) -> ssize_t override
    {
        if (m_write_time >= c_response_write_time) {
            return -1;
        }
        const std::chrono::steady_clock::time_point start  = std::chrono::steady_clock::now();
        const ssize_t                               result = m_stream.write(data, size);
        m_write_time += std::chrono::steady_clock::now() - start;
        return result;
    }
    void get_remote_ip_and_port(std::string& ip, int& port) const override { m_stream.get_remote_ip_and_port(ip, port); }
    void get_local_ip_and_port (std::string& ip, int& port) const override { m_stream.get_local_ip_and_port(ip, port); }
    auto socket  () const -> socket_t override { return m_stream.socket(); }
    auto duration() const -> time_t   override { return m_stream.duration(); }
    void set_read_timeout(const time_t sec, const time_t usec) override { m_stream.set_read_timeout(sec, usec); }
    void set_read_interrupt(std::function<bool()> interrupted) override { m_stream.set_read_interrupt(std::move(interrupted)); }
    auto buffered_data(std::size_t& size) const -> const char* override { return m_stream.buffered_data(size); }
    void consume_buffered(const std::size_t size) override { m_stream.consume_buffered(size); }

private:
    httplib::detail::SocketStream       m_stream;
    std::chrono::milliseconds           m_request_read_time;
    std::chrono::steady_clock::duration m_write_time{0};
};

[[nodiscard]] auto shutdown_read(const socket_t sock) -> int
{
#if defined(_WIN32)
    return ::shutdown(sock, SD_RECEIVE);
#else
    return ::shutdown(sock, SHUT_RD);
#endif
}

} // anonymous namespace

auto is_loopback_host(const std::string_view host, const int port) -> bool
{
    const std::optional<Authority> authority = parse_authority(trim(host));
    return authority.has_value() && is_loopback_name(authority->host) && (authority->port.value_or(80) == port);
}

auto is_loopback_origin(const std::string_view origin) -> bool
{
    const std::string lower = to_lower(trim(origin));
    for (const std::string_view scheme : {std::string_view{"http://"}, std::string_view{"https://"}}) {
        if (lower.starts_with(scheme)) {
            const std::optional<Authority> authority = parse_authority(std::string_view{lower}.substr(scheme.size()));
            return authority.has_value() && is_loopback_name(authority->host);
        }
    }
    return false;
}

auto is_json_content_type(const std::string_view content_type) -> bool
{
    return to_lower(trim(content_type.substr(0, content_type.find(';')))) == "application/json";
}

auto check_request_headers(const httplib::Request& request, const int port) -> Http_refusal
{
    if ((request.get_header_value_count("Host") != 1) || !is_loopback_host(request.get_header_value("Host"), port)) {
        return Http_refusal{.status = 403, .message = "Host must be 127.0.0.1 or localhost with the port of the server"};
    }
    const std::size_t origin_count = request.get_header_value_count("Origin");
    if ((origin_count > 1) || ((origin_count == 1) && !is_loopback_origin(request.get_header_value("Origin")))) {
        return Http_refusal{.status = 403, .message = "Origin must be a loopback origin"};
    }
    if ((request.method == "POST") && !is_json_content_type(request.get_header_value("Content-Type"))) {
        return Http_refusal{.status = 415, .message = "Content-Type must be application/json"};
    }
    return {};
}

Mcp_http_server::Mcp_http_server(const std::chrono::milliseconds request_read_time)
    : m_request_read_time{request_read_time}
{
    new_task_queue = [] { return new Connection_threads{}; };
}

void Mcp_http_server::close_connections(const std::chrono::milliseconds grace)
{
    std::unique_lock<std::mutex> lock{m_mutex};
    m_closing = true;
    // No further request is read, so an idle connection ends at once.
    for (const socket_t sock : m_connections) {
        static_cast<void>(shutdown_read(sock));
    }
    static_cast<void>(m_connection_ended.wait_for(lock, grace, [this] { return m_connections.empty(); }));
    for (const socket_t sock : m_connections) {
        static_cast<void>(httplib::detail::shutdown_socket(sock));
    }
}

auto Mcp_http_server::process_and_close_socket(const socket_t sock) -> bool
{
    bool accepted = false;
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        accepted = !m_closing;
        if (accepted) {
            m_connections.push_back(sock);
        }
    }

    bool result = false;
    if (accepted) {
        std::string remote_address;
        std::string local_address;
        int         remote_port = 0;
        int         local_port  = 0;
        httplib::detail::get_remote_ip_and_port(sock, remote_address, remote_port);
        httplib::detail::get_local_ip_and_port (sock, local_address,  local_port);
        // One stream for the connection: its buffer can hold the start of the next request.
        Deadline_stream connection{sock, read_timeout_sec_, read_timeout_usec_, write_timeout_sec_, write_timeout_usec_, m_request_read_time};
        std::size_t     served = 0;
        result = httplib::detail::process_server_socket_core(
            connection, served, keep_alive_max_count_,
            [&]() -> bool { return httplib::detail::keep_alive(svr_sock_, sock, keep_alive_timeout_sec_); },
            [&](Deadline_stream& stream, const bool close_connection, bool& connection_closed) -> bool {
                stream.start_request();
                return process_request(
                    stream, remote_address, remote_port, local_address, local_port, close_connection, connection_closed, nullptr
                );
            }
        );
        // Out of the list before the close: its number may be given to another file at once.
        const std::lock_guard<std::mutex> lock{m_mutex};
        std::erase(m_connections, sock);
        m_connection_ended.notify_all();
    }

    // A refused request leaves its body unread, and a close with unread data resets the connection: the reply would be lost.
    httplib::detail::drain_and_close_socket(sock);
    return result;
}

} // namespace editor
