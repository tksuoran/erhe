#include "agent_tools.hpp"
#include "game_fixture.hpp"
#include "player_view.hpp"
#include "rules_session.hpp"
#include "session_fixture.hpp"

#include <algorithm>
#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace hextiles::test {

class Command_batch_test : public Game_fixture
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

TEST_F(Command_batch_test, commands_run_in_order_until_one_is_refused)
{
    const std::string text = run({"produce u1 Infantry", "move u2 S S", "move u2 S", "rename u1 Rome", "end_round"});
    EXPECT_TRUE(text.starts_with("1 ok\n2 ok\n3 REFUSED 'move u2 S' not_enough_move_points: u2 has 0 of 30, Plain2 at 0,7 costs 15.")) << text;
    EXPECT_TRUE(has(text, "\n4-5 not carried out\n")) << text;
    EXPECT_EQ(session->commands.size(), 4u); // two steps
    EXPECT_EQ(state.find_unit(infantry[0])->location, (Tile_coordinate{0, 6}));
    EXPECT_EQ(state.find_unit(cities[0])->production, infantry_unit_type);
    EXPECT_TRUE(state.find_unit(cities[0])->name.empty());
    EXPECT_EQ(state.current_player, 0);
    EXPECT_TRUE(has(text, "u2 Infantry 0,6 mp0/30")) << text; // the changes
    EXPECT_FALSE(has(text, "PLAYERS")) << text;
}

TEST_F(Command_batch_test, a_late_step_tells_how_far_it_came)
{
    const std::string text = run({"move u2 S S S"});
    EXPECT_TRUE(has(text, "1 REFUSED 'move u2 S S S' step 3, 2 steps were made: not_enough_move_points")) << text;
}

TEST_F(Command_batch_test, an_attack_ends_the_steps_and_the_batch_goes_on)
{
    static_cast<void>(add(1, 8, {0, 5}));
    connect();
    const std::string text = run({"move u2 S S", "produce u1 Settler"});
    EXPECT_EQ(session->commands.size(), 2u) << text;
    if (state.find_unit(infantry[0]) != nullptr) {
        EXPECT_TRUE(has(text, "1 ok: attacked 0,5, u2 stays at 0,4; the last 1 steps were not made\n2 ok\n")) << text;
    } else {
        EXPECT_TRUE(has(text, "1 ok: u2 is lost; the last 1 steps were not made\n2 ok\n")) << text;
    }
    EXPECT_TRUE(has(text, "Your u2 Infantry at 0,4 attacked P2 at 0,5.")) << text;
}

// Player_control drives the order from the handlers of the session: whoever polls the session keeps it going
TEST_F(Command_batch_test, a_goto_goes_on_in_the_next_rounds_when_nobody_asks)
{
    for (const Tile_coordinate position : {Tile_coordinate{0, 8}, Tile_coordinate{0, 9}}) {
        state.known_terrain[0].learn(position, state.map.get_terrain_tile(position));
    }
    state.map.hex_circle({0, 6}, 0, 4, [this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); });
    connect();
    const std::string first = run({"goto u2 0,9", "end_round"});
    EXPECT_TRUE(first.starts_with("1 ok: at 0,6, 3 hexes to go, 2 more rounds\n2 ok\n")) << first;
    EXPECT_TRUE(has(first, "P2 plays")) << first;
    EXPECT_FALSE(tools.is_wait_over());

    for (int round = 0; (round < 5) && (state.find_unit(infantry[0])->location != Tile_coordinate{0, 9}); ++round) {
        end_turn_of_other();
        ASSERT_NO_FATAL_FAILURE(poll()); // nobody calls a tool
        EXPECT_TRUE(tools.is_wait_over());
        if (state.find_unit(infantry[0])->location != Tile_coordinate{0, 9}) {
            std::vector<Game_event> round_events;
            ASSERT_EQ(execute(get_tiles(), state, 0, End_round_command{}, round_events), Command_result::ok); // the host, for a player that is too slow
            session->show(round_events);
        }
    }
    EXPECT_EQ(state.find_unit(infantry[0])->location, (Tile_coordinate{0, 9}));
    EXPECT_EQ(state.turn, 7);
    const std::string text = tools.get_state(State_detail::changes).text;
    EXPECT_TRUE(has(text, "Your u2 arrived at 0,9.")) << text;
    EXPECT_TRUE(has(text, "u2 Infantry 0,9 mp15/30")) << text;
}

TEST_F(Command_batch_test, a_goto_that_stops_tells_why)
{
    state.find_unit(infantry[0])->move_points = 15;
    connect();
    std::string text = run({"goto u2 0,6", "end_round"});
    EXPECT_TRUE(has(text, "1 ok: at 0,5, 1 hexes to go, 1 more rounds")) << text;
    static_cast<void>(add(1, infantry_unit_type, {1, 5}));
    end_turn_of_other();
    ASSERT_NO_FATAL_FAILURE(poll());
    text = tools.get_state(State_detail::changes).text;
    EXPECT_TRUE(has(text, "Your u2 gave up its goto 0,6 at 0,5: an enemy is next to it.")) << text;
    EXPECT_TRUE(has(text, "YOUR UNITS new or changed\nu2 Infantry 0,5\n")) << text; // no goto any more, and full mp

    text = run({"goto u2 15,15"});
    EXPECT_TRUE(has(text, "REFUSED 'goto u2 15,15' hex_not_explored: u2 to 15,15.")) << text;
    text = run({"goto u2 1,5"});
    EXPECT_TRUE(has(text, "enemy_in_hex")) << text;
}

TEST_F(Command_batch_test, a_command_after_the_end_of_the_turn_is_not_sent)
{
    std::string text = run({"end_round", "move u2 S"});
    EXPECT_TRUE(text.starts_with("1 ok\n2 REFUSED 'move u2 S' turn_over: Your turn ended before this command")) << text;
    EXPECT_EQ(session->commands.size(), 1u);
    text = run({"move u2 S", "end_round"});
    EXPECT_TRUE(text.starts_with("1 REFUSED 'move u2 S' not_your_turn: ")) << text;
    EXPECT_TRUE(has(text, "\n2 not carried out\n")) << text;
    EXPECT_EQ(session->commands.size(), 1u);
}

// The next own turn can begin before the batch looks again: the rest was meant for the last one
TEST_F(Command_batch_test, the_rest_of_a_batch_does_not_run_in_a_later_turn)
{
    tools.start_commands(std::vector<std::string>{"end_round", "move u2 S"});
    session->answer();
    end_turn_of_other();
    ASSERT_TRUE(tools.get_control().is_own_turn());
    tools.update();
    const std::optional<Tool_result> result = tools.take_command_result();
    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(has(result->text, "turn_over")) << result->text;
    EXPECT_EQ(session->commands.size(), 1u);
}

TEST_F(Command_batch_test, a_batch_goes_on_in_the_next_round_of_the_same_turn)
{
    state.turn = 1; // 12 rounds
    connect();
    const std::string text = run({"move u2 S S", "end_round", "move u2 S S", "end_round"});
    EXPECT_TRUE(text.starts_with("1 ok\n2 ok\n3 ok\n4 ok\nturn 1 round 3 of 12: YOUR TURN")) << text;
    EXPECT_EQ(state.find_unit(infantry[0])->location, (Tile_coordinate{0, 8}));
}

// A command that the host gets after it ended the turn
TEST_F(Command_batch_test, the_answer_of_a_host_that_ended_the_turn)
{
    std::vector<Game_event> round_events;
    ASSERT_EQ(execute(get_tiles(), state, 0, End_round_command{}, round_events), Command_result::ok);
    tools.start_commands(std::vector<std::string>{"move u2 S", "end_round"}); // the view is still the one before
    session->show(round_events);
    poll();
    const std::optional<Tool_result> result = tools.take_command_result();
    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(result->text.starts_with("1 REFUSED 'move u2 S' not_current_player: ")) << result->text;
    EXPECT_TRUE(has(result->text, "P2 plays")) << result->text;
}

// The same for a step of an order, which is no reason to forget the order
TEST_F(Command_batch_test, an_order_survives_the_end_of_the_turn_by_the_host)
{
    tools.start_commands(std::vector<std::string>{"goto u2 0,6", "end_round"});
    std::vector<Game_event> round_events;
    session->before_command = [this, &round_events]() -> void {
        session->before_command = {};
        ASSERT_EQ(execute(get_tiles(), state, 0, End_round_command{}, round_events), Command_result::ok);
    };
    session->answer(); // to the first step; the second one comes too late
    ASSERT_TRUE(session->has_command());
    session->show(round_events);
    poll();
    const std::optional<Tool_result> result = tools.take_command_result();
    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(result->text.starts_with("1 ok: at 0,5, 1 hexes to go, 1 more rounds\n2 REFUSED 'end_round' turn_over: ")) << result->text;
    EXPECT_TRUE(tools.get_control().get_orders().get_move_to(infantry[0]).has_value());
    end_turn_of_other();
    poll();
    EXPECT_EQ(state.find_unit(infantry[0])->location, (Tile_coordinate{0, 6}));
}

TEST_F(Command_batch_test, a_lost_connection_ends_the_batch)
{
    tools.start_commands(std::vector<std::string>{"move u2 S", "move u2 S", "end_round"});
    session->close();
    tools.update();
    std::optional<Tool_result> result = tools.take_command_result();
    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(result->text.starts_with("1 REFUSED 'move u2 S' connection_lost: ")) << result->text;
    EXPECT_TRUE(has(result->text, "\n2-3 not carried out\nNOT CONNECTED")) << result->text;
    EXPECT_TRUE(tools.is_wait_over());

    EXPECT_TRUE(run({"end_round"}).starts_with("1 REFUSED 'end_round' not_connected: "));
    connect();
    tools.start_commands(std::vector<std::string>{"end_round"});
    session->answer();
    tools.update();
    result = tools.take_command_result();
    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(result->text.starts_with("1 ok\n")) << result->text;
}

TEST_F(Command_batch_test, a_new_session_ends_the_batch_and_tells_that_the_orders_are_gone)
{
    tools.start_commands(std::vector<std::string>{"goto u2 0,6", "end_round"});
    ASSERT_TRUE(session->has_command());
    tools.set_session(nullptr);
    session.emplace(state);
    tools.set_session(&session.value());
    const std::optional<Tool_result> result = tools.take_command_result(); // before the first view
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->text.find("1 REFUSED 'goto u2 0,6' connection_lost: "), 0u) << result->text;
    EXPECT_FALSE(tools.is_wait_over());
    EXPECT_EQ(tools.get_state(State_detail::changes).status, Tool_status::error);
    session->report();
    const std::string text = tools.get_state(State_detail::changes).text;
    EXPECT_TRUE(has(text, "All goto orders are gone")) << text;
    EXPECT_TRUE(has(text, "PLAYERS")) << text; // everything
}

TEST_F(Command_batch_test, the_end_of_the_game_ends_the_batch)
{
    const std::string text = run({"resign", "end_round"});
    EXPECT_TRUE(text.starts_with("1 ok\n2 REFUSED 'end_round' game_over: ")) << text;
    EXPECT_TRUE(has(text, "GAME OVER, P2 won")) << text;
    EXPECT_TRUE(tools.is_wait_over());
}

TEST_F(Command_batch_test, resign_is_possible_outside_the_own_turn)
{
    static_cast<void>(run({"end_round"}));
    EXPECT_TRUE(run({"resign"}).starts_with("1 ok\n"));
    EXPECT_EQ(state.winner, 1);
}

TEST_F(Command_batch_test, every_wrong_command_has_its_error)
{
    static_cast<void>(add(1, infantry_unit_type, {0, 6}));
    connect();
    class Case
    {
    public:
        const char* command;
        const char* error;
    };
    for (const Case& entry : {
        Case{"",                    "unknown_command"},
        Case{"fly u2 N",            "unknown_command"},
        Case{"Move u2 N",           "unknown_command"},
        Case{"move u2",             "missing_argument: the form is move <unit> <direction>"},
        Case{"end_round now",       "extra_argument"},
        Case{"goto u2 3,4 5,6",     "extra_argument"},
        Case{"move 2 N",            "bad_unit: '2'"},
        Case{"move u99 N",          "unknown_unit: u99"},
        Case{"move u5 N",           "enemy_unit: u5 belongs to P2"},
        Case{"move u2 N E",         "bad_direction: 'E'"},
        Case{"goto u2 north",       "bad_hex: 'north'"},
        Case{"goto u2 20,4",        "hex_not_on_map: 20,4 on a map of 20x16"},
        Case{"goto u2 0,4",         "already_there"},
        Case{"goto u1 1,4",         "city_can_not_move"},
        Case{"produce u1 Tank",     "unknown_type: 'Tank'"},
        Case{"produce u1 a",        "ambiguous_type: 'a'"},
        Case{"produce u1 City4",    "unknown_type"},
        Case{"produce u2 Infantry", "not_a_city"},
        Case{"produce u1 H_Panzer", "technology_too_low: H_Panzer needs 45, you have 33"},
        Case{"rename u1 a\nb",      "bad_name: 'a?b'"},
        Case{"rename u1 123456789012345678901234567890123", "bad_name: 33 bytes"},
        Case{"capture u2",          "city_already_here"},
        Case{"fire u2 0,6",         "no_ranged_attack"},
        Case{"unload u2 N",         "unit_not_carried"},
        Case{"load u2 u2",          "not_cargo_of_carrier"}
    }) {
        const std::string text = run({entry.command});
        EXPECT_TRUE(text.starts_with("1 REFUSED ")) << text;
        EXPECT_TRUE(has(text, std::string{" "} + entry.error)) << text;
        EXPECT_EQ(std::count(text.begin(), text.end(), '\n') > 1, true);
    }
    EXPECT_EQ(state.current_player, 0);

    tools.start_commands({});
    EXPECT_EQ(tools.take_command_result()->status, Tool_status::error);
    tools.start_commands(std::vector<std::string>(max_batch_size + 1, "end_round"));
    EXPECT_TRUE(has(tools.take_command_result()->text, "too_many_commands: 101 of at most 100")) ;
    EXPECT_EQ(state.current_player, 0);
}

TEST_F(Command_batch_test, names_come_with_and_without_quotes)
{
    EXPECT_TRUE(run({"rename u1 New York"}).starts_with("1 ok\n"));
    EXPECT_EQ(state.find_unit(cities[0])->name, "New York");
    EXPECT_TRUE(run({"rename u1 \"Rome\""}).starts_with("1 ok\n"));
    EXPECT_EQ(state.find_unit(cities[0])->name, "Rome");
}

TEST_F(Command_batch_test, cargo_is_loaded_and_unloaded)
{
    constexpr unit_t transport = 21;
    const unit_id_t  ship      = add(0, transport, {0, 5});
    connect();
    const std::string id = "u" + std::to_string(ship);
    std::string text = run({"load " + id + " u2", "move u2 N"});
    EXPECT_TRUE(text.starts_with("1 ok\n2 REFUSED 'move u2 N' unit_is_carried: u2 is in " + id)) << text;
    EXPECT_TRUE(has(text, "u2 Infantry 0,5 in " + id)) << text;
    text = run({"unload u2 S S"});
    EXPECT_TRUE(text.starts_with("1 ok\n")) << text;
    EXPECT_EQ(state.find_unit(infantry[0])->location, (Tile_coordinate{0, 7}));
}

// The same over the network, where several messages can arrive in one poll
class Network_batch_test : public Session_fixture
{
};

TEST_F(Network_batch_test, an_agent_plays_its_turn_and_the_host_ends_the_next_one)
{
    Agent_tools tools{get_tiles()};
    add_client("Agent", Seat_kind::agent);
    ASSERT_TRUE(poll_until([this]() -> bool { return host.get_lobby().player_names.size() == 2; }));
    tools.set_session(clients[0].get());
    EXPECT_EQ(tools.get_rules().status, Tool_status::error);
    Game_parameters parameters = make_random_game_parameters(1, Start::with_city);
    parameters.protection_turn_count = 0;
    start(make_random_game_map(Start::with_city), parameters);

    const auto poll_tools = [this, &tools](const std::function<bool()>& condition) -> bool {
        return poll_until([&tools, &condition]() -> bool { tools.update(); return condition(); });
    };
    static_cast<void>(host.send_command(End_round_command{}));
    ASSERT_TRUE(poll_tools([&tools]() -> bool { return tools.is_wait_over(); }));
    const std::string state_text = tools.get_state(State_detail::changes).text;
    EXPECT_NE(state_text.find("YOUR TURN, "), std::string::npos) << state_text;
    EXPECT_NE(state_text.find(" s left"), std::string::npos) << state_text;

    std::string city;
    for (const Unit& unit : tools.get_control().get_view()->own_units) {
        city = is_city(get_tiles(), unit) ? "u" + std::to_string(unit.id) : city;
    }
    tools.start_commands(std::vector<std::string>{"produce " + city + " Infantry", "end_round"});
    std::optional<Tool_result> result;
    ASSERT_TRUE(poll_tools([&tools, &result]() -> bool { result = tools.take_command_result(); return result.has_value(); }));
    EXPECT_TRUE(result->text.starts_with("1 ok\n2 ok\n")) << result->text;

    static_cast<void>(host.send_command(End_round_command{}));
    ASSERT_TRUE(poll_tools([&tools]() -> bool { return tools.is_wait_over(); }));
    advance_clock(std::chrono::seconds{61});
    ASSERT_TRUE(poll_tools([&tools]() -> bool { return !tools.get_control().is_own_turn(); }));
    tools.start_commands(std::vector<std::string>{"end_round"});
    result = tools.take_command_result();
    ASSERT_TRUE(result.has_value());
    EXPECT_NE(result->text.find("not_your_turn"), std::string::npos) << result->text;
    tools.set_session(nullptr);
}

} // namespace hextiles::test
