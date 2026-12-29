#include "mcp_envelope.hpp"

#include "command_batch.hpp"
#include "json_reader.hpp"
#include "line_reader.hpp"
#include "moves_text.hpp"
#include "protocol.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace power_deluxe {

namespace {

using json = nlohmann::json;

constexpr std::size_t max_unit_text_length    = 24;
constexpr std::size_t max_center_text_length  = 32;
constexpr std::size_t max_command_length      = 1024; // skip and sentry list many units
constexpr std::size_t max_command_count       = 4 * max_batch_size; // up to here the tool itself tells how many are too many
constexpr std::size_t max_name_text_length    = 64;
constexpr int         max_line_depth          = 64; // a client can add fields of its own to a message

constexpr std::array<const char*, 3> c_supported_versions = {"2025-06-18", "2025-03-26", "2024-11-05"};

[[nodiscard]] auto dump(const json& value) -> std::string
{
    return value.dump(-1, ' ', false, json::error_handler_t::replace);
}

// What the client sent, cut and with the characters that a log line should not hold
[[nodiscard]] auto echo(const std::string& text) -> std::string
{
    std::string result;
    for (const char c : text.substr(0, max_name_text_length)) {
        result += ((static_cast<unsigned char>(c) < 0x20u) || (c == 0x7f)) ? '?' : c;
    }
    return result;
}

[[nodiscard]] auto make_schema(json properties, std::vector<std::string> required) -> json
{
    json schema = {{"type", "object"}, {"properties", std::move(properties)}, {"additionalProperties", false}};
    if (!required.empty()) {
        schema["required"] = std::move(required);
    }
    return schema;
}

[[nodiscard]] auto make_tool(const char* const name, const char* const description, json schema) -> json
{
    return {{"name", name}, {"description", description}, {"inputSchema", std::move(schema)}};
}

[[nodiscard]] auto make_tools() -> json
{
    json tools = json::array();
    tools.push_back(make_tool(
        "get_rules",
        "The rules of this game, the unit types you can build and how to read the other tools. Call once, when the game has started.",
        make_schema(json::object(), {})
    ));
    tools.push_back(make_tool(
        "get_state",
        "Your turn, cities, units and the enemies in sight. After the first call only what changed; full=true gives all of it.",
        make_schema({{"full", {{"type", "boolean"}, {"description", "everything, not only the changes"}}}}, {})
    ));
    tools.push_back(make_tool(
        "get_moves",
        "What one of your units or cities can do now: neighbor hexes, attacks and shots with odds, ways to go. Call it for a unit you are not sure about.",
        make_schema({{"unit", {{"type", "string"}, {"description", "u7"}}}}, {"unit"})
    ));
    tools.push_back(make_tool(
        "look",
        "The terrain and the units within radius 1 to 8 of a hex.",
        make_schema(
            {
                {"center", {{"type", "string"}, {"description", "x,y"}}},
                {"radius", {{"type", "integer"}, {"minimum", 1}, {"maximum", max_look_radius}, {"default", default_look_radius}}}
            },
            {"center"}
        )
    ));
    tools.push_back(make_tool(
        "command",
        "Commands in order, in your turn; a refused one stops no other. Verbs: move u7 N NE, goto u7 u9 34,12, produce u3 Infantry, capture u7, "
        "load u9 u7, unload u7 SE, fire u7 34,12, skip u7 u9, sentry u7, rename u3 name, cancel u7, tell P2 text, end_round, resign. end_round needs orders for all units and idle cities.",
        make_schema(
            {{"commands", {{"type", "array"}, {"items", {{"type", "string"}}}, {"minItems", 1}, {"maxItems", max_batch_size}}}},
            {"commands"}
        )
    ));
    tools.push_back(make_tool(
        "wait",
        "Waits until it is your turn, the game ends or timeout_s has passed. Call it first and after end_round; if it says not your turn yet, call it again.",
        make_schema({{"timeout_s", {{"type", "number"}, {"minimum", 0}, {"maximum", max_wait_seconds}, {"default", default_wait_seconds}}}}, {})
    ));
    tools.push_back(make_tool(
        "note",
        "A reason for a move, or after the game a comment on the rules. Up to 1000 bytes. Only the host records it.",
        make_schema({{"text", {{"type", "string"}, {"maxLength", max_note_length}}}}, {"text"})
    ));
    return tools;
}

[[nodiscard]] auto make_tool_error_text(const std::string& what, const std::string& advice) -> Tool_result
{
    return Tool_result{.status = Tool_status::error, .text = fmt::format("bad_argument: {}; {}\n", what, advice)};
}

class Argument_check
{
public:
    explicit Argument_check(const json& arguments) : m_arguments{arguments} {}

    // Names other than these are an error
    [[nodiscard]] auto allow(const std::initializer_list<const char*> names) -> bool
    {
        for (const auto& [key, value] : m_arguments.items()) {
            bool is_known = false;
            for (const char* const name : names) {
                is_known = is_known || (key == name);
            }
            if (!is_known) {
                m_error = make_tool_error_text("unknown argument " + echo(key), "see the input schema of the tool");
                return false;
            }
        }
        return true;
    }

    [[nodiscard]] auto has(const char* const name) const -> bool { return m_arguments.contains(name) && !m_arguments.at(name).is_null(); }

    [[nodiscard]] auto get_string(const char* const name, const std::size_t limit, std::string& out) -> bool
    {
        const json& value = m_arguments.at(name);
        if (!value.is_string()) {
            m_error = make_tool_error_text(fmt::format("{} is not a string", name), "send text");
            return false;
        }
        out = value.get<std::string>();
        if (out.size() > limit) {
            m_error = make_tool_error_text(fmt::format("{} has {} bytes of at most {}", name, out.size(), limit), "send less");
            return false;
        }
        return true;
    }

    [[nodiscard]] auto require(const char* const name) -> bool
    {
        if (has(name)) {
            return true;
        }
        m_error = make_tool_error_text(fmt::format("{} is missing", name), "send it");
        return false;
    }

    [[nodiscard]] auto get_error() const -> const Tool_result& { return m_error; }
    void set_error(Tool_result error) { m_error = std::move(error); }

private:
    const json& m_arguments;
    Tool_result m_error;
};

// Fills the call from the arguments; false with the error in the check
[[nodiscard]] auto read_arguments(const json& arguments, Argument_check& check, Tool_call& call) -> bool
{
    switch (call.tool) {
        case Agent_tool::get_rules: {
            return check.allow({});
        }
        case Agent_tool::get_state: {
            if (!check.allow({"full"})) {
                return false;
            }
            if (check.has("full")) {
                if (!arguments.at("full").is_boolean()) {
                    check.set_error(make_tool_error_text("full is not true or false", "send true or false"));
                    return false;
                }
                call.is_full = arguments.at("full").get<bool>();
            }
            return true;
        }
        case Agent_tool::get_moves: {
            return check.allow({"unit"}) && check.require("unit") && check.get_string("unit", max_unit_text_length, call.unit);
        }
        case Agent_tool::look: {
            if (!check.allow({"center", "radius"}) || !check.require("center") || !check.get_string("center", max_center_text_length, call.center)) {
                return false;
            }
            if (check.has("radius")) {
                const json& radius = arguments.at("radius");
                if (!radius.is_number_integer() || (radius.get<long long>() < std::numeric_limits<int>::min()) || (radius.get<long long>() > std::numeric_limits<int>::max())) {
                    check.set_error(make_tool_error_text("radius is not an integer", fmt::format("send 1 to {}", max_look_radius)));
                    return false;
                }
                call.radius = radius.get<int>(); // the range is the tool's to check
            }
            return true;
        }
        case Agent_tool::command: {
            if (!check.allow({"commands"}) || !check.require("commands")) {
                return false;
            }
            const json& commands = arguments.at("commands");
            if (!commands.is_array() || (commands.size() > max_command_count)) {
                check.set_error(make_tool_error_text(fmt::format("commands is not a list of at most {} strings", max_batch_size), "send a list of strings"));
                return false;
            }
            for (const json& command : commands) {
                if (!command.is_string() || (command.get_ref<const std::string&>().size() > max_command_length)) {
                    check.set_error(make_tool_error_text(fmt::format("a command is not a string of at most {} bytes", max_command_length), "send a list of strings"));
                    return false;
                }
                call.commands.push_back(command.get<std::string>());
            }
            return true;
        }
        case Agent_tool::wait: {
            if (!check.allow({"timeout_s"})) {
                return false;
            }
            if (check.has("timeout_s")) {
                const json& timeout = arguments.at("timeout_s");
                const bool  is_ok   = timeout.is_number() && std::isfinite(timeout.get<double>()) && (timeout.get<double>() >= 0.0) && (timeout.get<double>() <= static_cast<double>(max_wait_seconds));
                if (!is_ok) {
                    check.set_error(make_tool_error_text("timeout_s is not a number of seconds", fmt::format("send 0 to {}", max_wait_seconds)));
                    return false;
                }
                call.timeout_s = timeout.get<double>();
            }
            return true;
        }
        case Agent_tool::note: {
            if (!check.allow({"text"}) || !check.require("text") || !check.get_string("text", max_note_length, call.text)) {
                return false;
            }
            if (!is_valid_note(call.text)) {
                check.set_error(make_tool_error_text("text is empty or has characters that a note cannot have", "send 1 to 1000 bytes of text without control characters"));
                return false;
            }
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto find_tool(const std::string& name) -> std::optional<Agent_tool>
{
    for (unsigned int i = 0; i <= static_cast<unsigned int>(Agent_tool::note); ++i) {
        const Agent_tool tool = static_cast<Agent_tool>(i);
        if (name == get_name(tool)) {
            return tool;
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto make_initialize_result(const std::string& id, const json& params) -> std::string
{
    std::string version = c_supported_versions[0];
    if (params.is_object() && params.contains("protocolVersion") && params["protocolVersion"].is_string()) {
        for (const char* const supported : c_supported_versions) {
            if (params["protocolVersion"].get<std::string>() == supported) {
                version = supported;
            }
        }
    }
    const json result = {
        {"protocolVersion", version},
        {"capabilities", {{"tools", json::object()}}},
        {"serverInfo", {{"name", "power_deluxe_agent"}, {"version", "1"}}}
    };
    return dump({{"jsonrpc", "2.0"}, {"id", json::parse(id)}, {"result", result}});
}

} // namespace

auto get_name(const Agent_tool tool) -> const char*
{
    switch (tool) {
        case Agent_tool::get_rules: return "get_rules";
        case Agent_tool::get_state: return "get_state";
        case Agent_tool::get_moves: return "get_moves";
        case Agent_tool::look:      return "look";
        case Agent_tool::command:   return "command";
        case Agent_tool::wait:      return "wait";
        case Agent_tool::note:      return "note";
        default:                    return "?";
    }
}

auto Mcp_envelope::make_result(const std::string& id, const Tool_result& result) -> std::string
{
    const json content = json::array({{{"type", "text"}, {"text", result.text}}});
    return dump({{"jsonrpc", "2.0"}, {"id", json::parse(id)}, {"result", {{"content", content}, {"isError", result.status == Tool_status::error}}}});
}

auto Mcp_envelope::make_error(const std::string& id, const int code, const std::string& message) -> std::string
{
    return dump({{"jsonrpc", "2.0"}, {"id", json::parse(id)}, {"error", {{"code", code}, {"message", message}}}});
}

auto Mcp_envelope::make_tools_list(const std::string& id) -> std::string
{
    return dump({{"jsonrpc", "2.0"}, {"id", json::parse(id)}, {"result", {{"tools", make_tools()}}}});
}

auto Mcp_envelope::read_too_long_line() const -> Envelope_input
{
    return Envelope_input{.reply = make_error("null", jsonrpc_invalid_request, fmt::format("The line is over {} bytes and was dropped", max_line_bytes))};
}

auto Mcp_envelope::read_line(const std::string_view line) const -> Envelope_input
{
    const std::string_view::size_type first = line.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) {
        return {}; // an empty line says nothing
    }
    if (is_too_deep(line, max_line_depth)) {
        return Envelope_input{.reply = make_error("null", jsonrpc_invalid_request, fmt::format("The line has more than {} levels of brackets", max_line_depth))};
    }
    const json message = json::parse(line.begin(), line.end(), nullptr, false);
    if (message.is_discarded()) {
        return Envelope_input{.reply = make_error("null", jsonrpc_parse_error, "The line is not JSON")};
    }
    if (!message.is_object()) {
        return Envelope_input{.reply = make_error("null", jsonrpc_invalid_request, "A message is a JSON object, batches are not used")};
    }

    // An id is a string or an integer; without one it is a notification, and a response of the client needs no answer
    const bool        has_id = message.contains("id");
    std::string       id     = "null";
    if (has_id) {
        const json& id_value = message["id"];
        if (!id_value.is_string() && !id_value.is_number_integer()) {
            return Envelope_input{.reply = make_error("null", jsonrpc_invalid_request, "The id is a string or an integer")};
        }
        id = dump(id_value);
    }
    if (!message.contains("method")) {
        return has_id && !message.contains("result") && !message.contains("error")
            ? Envelope_input{.reply = make_error(id, jsonrpc_invalid_request, "The message has no method")}
            : Envelope_input{};
    }
    if (!message["method"].is_string()) {
        return Envelope_input{.reply = make_error(id, jsonrpc_invalid_request, "The method is a string")};
    }
    const std::string method = message["method"].get<std::string>();
    const json        params = message.contains("params") ? message["params"] : json{};
    if (message.contains("params") && !params.is_object() && !params.is_array() && !params.is_null()) {
        return Envelope_input{.reply = make_error(id, jsonrpc_invalid_params, "The params are an object")};
    }

    if (method == "notifications/cancelled") {
        if (params.is_object() && params.contains("requestId") && (params["requestId"].is_string() || params["requestId"].is_number_integer())) {
            return Envelope_input{.cancelled = dump(params["requestId"])};
        }
        return {};
    }
    if (!has_id) {
        return {}; // notifications/initialized and the others
    }
    if (method == "initialize") {
        return Envelope_input{.reply = make_initialize_result(id, params)};
    }
    if (method == "ping") {
        return Envelope_input{.reply = dump({{"jsonrpc", "2.0"}, {"id", json::parse(id)}, {"result", json::object()}})};
    }
    if (method == "tools/list") {
        return Envelope_input{.reply = make_tools_list(id)};
    }
    if (method != "tools/call") {
        return Envelope_input{.reply = make_error(id, jsonrpc_method_not_found, "Method not found: " + echo(method))};
    }

    if (!params.is_object() || !params.contains("name") || !params["name"].is_string()) {
        return Envelope_input{.reply = make_error(id, jsonrpc_invalid_params, "params.name is the name of a tool")};
    }
    const std::string                name = params["name"].get<std::string>();
    const std::optional<Agent_tool>  tool = find_tool(name);
    if (!tool.has_value()) {
        return Envelope_input{.reply = make_error(id, jsonrpc_invalid_params, "Unknown tool: " + echo(name))};
    }
    json arguments = json::object();
    if (params.contains("arguments") && !params["arguments"].is_null()) {
        if (!params["arguments"].is_object()) {
            return Envelope_input{.reply = make_error(id, jsonrpc_invalid_params, "params.arguments is an object")};
        }
        arguments = params["arguments"];
    }
    Tool_call call{.id = id, .tool = tool.value()};
    Argument_check check{arguments};
    if (!read_arguments(arguments, check, call)) {
        return Envelope_input{.reply = make_result(id, check.get_error())};
    }
    return Envelope_input{.call = std::move(call)};
}

} // namespace power_deluxe
