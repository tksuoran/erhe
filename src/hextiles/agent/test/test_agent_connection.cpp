#include "agent_connection.hpp"
#include "agent_settings.hpp"

#include <gtest/gtest.h>

#include <set>

namespace hextiles::test {

TEST(Agent_connection, the_time_between_tries_grows_to_a_limit)
{
    std::chrono::milliseconds before{0};
    for (int attempt = 1; attempt <= 12; ++attempt) {
        const std::chrono::milliseconds delay = get_retry_delay(attempt);
        EXPECT_GE(delay, before) << attempt;
        EXPECT_LE(delay, std::chrono::seconds{10}) << attempt;
        before = delay;
    }
    EXPECT_LT(get_retry_delay(1), get_retry_delay(3));
    EXPECT_EQ(get_retry_delay(12), std::chrono::seconds{10});
    EXPECT_EQ(get_retry_delay(0), get_retry_delay(1));
}

TEST(Agent_connection, what_to_do_after_each_end)
{
    constexpr Game_phase not_started = Game_phase::not_started;
    constexpr Game_phase running     = Game_phase::running;
    constexpr Entry_kind join        = Entry_kind::join;
    constexpr Entry_kind rejoin      = Entry_kind::rejoin;
    const auto decide = [](const Game_phase phase, const Entry_kind entry, const Session_end end, const Refusal_reason refusal = Refusal_reason::unknown) -> Next_step {
        return decide_next_step(phase, entry, end, refusal);
    };
    // A host that is not there yet, or a connection that broke
    EXPECT_EQ(decide(not_started, join, Session_end::connect_failed), Next_step::retry_same);
    EXPECT_EQ(decide(not_started, rejoin, Session_end::connect_failed), Next_step::rejoin);
    EXPECT_EQ(decide(running, join, Session_end::connection_lost), Next_step::rejoin);
    EXPECT_EQ(decide(Game_phase::over, join, Session_end::connection_lost), Next_step::stop); // the game is over
    EXPECT_EQ(decide(running, join, Session_end::closed_by_host), Next_step::rejoin); // a host that stopped
    // The ticket is not valid, or the host ends the game
    for (const Refusal_reason reason : {Refusal_reason::bad_token, Refusal_reason::game_ended}) {
        EXPECT_EQ(decide(not_started, rejoin, Session_end::refused, reason), Next_step::join_new);
        EXPECT_EQ(decide(not_started, join, Session_end::refused, reason), Next_step::stop);
        EXPECT_EQ(decide(running, rejoin, Session_end::refused, reason), Next_step::stop);
    }
    // A refusal that a new try does not change
    for (const Refusal_reason reason : {Refusal_reason::wrong_version, Refusal_reason::wrong_definitions, Refusal_reason::name_taken, Refusal_reason::game_full,
                                        Refusal_reason::game_running, Refusal_reason::bad_name, Refusal_reason::replaced, Refusal_reason::already_joined}) {
        EXPECT_EQ(decide(not_started, join, Session_end::refused, reason), Next_step::stop) << c_str(reason);
        EXPECT_EQ(decide(not_started, rejoin, Session_end::refused, reason), Next_step::stop) << c_str(reason);
    }
    EXPECT_EQ(decide(not_started, join, Session_end::refused, Refusal_reason::too_many_connections), Next_step::retry_same);
    EXPECT_EQ(decide(not_started, join, Session_end::bad_host), Next_step::stop);
}

TEST(Agent_connection, a_name_is_made_safe_for_a_path)
{
    EXPECT_EQ(make_path_name("Ann_1-b"), "Ann_1-b");
    const std::string a = make_path_name("a b");
    const std::string b = make_path_name("a_b");
    EXPECT_NE(a, b); // the changed one has a hash
    EXPECT_EQ(b, "a_b");
    for (const std::string& name : {std::string{"../../etc"}, std::string{"a/b\\c:d"}, std::string{"\xc3\xa4 x"}, std::string{""}, std::string(500, 'x')}) {
        const std::string path_name = make_path_name(name);
        EXPECT_EQ(path_name.find_first_of("/\\:."), std::string::npos) << name;
        EXPECT_FALSE(path_name.empty());
        EXPECT_LE(path_name.size(), 60u);
    }
    EXPECT_EQ(make_default_state_directory("Ann"), std::filesystem::path{"state"} / "hextiles" / "agents" / "Ann");
    EXPECT_EQ(make_log_path("Ann"), std::filesystem::path{"logs"} / "agent_Ann.txt");
}

} // namespace hextiles::test
