#include "assets/asset_download.hpp"

#include "erhe_time/manual_clock.hpp"

#include <gtest/gtest.h>
#include <httplib.h>

#include <chrono>
#include <csignal>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>

namespace {

using editor::Asset_download;
using editor::Download_request;
using editor::Download_result;
using editor::Download_timeouts;
using editor::Download_url;

[[nodiscard]] auto make_url(const std::string& text) -> Download_url
{
    Download_url url{};
    EXPECT_EQ(editor::parse_download_url(text, url), "");
    return url;
}

[[nodiscard]] auto read_file(const std::filesystem::path& path) -> std::string
{
    std::ifstream file{path, std::ios::binary};
    return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

// Takes connections and never answers.
class Silent_server : public httplib::Server
{
public:
    void wait_for_connection() const
    {
        EXPECT_GT(httplib::detail::select_read(svr_sock_, 300, 0), 0);
    }
};

// A server on a loopback port. A held response sends its first bytes and no more until the test ends. The time of the
// downloads stands unless the test moves it; httplib's own limits are far from what any test takes.
class Asset_download_test : public testing::Test
{
protected:
    void SetUp() override
    {
        m_directory = std::filesystem::temp_directory_path() / ("erhe_asset_download_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(m_directory);
        m_server.Get("/file", [](const httplib::Request&, httplib::Response& response) {
            response.set_content("abc", "application/octet-stream");
        });
        m_server.Get("/unsized", [](const httplib::Request&, httplib::Response& response) {
            response.set_chunked_content_provider("application/octet-stream", [](std::size_t, httplib::DataSink& sink) -> bool {
                const std::string text(1000, 'x');
                sink.write(text.data(), text.size());
                sink.done();
                return true;
            });
        });
        m_server.Get("/held", [this](const httplib::Request&, httplib::Response& response) {
            response.set_chunked_content_provider("application/octet-stream", [this](const std::size_t offset, httplib::DataSink& sink) -> bool {
                if (offset == 0) {
                    return sink.write("abc", 3);
                }
                std::unique_lock<std::mutex> lock{m_mutex};
                if (m_on_held) {
                    m_on_held();
                }
                m_condition.wait(lock, [this]() { return m_released; });
                return false;
            });
        });
        m_server.Get("/slowly_moved", [this](const httplib::Request&, httplib::Response& response) {
            m_clock.advance((3 * c_stall) / 5); // the server takes its time
            response.set_redirect("/slow");
        });
        m_server.Get("/slow", [this](const httplib::Request&, httplib::Response& response) {
            m_clock.advance((3 * c_stall) / 5);
            response.set_content("abc", "application/octet-stream");
        });
        m_server.Get("/moved", [](const httplib::Request&, httplib::Response& response) { response.set_redirect("file"); });
        m_server.Get("/loop",  [](const httplib::Request&, httplib::Response& response) { response.set_redirect("/loop"); });
        m_server.Get("/page",  [](const httplib::Request&, httplib::Response& response) { response.set_content("<p>text</p>", "text/html"); });
        m_server.set_read_timeout(std::chrono::minutes{5});
        m_port   = m_server.bind_to_any_port("127.0.0.1");
        m_thread = std::thread{[this]() { m_server.listen_after_bind(); }};
        m_server.wait_until_ready();
    }

    void TearDown() override
    {
        {
            std::lock_guard<std::mutex> lock{m_mutex};
            m_released = true;
        }
        m_condition.notify_all();
        m_server.stop();
        m_thread.join();
        std::error_code error_code;
        std::filesystem::remove_all(m_directory, error_code);
    }

    [[nodiscard]] auto make_request(const std::string& path, const std::uint64_t max_bytes) const -> Download_request
    {
        return Download_request{
            .url         = make_url("http://127.0.0.1:" + std::to_string(m_port) + path),
            .target_path = m_directory / "target",
            .max_bytes   = max_bytes
        };
    }

    static constexpr std::chrono::minutes c_stall{60};

    erhe::time::Manual_clock m_clock;
    const Download_timeouts  m_timeouts{.connect = std::chrono::minutes{5}, .stall = c_stall, .clock = &m_clock};
    std::function<void()>    m_on_held; // in the thread of the server, once a response is held
    httplib::Server         m_server;
    std::thread             m_thread;
    std::filesystem::path   m_directory;
    int                     m_port{0};
    std::mutex              m_mutex;
    std::condition_variable m_condition;
    bool                    m_released{false};
};

TEST_F(Asset_download_test, writes_the_file)
{
    Asset_download        download{m_timeouts};
    const Download_result result = download.get(make_request("/file", 3));
    EXPECT_EQ(result.error, "");
    EXPECT_EQ(result.byte_count, 3u);
    EXPECT_EQ(read_file(m_directory / "target"), "abc");
}

TEST_F(Asset_download_test, follows_a_redirect)
{
    Asset_download        download{m_timeouts};
    const Download_result result = download.get(make_request("/moved", 3));
    EXPECT_EQ(result.error, "");
    EXPECT_EQ(read_file(m_directory / "target"), "abc");
}

TEST_F(Asset_download_test, refuses_endless_redirects)
{
    Asset_download download{m_timeouts};
    EXPECT_NE(download.get(make_request("/loop", 3)).error.find("redirects"), std::string::npos);
}

TEST_F(Asset_download_test, returns_a_page)
{
    Asset_download        download{m_timeouts};
    const Download_result result = download.get(make_request("/page", 1000));
    EXPECT_EQ(result.error, "");
    EXPECT_EQ(result.page, "<p>text</p>");
    EXPECT_FALSE(std::filesystem::exists(m_directory / "target"));
}

TEST_F(Asset_download_test, refuses_more_than_the_limit)
{
    Asset_download download{m_timeouts};
    EXPECT_NE(download.get(make_request("/file",    2)).error.find("more than"),   std::string::npos); // stated size
    EXPECT_NE(download.get(make_request("/unsized", 999)).error.find("more than"), std::string::npos); // received size
    EXPECT_EQ(download.get(make_request("/unsized", 1000)).error, "");
}

TEST_F(Asset_download_test, checks_the_hash)
{
    Asset_download   download{m_timeouts};
    Download_request request = make_request("/file", 3);
    request.sha256 = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"; // of "abc"
    EXPECT_EQ(download.get(request).error, "");
    request.sha256[0] = 'c';
    EXPECT_NE(download.get(request).error.find("SHA-256"), std::string::npos);
}

TEST_F(Asset_download_test, a_server_that_stops_sending_fails_the_download)
{
    Asset_download download{m_timeouts};
    m_on_held = [this]() { m_clock.advance(c_stall); };
    EXPECT_NE(download.get(make_request("/held", 1000)).error.find("too little"), std::string::npos);
    EXPECT_EQ(download.get(make_request("/file", 3)).error, ""); // the next one has its own time
}

TEST_F(Asset_download_test, each_request_of_a_redirect_has_the_whole_time)
{
    Asset_download download{m_timeouts};
    EXPECT_EQ(download.get(make_request("/slowly_moved", 3)).error, "");
    EXPECT_EQ(read_file(m_directory / "target"), "abc");
}

TEST_F(Asset_download_test, a_download_that_is_complete_at_the_deadline_is_a_success)
{
    Asset_download   download{m_timeouts};
    Download_request request = make_request("/file", 3);
    request.on_progress = [this](std::uint64_t, std::uint64_t) { m_clock.advance(2 * c_stall); }; // over the deadline
    EXPECT_EQ(download.get(request).error, "");
    EXPECT_EQ(download.get(make_request("/file", 3)).error, "");
}

#if !defined(_WIN32)
TEST_F(Asset_download_test, the_signal_mask_of_the_thread_stays)
{
    sigset_t before;
    ASSERT_EQ(pthread_sigmask(SIG_BLOCK, nullptr, &before), 0);
    ASSERT_EQ(sigismember(&before, SIGPIPE), 0);
    Asset_download download{m_timeouts};
    EXPECT_EQ(download.get(make_request("/file", 3)).error, "");
    sigset_t after;
    ASSERT_EQ(pthread_sigmask(SIG_BLOCK, nullptr, &after), 0);
    EXPECT_EQ(sigismember(&after, SIGPIPE), 0);
}
#endif

TEST_F(Asset_download_test, cancel_ends_a_waiting_download)
{
    Asset_download download{m_timeouts}; // the time stands: only the cancel ends the wait
    m_on_held = [&download]() { download.cancel(); };
    EXPECT_EQ(download.get(make_request("/held", 1000)).error, "cancelled");
    EXPECT_EQ(download.get(make_request("/file", 3)).error, "cancelled");
    download.reset();
    EXPECT_EQ(download.get(make_request("/file", 3)).error, "");
}

TEST_F(Asset_download_test, a_silent_server_ends_a_tls_handshake)
{
    Silent_server  silent;
    const int      port = silent.bind_to_any_port("127.0.0.1");
    Asset_download download{m_timeouts};
    std::thread    timer{[this, &silent]() {
        silent.wait_for_connection(); // the handshake waits from here on
        m_clock.advance(c_stall);
    }};
    Download_request request = make_request("/file", 3);
    request.url = make_url("https://127.0.0.1:" + std::to_string(port) + "/file");
    EXPECT_NE(download.get(request).error.find("too little"), std::string::npos);
    timer.join();
}

TEST(Download_url, takes_http_and_https_only)
{
    Download_url url = make_url("HTTPS://example.com:8443/a/b?c=d#e");
    EXPECT_EQ(url.to_string(), "https://example.com:8443/a/b?c=d");
    EXPECT_EQ(url.host, "example.com");
    EXPECT_EQ(make_url("https://example.com").path, "/");
    for (const char* const text : {"", "example.com/a", "ftp://example.com/a", "https:///a", "https://name@example.com/a", "https://example.com:0/a", "https://example.com/a b"}) {
        EXPECT_NE(editor::parse_download_url(text, url), "") << text;
    }
}

TEST(Download_url, a_redirect_stays_on_https)
{
    const Download_url from = make_url("https://example.com/a/b?c=d");
    Download_url       to{};
    EXPECT_EQ(editor::resolve_redirect(from, "https://example.org/x", to), "");
    EXPECT_EQ(to.to_string(), "https://example.org/x");
    EXPECT_EQ(editor::resolve_redirect(from, "//example.org/x", to), "");
    EXPECT_EQ(to.to_string(), "https://example.org/x");
    EXPECT_EQ(editor::resolve_redirect(from, "/x", to), "");
    EXPECT_EQ(to.to_string(), "https://example.com/x");
    EXPECT_EQ(editor::resolve_redirect(from, "x?y=z:w", to), "");
    EXPECT_EQ(to.to_string(), "https://example.com/a/x?y=z:w");
    EXPECT_NE(editor::resolve_redirect(from, "http://example.com/a/b", to), "");
    EXPECT_NE(editor::resolve_redirect(from, "file:///a", to), "");
    EXPECT_EQ(editor::resolve_redirect(make_url("http://example.com/a"), "https://example.com/a", to), "");
}

TEST(Download_url, google_drive_form)
{
    const auto make_page = [](const std::string& action) {
        return "<form id=\"f\" action=\"" + action + "\" method=\"get\"><input type=\"submit\" value=\"go\"/>"
            "<input type=\"hidden\" name=\"id\" value=\"i 1\"><input type=\"hidden\" name=\"confirm\" value=\"t\"></form>";
    };
    Download_url url{};
    EXPECT_EQ(editor::parse_google_drive_page(make_page("https://drive.usercontent.google.com/download"), url), "");
    EXPECT_EQ(url.to_string(), "https://drive.usercontent.google.com/download?id=i%201&confirm=t");
    EXPECT_NE(editor::parse_google_drive_page(make_page("http://drive.usercontent.google.com/download"), url), "");
    EXPECT_NE(editor::parse_google_drive_page(make_page("https://example.com/download"), url), "");
    EXPECT_NE(editor::parse_google_drive_page("<p>no form</p>", url), "");
}

}
