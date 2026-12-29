#include "network_game_fixture.hpp"

#include "game_recording.hpp"
#include "name_text.hpp"
#include "recording_file.hpp"

#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace power_deluxe::test {

namespace {

constexpr int c_all = no_player;

[[nodiscard]] auto get_texts(const Session& session) -> std::vector<std::string>
{
    std::vector<std::string> texts;
    for (const Player_message& message : session.get_messages()) {
        texts.push_back(message.text);
    }
    return texts;
}

}

// Rule R20. The host is player 0, client i is player i + 1 and the raw client the last one.
class Messages : public Network_game
{
protected:
    void SetUp() override
    {
        directory = std::filesystem::temp_directory_path() / ("power_deluxe_messages_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        open(Host_settings{.recording_directory = directory});
    }

    void TearDown() override
    {
        host.close();
        std::filesystem::remove_all(directory);
    }

    void start_with_raw()
    {
        ASSERT_NO_FATAL_FAILURE(start_game(make_fast_parameters(1), 2, Raw_player::last));
        for (Session* const session : sessions) {
            session->set_message_result_handler([this](uint32_t, const Message_result result) -> void { answers.push_back(result); });
        }
    }

    [[nodiscard]] auto tell(const int player, const int receiver, const std::string& text) -> Message_result
    {
        answers.clear();
        EXPECT_NE(sessions[player]->send_message(receiver, text), no_request);
        EXPECT_TRUE(poll_until([this]() -> bool { return !answers.empty(); }));
        return answers.empty() ? Message_result::bad_text : answers.front();
    }

    // Past every check of Client_session
    [[nodiscard]] auto tell_raw(const int receiver, const std::string& text) -> Message_result
    {
        raw->received.clear();
        raw->send(encode(Send_message_message{.request = 9, .receiver = receiver, .text = text}));
        std::optional<Message_result> result;
        EXPECT_TRUE(
            poll_until(
                [this, &result]() -> bool {
                    for (const std::string& received : raw->received) {
                        const std::optional<Host_message> message = decode_host_message(received);
                        if (message.has_value() && std::holds_alternative<Message_result_message>(message.value())) {
                            result = std::get<Message_result_message>(message.value()).result;
                        }
                    }
                    return result.has_value();
                }
            )
        );
        return result.value_or(Message_result::ok);
    }

    std::filesystem::path       directory;
    std::vector<Message_result> answers;
};

TEST(Message_text, what_is_valid)
{
    EXPECT_TRUE (is_valid_player_message("Peace?"));
    EXPECT_TRUE (is_valid_player_message("%s %n ##id ###x")) << "shown as text, never as a format";
    EXPECT_FALSE(is_valid_player_message(""));
    EXPECT_FALSE(is_valid_player_message("   "));
    EXPECT_FALSE(is_valid_player_message("two\nlines"));
    EXPECT_FALSE(is_valid_player_message(std::string_view{"a\0b", 3}));
    EXPECT_FALSE(is_valid_player_message("\x1b[31m"));
    EXPECT_FALSE(is_valid_player_message("\xc3"));
    EXPECT_FALSE(is_valid_player_message("\xed\xa0\x80")) << "a surrogate";
    std::string wide;
    for (int i = 0; i < max_message_characters; ++i) {
        wide += "\xe2\x82\xac";
    }
    EXPECT_TRUE (is_valid_player_message(wide)) << "characters count, not bytes";
    EXPECT_FALSE(is_valid_player_message(wide + "x"));
}

TEST_F(Messages, one_to_one_is_for_the_two_and_one_to_all_for_everyone)
{
    ASSERT_NO_FATAL_FAILURE(start_with_raw());
    EXPECT_EQ(tell(1, 2, "SECRET plan"), Message_result::ok) << "outside its own turn";
    EXPECT_EQ(tell(0, 1, "From the host"), Message_result::ok);
    EXPECT_EQ(tell(2, c_all, "Hello all"), Message_result::ok);
    ASSERT_TRUE(poll_until([this]() -> bool { return (host.get_messages().size() == 2) && (clients[0]->get_messages().size() == 3) && (clients[1]->get_messages().size() == 2); }));
    EXPECT_EQ(get_texts(host),        (std::vector<std::string>{"From the host", "Hello all"}));
    EXPECT_EQ(get_texts(*clients[0]), (std::vector<std::string>{"SECRET plan", "From the host", "Hello all"}));
    EXPECT_EQ(get_texts(*clients[1]), (std::vector<std::string>{"SECRET plan", "Hello all"}));
    EXPECT_EQ(clients[1]->get_messages()[1], (Player_message{.number = 2, .sender = 2, .receiver = c_all, .turn = 1, .text = "Hello all"})) << "numbers tell nothing of the messages of others";

    // The last player gets the one to all and not a byte of the others
    ASSERT_TRUE(poll_until([this]() -> bool { return raw->received.back().find("Hello all") != std::string::npos; }));
    for (const std::string& text : raw->received) {
        EXPECT_EQ(text.find("SECRET"), std::string::npos);
        EXPECT_EQ(text.find("From the host"), std::string::npos);
    }
    // They change nothing of the game
    ASSERT_TRUE(have_all_views({}));
    ASSERT_NO_FATAL_FAILURE(play(End_round_command{}));
}

TEST_F(Messages, the_host_refuses_with_a_reason_and_records_nothing)
{
    ASSERT_NO_FATAL_FAILURE(start_with_raw());
    EXPECT_EQ(clients[0]->send_message(0, ""), no_request) << "a client does not send what is not valid";
    EXPECT_EQ(tell_raw(0,  ""),                        Message_result::bad_text);
    EXPECT_EQ(tell_raw(0,  "a\nb"),                    Message_result::bad_text);
    EXPECT_EQ(tell_raw(0,  std::string(201, 'x')),     Message_result::bad_text);
    EXPECT_EQ(tell_raw(3,  "to myself"),               Message_result::bad_receiver);
    EXPECT_EQ(tell_raw(4,  "to nobody"),               Message_result::bad_receiver);
    EXPECT_EQ(tell_raw(-2, "to nobody"),               Message_result::bad_receiver);
    EXPECT_TRUE(host.get_messages().empty());
    EXPECT_EQ(tell_raw(0,  "%s%n \"quoted\""),         Message_result::ok);
    EXPECT_EQ(get_texts(host), std::vector<std::string>{"%s%n \"quoted\""});

    // Bytes that are no UTF-8 are no message of the protocol
    raw->send("{\"type\":\"send_message\",\"request\":1,\"receiver\":0,\"text\":\"\xff\"}");
    ASSERT_TRUE(poll_until([this]() -> bool { return raw->is_closed(); }));
    EXPECT_EQ(raw->get_refusal(), Refusal_reason::bad_message);
    EXPECT_EQ(host.get_messages().size(), 1u);
}

TEST_F(Messages, ten_in_a_turn_for_each_player)
{
    ASSERT_NO_FATAL_FAILURE(start_with_raw());
    for (int i = 0; i < max_turn_message_count; ++i) {
        ASSERT_EQ(tell(1, 0, "spam"), Message_result::ok);
    }
    EXPECT_EQ(tell(1, 0, "too many"), Message_result::turn_limit);
    EXPECT_EQ(tell(1, 2, "too many"), Message_result::turn_limit) << "whoever gets them";
    EXPECT_EQ(tell(2, 0, "mine"), Message_result::ok) << "each player has its own";
    ASSERT_NO_FATAL_FAILURE(play(End_round_command{}));
    EXPECT_EQ(tell(1, 0, "again"), Message_result::ok);
    EXPECT_EQ(host.get_messages().size(), static_cast<std::size_t>(max_turn_message_count) + 2);
}

TEST_F(Messages, one_who_was_away_gets_them_and_so_does_one_who_is_out)
{
    ASSERT_NO_FATAL_FAILURE(start_with_raw());
    ASSERT_EQ(tell(0, 1, "before"), Message_result::ok);
    const std::string token = clients[0]->get_token();
    clients[0]->close();
    set_session(1, nullptr);
    ASSERT_TRUE(poll_until([this]() -> bool { return host.is_away(1); }));
    ASSERT_EQ(tell(2, 0, "not for player 1"), Message_result::ok);
    ASSERT_EQ(tell(2, 1, "while you were away"), Message_result::ok);
    Client_session& back = add_rejoin(token);
    ASSERT_TRUE(poll_until([&back]() -> bool { return back.get_messages().size() == 2; }));
    EXPECT_EQ(get_texts(back), (std::vector<std::string>{"before", "while you were away"}));
    EXPECT_EQ(back.get_messages()[1].number, 2);
    ASSERT_EQ(tell(0, 1, "after"), Message_result::ok);
    ASSERT_TRUE(poll_until([&back]() -> bool { return back.get_messages().size() == 3; }));
    EXPECT_EQ(back.get_messages()[2].number, 3);

    ASSERT_NO_FATAL_FAILURE(set_session(1, &back));
    ASSERT_TRUE(poll_until([this]() -> bool { return has_true_view(1); }));
    ASSERT_NO_FATAL_FAILURE(play(2, Resign_command{}));
    EXPECT_EQ(tell(2, 0, "I am out"), Message_result::ok);
    EXPECT_EQ(tell(0, 2, "I know"),   Message_result::ok);
}

TEST_F(Messages, the_file_has_all_of_them_and_the_state_none)
{
    ASSERT_NO_FATAL_FAILURE(start_with_raw());
    ASSERT_EQ(tell(1, 2, "one"), Message_result::ok);
    ASSERT_NO_FATAL_FAILURE(play(End_round_command{}));
    ASSERT_EQ(tell(0, c_all, "two"), Message_result::ok);
    const std::filesystem::path path = host.get_recording_path();
    host.close();
    const Recording_result result = read_recording_file(get_shared_tiles(), path);
    ASSERT_EQ(result.recording_status, Recording_status::ok) << result.message;
    EXPECT_EQ(
        result.recording->messages,
        (std::vector<Recorded_message>{{.player = 1, .receiver = 2, .position = 0, .text = "one"}, {.player = 0, .receiver = c_all, .position = 1, .text = "two"}})
    );
    EXPECT_EQ(result.recording->commands.size(), 1u);
    EXPECT_EQ(read_recording_summary(get_shared_tiles(), path).recording_status, Recording_status::ok);
}

TEST_F(Messages, a_client_takes_only_messages_that_it_can_have)
{
    ASSERT_NO_FATAL_FAILURE(start_with_raw());
    EXPECT_FALSE(decode_host_message(encode(Player_messages_message{.messages = {Player_message{.number = 1, .sender = 0, .text = "a\nb"}}})).has_value());
    EXPECT_FALSE(decode_host_message(encode(Player_messages_message{.messages = {Player_message{.number = 1, .sender = 7, .text = "a"}}})).has_value());
    EXPECT_FALSE(decode_host_message(encode(Player_messages_message{.messages = {Player_message{.number = 0, .sender = 0, .text = "a"}}})).has_value());
    EXPECT_TRUE (decode_host_message(encode(Player_messages_message{.messages = {Player_message{.number = 1, .sender = 0, .text = "a"}}})).has_value());
}

} // namespace power_deluxe::test
