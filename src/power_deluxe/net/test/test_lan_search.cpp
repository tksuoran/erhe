#include "lan_search.hpp"
#include "session_fixture.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <string>

using namespace power_deluxe;
using namespace power_deluxe::test;

namespace {

constexpr int search_port = 47331;

[[nodiscard]] auto make_notice() -> Lobby_notice
{
    return Lobby_notice{.id = 0xfedcba9876543210u, .version = protocol_version, .port = 34567, .name = "Ann {1}", .player_count = 1, .player_limit = 4, .turn = 0};
}

}

class Lan_lobby : public Session_fixture
{
};

TEST(Lan_search, the_port_of_the_variable)
{
    EXPECT_EQ(make_search_port(nullptr), default_search_port);
    EXPECT_EQ(make_search_port("4711"),  4711);
    for (const char* const off : {"0", "", "x", "12x", "-1", "65536"}) {
        EXPECT_EQ(make_search_port(off), 0) << off;
    }
}

TEST(Lan_search, a_notice_is_read_back_and_a_bad_one_is_not)
{
    EXPECT_EQ(decode_lobby_notice(encode_lobby_notice(make_notice())), make_notice());
    Lobby_notice wrong = make_notice();
    wrong.port = 0;
    EXPECT_FALSE(decode_lobby_notice(encode_lobby_notice(wrong)).has_value());
    wrong = make_notice();
    wrong.player_limit = max_player_count + 1;
    EXPECT_FALSE(decode_lobby_notice(encode_lobby_notice(wrong)).has_value());
    wrong = make_notice();
    wrong.name = " ";
    EXPECT_FALSE(decode_lobby_notice(encode_lobby_notice(wrong)).has_value());
    for (const std::string& text : {std::string{}, std::string{"{}"}, std::string{"[1]"}, std::string{"7"}, std::string(1200, '['), std::string{"{\"power_deluxe_lobby\": \"x\"}"}}) {
        EXPECT_FALSE(decode_lobby_notice(text).has_value()) << text;
    }
}

TEST_F(Lan_lobby, an_open_lobby_is_found_until_it_is_silent)
{
    open(Host_settings{});
    Lan_beacon beacon;
    beacon.open("127.0.0.1", search_port);
    Lan_search search;
    search.start("127.0.0.1", search_port);
    ASSERT_TRUE(search.is_active());

    ASSERT_TRUE(
        poll_until(
            [&]() -> bool {
                static_cast<void>(search.poll(clock));
                beacon.poll(host, port);
                return !search.get_lobbies().empty();
            }
        )
    );
    ASSERT_EQ(search.get_lobbies().size(), 1u);
    const Found_lobby lobby = search.get_lobbies().front();
    EXPECT_EQ(lobby.address,             "127.0.0.1");
    EXPECT_EQ(lobby.notice.port,         port);
    EXPECT_EQ(lobby.notice.name,         host.get_lobby().player_names.front());
    EXPECT_EQ(lobby.notice.player_count, 1);
    beacon.close();
    for (int i = 0; i < 600; ++i) { // frames alone are no silence
        clock.begin_frame();
        static_cast<void>(search.poll(clock));
    }
    advance_clock(std::chrono::seconds{6});
    static_cast<void>(search.poll(clock));
    EXPECT_EQ(search.get_lobbies().size(), 1u);
    advance_clock(std::chrono::seconds{2});
    EXPECT_TRUE(search.poll(clock));
    EXPECT_TRUE(search.get_lobbies().empty());
    search.stop();
    EXPECT_FALSE(search.is_active());
}
