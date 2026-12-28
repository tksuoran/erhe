#pragma once

#include "erhe_time/clock.hpp"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

namespace httplib { class Client; }

namespace editor {

// A URL taken apart: "https://host:port" and "/path?query".
class Download_url
{
public:
    std::string scheme;    // "http" or "https"
    std::string host;      // without the port
    std::string authority; // host and port
    std::string path;      // with the query, never empty

    [[nodiscard]] auto get_scheme_host() const -> std::string;
    [[nodiscard]] auto to_string      () const -> std::string;
};

// Each returns an empty string, or why the URL is refused.
[[nodiscard]] auto parse_download_url(const std::string& url, Download_url& out_url) -> std::string;

// A redirect never leaves https.
[[nodiscard]] auto resolve_redirect(const Download_url& from, const std::string& location, Download_url& out_url) -> std::string;

// The download URL that the form of Google Drive's virus scan page asks for: https, on a host of Google.
[[nodiscard]] auto parse_google_drive_page(const std::string& page, Download_url& out_url) -> std::string;

class Download_timeouts
{
public:
    std::chrono::milliseconds connect{std::chrono::seconds{10}};
    std::chrono::milliseconds stall  {std::chrono::seconds{60}}; // for c_min_download_progress more bytes, or the end
    const erhe::time::Clock*  clock  {&erhe::time::get_steady_clock()}; // of the stall time
};

inline constexpr std::uint64_t c_min_download_progress = 64 * 1024;

class Download_request
{
public:
    Download_url                                      url{};
    std::filesystem::path                             target_path{};
    std::uint64_t                                     max_bytes{0};
    std::string                                       sha256{}; // lower case hex; empty: not checked
    std::function<void(std::uint64_t, std::uint64_t)> on_progress{}; // done, total (0: not stated)
};

class Download_result
{
public:
    std::string   error{};
    std::string   page{};       // the server answered with an HTML page, and target_path is not written
    std::uint64_t byte_count{0};
};

// HTTP(S) downloads of one worker thread (doc/editor/asset_fetch.md "Limits").
class Asset_download
{
public:
    explicit Asset_download(const Download_timeouts& timeouts = {});
    ~Asset_download() noexcept;

    Asset_download(const Asset_download&) = delete;
    Asset_download& operator=(const Asset_download&) = delete;

    // Worker thread. Requests of one host share a connection.
    [[nodiscard]] auto get(const Download_request& request) -> Download_result;

    // Any thread: a running get() returns, later ones fail, until reset().
    void cancel();
    void reset();
    [[nodiscard]] auto is_cancelled() const -> bool;

private:
    class Socket_handle;

    [[nodiscard]] auto get_one(const Download_request& request, const Download_url& url, std::string& out_location) -> Download_result;
    void prepare_client(const Download_url& url);
    void watch();
    void note_progress();

    Download_timeouts                     m_timeouts;
    std::unique_ptr<httplib::Client>      m_client;
    std::string                           m_client_scheme_host;

    mutable std::mutex                    m_mutex;
    std::condition_variable               m_condition;
    std::unique_ptr<Socket_handle>        m_socket;
    std::chrono::steady_clock::time_point m_deadline{};
    bool                                  m_busy     {false};
    bool                                  m_stalled  {false};
    bool                                  m_cancelled{false};
};

}
