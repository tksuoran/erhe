#pragma once

#include "erhe_net/net_os.hpp"

#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>

namespace erhe::net {

class Request_limit;

class Http_answer
{
public:
    int         status{0};
    std::string body;
};

enum class Http_result : unsigned int {
    ok = 0,
    no_answer, // none in time, or stopped by the Request_limit
    bad_answer // cut, too long or not HTTP
};

// Takes the bytes of one answer in pieces of any size (HTTP/1.1, RFC 9112)
class Http_answer_reader
{
public:
    static constexpr std::size_t max_head_size = 16 * 1024; // of the status line and the headers, those of interim answers (1xx) included

    enum class State : unsigned int {
        needs_more = 0,
        complete,
        failed
    };

    explicit Http_answer_reader(std::size_t max_body_size);

    auto append   (std::string_view bytes) -> State;
    auto end_input() -> State; // the router has closed the connection

    [[nodiscard]] auto get_answer() const -> const Http_answer&;

private:
    // What the next bytes are
    enum class Part : unsigned int {
        status_line = 0,
        header,
        sized_body,
        chunk_size,
        chunk,
        chunk_end,
        trailer,
        open_body, // to the end of the connection
        none
    };

    [[nodiscard]] auto read_line  (std::string_view line) -> State;
    [[nodiscard]] auto read_header(std::string_view line) -> State;
    [[nodiscard]] auto end_head   () -> State;
    [[nodiscard]] auto is_in_body () const -> bool;
    [[nodiscard]] auto finish     () -> State;
    [[nodiscard]] auto fail       () -> State;

    std::size_t m_max_body_size;
    Http_answer m_answer;
    State       m_state     {State::needs_more};
    Part        m_part      {Part::status_line};
    std::string m_line;           // the begin of a line that is not complete
    std::size_t m_head_size {0};  // bytes that are no body
    std::size_t m_rest      {0};  // of the body or of the chunk
    bool        m_has_length{false};
    bool        m_is_chunked{false};
};

// Sends the request over a connection of its own and waits for the answer. The time is that of everything together,
// whatever the other end sends meanwhile, and the limit ends it earlier.
[[nodiscard]] auto exchange_http(
    const Request_limit&      limit,
    in_addr                   address,
    int                       port,
    std::string_view          request,
    std::chrono::milliseconds time,
    std::size_t               max_body_size,
    Http_answer&              out_answer
) -> Http_result;

} // namespace erhe::net
