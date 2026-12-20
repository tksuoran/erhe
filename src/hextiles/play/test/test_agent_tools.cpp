#include "agent_tools.hpp"
#include "battle_terrain.hpp"
#include "bot.hpp"
#include "game_fixture.hpp"
#include "game_recording.hpp"
#include "game_setup.hpp"
#include "player_view.hpp"
#include "recording_file.hpp"
#include "rules_session.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace hextiles::test {

class Agent_tools_test : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        state.turn = state.parameters.protection_turn_count + 1;
    }

    void TearDown() override { tools.set_session(nullptr); }

    void connect()
    {
        tools.set_session(nullptr);
        session.emplace(state);
        tools.set_session(&session.value());
        session->report();
    }

    [[nodiscard]] static auto has(const std::string& text, const std::string& part) -> bool { return text.find(part) != std::string::npos; }

    static constexpr unit_t      artillery{25};
    std::optional<Rules_session> session;
    Agent_tools                  tools;
};

TEST_F(Agent_tools_test, the_rules_name_every_type_that_can_be_produced)
{
    EXPECT_EQ(tools.get_rules().status, Tool_status::error); // no game yet
    connect();
    const Tool_result rules = tools.get_rules();
    const Agent_names names{get_tiles()};
    EXPECT_EQ(rules.status, Tool_status::ok);
    for (const unit_t type : collect_battle_types(get_tiles()).units) {
        EXPECT_TRUE(has(rules.text, "\n" + names.get_unit_type(type) + " tech")) << names.get_unit_type(type);
    }
    EXPECT_TRUE(has(rules.text, "\nInfantry tech0 6/5/4/3 hp5 mp30 td14 g Ground 1/5/2/1 5/5/8/8 c12 l10 v2/3 b(pF) h(mp20 a10 d15 v1/1)\n")) << rules.text;
    EXPECT_TRUE(has(rules.text, " v3/2 h(mp40 a20 d20 v1/1 range3) fuel70 ")) << rules.text; // the submarine
    EXPECT_TRUE(has(rules.text, "\nSwamp1 aAg 30 25 10 hg\n")) << rules.text;
    EXPECT_TRUE(has(rules.text, "2 players on 20x16 hexes"));
    EXPECT_TRUE(has(rules.text, "12 in turn 1, 8 in turn 2, then 1"));
    EXPECT_EQ(std::count_if(rules.text.begin(), rules.text.end(), [](const char c) -> bool { return (static_cast<unsigned char>(c) > 126u); }), 0);
    EXPECT_TRUE(has(rules.text, "its attack there is 6, and a City4 has defense 15 and hp 33, so a strike takes at most 2 hp, one of AntiTank with 12 up to 8.")) << rules.text;
    EXPECT_TRUE(has(rules.text, " Mech_Inf 8.8 (tech0), AntiTank 12 (tech22), Artillery 12 by fire (tech40), Bomber 14 (tech43), Heavy_AA 16 by fire (tech46), AtBomber 18 (tech66).")) << rules.text;
    EXPECT_LT(rules.text.size(), 14000u);
    GTEST_LOG_(INFO) << "get_rules has " << rules.text.size() << " bytes";
}

// Rule R19: the player learns its own number of cities and nothing of the others, until the end
TEST_F(Agent_tools_test, the_turn_limit_in_the_texts)
{
    state.turn = 5;
    connect();
    EXPECT_FALSE(has(tools.get_rules().text, "Turn limit"));
    EXPECT_FALSE(has(tools.get_state(State_detail::full).text, "Turn limit"));
    state.parameters.max_turn_count = 6;
    add(1, infantry_unit_type, {10, 8});
    connect();
    EXPECT_TRUE(has(tools.get_rules().text, " Turn limit: after turn 6 the player with the most cities wins, ")) << tools.get_rules().text;
    EXPECT_LT(tools.get_rules().text.size(), 14000u);
    EXPECT_TRUE(has(tools.get_state(State_detail::full).text, " Turn limit 6: 2 left with this one, you have 1 city.\n")) << tools.get_state(State_detail::full).text;
    state.turn = 7;
    connect();
    EXPECT_TRUE(has(tools.get_state(State_detail::full).text, " The turn limit 6 ended in a tie: ")) << tools.get_state(State_detail::full).text;
    ASSERT_EQ(execute(get_tiles(), state, 0, End_round_command{}, events), Command_result::ok);
    ASSERT_EQ(execute(get_tiles(), state, 1, End_round_command{}, events), Command_result::ok);
    connect();
    EXPECT_TRUE(has(tools.get_state(State_detail::full).text, "turn 7: GAME OVER, P2 won by the turn limit: P1 1 city 1 unit, P2 1 city 2 units\n")) << tools.get_state(State_detail::full).text;
}

TEST_F(Agent_tools_test, the_moves_of_a_unit)
{
    set_terrain({0, 5}, 8);                    // swamp, threat 25
    set_terrain({1, 5}, 1);                    // water
    set_terrain({2, 6}, find_city_terrain(2)); // free
    const unit_id_t enemy = add(1, infantry_unit_type, {0, 3});
    state.find_unit(infantry[0])->terrain_defense = 12;
    for (const Unit& unit : std::vector<Unit>{state.units}) {
        reveal_terrain(get_tiles(), state, unit);
    }
    state.map.hex_circle({0, 4}, 0, 3, [this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); });
    connect();
    const std::string text = tools.get_moves("u2").text;
    EXPECT_TRUE(text.starts_with("u2 Infantry at 0,4 on City4, hp5/5, xp10, mp30/30\n")) << text;
    EXPECT_TRUE(has(text, "\nN 0,3 Plain2 15: attack u" + std::to_string(enemy) + " Infantry P2: your 2 against 1: destroy all ")) << text; // the city fights too
    EXPECT_TRUE(has(text, "\nS 0,5 Swamp1 30: move, terrain takes 0-12 hp\n")) << text;
    EXPECT_TRUE(has(text, "\nSE 1,5 Water_d 20: no, terrain_not_passable\n")) << text;
    EXPECT_TRUE(has(text, "\n2,6 SE3 free: goto 2,6, ")) << text;
    EXPECT_TRUE(has(text, "\n0,3 N1 u" + std::to_string(enemy) + " Infantry P2: next to you\n")) << text;
    EXPECT_TRUE(has(text, "\nEXPLORE")) << text;
    EXPECT_FALSE(has(text, "FIRE")) << text;

    EXPECT_TRUE(has(tools.get_moves("7").text, "bad_unit: '7'"));
    EXPECT_TRUE(has(tools.get_moves("u77").text, "unknown_unit: u77"));
    EXPECT_TRUE(has(tools.get_moves("u" + std::to_string(enemy)).text, "enemy_unit"));
}

// The same numbers as the player at the window gets
TEST_F(Agent_tools_test, the_odds_are_those_of_the_calculator)
{
    const unit_id_t gun = add(0, artillery, {10, 10});
    static_cast<void>(add(0, infantry_unit_type, {10, 8}));
    static_cast<void>(add(1, 8, {10, 6}));
    static_cast<void>(add(1, infantry_unit_type, {10, 7}));
    connect();
    const std::string id   = "u" + std::to_string(gun);
    std::string       text = tools.get_moves(id).text;
    Attack_odds_calculator calculator{get_tiles()};
    Attack_odds            odds;
    ASSERT_TRUE(calculator.calculate(
        tools.get_control().get_known_state(), tools.get_control().get_enemy_memory(), *state.find_unit(gun), {10, 7}, Attack_kind::ranged, Command_result::ok, odds
    ));
    EXPECT_TRUE(has(text, "FIRE: range 2 to 8, shots left 3 of 3, ammo 18 of 18\n")) << text;
    EXPECT_TRUE(has(text, "\nfire " + id + " 10,7 N3: u")) << text;
    EXPECT_TRUE(has(text, "\nfire " + id + " 10,6 N4: u")) << text;
    EXPECT_TRUE(has(text, fmt::format("a shot destroys {:.0f}%, leaves hp{:.1f}/5", 100.0 * odds.defender_destroyed, odds.defender_left))) << text;

    state.turn = state.parameters.protection_turn_count;
    connect();
    text = tools.get_moves(id).text;
    EXPECT_TRUE(has(text, "not now: protection_in_force\nfire ")) << text;
}

TEST_F(Agent_tools_test, outside_the_own_turn_the_moves_are_those_of_the_next_round)
{
    state.find_unit(infantry[0])->move_points = 0;
    state.current_player = 1;
    connect();
    const std::string text = tools.get_moves("u2").text;
    EXPECT_TRUE(has(text, "mp30/30\nIt is not your turn.")) << text;
    EXPECT_TRUE(has(text, "\nN 0,3 Plain2 15: move\n")) << text;
}

TEST_F(Agent_tools_test, a_unit_that_lost_something_is_shown_the_way_to_rest)
{
    constexpr unit_t fighter = 10;
    const unit_id_t  plane   = add(0, fighter, {0, 7});
    const std::string id     = "u" + std::to_string(plane);
    connect();
    EXPECT_FALSE(has(tools.get_moves(id).text, "REST"));
    state.find_unit(plane)->fuel = 3;
    connect();
    EXPECT_TRUE(has(tools.get_moves(id).text, "\nREST, nearest own city: 0,4 N3: goto 0,4, this round\n")) << tools.get_moves(id).text;
    state.find_unit(plane)->fuel = 2;
    connect();
    EXPECT_TRUE(has(tools.get_moves(id).text, "goto 0,4, this round, beyond its fuel\n")) << tools.get_moves(id).text;
    state.find_unit(plane)->location = {0, 4};
    connect();
    EXPECT_TRUE(has(tools.get_moves(id).text, "\nREST: it gets back more")) << tools.get_moves(id).text;
}

TEST_F(Agent_tools_test, a_city_to_take_with_enemies_in_it)
{
    set_terrain({0, 8}, find_city_terrain(2));
    const unit_id_t scout = add(0, infantry_unit_type, {0, 10});
    static_cast<void>(add(1, infantry_unit_type, {0, 8}));
    reveal_terrain(get_tiles(), state, *state.find_unit(scout));
    connect();
    std::string text = tools.get_moves("u" + std::to_string(scout)).text;
    EXPECT_TRUE(has(text, "\n0,8 N2 free, enemies in it: goto 0,9, this round\n")) << text;
    state.find_unit(scout)->location = {0, 9};
    connect();
    text = tools.get_moves("u" + std::to_string(scout)).text;
    EXPECT_TRUE(has(text, "\n0,8 N1 free, enemies in it: next to you\n")) << text;
}

TEST_F(Agent_tools_test, a_city_without_hit_points_falls_with_its_last_defender)
{
    const Tile_coordinate location = get_city_location(1);
    const std::string     city     = "u" + std::to_string(cities[1]);
    const unit_id_t       unit     = add(0, infantry_unit_type, state.map.neighbor(location, direction_south));
    const unit_id_t       gun      = add(0, artillery, {7, 8});
    state.find_unit(cities[0])->hit_points = -41;
    connect();
    EXPECT_TRUE(has(tools.get_state(State_detail::full).text, "\nu1 0,4 City4 hp0/33 (falls with its last defender) makes nothing\n")) << tools.get_state(State_detail::full).text;
    EXPECT_TRUE(tools.get_moves("u1").text.starts_with("u1 City4 at 0,4 on City4, hp0/33 (falls with its last defender), xp10\n")) << tools.get_moves("u1").text;
    EXPECT_FALSE(has(tools.get_moves("u" + std::to_string(unit)).text, "falls with"));

    const std::vector<Game_event> battle{
        Game_event{.type = Event_type::unit_damaged, .cause = Event_cause::combat, .player = 1, .other_player = 0, .unit = cities[1], .unit_type = state.find_unit(cities[1])->type, .location = location, .amount = 33, .seen_by = 1}
    };
    state.find_unit(cities[1])->hit_points = 0;
    session->show(battle);
    std::string text = tools.get_state(State_detail::changes).text;
    EXPECT_TRUE(has(text, "\n" + city + " City4 P2 5,4 hp0/33 (falls with its last defender); ")) << text;
    text = tools.get_moves("u" + std::to_string(unit)).text;
    EXPECT_TRUE(has(text, "they ")) << text;
    EXPECT_TRUE(has(text, "; " + city + " has hp0/33 (falls with its last defender)\n")) << text;
    text = tools.get_moves("u" + std::to_string(gun)).text;
    EXPECT_TRUE(has(text.substr(text.find("\nfire ")), "; " + city + " has hp0/33 (falls with its last defender)\n")) << text;
}

TEST_F(Agent_tools_test, what_a_city_can_make)
{
    state.find_unit(cities[0])->production          = infantry_unit_type;
    state.find_unit(cities[0])->production_progress = 2;
    connect();
    const std::string text = tools.get_moves("u1").text;
    EXPECT_TRUE(has(text, "Settler 4, Infantry 1,")) << text;
    EXPECT_TRUE(has(text, "\nnot here, no neighbor hex takes them: T_Boat")) << text;
    EXPECT_TRUE(has(text, "\nnext with technology 35: ")) << text;
}

TEST_F(Agent_tools_test, cargo_and_capture_are_offered_when_possible)
{
    constexpr unit_t transport = 21;
    const unit_id_t  ship      = add(0, transport, {0, 5});
    const unit_id_t  settler   = add(0, Unit_settler, {3, 8});
    set_terrain({3, 8}, find_city_terrain(1));
    reveal_terrain(get_tiles(), state, *state.find_unit(settler));
    connect();
    const std::string id = "u" + std::to_string(ship);
    EXPECT_TRUE(has(tools.get_moves("u2").text, "possible now: load " + id + " u2 (Transport)")) << tools.get_moves("u2").text;
    EXPECT_TRUE(has(tools.get_moves(id).text,   "cargo 0 of 99: none\npossible now: load " + id + " u2 (Infantry)")) << tools.get_moves(id).text;
    EXPECT_TRUE(has(tools.get_moves("u" + std::to_string(settler)).text, "possible now: capture u" + std::to_string(settler)));
    load(ship, infantry[0]);
    session->report();
    EXPECT_TRUE(has(tools.get_moves("u2").text, "\nS 0,6 Plain2 15: unload\n")) << tools.get_moves("u2").text;
}

TEST_F(Agent_tools_test, look_names_what_is_not_the_common_terrain)
{
    set_terrain({1, 5}, 1);
    static_cast<void>(add(1, infantry_unit_type, {0, 6}));
    reveal_terrain(get_tiles(), state, *state.find_unit(infantry[0]));
    reveal_terrain(get_tiles(), state, *state.find_unit(cities[0]));
    connect();
    const std::string text = tools.look("0,4", 2).text;
    EXPECT_TRUE(text.starts_with("19 hexes up to 2 from 0,4")) << text;
    EXPECT_TRUE(has(text, "\n0,6 S2: u5 Infantry P2\n")) << text;
    EXPECT_TRUE(has(text, "\nWater_d: 1,5 SE1\n")) << text;
    EXPECT_TRUE(has(text, "\nall other hexes: Plain2\n")) << text;
    EXPECT_TRUE(has(tools.look("12,12", 1).text, "nothing here is explored"));
    EXPECT_TRUE(has(tools.look("0,4", 9).text, "bad_radius: 9"));
    EXPECT_TRUE(has(tools.look("0,4", 0).text, "bad_radius: 0"));
    EXPECT_TRUE(has(tools.look("0", 2).text, "bad_hex"));
    EXPECT_TRUE(has(tools.look("20,0", 2).text, "hex_not_on_map"));
    EXPECT_LT(tools.look("0,4", 8).text.size(), 4000u);
}

// Writes every text of a game of bots into HEXTILES_SAMPLE_DIRECTORY, on the map and with the parameters of the recording
// HEXTILES_SAMPLE_RECORDING; HEXTILES_SAMPLE_TURN is when (20)
TEST(Agent_samples, DISABLED_write_all_texts)
{
    const char* const directory_name = std::getenv("HEXTILES_SAMPLE_DIRECTORY");
    const char* const recording_name = std::getenv("HEXTILES_SAMPLE_RECORDING");
    const char* const turn_text      = std::getenv("HEXTILES_SAMPLE_TURN");
    ASSERT_TRUE((directory_name != nullptr) && (recording_name != nullptr));
    const Recording_result recording = read_recording_file(get_shared_tiles(), recording_name);
    ASSERT_EQ(recording.recording_status, Recording_status::ok) << recording.message;
    const Recording_header&  header    = recording.recording->header;
    const int                last_turn = (turn_text != nullptr) ? std::atoi(turn_text) : 20;
    std::vector<std::string> names;
    for (const Recorded_player& player : header.players) {
        names.push_back(player.name);
    }
    Game_state state;
    ASSERT_EQ(create_game(get_tiles(), header.map, header.parameters, names, state), Setup_result::ok);
    Rules_session session{state, 0};
    Agent_tools   tools;
    tools.set_session(&session);
    session.seconds_left = 52;
    session.report();

    const std::filesystem::path directory{directory_name};
    const auto write = [&directory](const std::string& name, const std::string& text) -> void {
        std::ofstream{directory / (name + ".txt")} << text;
        GTEST_LOG_(INFO) << name << ": " << text.size() << " bytes";
    };
    write("get_rules",        tools.get_rules().text);
    write("get_state_turn_1", tools.get_state(State_detail::changes).text);

    std::vector<Bot> bots;
    for (int player = 0; player < state.get_player_count(); ++player) {
        bots.emplace_back(get_tiles(), 7, player);
    }
    std::vector<Game_event> events;
    Player_view             view;
    Command_result          result       = Command_result::ok;
    int                     written_turn = 0;
    std::size_t             total_size   = 0;
    while ((state.winner == no_player) && (state.turn < last_turn)) {
        const int player = state.current_player;
        Bot&      bot    = bots[static_cast<std::size_t>(player)];
        make_player_view(get_tiles(), state, player, events, view);
        if (result == Command_result::ok) {
            bot.on_view(view);
        }
        result = execute(get_tiles(), state, player, bot.next_command(view), events);
        bot.on_result(result);
        if (result != Command_result::ok) {
            continue;
        }
        session.show(events);
        if ((state.current_player == 0) && (written_turn != state.turn)) { // what wait gives
            written_turn = state.turn;
            const std::string text = tools.get_state(State_detail::changes).text;
            total_size += text.size();
            write("wait_turn_" + std::to_string(state.turn), text);
        }
    }
    GTEST_LOG_(INFO) << "wait on average: " << (total_size / static_cast<std::size_t>(std::max(1, written_turn))) << " bytes";
    ASSERT_EQ(state.current_player, 0);
    write("get_state_full", tools.get_state(State_detail::full).text);

    std::string              moves;
    std::vector<std::string> commands;
    for (const Unit& unit : tools.get_control().get_view()->own_units) {
        const std::string id   = to_unit_text(unit.id);
        const std::string text = tools.get_moves(id).text;
        moves += text + "----- " + std::to_string(text.size()) + " bytes\n";
        if (!is_city(get_tiles(), unit) && (commands.size() < 6)) {
            commands.push_back("move " + id + " " + get_direction_name(static_cast<direction_t>(commands.size() % direction_count)));
            commands.push_back("goto " + id + " " + to_text(tools.get_control().get_view()->own_units.front().location));
        }
    }
    write("get_moves_of_all", moves);
    const Tile_coordinate center = tools.get_control().get_view()->own_units.front().location;
    write("look_3", tools.look(to_text(center), 3).text);
    write("look_8", tools.look(to_text(center), 8).text);

    std::string results;
    for (const std::string& command : commands) { // one by one, so that a refusal does not stop the sample
        tools.start_commands(std::vector<std::string>{command});
        while (session.has_command()) {
            session.answer();
            tools.update();
        }
        results += tools.take_command_result()->text + "-----\n";
    }
    write("command_one_by_one", results);
    tools.start_commands(std::vector<std::string>{"end_round", "move u1 N", "end_round"});
    while (session.has_command()) {
        session.answer();
        tools.update();
    }
    write("command_end_round", tools.take_command_result()->text);
    tools.set_session(nullptr);
}

} // namespace hextiles::test
