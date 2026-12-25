#include "mcp/mcp_auth_token.hpp"

#include <fmt/format.h>

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <system_error>
#include <utility>

#if !defined(_WIN32)
#   include <cerrno>
#   include <cstring>
#   include <sys/stat.h>
#   include <unistd.h> // getuid
#endif

namespace editor {

auto auth_token_path() -> std::filesystem::path
{
    // ERHE_MCP_TOKEN_FILE names the token file explicitly (the mode and
    // ownership checks in load_auth_token still apply). Lets a second editor
    // instance run with its own token - mcp_server_tests' auth fixture.
    const char* const override_path = std::getenv("ERHE_MCP_TOKEN_FILE");
    if ((override_path != nullptr) && (override_path[0] != '\0')) {
        return std::filesystem::path{override_path};
    }
#if defined(_WIN32)
    const char* base = std::getenv("USERPROFILE");
#else
    const char* base = std::getenv("HOME");
#endif
    if (base == nullptr || base[0] == '\0') {
        return {};
    }
    return std::filesystem::path{base} / ".agents" / "erhe_mcp_token";
}

auto load_auth_token() -> Auth_token
{
    const std::filesystem::path path = auth_token_path();
    if (path.empty()) {
        return {};
    }
    const auto unusable = [&path](const std::string& reason) -> Auth_token {
        return Auth_token{.state = Auth_token_state::unusable, .token = {}, .message = fmt::format("token file {}: {}", path.string(), reason)};
    };
    const char* const override_path = std::getenv("ERHE_MCP_TOKEN_FILE");
    const bool        named         = (override_path != nullptr) && (override_path[0] != '\0');
    std::error_code   ec;
    const bool        exists        = std::filesystem::exists(path, ec);
    if (ec) {
        return unusable(ec.message());
    }
    if (!exists) {
        return named ? unusable("ERHE_MCP_TOKEN_FILE names it and it does not exist") : Auth_token{};
    }
    if (!std::filesystem::is_regular_file(path, ec)) {
        return unusable("it is not a regular file");
    }

#if !defined(_WIN32)
    struct stat st{};
    if (::stat(path.string().c_str(), &st) != 0) {
        return unusable(std::strerror(errno));
    }
    const mode_t mode_bits = st.st_mode & 0777;
    if (mode_bits != 0600) {
        return unusable(fmt::format("its mode is {:o}, not 600", mode_bits));
    }
    if (st.st_uid != ::getuid()) {
        return unusable(fmt::format("it does not belong to uid {}", static_cast<unsigned long>(::getuid())));
    }
#endif

    std::ifstream in{path};
    if (!in) {
        return unusable("it cannot be read");
    }
    std::stringstream buf;
    buf << in.rdbuf();
    std::string token = buf.str();
    while (!token.empty() && (token.back() == '\n' || token.back() == '\r' || token.back() == ' ' || token.back() == '\t')) {
        token.pop_back();
    }
    if (token.empty()) {
        return unusable("it is empty");
    }
    return Auth_token{.state = Auth_token_state::loaded, .token = std::move(token), .message = {}};
}

} // namespace editor
