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

class Mcp_request_test_connection : public testing::Test
{
protected:
    void SetUp() override
    {
        m_server.Get ("/health", [](const httplib::Request&, httplib::Response& response) { response.set_content("ok", "text/plain"); });
        m_server.Post("/mcp",    [](const httplib::Request&, httplib::Response& response) { response.set_content("ok", "text/plain"); });
        m_port   = m_server.bind_to_any_port("127.0.0.1");
        m_thread = std::thread{[this]() { m_server.listen_after_bind(); }};
        m_server.wait_until_ready();
    }
    void TearDown() override
    {
        stop();
        for (std::thread& client : m_clients) {
            client.join();
        }
    }
    void stop()
    {
        if (m_thread.joinable()) {
            m_server.stop();
            m_server.close_connections(std::chrono::milliseconds{100});
            m_thread.join();
        }
    }

    // Clients that send a byte of a long body now and then, until the server ends the connection.
    void start_slow_clients(const int count)
    {
        for (int i = 0; i < count; ++i) {
            m_clients.emplace_back([this]() {
                httplib::Client client{"127.0.0.1", m_port};
                static_cast<void>(client.Post(
                    "/mcp", std::size_t{1'000'000},
                    [this](std::size_t, std::size_t, httplib::DataSink& sink) -> bool {
                        std::unique_lock<std::mutex> lock{m_mutex};
                        ++m_sent;
                        m_condition.notify_all();
                        static_cast<void>(m_condition.wait_for(lock, std::chrono::milliseconds{200}, []() { return false; }));
                        return sink.write("x", 1);
                    },
                    "application/json"
                ));
                std::lock_guard<std::mutex> lock{m_mutex};
                ++m_ended;
                m_condition.notify_all();
            });
        }
        std::unique_lock<std::mutex> lock{m_mutex};
        ASSERT_TRUE(m_condition.wait_for(lock, std::chrono::seconds{10}, [this, count]() { return m_sent >= count; }));
    }

    editor::Mcp_http_server  m_server;
    std::thread              m_thread;
    int                      m_port{0};
    std::vector<std::thread> m_clients;
    std::mutex               m_mutex;
    std::condition_variable  m_condition;
    int                      m_sent {0};
    int                      m_ended{0};
};

TEST_F(Mcp_request_test_connection, a_slow_request_ends_and_others_are_served)
{
    constexpr int slow_client_count = 32;
    start_slow_clients(slow_client_count);

    httplib::Client client{"127.0.0.1", m_port};
    client.set_read_timeout(5, 0);
    const httplib::Result health = client.Get("/health");
    ASSERT_TRUE(health) << "a request waits for the slow ones";
    EXPECT_EQ(health->status, 200);

    std::unique_lock<std::mutex> lock{m_mutex};
    EXPECT_TRUE(m_condition.wait_for(lock, std::chrono::seconds{20}, [this]() { return m_ended == slow_client_count; })) << m_ended << " ended";
}

TEST_F(Mcp_request_test_connection, stop_does_not_wait_for_a_client)
{
    start_slow_clients(4);
    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    stop();
    EXPECT_LT(std::chrono::steady_clock::now() - begin, std::chrono::seconds{3});
}

}
