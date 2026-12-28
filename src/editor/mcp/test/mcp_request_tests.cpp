// The HTTP side of the MCP server and its token file, without an editor.

#include "mcp/mcp_auth_token.hpp"
#include "mcp/mcp_http_server.hpp"

#include <gtest/gtest.h>
#include <httplib.h>

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace {

using editor::Auth_token;
using editor::Auth_token_state;

TEST(Mcp_request_test, host_is_loopback_with_the_port_of_the_server)
{
    for (const char* const host : {"127.0.0.1:3743", "localhost:3743", "LOCALHOST:3743", "[::1]:3743"}) {
        EXPECT_TRUE(editor::is_loopback_host(host, 3743)) << host;
    }
    for (const char* const host : {"", "127.0.0.1", "127.0.0.1:3744", "example.com:3743", "localhost.example.com:3743", "127.0.0.1:3743x", "127.0.0.1:"}) {
        EXPECT_FALSE(editor::is_loopback_host(host, 3743)) << host;
    }
}

TEST(Mcp_request_test, origin_is_loopback)
{
    for (const char* const origin : {"http://127.0.0.1", "http://localhost:6274", "https://localhost", "http://[::1]:80"}) {
        EXPECT_TRUE(editor::is_loopback_origin(origin)) << origin;
    }
    for (const char* const origin : {"", "null", "https://example.com", "http://localhost.example.com", "file://localhost"}) {
        EXPECT_FALSE(editor::is_loopback_origin(origin)) << origin;
    }
}

TEST(Mcp_request_test, content_type_is_json)
{
    EXPECT_TRUE (editor::is_json_content_type("application/json"));
    EXPECT_TRUE (editor::is_json_content_type("Application/JSON; charset=utf-8"));
    EXPECT_FALSE(editor::is_json_content_type(""));
    EXPECT_FALSE(editor::is_json_content_type("text/plain"));
    EXPECT_FALSE(editor::is_json_content_type("application/json5"));
}

class Mcp_request_test_token_file : public testing::Test
{
protected:
    void SetUp() override
    {
        m_path = std::filesystem::temp_directory_path() / ("erhe_mcp_token_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        set_variable(m_path.string());
    }
    void TearDown() override
    {
        set_variable({});
        std::error_code error_code;
        std::filesystem::remove_all(m_path, error_code);
    }
    static void set_variable(const std::string& value)
    {
#if defined(_WIN32)
        _putenv_s("ERHE_MCP_TOKEN_FILE", value.c_str());
#else
        setenv("ERHE_MCP_TOKEN_FILE", value.c_str(), 1);
#endif
    }
    void write(const std::string& text, const std::filesystem::perms perms) const
    {
        std::ofstream{m_path} << text;
        std::filesystem::permissions(m_path, perms);
    }

    static constexpr std::filesystem::perms c_owner_only = std::filesystem::perms::owner_read | std::filesystem::perms::owner_write;

    std::filesystem::path m_path;
};

TEST_F(Mcp_request_test_token_file, is_loaded_and_trimmed)
{
    write("secret\n", c_owner_only);
    const Auth_token token = editor::load_auth_token();
    EXPECT_EQ(token.state, Auth_token_state::loaded) << token.message;
    EXPECT_EQ(token.token, "secret");
}

TEST_F(Mcp_request_test_token_file, a_named_file_that_cannot_be_used_is_an_error)
{
    EXPECT_EQ(editor::load_auth_token().state, Auth_token_state::unusable) << "missing";
    write("\n", c_owner_only);
    EXPECT_EQ(editor::load_auth_token().state, Auth_token_state::unusable) << "empty";
#if !defined(_WIN32)
    write("secret\n", c_owner_only | std::filesystem::perms::group_read);
    EXPECT_EQ(editor::load_auth_token().state, Auth_token_state::unusable) << "readable by others";
#endif
    std::filesystem::remove(m_path);
    std::filesystem::create_directory(m_path);
    EXPECT_EQ(editor::load_auth_token().state, Auth_token_state::unusable) << "a directory";
}

constexpr std::chrono::minutes c_hang_limit{5};
constexpr std::size_t          c_body_size{1'000'000'000'000}; // no client sends it all

enum class Body : unsigned int {
    held = 0, // one byte, and no more until the server ends the connection
    endless
};

class Mcp_request_test_connection : public testing::Test
{
protected:
    explicit Mcp_request_test_connection(const std::chrono::milliseconds request_read_time = std::chrono::hours{1})
        : m_server{request_read_time}
    {
    }

    void SetUp() override
    {
        m_server.Get ("/health", [](const httplib::Request&, httplib::Response& response) { response.set_content("ok", "text/plain"); });
        m_server.Post("/mcp",    [](const httplib::Request&, httplib::Response& response) { response.set_content("ok", "text/plain"); });
        m_server.set_read_timeout(std::chrono::hours{1}); // for one read; the time of the whole request is the shorter one
        m_server.set_payload_max_length(c_body_size);
        m_port   = m_server.bind_to_any_port("127.0.0.1");
        m_thread = std::thread{[this]() { m_server.listen_after_bind(); }};
        m_server.wait_until_ready();
    }
    void TearDown() override
    {
        {
            const std::lock_guard<std::mutex> lock{m_mutex};
            m_released = true;
        }
        m_condition.notify_all();
        stop();
        for (std::thread& client : m_clients) {
            client.join();
        }
    }
    void stop()
    {
        if (m_thread.joinable()) {
            m_server.stop();
            m_server.close_connections(std::chrono::milliseconds{1});
            m_thread.join();
        }
    }

    // Clients that never come to the end of their request.
    void start_slow_clients(const int count, const Body body)
    {
        for (int i = 0; i < count; ++i) {
            m_clients.emplace_back([this, body]() {
                httplib::Client client{"127.0.0.1", m_port};
                static_cast<void>(client.Post(
                    "/mcp", c_body_size,
                    [this, body](std::size_t, std::size_t, httplib::DataSink& sink) -> bool {
                        if (!sink.write("x", 1)) {
                            return false;
                        }
                        std::unique_lock<std::mutex> lock{m_mutex};
                        ++m_sent;
                        m_condition.notify_all();
                        m_condition.wait(lock, [this, body]() { return m_released || (body == Body::endless); });
                        return !m_released;
                    },
                    "application/json"
                ));
                std::lock_guard<std::mutex> lock{m_mutex};
                ++m_ended;
                m_condition.notify_all();
            });
        }
    }

    void wait_until_sent(const int count)
    {
        std::unique_lock<std::mutex> lock{m_mutex};
        ASSERT_TRUE(m_condition.wait_for(lock, c_hang_limit, [this, count]() { return m_sent >= count; }));
    }

    editor::Mcp_http_server  m_server;
    std::thread              m_thread;
    int                      m_port{0};
    std::vector<std::thread> m_clients;
    std::mutex               m_mutex;
    std::condition_variable  m_condition;
    int                      m_sent    {0};
    int                      m_ended   {0};
    bool                     m_released{false};
};

// The time for a request passes on any computer; nothing here has to be ready before it.
class Mcp_request_test_short_time : public Mcp_request_test_connection
{
protected:
    Mcp_request_test_short_time() : Mcp_request_test_connection{std::chrono::milliseconds{50}} {}
};

TEST_F(Mcp_request_test_connection, others_are_served_beside_slow_requests)
{
    constexpr int slow_client_count = 32;
    start_slow_clients(slow_client_count, Body::held);
    ASSERT_NO_FATAL_FAILURE(wait_until_sent(slow_client_count));

    httplib::Client client{"127.0.0.1", m_port};
    client.set_read_timeout(c_hang_limit);
    const httplib::Result health = client.Get("/health");
    ASSERT_TRUE(health) << "a request waits for the slow ones";
    EXPECT_EQ(health->status, 200);
    const std::lock_guard<std::mutex> lock{m_mutex};
    EXPECT_EQ(m_ended, 0) << "the slow ones are still there";
}

TEST_F(Mcp_request_test_short_time, a_slow_request_ends)
{
    constexpr int slow_client_count = 32;
    start_slow_clients(slow_client_count, Body::endless);
    std::unique_lock<std::mutex> lock{m_mutex};
    EXPECT_TRUE(m_condition.wait_for(lock, c_hang_limit, [this]() { return m_ended == slow_client_count; })) << m_ended << " ended";
}

TEST_F(Mcp_request_test_connection, stop_does_not_wait_for_a_client)
{
    start_slow_clients(4, Body::endless);
    ASSERT_NO_FATAL_FAILURE(wait_until_sent(4));
    stop(); // returns, though a request can take an hour here
}

}
