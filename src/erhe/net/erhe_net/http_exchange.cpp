#include "erhe_net/http_exchange.hpp"
#include "erhe_net/request_limit.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <system_error>

namespace erhe::net {

namespace {

constexpr std::chrono::milliseconds connect_time{1000};

[[nodiscard]] auto to_lower(const char c) -> char
{
    return ((c >= 'A') && (c <= 'Z')) ? static_cast<char>(c - 'A' + 'a') : c;
}

[[nodiscard]] auto is_same_word(const std::string_view a, const std::string_view b) -> bool
{
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const char lhs, const char rhs) -> bool { return to_lower(lhs) == to_lower(rhs); });
}

[[nodiscard]] auto trim(const std::string_view text) -> std::string_view
{
    const std::size_t first = text.find_first_not_of(" \t");
    return (first == std::string_view::npos) ? std::string_view{} : text.substr(first, text.find_last_not_of(" \t") + 1 - first);
}

[[nodiscard]] auto parse_size(const std::string_view text, const int base, std::size_t& out_size) -> bool
{
    const std::from_chars_result result = std::from_chars(text.data(), text.data() + text.size(), out_size, base);
    return !text.empty() && (result.ec == std::errc{}) && (result.ptr == (text.data() + text.size()));
}

enum class Wait_result : unsigned int {
    ready = 0,
    over // the time, or by the Request_limit
};

// A TCP connection with one deadline for all that is done with it
class Http_connection
{
public:
    Http_connection(const Request_limit& limit, const std::chrono::steady_clock::time_point deadline)
        : m_limit   {limit}
        , m_deadline{deadline}
        , m_socket  {::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)}
    {
    }

    ~Http_connection() noexcept
    {
        if (is_socket_good(m_socket)) {
            closesocket(m_socket);
        }
    }

    Http_connection(const Http_connection&) = delete;
    auto operator=(const Http_connection&) -> Http_connection& = delete;

    [[nodiscard]] auto connect(const in_addr address, const int port) -> bool
    {
        if (!is_socket_good(m_socket) || !prepare_socket(m_socket)) {
            return false;
        }
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_addr   = address;
        to.sin_port   = htons(static_cast<uint16_t>(port));
        if (::connect(m_socket, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) != SOCKET_ERROR) {
            return true;
        }
        if (!is_error_busy(get_net_last_error())) {
            return false;
        }
        const std::chrono::steady_clock::time_point deadline = std::min(m_deadline, std::chrono::steady_clock::now() + connect_time);
        return (wait(POLLOUT, deadline) == Wait_result::ready) && (get_socket_option(m_socket, Socket_option::Error) == 0);
    }

    [[nodiscard]] auto send(std::string_view bytes) -> bool
    {
        while (!bytes.empty()) {
            if (wait(POLLOUT, m_deadline) != Wait_result::ready) {
                return false;
            }
            const Socket_io_result sent = ::send(m_socket, bytes.data(), static_cast<int>(bytes.size()), ERHE_NET_SEND_FLAGS);
            if (sent >= 0) {
                bytes.remove_prefix(static_cast<std::size_t>(sent));
            } else if (!is_error_busy(get_net_last_error())) {
                return false;
            }
        }
        return true;
    }

    [[nodiscard]] auto receive(Http_answer_reader& reader) -> Http_result
    {
        std::array<char, 4096> buffer{};
        for (;;) {
            if (wait(POLLIN, m_deadline) != Wait_result::ready) {
                return Http_result::no_answer;
            }
            const Socket_io_result received = ::recv(m_socket, buffer.data(), static_cast<int>(buffer.size()), 0);
            if ((received < 0) && is_error_busy(get_net_last_error())) {
                continue;
            }
            const Http_answer_reader::State state = (received > 0)
                ? reader.append(std::string_view{buffer.data(), static_cast<std::size_t>(received)})
                : reader.end_input();
            if (state != Http_answer_reader::State::needs_more) {
                return (state == Http_answer_reader::State::complete) ? Http_result::ok : Http_result::bad_answer;
            }
        }
    }

private:
    // Looks at the deadline and the limit each time, also when the socket is always ready
    [[nodiscard]] auto wait(const short events, const std::chrono::steady_clock::time_point deadline) const -> Wait_result
    {
        for (;;) {
            const std::chrono::milliseconds rest  = std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
            const std::chrono::milliseconds slice = m_limit.get_time(Request_limit::poll_interval);
            if ((rest.count() <= 0) || (slice.count() <= 0)) {
                return Wait_result::over;
            }
            pollfd entry{};
            entry.fd     = m_socket;
            entry.events = events;
            if (poll_descriptors(&entry, 1, static_cast<int>(std::min(rest, slice).count())) > 0) {
                return Wait_result::ready; // an error too: the next call on the socket tells it
            }
        }
    }

    const Request_limit&                  m_limit;
    std::chrono::steady_clock::time_point m_deadline;
    SOCKET                                m_socket;
};

}

Http_answer_reader::Http_answer_reader(const std::size_t max_body_size)
    : m_max_body_size{max_body_size}
{
}

auto Http_answer_reader::get_answer() const -> const Http_answer&
{
    return m_answer;
}

auto Http_answer_reader::finish() -> State
{
    m_part  = Part::none;
    m_state = State::complete;
    return m_state;
}

auto Http_answer_reader::fail() -> State
{
    m_part  = Part::none;
    m_state = State::failed;
    return m_state;
}

auto Http_answer_reader::is_in_body() const -> bool
{
    return (m_part == Part::sized_body) || (m_part == Part::chunk) || (m_part == Part::open_body);
}

auto Http_answer_reader::append(std::string_view bytes) -> State
{
    while ((m_state == State::needs_more) && !bytes.empty()) {
        if (is_in_body()) {
            const std::size_t size = (m_part == Part::open_body) ? bytes.size() : std::min(bytes.size(), m_rest);
            if (size > (m_max_body_size - m_answer.body.size())) {
                return fail();
            }
            m_answer.body.append(bytes.substr(0, size));
            bytes.remove_prefix(size);
            if (m_part == Part::open_body) {
                continue;
            }
            m_rest -= size;
            if (m_rest == 0) {
                if (m_part == Part::sized_body) {
                    return finish();
                }
                m_part = Part::chunk_end;
            }
            continue;
        }
        const std::size_t line_feed = bytes.find('\n');
        const std::size_t size      = (line_feed == std::string_view::npos) ? bytes.size() : (line_feed + 1);
        m_head_size += size;
        if (m_head_size > max_head_size) {
            return fail();
        }
        m_line.append(bytes.substr(0, size));
        bytes.remove_prefix(size);
        if (line_feed == std::string_view::npos) {
            continue;
        }
        std::string line;
        line.swap(m_line);
        line.pop_back();
        if (!line.empty() && (line.back() == '\r')) {
            line.pop_back();
        }
        m_state = read_line(line);
    }
    return m_state;
}

auto Http_answer_reader::end_input() -> State
{
    if (m_state != State::needs_more) {
        return m_state;
    }
    return (m_part == Part::open_body) ? finish() : fail();
}

auto Http_answer_reader::read_line(const std::string_view line) -> State
{
    switch (m_part) {
        case Part::status_line: {
            // "HTTP/1.1 200 OK"
            constexpr std::size_t status_begin = 9;
            constexpr std::size_t status_size  = 3;
            std::size_t           status       = 0;
            const bool is_status =
                line.starts_with("HTTP/1.") &&
                (line.size() >= (status_begin + status_size)) &&
                (line[status_begin - 1] == ' ') &&
                ((line.size() == (status_begin + status_size)) || (line[status_begin + status_size] == ' ')) &&
                parse_size(line.substr(status_begin, status_size), 10, status) &&
                (status >= 100);
            if (!is_status) {
                return fail();
            }
            m_answer.status = static_cast<int>(status);
            m_part          = Part::header;
            return State::needs_more;
        }
        case Part::header: {
            return line.empty() ? end_head() : read_header(line);
        }
        case Part::chunk_size: {
            std::size_t size = 0;
            if (!parse_size(trim(line.substr(0, line.find(';'))), 16, size)) {
                return fail();
            }
            m_rest = size;
            m_part = (size == 0) ? Part::trailer : Part::chunk;
            return State::needs_more;
        }
        case Part::chunk_end: {
            if (!line.empty()) {
                return fail();
            }
            m_part = Part::chunk_size;
            return State::needs_more;
        }
        case Part::trailer: {
            return line.empty() ? finish() : State::needs_more;
        }
        default: {
            return fail();
        }
    }
}

auto Http_answer_reader::read_header(const std::string_view line) -> State
{
    const std::size_t colon = line.find(':');
    if (colon == std::string_view::npos) {
        return State::needs_more; // nothing that is needed here
    }
    const std::string_view name  = trim(line.substr(0, colon));
    const std::string_view value = trim(line.substr(colon + 1));
    if (is_same_word(name, "content-length")) {
        if (!parse_size(value, 10, m_rest)) {
            return fail();
        }
        m_has_length = true;
    } else if (is_same_word(name, "transfer-encoding")) {
        if (!is_same_word(value, "chunked")) {
            return fail();
        }
        m_is_chunked = true;
    }
    return State::needs_more;
}

auto Http_answer_reader::end_head() -> State
{
    if (m_answer.status < 200) { // an interim answer, the real one follows
        m_part       = Part::status_line;
        m_has_length = false;
        m_is_chunked = false;
        m_rest       = 0;
        return State::needs_more;
    }
    if (m_is_chunked) {
        m_part = Part::chunk_size;
        return State::needs_more;
    }
    if (!m_has_length) {
        m_part = Part::open_body;
        return State::needs_more;
    }
    if (m_rest > m_max_body_size) {
        return fail();
    }
    m_part = Part::sized_body;
    return (m_rest == 0) ? finish() : State::needs_more;
}

auto exchange_http(
    const Request_limit&            limit,
    const in_addr                   address,
    const int                       port,
    const std::string_view          request,
    const std::chrono::milliseconds time,
    const std::size_t               max_body_size,
    Http_answer&                    out_answer
) -> Http_result
{
    Http_connection connection{limit, std::chrono::steady_clock::now() + time};
    if (!connection.connect(address, port) || !connection.send(request)) {
        return Http_result::no_answer;
    }
    Http_answer_reader reader{max_body_size};
    const Http_result  result = connection.receive(reader);
    if (result == Http_result::ok) {
        out_answer = reader.get_answer();
    }
    return result;
}

} // namespace erhe::net
