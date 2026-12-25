#pragma once

// The bearer token file (doc/agents/mcp_server_usage.md "Authentication").

#include <filesystem>
#include <string>

namespace editor {

// Returns the path named by ERHE_MCP_TOKEN_FILE when set, else
// $HOME/.agents/erhe_mcp_token (or %USERPROFILE%\.agents\... on Windows).
// The directory is not created here; the file is optional.
auto auth_token_path() -> std::filesystem::path;

enum class Auth_token_state : unsigned int
{
    none = 0, // no file is named and the default one does not exist: no authentication
    loaded,
    unusable  // the file cannot be used: the server does not start
};

class Auth_token
{
public:
    Auth_token_state state{Auth_token_state::none};
    std::string      token;
    std::string      message; // why it is unusable
};

// The trimmed contents of auth_token_path(). On POSIX the file must have mode 0600 and belong to the user.
[[nodiscard]] auto load_auth_token() -> Auth_token;

} // namespace editor
