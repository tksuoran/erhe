#pragma once

// HTTP side of the MCP server: connection deadlines and the header checks (doc/agents/mcp_server_usage.md "Requests").

#include <httplib.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

[[nodiscard]] auto is_loopback_host    (std::string_view host, int port) -> bool;
[[nodiscard]] auto is_loopback_origin  (std::string_view origin) -> bool;
[[nodiscard]] auto is_json_content_type(std::string_view content_type) -> bool;

// Why the headers of a request are refused; empty when they are accepted.
class Http_refusal
{
public:
    int         status{0};
    std::string message;
};
[[nodiscard]] auto check_request_headers(const httplib::Request& request, int port) -> Http_refusal;

class Mcp_http_server : public httplib::Server
{
public:
    // request_read_time: for a whole request, not for one read
    explicit Mcp_http_server(std::chrono::milliseconds request_read_time = std::chrono::seconds{10});

    // After stop(): replies under way get the grace period, then every connection ends.
    void close_connections(std::chrono::milliseconds grace);

private:
    auto process_and_close_socket(socket_t sock) -> bool override;

    std::chrono::milliseconds m_request_read_time;
    std::mutex              m_mutex;
    std::condition_variable m_connection_ended;
    std::vector<socket_t>   m_connections;
    bool                    m_closing{false};
};

} // namespace editor
