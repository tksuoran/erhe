#include "agent_server.hpp"

#include "bot_player.hpp"
#include "rejoin_store.hpp"
#include "session_fixture.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace hextiles::test {

namespace {

using json = nlohmann::json;

}

// An agent and a bot against a host that observes: the agent is player 0, the first who joined
class Agent_server_test : public Session_fixture
{
protected:
    void SetUp() override
    {
        open(Host_settings{.role = Host_role::observer, .turn_limit = std::chrono::seconds{0}});
        directory = std::filesystem::path{testing::TempDir()} / fmt::format("hextiles_agent_{}", std::chrono::steady_clock::now().time_since_epoch().count());
        const Agent_settings settings{.address = "127.0.0.1", .port = port, .name = "Ann", .state_directory = directory};
        server = std::make_unique<Agent_server>(get_tiles(), settings, [this](const std::string& line) -> bool { replies.push_back(line); return true; });
        server->start();
    }

    void TearDown() override
    {
        server.reset();
        std::filesystem::remove_all(directory);
    }

    [[nodiscard]] auto run_until(const std::function<bool()>& condition) -> bool
    {
        return poll_until([this, &condition]() -> bool {
            server->update();
            if (bot) {
                bot->poll(0);
            }
            return condition();
        });
    }

    void join_bot_and_start()
    {
        ASSERT_TRUE(run_until([this]() -> bool { return server->get_connection().get_state() == Connection_state::lobby; }));
        bot = std::make_unique<Bot_player>(get_tiles(), uint64_t{3});
        ASSERT_TRUE(bot->connect("127.0.0.1", port, "Bot"));
        ASSERT_TRUE(run_until([this]() -> bool { return bot->get_session().get_session_state() == Session_state::lobby; }));
        ASSERT_EQ(host.set_game(make_random_game_map(Start::with_city), make_random_game_parameters(1, Start::with_city)), Host_result::ok);
        ASSERT_EQ(host.start_game(), Host_result::ok);
        ASSERT_TRUE(run_until([this]() -> bool { return server->has_game() && (bot->get_session().get_view() != nullptr); }));
    }

    void send(const std::string& id, const std::string& tool, const std::string& arguments = "{}")
    {
        server->on_line(R"({"jsonrpc":"2.0","id":)" + id + R"(,"method":"tools/call","params":{"name":")" + tool + R"(","arguments":)" + arguments + "}}");
    }

    // The text of the result with this id; replies has them all
    [[nodiscard]] auto find(const std::string& id) const -> json
    {
        for (const std::string& line : replies) {
            const json reply = json::parse(line);
            if (reply["id"] == json::parse(id)) {
                return reply;
            }
        }
        return json{};
    }

    [[nodiscard]] static auto text_of(const json& reply) -> std::string
    {
        return reply.contains("result") ? reply["result"]["content"][0]["text"].get<std::string>() : std::string{};
    }

    [[nodiscard]] auto has_reply(const std::string& id) const -> bool { return !find(id).is_null(); }

    std::filesystem::path          directory;
    std::unique_ptr<Agent_server>  server;
    std::unique_ptr<Bot_player>    bot;
    std::vector<std::string>       replies;
};

TEST_F(Agent_server_test, every_tool_answers_in_the_lobby)
{
    ASSERT_TRUE(run_until([this]() -> bool { return server->get_connection().get_state() == Connection_state::lobby; }));
    send("1", "get_state");
    send("2", "get_rules");
    send("3", "get_moves", R"({"unit":"u1"})");
    send("4", "look", R"({"center":"1,1"})");
    send("5", "command", R"({"commands":["end_round"]})");
    send("6", "note", R"({"text":"hello"})");
    send("7", "wait", R"({"timeout_s":0})");
    ASSERT_EQ(replies.size(), 7u);
    EXPECT_FALSE(find("1")["result"]["isError"].get<bool>());
    EXPECT_NE(text_of(find("1")).find("lobby"), std::string::npos) << text_of(find("1"));
    EXPECT_NE(text_of(find("1")).find("\"Ann\""), std::string::npos);
    for (const char* const id : {"2", "3", "4", "5", "6"}) {
        EXPECT_TRUE(find(id)["result"]["isError"].get<bool>()) << id;
        EXPECT_NE(text_of(find(id)).find("not started"), std::string::npos) << id << ": " << text_of(find(id));
    }
    EXPECT_FALSE(find("7")["result"]["isError"].get<bool>());
    EXPECT_NE(text_of(find("7")).find("Call wait"), std::string::npos);
}

TEST_F(Agent_server_test, a_wait_in_the_lobby_returns_when_the_game_starts_and_it_is_the_turn_of_the_agent)
{
    ASSERT_TRUE(run_until([this]() -> bool { return server->get_connection().get_state() == Connection_state::lobby; }));
    send("1", "wait", R"({"timeout_s":30})");
    server->on_line(R"({"jsonrpc":"2.0","id":2,"method":"ping"})");
    EXPECT_TRUE(has_reply("2")); // answered while the wait goes on
    EXPECT_FALSE(has_reply("1"));
    join_bot_and_start();
    ASSERT_TRUE(run_until([this]() -> bool { return has_reply("1"); }));
    EXPECT_NE(text_of(find("1")).find("YOUR TURN"), std::string::npos) << text_of(find("1"));
}

TEST_F(Agent_server_test, a_wait_in_the_turn_of_another_returns_at_its_timeout_and_a_second_call_waits_for_the_first)
{
    ASSERT_NO_FATAL_FAILURE(join_bot_and_start());
    send("1", "command", R"({"commands":["end_round"]})");
    ASSERT_TRUE(run_until([this]() -> bool { return has_reply("1"); }));
    EXPECT_FALSE(find("1")["result"]["isError"].get<bool>()) << text_of(find("1"));
    // The host and the bot are not polled: nobody moves
    send("2", "wait", R"({"timeout_s":0.2})");
    send("3", "get_state");
    EXPECT_FALSE(has_reply("2"));
    EXPECT_FALSE(has_reply("3")); // queued behind the wait
    const std::chrono::steady_clock::time_point limit = std::chrono::steady_clock::now() + std::chrono::seconds{20};
    while (!has_reply("2") && (std::chrono::steady_clock::now() < limit)) {
        server->update();
    }
    ASSERT_TRUE(has_reply("2"));
    EXPECT_NE(text_of(find("2")).find("not your turn yet, call wait again"), std::string::npos) << text_of(find("2"));
    EXPECT_TRUE(has_reply("3"));
    EXPECT_LT(replies.size() - 1, 4u);
    EXPECT_EQ(json::parse(replies[replies.size() - 2])["id"], 2); // in the order of the calls
}

TEST_F(Agent_server_test, a_cancelled_wait_gets_no_answer_and_a_call_behind_it_runs)
{
    ASSERT_NO_FATAL_FAILURE(join_bot_and_start());
    send("1", "command", R"({"commands":["end_round"]})");
    ASSERT_TRUE(run_until([this]() -> bool { return has_reply("1"); }));
    send("2", "wait", R"({"timeout_s":30})");
    send("3", "wait", R"({"timeout_s":30})");
    send("4", "get_state");
    server->on_line(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":3}})"); // one that has not begun
    server->on_line(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":2}})"); // the one that runs
    server->update();
    EXPECT_FALSE(has_reply("2"));
    EXPECT_FALSE(has_reply("3"));
    EXPECT_TRUE(has_reply("4"));
    server->on_line(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":99}})"); // unknown: ignored
    EXPECT_EQ(replies.size(), 2u);
}

TEST_F(Agent_server_test, a_wait_in_the_turn_of_another_returns_when_the_turn_comes)
{
    ASSERT_NO_FATAL_FAILURE(join_bot_and_start());
    send("1", "command", R"({"commands":["end_round"]})");
    ASSERT_TRUE(run_until([this]() -> bool { return has_reply("1"); }));
    send("2", "wait", R"({"timeout_s":50})");
    ASSERT_TRUE(run_until([this]() -> bool { return has_reply("2"); }));
    EXPECT_NE(text_of(find("2")).find("YOUR TURN"), std::string::npos) << text_of(find("2"));
    EXPECT_EQ(text_of(find("2")).find("not your turn yet"), std::string::npos);
}

TEST_F(Agent_server_test, the_token_is_in_no_text)
{
    ASSERT_NO_FATAL_FAILURE(join_bot_and_start());
    Rejoin_store store{directory};
    ASSERT_EQ(store.get_tickets().size(), 1u);
    const std::string token = store.get_tickets()[0].token;
    ASSERT_FALSE(token.empty());
    for (const char* const tool : {"get_rules", "get_state", "wait"}) {
        send("1", tool, std::string{tool} == "wait" ? R"({"timeout_s":0})" : "{}");
    }
    send("2", "get_state", R"({"full":true})");
    for (const std::string& line : replies) {
        EXPECT_EQ(line.find(token), std::string::npos);
    }
}

TEST_F(Agent_server_test, after_the_host_has_closed_the_game_every_tool_still_answers)
{
    ASSERT_NO_FATAL_FAILURE(join_bot_and_start());
    host.close();
    ASSERT_TRUE(run_until([this]() -> bool { return server->get_connection().get_state() == Connection_state::ended; }));
    replies.clear();
    send("1", "wait", R"({"timeout_s":30})"); // returns at once
    send("2", "get_state");
    send("3", "get_moves", R"({"unit":"u1"})");
    send("4", "command", R"({"commands":["end_round"]})");
    send("5", "note", R"({"text":"x"})");
    send("6", "get_rules");
    ASSERT_EQ(replies.size(), 6u);
    EXPECT_NE(text_of(find("1")).find("NO CONNECTION"), std::string::npos) << text_of(find("1"));
    EXPECT_NE(text_of(find("2")).find("NO CONNECTION"), std::string::npos) << text_of(find("2"));
    EXPECT_NE(text_of(find("2")).find("GAME") == std::string::npos ? text_of(find("2")).find("turn") : 0, std::string::npos); // the last view
    EXPECT_TRUE(find("4")["result"]["isError"].get<bool>());
    EXPECT_TRUE(find("5")["result"]["isError"].get<bool>());
    EXPECT_FALSE(find("6")["result"]["isError"].get<bool>());
    EXPECT_TRUE(Rejoin_store{directory}.get_tickets().empty()); // nothing to come back to
}

} // namespace hextiles::test
