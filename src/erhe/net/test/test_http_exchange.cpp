#include "erhe_net/http_exchange.hpp"
#include "erhe_net/net_os.hpp"
#include "erhe_net/request_limit.hpp"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace erhe::net;

namespace {

using State = Http_answer_reader::State;

constexpr std::size_t c_max_body_size = 1000;

[[nodiscard]] auto repeat(const std::string_view text, const std::size_t count) -> std::string
{
    std::string result;
    for (std::size_t i = 0; i < count; ++i) {
        result += text;
    }
    return result;
}

// The answer in pieces of one size, then the end of the connection unless it was complete before
[[nodiscard]] auto read(const std::string_view text, const std::size_t piece_size, Http_answer& out_answer) -> State
{
    Http_answer_reader reader{c_max_body_size};
    State              state = State::needs_more;
    for (std::size_t begin = 0; (begin < text.size()) && (state == State::needs_more); begin += piece_size) {
        state = reader.append(text.substr(begin, piece_size));
    }
    if (state == State::needs_more) {
        state = reader.end_input();
    }
    out_answer = reader.get_answer();
    return state;
}

// Sends a text, then another one again and again until the client closes or the server ends
class Repeating_server
{
public:
    Repeating_server(const std::string& begin, const std::string& repeated, const std::chrono::milliseconds pause)
        : m_listener{::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)}
    {
        sockaddr_in address{};
        address.sin_family      = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t length = sizeof(address);
        EXPECT_EQ(::bind(m_listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)), 0);
        EXPECT_EQ(::getsockname(m_listener, reinterpret_cast<sockaddr*>(&address), &length), 0);
        EXPECT_EQ(::listen(m_listener, 1), 0);
        EXPECT_TRUE(prepare_socket(m_listener));
        m_port   = ntohs(address.sin_port);
        m_thread = std::thread{[this, begin, repeated, pause]() -> void { run(begin, repeated, pause); }};
    }

    ~Repeating_server()
    {
        {
            const std::lock_guard<std::mutex> lock{m_mutex};
            m_is_ending = true;
        }
        m_changed.notify_all();
        m_thread.join();
        closesocket(m_listener);
    }

    Repeating_server(const Repeating_server&) = delete;
    auto operator=(const Repeating_server&) -> Repeating_server& = delete;

    [[nodiscard]] auto get_port() const -> int { return m_port; }

private:
    // True at the end of the server
    [[nodiscard]] auto wait(const std::chrono::milliseconds time) -> bool
    {
        std::unique_lock<std::mutex> lock{m_mutex};
        return m_changed.wait_for(lock, time, [this]() -> bool { return m_is_ending; });
    }

    [[nodiscard]] auto wait_ready(const SOCKET socket, const short events) -> bool
    {
        while (!wait(std::chrono::milliseconds{0})) {
            pollfd entry{};
            entry.fd     = socket;
            entry.events = events;
            if (poll_descriptors(&entry, 1, 20) > 0) {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] auto send(const SOCKET connection, const std::string_view text) -> bool
    {
        std::size_t done = 0;
        while (done < text.size()) {
            if (!wait_ready(connection, POLLOUT)) {
                return false;
            }
            const Socket_io_result sent = ::send(connection, text.data() + done, static_cast<int>(text.size() - done), ERHE_NET_SEND_FLAGS);
            if (sent > 0) {
                done += static_cast<std::size_t>(sent);
            } else if (!is_error_busy(get_net_last_error())) {
                return false;
            }
        }
        return true;
    }

    void run(const std::string& begin, const std::string& repeated, const std::chrono::milliseconds pause)
    {
        if (!wait_ready(m_listener, POLLIN)) {
            return;
        }
        const SOCKET connection = ::accept(m_listener, nullptr, nullptr);
        if (!is_socket_good(connection)) {
            return;
        }
        if (prepare_socket(connection) && send(connection, begin)) {
            while (send(connection, repeated) && !wait(pause)) {
            }
        }
        closesocket(connection);
    }

    SOCKET                  m_listener;
    int                     m_port{0};
    std::mutex              m_mutex;
    std::condition_variable m_changed;
    bool                    m_is_ending{false};
    std::thread             m_thread;
};

[[nodiscard]] auto get_loopback() -> in_addr
{
    in_addr address{};
    address.s_addr = htonl(INADDR_LOOPBACK);
    return address;
}

}

TEST(Http_answer_reader_test, reads_each_kind_of_body)
{
    class Case
    {
    public:
        std::string text;
        int         status{0};
        std::string body;
    };
    const std::vector<Case> cases{
        {"HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello", 200, "hello"},
        {"HTTP/1.1 200 OK\r\ncontent-length:5\r\n\r\nhello and more", 200, "hello"},
        {"HTTP/1.1 200\r\nContent-Length: 0\r\n\r\n", 200, ""},
        {"HTTP/1.0 200 OK\r\nServer: x\r\n\r\nto the end", 200, "to the end"},
        {"HTTP/1.1 500 Internal Server Error\n\nlines without a carriage return", 500, "lines without a carriage return"},
        {"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\nA;x=y\r\n and again\r\n0\r\nTrailer: x\r\n\r\n", 200, "hello and again"},
        {"HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok", 200, "ok"},
        {"HTTP/1.1 200 OK\r\nContent-Length: 1000\r\n\r\n" + std::string(c_max_body_size, 'x'), 200, std::string(c_max_body_size, 'x')}
    };
    for (const Case& test_case : cases) {
        for (const std::size_t piece_size : {std::size_t{1}, std::size_t{7}, test_case.text.size()}) {
            SCOPED_TRACE(test_case.text.substr(0, 80) + " in pieces of " + std::to_string(piece_size));
            Http_answer answer;
            ASSERT_EQ(read(test_case.text, piece_size, answer), State::complete);
            EXPECT_EQ(answer.status, test_case.status);
            EXPECT_EQ(answer.body,   test_case.body);
        }
    }
}

TEST(Http_answer_reader_test, refuses_what_is_no_whole_answer)
{
    const std::string              too_long(c_max_body_size + 1, 'x');
    const std::vector<std::string> cases{
        "",
        "hello\r\n\r\n",
        "HTTP/2 200 OK\r\n\r\n",
        "HTTP/1.1 2x0 OK\r\n\r\n",
        "HTTP/1.1 2000 OK\r\n\r\n",
        "HTTP/1.1 200 OK\r\n",
        "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhell",
        "HTTP/1.1 200 OK\r\nContent-Length: -5\r\n\r\nhello",
        "HTTP/1.1 200 OK\r\nContent-Length: 18446744073709551616\r\n\r\nhello",
        "HTTP/1.1 200 OK\r\nContent-Length: 1001\r\n\r\n",
        "HTTP/1.1 200 OK\r\n\r\n" + too_long,
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip\r\n\r\nhello",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello!\r\n0\r\n\r\n",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nx\r\nhello\r\n0\r\n\r\n",
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nffffffffffffffff\r\nhello\r\n" + too_long,
        "HTTP/1.1 200 OK\r\nX: " + std::string(Http_answer_reader::max_head_size, 'x') + "\r\n\r\n",
        repeat("HTTP/1.1 100 Continue\r\n\r\n", 1000)
    };
    for (const std::string& text : cases) {
        for (const std::size_t piece_size : {std::size_t{1}, std::size_t{4096}}) {
            Http_answer answer;
            EXPECT_EQ(read(text, piece_size, answer), State::failed) << text.substr(0, 80) << " in pieces of " << piece_size;
        }
    }
}

// Catches: a time that starts again with each piece that arrives
TEST(Http_exchange_test, the_time_is_that_of_the_whole_request)
{
    const std::vector<std::string> begins{"", "HTTP/1.1 200 OK\r\nX: ", "HTTP/1.1 200 OK\r\n\r\n"};
    for (const std::string& begin : begins) {
        SCOPED_TRACE(begin);
        const Repeating_server server{begin, begin.empty() ? "H" : "x", std::chrono::milliseconds{20}};
        Request_limit          limit;
        limit.start();
        Http_answer                                 answer;
        const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        EXPECT_NE(exchange_http(limit, get_loopback(), server.get_port(), "GET / HTTP/1.1\r\n\r\n", std::chrono::milliseconds{300}, 1'000'000, answer), Http_result::ok);
        EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds{3});
    }
}

TEST(Http_exchange_test, interim_answers_without_end_are_a_bad_answer)
{
    const Repeating_server server{"", repeat("HTTP/1.1 100 Continue\r\n\r\n", 100), std::chrono::milliseconds{0}};
    Request_limit          limit;
    limit.start();
    Http_answer answer;
    EXPECT_EQ(
        exchange_http(limit, get_loopback(), server.get_port(), "GET / HTTP/1.1\r\n\r\n", std::chrono::seconds{20}, 1'000'000, answer),
        Http_result::bad_answer
    );
}

TEST(Http_exchange_test, stop_ends_a_request_that_gets_data)
{
    const Repeating_server server{"HTTP/1.1 200 OK\r\n\r\n", "x", std::chrono::milliseconds{5}};
    Request_limit          limit;
    limit.start();
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    std::thread stopper{[&limit]() -> void {
        std::this_thread::sleep_for(std::chrono::milliseconds{100}); // in the middle of the answer
        limit.stop();
    }};
    Http_answer answer;
    EXPECT_EQ(
        exchange_http(limit, get_loopback(), server.get_port(), "GET / HTTP/1.1\r\n\r\n", std::chrono::seconds{20}, 1'000'000, answer),
        Http_result::no_answer
    );
    stopper.join();
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds{5});
}
