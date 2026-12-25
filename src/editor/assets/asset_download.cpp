#include "assets/asset_download.hpp"

#include "erhe_defer/defer.hpp"
#include "erhe_file/file.hpp"
#include "erhe_gltf/gltf_uri.hpp"

#include <fmt/format.h>
#include <httplib.h>
#include <openssl/evp.h>

#if !defined(_WIN32)
#   include <csignal>
#   include <fcntl.h>
#   include <sys/socket.h>
#   include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <string_view>
#include <system_error>
#include <thread>

namespace editor {

namespace {

constexpr std::size_t c_max_page_size      = 1024 * 1024;
constexpr std::size_t c_max_url_size       = 16 * 1024;
constexpr int         c_max_redirect_count = 10;

// httplib reads the certificate store of Windows and the keychain of macOS. Elsewhere it would
// take the directory compiled into OpenSSL, which is not the system's.
#if defined(__ANDROID__)
auto get_ca_directory() -> std::string
{
    std::error_code error_code;
    if (std::filesystem::is_directory("/apex/com.android.conscrypt/cacerts", error_code)) {
        return "/apex/com.android.conscrypt/cacerts";
    }
    return "/system/etc/security/cacerts";
}
#elif defined(__linux__)
auto get_ca_file() -> std::string
{
    constexpr std::array<const char*, 5> candidates{
        "/etc/ssl/certs/ca-certificates.crt", // Debian, Ubuntu, Arch
        "/etc/pki/tls/certs/ca-bundle.crt",   // Fedora, RHEL
        "/etc/ssl/ca-bundle.pem",             // openSUSE
        "/etc/pki/tls/cacert.pem",
        "/etc/ssl/cert.pem"                   // Alpine
    };
    for (const char* const candidate : candidates) {
        std::error_code error_code;
        if (std::filesystem::is_regular_file(candidate, error_code)) {
            return candidate;
        }
    }
    return {};
}
#endif

class Sha256
{
public:
    Sha256() : m_context{EVP_MD_CTX_new()}
    {
        m_ok = (m_context != nullptr) && (EVP_DigestInit_ex(m_context, EVP_sha256(), nullptr) == 1);
    }
    ~Sha256() noexcept
    {
        EVP_MD_CTX_free(m_context);
    }
    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;

    void add(const char* const data, const std::size_t length)
    {
        m_ok = m_ok && (EVP_DigestUpdate(m_context, data, length) == 1);
    }

    // Empty when OpenSSL failed.
    [[nodiscard]] auto finish() -> std::string
    {
        std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
        unsigned int                               size = 0;
        if (!m_ok || (EVP_DigestFinal_ex(m_context, digest.data(), &size) != 1)) {
            return {};
        }
        std::string text;
        for (unsigned int i = 0; i < size; ++i) {
            text += fmt::format("{:02x}", digest[i]);
        }
        return text;
    }

private:
    EVP_MD_CTX* m_context;
    bool        m_ok{false};
};

[[nodiscard]] auto is_redirect_status(const int status) -> bool
{
    return (status == 301) || (status == 302) || (status == 303) || (status == 307) || (status == 308);
}

// The text between `before` and the next quote at or after io_position, which moves behind it.
[[nodiscard]] auto find_quoted(const std::string& text, const std::string_view before, std::size_t& io_position, std::string& out_value) -> bool
{
    const std::size_t begin = text.find(before, io_position);
    if (begin == std::string::npos) {
        return false;
    }
    const std::size_t value_begin = begin + before.size();
    const std::size_t value_end   = text.find('"', value_begin);
    if (value_end == std::string::npos) {
        return false;
    }
    out_value   = text.substr(value_begin, value_end - value_begin);
    io_position = value_end + 1;
    return true;
}

} // anonymous namespace

auto Download_url::get_scheme_host() const -> std::string
{
    return scheme + "://" + authority;
}

auto Download_url::to_string() const -> std::string
{
    return get_scheme_host() + path;
}

auto parse_download_url(const std::string& url, Download_url& out_url) -> std::string
{
    if (url.size() > c_max_url_size) {
        return "the URL is too long";
    }
    if (std::any_of(url.begin(), url.end(), [](const char c) { return (static_cast<unsigned char>(c) <= 0x20) || (c == 0x7f); })) {
        return "the URL has a space or a control character";
    }
    const std::size_t scheme_end = url.find("://");
    if (scheme_end == std::string::npos) {
        return "the URL has no scheme";
    }
    Download_url result{};
    result.scheme = url.substr(0, scheme_end);
    std::transform(result.scheme.begin(), result.scheme.end(), result.scheme.begin(), [](const char c) {
        return ((c >= 'A') && (c <= 'Z')) ? static_cast<char>(c - 'A' + 'a') : c;
    });
    if ((result.scheme != "https") && (result.scheme != "http")) {
        return "the URL is not http or https";
    }

    const std::size_t authority_begin = scheme_end + 3;
    const std::size_t authority_end   = std::min(url.find_first_of("/?#", authority_begin), url.size());
    result.authority = url.substr(authority_begin, authority_end - authority_begin);
    const std::size_t colon = result.authority.find(':');
    result.host = result.authority.substr(0, colon);
    const bool host_ok = !result.host.empty() && std::all_of(result.host.begin(), result.host.end(), [](const char c) {
        return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')) || (c == '-') || (c == '.') || (c == '_');
    });
    if (!host_ok) {
        return "the URL has no plain host name";
    }
    if (colon != std::string::npos) {
        const std::string port = result.authority.substr(colon + 1);
        const bool digits = !port.empty() && (port.size() <= 5) && std::all_of(port.begin(), port.end(), [](const char c) { return (c >= '0') && (c <= '9'); });
        if (!digits || (std::stoi(port) < 1) || (std::stoi(port) > 65535)) {
            return "the URL has no valid port";
        }
    }

    const std::size_t fragment = std::min(url.find('#', authority_end), url.size());
    result.path = url.substr(authority_end, fragment - authority_end);
    if (!result.path.starts_with('/')) {
        result.path.insert(0, 1, '/');
    }
    out_url = std::move(result);
    return {};
}

auto resolve_redirect(const Download_url& from, const std::string& location, Download_url& out_url) -> std::string
{
    if (location.empty()) {
        return "the redirect names no URL";
    }
    std::string absolute;
    const std::string from_path = from.path.substr(0, from.path.find('?'));
    if (location.starts_with("//")) {
        absolute = from.scheme + ":" + location;
    } else if (location.starts_with('/')) {
        absolute = from.get_scheme_host() + location;
    } else if (location.starts_with('?')) {
        absolute = from.get_scheme_host() + from_path + location;
    } else if (location.substr(0, location.find_first_of("/?#")).find(':') != std::string::npos) {
        absolute = location;
    } else {
        absolute = from.get_scheme_host() + from_path.substr(0, from_path.rfind('/') + 1) + location;
    }
    Download_url url{};
    std::string error = parse_download_url(absolute, url);
    if (error.empty() && (from.scheme == "https") && (url.scheme != "https")) {
        error = "the redirect leaves https";
    }
    if (error.empty()) {
        out_url = std::move(url);
    }
    return error;
}

auto parse_google_drive_page(const std::string& page, Download_url& out_url) -> std::string
{
    std::string text;
    std::size_t position = 0;
    if (!find_quoted(page, "action=\"", position, text)) {
        return "the page has no download form";
    }
    char        separator   = '?';
    bool        has_confirm = false;
    std::string name;
    std::string value;
    position = 0;
    while (find_quoted(page, "name=\"", position, name)) {
        constexpr std::string_view value_attribute{" value=\""};
        if (page.compare(position, value_attribute.size(), value_attribute) != 0) {
            continue;
        }
        if (!find_quoted(page, value_attribute, position, value)) {
            break;
        }
        has_confirm = has_confirm || (name == "confirm");
        text += fmt::format("{}{}={}", separator, erhe::gltf::percent_encode_uri_segment(name), erhe::gltf::percent_encode_uri_segment(value));
        separator = '&';
    }
    if (!has_confirm) {
        return "the page has no download form";
    }
    Download_url url{};
    std::string error = parse_download_url(text, url);
    if (!error.empty()) {
        return error;
    }
    const bool google_host = (url.host == "google.com") || url.host.ends_with(".google.com") || url.host.ends_with(".googleusercontent.com");
    if ((url.scheme != "https") || !google_host) {
        return "the download form names another host";
    }
    out_url = std::move(url);
    return {};
}

#if !defined(_WIN32)
// OpenSSL writes without MSG_NOSIGNAL, and watch() may have shut the socket down: SIGPIPE is
// blocked in this thread for the scope, and one that arrived is taken before the mask goes back.
class Scoped_sigpipe_block
{
public:
    Scoped_sigpipe_block()
    {
        static_cast<void>(sigemptyset(&m_signals));
        static_cast<void>(sigaddset(&m_signals, SIGPIPE));
        static_cast<void>(pthread_sigmask(SIG_BLOCK, &m_signals, &m_previous));
    }
    ~Scoped_sigpipe_block() noexcept
    {
        if (sigismember(&m_previous, SIGPIPE) == 1) {
            return;
        }
        sigset_t pending;
        static_cast<void>(sigemptyset(&pending));
        static_cast<void>(sigpending(&pending));
        if (sigismember(&pending, SIGPIPE) == 1) {
            int signal = 0;
            static_cast<void>(sigwait(&m_signals, &signal));
        }
        static_cast<void>(pthread_sigmask(SIG_SETMASK, &m_previous, nullptr));
    }
    Scoped_sigpipe_block(const Scoped_sigpipe_block&) = delete;
    Scoped_sigpipe_block& operator=(const Scoped_sigpipe_block&) = delete;

private:
    sigset_t m_signals {};
    sigset_t m_previous{};
};
#endif

// A second handle of httplib's socket: the watch thread shuts it down while httplib owns, and may close, the first.
class Asset_download::Socket_handle
{
public:
#if defined(_WIN32)
    explicit Socket_handle(const socket_t socket)
    {
        WSAPROTOCOL_INFOW info{};
        if (WSADuplicateSocketW(socket, GetCurrentProcessId(), &info) == 0) {
            m_socket = WSASocketW(FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO, &info, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
        }
    }
    ~Socket_handle() noexcept
    {
        if (m_socket != INVALID_SOCKET) {
            static_cast<void>(closesocket(m_socket));
        }
    }
    void shut_down()
    {
        static_cast<void>(::shutdown(m_socket, SD_BOTH));
        // The shutdown ends no wait that has begun, unless the server answers it.
        static_cast<void>(CancelIoEx(reinterpret_cast<HANDLE>(m_socket), nullptr));
    }
#else
    explicit Socket_handle(const socket_t socket) : m_socket{::fcntl(socket, F_DUPFD_CLOEXEC, 0)} {}
    ~Socket_handle() noexcept
    {
        if (m_socket >= 0) {
            static_cast<void>(::close(m_socket));
        }
    }
    void shut_down()
    {
        static_cast<void>(::shutdown(m_socket, SHUT_RDWR));
    }
#endif
    Socket_handle(const Socket_handle&) = delete;
    Socket_handle& operator=(const Socket_handle&) = delete;

private:
    socket_t m_socket{INVALID_SOCKET};
};

Asset_download::Asset_download(const Download_timeouts& timeouts)
    : m_timeouts{timeouts}
{
}

Asset_download::~Asset_download() noexcept = default;

void Asset_download::cancel()
{
    {
        std::lock_guard<std::mutex> lock{m_mutex};
        m_cancelled = true;
    }
    m_condition.notify_all();
}

void Asset_download::reset()
{
    std::lock_guard<std::mutex> lock{m_mutex};
    m_cancelled = false;
}

auto Asset_download::is_cancelled() const -> bool
{
    std::lock_guard<std::mutex> lock{m_mutex};
    return m_cancelled;
}

void Asset_download::note_progress()
{
    std::lock_guard<std::mutex> lock{m_mutex};
    m_deadline = std::chrono::steady_clock::now() + m_timeouts.stall;
}

// Watch thread of one get(): ends the connection at a cancel and at the deadline.
void Asset_download::watch()
{
    std::unique_lock<std::mutex> lock{m_mutex};
    while (m_busy) {
        const bool stalled = std::chrono::steady_clock::now() >= m_deadline;
        if (!m_cancelled && !m_stalled && !stalled) {
            static_cast<void>(m_condition.wait_until(lock, m_deadline));
            continue;
        }
        m_stalled = m_stalled || !m_cancelled;
        if (m_socket) {
            m_socket->shut_down();
        }
        // Again until the request ends: a socket that was not connecting yet takes no shutdown.
        static_cast<void>(m_condition.wait_for(lock, std::chrono::milliseconds{20}));
    }
}

void Asset_download::prepare_client(const Download_url& url)
{
    std::string scheme_host = url.get_scheme_host();
    if (m_client && (m_client_scheme_host == scheme_host)) {
        return;
    }
    m_client = std::make_unique<httplib::Client>(scheme_host);
    m_client_scheme_host = std::move(scheme_host);
    m_client->set_follow_location(false); // get() follows them, with a check of each
    m_client->set_path_encode(false);     // every URL here is encoded
    m_client->set_keep_alive(true);
    m_client->set_connection_timeout(m_timeouts.connect);
    m_client->set_read_timeout(2 * m_timeouts.stall); // watch() ends a stalled request
    m_client->set_write_timeout(2 * m_timeouts.stall);
    m_client->set_payload_max_length((std::numeric_limits<std::size_t>::max)()); // the receiver counts
    m_client->set_socket_options([this](const socket_t socket) {
        httplib::default_socket_options(socket);
        std::unique_ptr<Socket_handle> handle = std::make_unique<Socket_handle>(socket);
        std::lock_guard<std::mutex> lock{m_mutex};
        m_socket = std::move(handle);
    });
#if defined(__ANDROID__)
    m_client->set_ca_cert_path(std::string{}, get_ca_directory());
#elif defined(__linux__)
    m_client->set_ca_cert_path(get_ca_file());
#endif
}

auto Asset_download::get(const Download_request& request) -> Download_result
{
#if !defined(_WIN32)
    const Scoped_sigpipe_block sigpipe_block;
#endif
    {
        std::lock_guard<std::mutex> lock{m_mutex};
        m_busy     = true;
        m_stalled  = false;
        m_deadline = std::chrono::steady_clock::now() + m_timeouts.stall;
    }
    std::thread watch_thread{[this]() { watch(); }};
    ERHE_DEFER(
        {
            std::lock_guard<std::mutex> lock{m_mutex};
            m_busy = false;
        }
        m_condition.notify_all();
        watch_thread.join();
    );

    Download_url url = request.url;
    for (int i = 0; i <= c_max_redirect_count; ++i) {
        {
            // Each request has the whole time, and none begins on a connection that watch() ended.
            std::lock_guard<std::mutex> lock{m_mutex};
            m_stalled  = false;
            m_deadline = std::chrono::steady_clock::now() + m_timeouts.stall;
        }
        std::string     location;
        Download_result result = get_one(request, url, location);
        if (!result.error.empty() || location.empty()) {
            return result;
        }
        Download_url next{};
        const std::string error = resolve_redirect(url, location, next);
        if (!error.empty()) {
            return Download_result{.error = fmt::format("{}: {}", url.get_scheme_host(), error)};
        }
        url = std::move(next);
    }
    return Download_result{.error = fmt::format("{}: more than {} redirects", request.url.get_scheme_host(), c_max_redirect_count)};
}

auto Asset_download::get_one(const Download_request& request, const Download_url& url, std::string& out_location) -> Download_result
{
    enum class Body : unsigned int { file, page, dropped };

    const std::string name = url.get_scheme_host() + url.path.substr(0, url.path.find('?')); // a query can hold a signature
    if (is_cancelled()) {
        return Download_result{.error = "cancelled"};
    }
    prepare_client(url);

    Download_result result{};
    std::ofstream   file;
    Sha256          sha256;
    Body            body{Body::file};
    std::uint64_t   body_bytes     {0};
    std::uint64_t   deadline_bytes {0};
    std::uint64_t   stated_bytes   {0};
    const std::string too_large = fmt::format("{} has more than the {} bytes this download can have", name, request.max_bytes);

    const httplib::Result response = m_client->Get(
        url.path,
        httplib::Headers{},
        [&](const httplib::Response& head) -> bool {
            if (is_redirect_status(head.status)) {
                body = Body::dropped;
                return true;
            }
            if ((head.status != 200) || head.get_header_value("Content-Type").starts_with("text/html")) {
                body = Body::page;
                return true;
            }
            stated_bytes = head.get_header_value_u64("Content-Length", 0);
            if (stated_bytes > request.max_bytes) {
                result.error = too_large;
                return false;
            }
            std::error_code error_code;
            const std::filesystem::space_info space = std::filesystem::space(request.target_path.parent_path(), error_code);
            if (!error_code && (space.available < stated_bytes)) {
                result.error = fmt::format("{} has {} bytes, the disk has {} free", name, stated_bytes, space.available);
                return false;
            }
            file.open(request.target_path, std::ios::binary | std::ios::trunc);
            if (!file.is_open()) {
                result.error = fmt::format("cannot write {}", erhe::file::to_string(request.target_path));
                return false;
            }
            return true;
        },
        [&](const char* const data, const std::size_t length) -> bool {
            if (is_cancelled()) {
                return false;
            }
            body_bytes += length;
            if ((body_bytes - deadline_bytes) >= c_min_download_progress) {
                deadline_bytes = body_bytes;
                note_progress();
            }
            if (body != Body::file) {
                if (body_bytes > c_max_page_size) {
                    result.error = fmt::format("{} answered with a page of more than {} bytes", name, c_max_page_size);
                    return false;
                }
                if (body == Body::page) {
                    result.page.append(data, length);
                }
                return true;
            }
            if (body_bytes > request.max_bytes) {
                result.error = too_large;
                return false;
            }
            file.write(data, static_cast<std::streamsize>(length));
            if (!file.good()) {
                result.error = fmt::format("cannot write {}", erhe::file::to_string(request.target_path));
                return false;
            }
            if (!request.sha256.empty()) {
                sha256.add(data, length);
            }
            if (request.on_progress) {
                request.on_progress(body_bytes, stated_bytes);
            }
            return true;
        }
    );
    const bool file_opened = file.is_open();
    file.close();

    bool stalled = false;
    {
        std::lock_guard<std::mutex> lock{m_mutex};
        if (m_cancelled) {
            return Download_result{.error = "cancelled"};
        }
        stalled = m_stalled;
    }
    if (!result.error.empty()) {
        return result;
    }
    // An answer that states its end came whole, also when the deadline came with it.
    const bool is_whole = response && (response->has_header("Content-Length") || response->has_header("Transfer-Encoding"));
    if (stalled && !is_whole) {
        return Download_result{.error = fmt::format("{}: the server sent too little in {} ms", name, m_timeouts.stall.count())};
    }
    if (!response) {
        return Download_result{.error = fmt::format("{}: {} (TLS error {})", name, httplib::to_string(response.error()), response.ssl_backend_error())};
    }
    if (body == Body::dropped) {
        out_location = response->get_header_value("Location");
        return out_location.empty() ? Download_result{.error = fmt::format("{}: the redirect names no URL", name)} : Download_result{};
    }
    if (response->status != 200) {
        return Download_result{.error = fmt::format("{}: HTTP status {}", name, response->status)};
    }
    if (body == Body::page) {
        if (result.page.empty()) {
            result.error = fmt::format("{} answered with an empty page", name);
        }
        return result;
    }
    if (!file_opened || !file.good()) {
        return Download_result{.error = fmt::format("cannot write {}", erhe::file::to_string(request.target_path))};
    }
    if (!request.sha256.empty() && (sha256.finish() != request.sha256)) {
        return Download_result{.error = fmt::format("{}: the file is not the expected one (SHA-256 differs)", name)};
    }
    result.byte_count = body_bytes;
    return result;
}

}
