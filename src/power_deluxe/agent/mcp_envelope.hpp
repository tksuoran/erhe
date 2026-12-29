#pragma once

#include "agent_tools.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace power_deluxe {

enum class Agent_tool : unsigned int {
    get_rules = 0,
    get_state,
    get_moves,
    look,
    command,
    wait,
    note
};

[[nodiscard]] auto get_name(Agent_tool tool) -> const char*;

constexpr int default_wait_seconds = 45;
constexpr int max_wait_seconds     = 50;
constexpr int default_look_radius  = 3;

// A call of a tool with its arguments checked for type and size
class Tool_call
{
public:
    std::string              id;      // of the request, as JSON text
    Agent_tool               tool{Agent_tool::get_state};
    bool                     is_full{false};
    std::string              unit;
    std::string              center;
    int                      radius{default_look_radius};
    std::vector<std::string> commands;
    double                   timeout_s{static_cast<double>(default_wait_seconds)};
    std::string              text;
};

// What one input line asks for
class Envelope_input
{
public:
    std::string                reply;     // a line without its end, empty when none
    std::optional<Tool_call>   call;
    std::optional<std::string> cancelled; // the id of a request that the client no longer waits for
};

// JSON-RPC 2.0 of MCP over lines (doc/power_deluxe.md "Agent program"). No game, no session and no output: a line in, the answer out.
class Mcp_envelope
{
public:
    [[nodiscard]] auto read_line(std::string_view line) const -> Envelope_input;
    [[nodiscard]] auto read_too_long_line() const -> Envelope_input;

    [[nodiscard]] static auto make_result(const std::string& id, const Tool_result& result) -> std::string;
    [[nodiscard]] static auto make_error (const std::string& id, int code, const std::string& message) -> std::string; // id "null" when it is not known
    [[nodiscard]] static auto make_tools_list(const std::string& id) -> std::string;
};

constexpr int jsonrpc_parse_error     = -32700;
constexpr int jsonrpc_invalid_request = -32600;
constexpr int jsonrpc_method_not_found = -32601;
constexpr int jsonrpc_invalid_params  = -32602;

} // namespace power_deluxe
