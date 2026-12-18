#pragma once

#include "agent_tools.hpp"
#include "game_fixture.hpp"
#include "rules_session.hpp"

#include <optional>
#include <string>
#include <vector>

namespace hextiles::test {

// An agent that plays the first of two players: a city u1 and an infantry u2 in it
class Agent_batch_fixture : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        state.turn = state.parameters.protection_turn_count + 1; // one round for each turn, and attacks
        connect();
    }

    void TearDown() override { tools.set_session(nullptr); }

    void connect()
    {
        tools.set_session(nullptr);
        session.emplace(state);
        tools.set_session(&session.value());
        session->report();
        static_cast<void>(tools.get_state(State_detail::full));
    }

    // What the process of the agent does: polls the session, whether anyone asks or not
    void poll()
    {
        for (int i = 0; (i < 1000) && session->has_command(); ++i) {
            session->answer();
            tools.update();
        }
        ASSERT_FALSE(session->has_command());
    }

    [[nodiscard]] auto run(const std::vector<std::string>& commands) -> std::string
    {
        tools.start_commands(commands);
        poll();
        const std::optional<Tool_result> result = tools.take_command_result();
        EXPECT_TRUE(result.has_value());
        return result.has_value() ? result->text : std::string{};
    }

    // The other player ends its turn, and the agent is told
    void end_turn_of_other()
    {
        std::vector<Game_event> other_events;
        ASSERT_EQ(execute(get_tiles(), state, 1, End_round_command{}, other_events), Command_result::ok);
        session->show(other_events);
    }

    [[nodiscard]] static auto has(const std::string& text, const std::string& part) -> bool { return text.find(part) != std::string::npos; }

    std::optional<Rules_session> session;
    Agent_tools                  tools{get_tiles()};
};

} // namespace hextiles::test
