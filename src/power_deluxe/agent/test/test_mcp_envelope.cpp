#include "mcp_envelope.hpp"

#include "line_reader.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <string>

namespace power_deluxe::test {

namespace {

using json = nlohmann::json;

[[nodiscard]] auto call_text(const std::string& id, const std::string& tool, const std::string& arguments) -> std::string
{
    return R"({"jsonrpc":"2.0","id":)" + id + R"(,"method":"tools/call","params":{"name":")" + tool + R"(","arguments":)" + arguments + "}}";
}

[[nodiscard]] auto parse(const std::string& text) -> json
{
    const json result = json::parse(text, nullptr, false);
    EXPECT_FALSE(result.is_discarded()) << text;
    return result;
}

}

TEST(Mcp_envelope, initialize_answers_the_version_of_the_client_when_it_is_known)
{
    const Mcp_envelope envelope;
    const json known = parse(envelope.read_line(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2024-11-05"}})").reply);
    EXPECT_EQ(known["id"], 1);
    EXPECT_EQ(known["result"]["protocolVersion"], "2024-11-05");
    EXPECT_TRUE(known["result"]["capabilities"].contains("tools"));
    EXPECT_EQ(known["result"]["serverInfo"]["name"], "power_deluxe_agent");
    const json other = parse(envelope.read_line(R"({"jsonrpc":"2.0","id":"a","method":"initialize","params":{"protocolVersion":"2031-01-01"}})").reply);
    EXPECT_EQ(other["id"], "a");
    EXPECT_EQ(other["result"]["protocolVersion"], "2025-06-18");
    const json none = parse(envelope.read_line(R"({"jsonrpc":"2.0","id":2,"method":"initialize"})").reply);
    EXPECT_EQ(none["result"]["protocolVersion"], "2025-06-18");
}

TEST(Mcp_envelope, ping_and_notifications)
{
    const Mcp_envelope envelope;
    EXPECT_EQ(parse(envelope.read_line(R"({"jsonrpc":"2.0","id":5,"method":"ping"})").reply)["result"], json::object());
    EXPECT_TRUE(envelope.read_line(R"({"jsonrpc":"2.0","method":"notifications/initialized"})").reply.empty());
    EXPECT_TRUE(envelope.read_line(R"({"jsonrpc":"2.0","method":"no/such/notification","params":{}})").reply.empty()); // no id, no answer
    EXPECT_TRUE(envelope.read_line("").reply.empty());
    EXPECT_TRUE(envelope.read_line("  \r").reply.empty());
    EXPECT_TRUE(envelope.read_line(R"({"jsonrpc":"2.0","id":3,"result":{}})").reply.empty()); // a response of the client
}

TEST(Mcp_envelope, the_list_of_tools)
{
    const Mcp_envelope envelope;
    const std::string  text  = envelope.read_line(R"({"jsonrpc":"2.0","id":7,"method":"tools/list"})").reply;
    const json         reply = parse(text);
    const json&        tools = reply["result"]["tools"];
    ASSERT_EQ(tools.size(), 7u);
    const char* const names[] = {"get_rules", "get_state", "get_moves", "look", "command", "wait", "note"};
    for (std::size_t i = 0; i < 7; ++i) {
        EXPECT_EQ(tools[i]["name"], names[i]);
        EXPECT_LT(tools[i]["description"].get<std::string>().size(), 320u) << names[i]; // the model pays for it in every session
        EXPECT_EQ(tools[i]["inputSchema"]["type"], "object");
    }
    EXPECT_LT(text.size(), 4000u);
}

TEST(Mcp_envelope, malformed_lines_get_errors_with_a_null_id)
{
    const Mcp_envelope envelope;
    EXPECT_EQ(parse(envelope.read_line("{not json").reply)["error"]["code"], jsonrpc_parse_error);
    EXPECT_TRUE(parse(envelope.read_line("{not json").reply)["id"].is_null());
    EXPECT_EQ(parse(envelope.read_line("[1,2]").reply)["error"]["code"], jsonrpc_invalid_request);
    EXPECT_EQ(parse(envelope.read_line("42").reply)["error"]["code"], jsonrpc_invalid_request);
    EXPECT_EQ(parse(envelope.read_line(R"({"jsonrpc":"2.0","id":1.5,"method":"ping"})").reply)["error"]["code"], jsonrpc_invalid_request);
    EXPECT_EQ(parse(envelope.read_line(R"({"jsonrpc":"2.0","id":null,"method":"ping"})").reply)["error"]["code"], jsonrpc_invalid_request);
    EXPECT_EQ(parse(envelope.read_line(R"({"jsonrpc":"2.0","id":{"a":1},"method":"ping"})").reply)["error"]["code"], jsonrpc_invalid_request);
    const json no_method = parse(envelope.read_line(R"({"jsonrpc":"2.0","id":9})").reply);
    EXPECT_EQ(no_method["error"]["code"], jsonrpc_invalid_request);
    EXPECT_EQ(no_method["id"], 9);
    EXPECT_EQ(parse(envelope.read_line(R"({"jsonrpc":"2.0","id":9,"method":5})").reply)["error"]["code"], jsonrpc_invalid_request);
    EXPECT_EQ(parse(envelope.read_line(std::string{"\xff\xfe"}).reply)["error"]["code"], jsonrpc_parse_error);
    EXPECT_EQ(parse(envelope.read_too_long_line().reply)["error"]["code"], jsonrpc_invalid_request);
}

TEST(Mcp_envelope, a_line_has_a_limited_depth)
{
    const Mcp_envelope envelope;
    const auto make_ping = [](const std::size_t depth) -> std::string {
        return R"({"jsonrpc":"2.0","id":5,"method":"ping","params":)" + std::string(depth, '[') + std::string(depth, ']') + "}";
    };
    EXPECT_EQ(parse(envelope.read_line(make_ping(63)).reply)["id"], 5); // the object of the message is one level
    const json refused = parse(envelope.read_line(make_ping(64)).reply);
    EXPECT_EQ(refused["error"]["code"], jsonrpc_invalid_request);
    EXPECT_TRUE(refused["id"].is_null());
    // Brackets in a string are text
    EXPECT_EQ(parse(envelope.read_line(R"({"jsonrpc":"2.0","id":5,"method":"ping","params":[")" + std::string(100, '[') + "\"]}").reply)["id"], 5);
}

TEST(Mcp_envelope, an_unknown_method_is_an_error_only_with_an_id)
{
    const Mcp_envelope envelope;
    const json reply = parse(envelope.read_line(R"({"jsonrpc":"2.0","id":"x","method":"resources/list"})").reply);
    EXPECT_EQ(reply["error"]["code"], jsonrpc_method_not_found);
    EXPECT_EQ(reply["id"], "x");
    EXPECT_EQ(parse(envelope.read_line(R"({"jsonrpc":"2.0","id":4,"method":"ping","params":5})").reply)["error"]["code"], jsonrpc_invalid_params);
}

TEST(Mcp_envelope, a_call_of_an_unknown_tool_or_without_a_name_is_a_protocol_error)
{
    const Mcp_envelope envelope;
    const Envelope_input unknown = envelope.read_line(call_text("3", "no_such_tool", "{}"));
    EXPECT_FALSE(unknown.call.has_value());
    EXPECT_EQ(parse(unknown.reply)["error"]["code"], jsonrpc_invalid_params);
    EXPECT_EQ(parse(envelope.read_line(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{}})").reply)["error"]["code"], jsonrpc_invalid_params);
    EXPECT_EQ(parse(envelope.read_line(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":5}})").reply)["error"]["code"], jsonrpc_invalid_params);
    EXPECT_EQ(parse(envelope.read_line(R"({"jsonrpc":"2.0","id":3,"method":"tools/call"})").reply)["error"]["code"], jsonrpc_invalid_params);
    EXPECT_EQ(parse(envelope.read_line(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"wait","arguments":[1]}})").reply)["error"]["code"], jsonrpc_invalid_params);
}

TEST(Mcp_envelope, the_arguments_of_a_call_are_read)
{
    const Mcp_envelope envelope;
    {
        const Envelope_input input = envelope.read_line(call_text("1", "get_state", R"({"full":true})"));
        ASSERT_TRUE(input.call.has_value()) << input.reply;
        EXPECT_EQ(input.call->tool, Agent_tool::get_state);
        EXPECT_TRUE(input.call->is_full);
        EXPECT_EQ(input.call->id, "1");
    }
    {
        const Envelope_input input = envelope.read_line(call_text("\"a\"", "look", R"({"center":"12,5"})"));
        ASSERT_TRUE(input.call.has_value());
        EXPECT_EQ(input.call->id, "\"a\"");
        EXPECT_EQ(input.call->center, "12,5");
        EXPECT_EQ(input.call->radius, default_look_radius);
    }
    {
        const Envelope_input input = envelope.read_line(call_text("1", "command", R"({"commands":["move u1 N","end_round"]})"));
        ASSERT_TRUE(input.call.has_value());
        ASSERT_EQ(input.call->commands.size(), 2u);
        EXPECT_EQ(input.call->commands[1], "end_round");
    }
    {
        const Envelope_input input = envelope.read_line(call_text("1", "wait", "{}"));
        ASSERT_TRUE(input.call.has_value());
        EXPECT_EQ(input.call->timeout_s, 45.0);
        const Envelope_input zero = envelope.read_line(call_text("1", "wait", R"({"timeout_s":0})"));
        ASSERT_TRUE(zero.call.has_value());
        EXPECT_EQ(zero.call->timeout_s, 0.0);
        EXPECT_TRUE(envelope.read_line(call_text("1", "wait", R"({"timeout_s":2.5})")).call.has_value());
    }
    {
        const Envelope_input input = envelope.read_line(call_text("1", "note", R"({"text":"a reason"})"));
        ASSERT_TRUE(input.call.has_value());
        EXPECT_EQ(input.call->text, "a reason");
    }
    EXPECT_TRUE(envelope.read_line(call_text("1", "get_rules", "null")).call.has_value());
    EXPECT_TRUE(envelope.read_line(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"get_rules"}})").call.has_value());
}

TEST(Mcp_envelope, wrong_arguments_are_a_result_with_an_error_flag)
{
    const Mcp_envelope envelope;
    const std::string  wrong[] = {
        call_text("1", "get_state", R"({"full":"yes"})"),
        call_text("1", "get_state", R"({"fulll":true})"),
        call_text("1", "get_moves", "{}"),
        call_text("1", "get_moves", R"({"unit":7})"),
        call_text("1", "get_moves", R"({"unit":")" + std::string(100, 'u') + R"("})"),
        call_text("1", "look", R"({"center":"1,1","radius":2.5})"),
        call_text("1", "look", R"({"center":"1,1","radius":"3"})"),
        call_text("1", "look", R"({"radius":3})"),
        call_text("1", "command", R"({"commands":"end_round"})"),
        call_text("1", "command", R"({"commands":["end_round",5]})"),
        call_text("1", "command", "{}"),
        call_text("1", "wait", R"({"timeout_s":51})"),
        call_text("1", "wait", R"({"timeout_s":-1})"),
        call_text("1", "wait", R"({"timeout_s":"5"})"),
        call_text("1", "note", R"({"text":""})"),
        call_text("1", "note", R"({"text":")" + std::string(1001, 'a') + R"("})"),
        call_text("1", "note", R"({"text":"a\u0001b"})"),
        call_text("1", "get_rules", R"({"x":1})"),
    };
    for (const std::string& line : wrong) {
        const Envelope_input input = envelope.read_line(line);
        EXPECT_FALSE(input.call.has_value()) << line;
        const json reply = parse(input.reply);
        EXPECT_TRUE(reply["result"]["isError"].get<bool>()) << line;
        EXPECT_TRUE(reply["result"]["content"][0]["text"].get<std::string>().starts_with("bad_argument: ")) << line;
        EXPECT_EQ(reply["id"], 1);
    }
}

TEST(Mcp_envelope, a_cancel_names_the_request)
{
    const Mcp_envelope envelope;
    const Envelope_input integer = envelope.read_line(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":12,"reason":"x"}})");
    EXPECT_TRUE(integer.reply.empty());
    EXPECT_EQ(integer.cancelled, "12");
    const Envelope_input text = envelope.read_line(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":"a"}})");
    EXPECT_EQ(text.cancelled, "\"a\"");
    EXPECT_FALSE(envelope.read_line(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":[1]}})").cancelled.has_value());
    EXPECT_FALSE(envelope.read_line(R"({"jsonrpc":"2.0","method":"notifications/cancelled"})").cancelled.has_value());
}

TEST(Mcp_envelope, a_result_is_text_in_one_line)
{
    const std::string line = Mcp_envelope::make_result("\"q\"", Tool_result{.status = Tool_status::error, .text = "a\nb \"c\" \xc3\xa4\n"});
    EXPECT_EQ(line.find('\n'), std::string::npos);
    const json reply = parse(line);
    EXPECT_EQ(reply["id"], "q");
    EXPECT_TRUE(reply["result"]["isError"].get<bool>());
    EXPECT_EQ(reply["result"]["content"][0]["type"], "text");
    EXPECT_EQ(reply["result"]["content"][0]["text"], "a\nb \"c\" \xc3\xa4\n");
    const std::string invalid = Mcp_envelope::make_result("1", Tool_result{.text = "bad \xff byte"});
    EXPECT_FALSE(json::parse(invalid, nullptr, false).is_discarded()); // an invalid byte does not break the line
}

TEST(Mcp_envelope, the_limit_of_a_batch_is_the_same_in_every_text)
{
    std::string commands;
    for (int i = 0; i < 1000; ++i) {
        commands += (i == 0) ? "\"end_round\"" : ",\"end_round\"";
    }
    const Envelope_input input = Mcp_envelope{}.read_line(call_text("1", "command", "{\"commands\":[" + commands + "]}"));
    EXPECT_FALSE(input.call.has_value());
    EXPECT_NE(input.reply.find("at most 100 strings"), std::string::npos) << input.reply;
}

} // namespace power_deluxe::test
