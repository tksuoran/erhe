#include "agent_batch_fixture.hpp"
#include "agent_orders.hpp"
#include "movement.hpp"
#include "path_search.hpp"
#include "player_control.hpp"
#include "player_view.hpp"

#include <sstream>
#include <string>
#include <variant>
#include <vector>

namespace hextiles::test {

class Agent_orders_test : public Agent_batch_fixture
{
protected:
    void learn_map()
    {
        state.map.for_each_tile([this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); });
    }

    void end_own_round_by_host()
    {
        std::vector<Game_event> round_events;
        ASSERT_EQ(execute(get_tiles(), state, 0, End_round_command{}, round_events), Command_result::ok);
        session->show(round_events);
    }

    // The other player plays, and the next own round begins
    auto next_round() -> std::string
    {
        end_own_round_by_host();
        end_turn_of_other();
        poll();
        return tools.get_state(State_detail::changes).text;
    }

    void set_ring(const Tile_coordinate center, const int distance, const terrain_t terrain)
    {
        state.map.hex_circle(center, distance, distance, [this, terrain](const Tile_coordinate position) -> void { set_terrain(position, terrain); });
    }

    // Infantry has 5 hit points and terrain defense 14
    static constexpr terrain_t peak  = 28; // threat 19: 0 to 4 hit points
    static constexpr terrain_t swamp = 8;  // threat 25: 0 to 10

    [[nodiscard]] auto is_on_sentry(const unit_id_t unit) const -> bool { return tools.get_control().get_orders().is_on_sentry(unit); }
};

TEST_F(Agent_orders_test, end_round_needs_an_order_for_every_unit_and_idle_city)
{
    const unit_id_t second = add(0, infantry_unit_type, {10, 10});
    const unit_id_t third  = add(0, infantry_unit_type, {14, 10});
    state.find_unit(third)->move_points = 0; // can not act, so it needs none
    connect();
    EXPECT_TRUE(has(tools.get_state(State_detail::changes).text, "units that need an order: u2 " + to_unit_text(second) + "\ncities that make nothing and need produce: u1\n"));
    std::string text = run({"end_round"});
    EXPECT_TRUE(text.starts_with("1 REFUSED 'end_round' orders_missing: units u2 " + to_unit_text(second) + "; cities that make nothing u1. Command the units")) << text;
    EXPECT_TRUE(session->commands.empty());

    // Only what was carried out counts; a name is no order
    text = run({"move u2 S", "move " + to_unit_text(second) + " N E", "rename u1 Rome", "end_round"});
    EXPECT_TRUE(has(text, "\n4 REFUSED 'end_round' orders_missing: units " + to_unit_text(second) + "; cities that make nothing u1.")) << text;

    // A refused command before it does not matter when all have one in the end
    text = run({"move u2 N N N N", "produce u1 Infantry", "skip " + to_unit_text(second), "end_round"});
    EXPECT_TRUE(text.starts_with("1 REFUSED ")) << text;
    EXPECT_TRUE(has(text, "\n2 ok\n3 ok\n4 ok\n")) << text;
    EXPECT_EQ(state.current_player, 1);

    end_turn_of_other();
    text = tools.get_state(State_detail::changes).text;
    EXPECT_TRUE(has(text, "units that need an order: u2 " + to_unit_text(second) + " " + to_unit_text(third) + "\n")) << text; // a skip is for one round
    EXPECT_FALSE(has(text, "cities that make nothing")) << text;
}

TEST_F(Agent_orders_test, a_captured_city_needs_a_product)
{
    set_terrain({0, 5}, find_city_terrain(2));
    connect();
    std::string text = run({"produce u1 Infantry", "move u2 S", "capture u2", "end_round"});
    EXPECT_TRUE(has(text, "\n4 REFUSED 'end_round' orders_missing: cities that make nothing u2.")) << text;
    text = run({"produce u2 Infantry", "end_round"});
    EXPECT_TRUE(text.starts_with("1 ok\n2 ok\n")) << text;
}

TEST_F(Agent_orders_test, a_city_is_not_skipped_and_goes_on_with_what_it_makes)
{
    const std::string text = run({"produce u1 Infantry", "produce u1 none", "skip u1", "skip u2 u1", "end_round"});
    EXPECT_TRUE(text.starts_with("1 ok\n2 REFUSED 'produce u1 none' city_must_produce: u1. ")) << text;
    EXPECT_TRUE(has(text, "\n3 REFUSED 'skip u1' city_must_produce: u1. ")) << text;
    EXPECT_TRUE(has(text, "\n4 ok: but not for 'u1' (city_must_produce)\n5 ok\n")) << text;
    EXPECT_EQ(state.find_unit(cities[0])->production, infantry_unit_type);
}

TEST_F(Agent_orders_test, a_city_that_can_make_nothing_at_all_needs_no_order)
{
    state.players[0].technology = -1000;
    connect();
    EXPECT_FALSE(has(tools.get_state(State_detail::full).text, "cities that make nothing"));
    EXPECT_TRUE(run({"produce u1 none", "skip u1 u2", "end_round"}).starts_with("1 ok\n2 ok\n3 ok\n"));
}

TEST_F(Agent_orders_test, a_goto_that_runs_is_an_order_and_one_that_has_ended_is_not)
{
    learn_map();
    connect();
    static_cast<void>(run({"goto u2 0,9", "produce u1 Infantry", "end_round"}));
    end_turn_of_other();
    poll();
    std::string text = tools.get_state(State_detail::changes).text;
    EXPECT_TRUE(has(text, "\nall have an order: end_round\n")) << text;
    EXPECT_TRUE(run({"end_round"}).starts_with("1 ok\n"));
    end_turn_of_other();
    poll();
    text = tools.get_state(State_detail::changes).text;
    EXPECT_TRUE(has(text, "Your u2 arrived at 0,9.")) << text;
    EXPECT_TRUE(has(text, "\nunits that need an order: u2\n")) << text; // 15 move points are left
    static_cast<void>(run({"skip u2"}));
    text = run({"cancel u2", "end_round"});
    EXPECT_TRUE(has(text, "orders_missing: units u2.")) << text;
}

// The ids of the refusal are one line that skip takes
TEST_F(Agent_orders_test, the_list_of_many_units_can_be_used_as_it_is)
{
    constexpr int count = 70;
    int           added = 0;
    state.map.for_each_tile(
        [this, &added](const Tile_coordinate position) -> void {
            if (((position.x % 2) == 0) && (position.y >= 2) && (added < count) && (state.map.distance(position, {0, 4}) > 2) && (state.map.distance(position, {5, 4}) > 2)) {
                static_cast<void>(add(0, infantry_unit_type, position));
                ++added;
            }
        }
    );
    ASSERT_EQ(added, count);
    connect();
    const std::string text  = run({"end_round"});
    const std::size_t begin = text.find("units ") + 6;
    const std::string ids   = text.substr(begin, text.find(';') - begin);
    std::istringstream words{ids};
    int                id_count = 0;
    for (std::string word; words >> word;) {
        ++id_count;
    }
    EXPECT_EQ(id_count, count + 1);
    EXPECT_TRUE(run({"skip " + ids, "produce u1 Infantry", "end_round"}).starts_with("1 ok\n2 ok\n3 ok\n"));
    EXPECT_EQ(state.current_player, 1);
}

TEST_F(Agent_orders_test, skip_and_sentry_take_the_units_that_they_can)
{
    const std::string text = run({"skip u2 u99", "sentry u1 u2"});
    EXPECT_TRUE(text.starts_with("1 ok: but not for 'u99' (unknown_unit)\n2 ok: but not for 'u1' (not_for_city)\n")) << text;
    EXPECT_TRUE(has(tools.get_state(State_detail::full).text, "\nu2 Infantry 0,4; sentry\n"));
    EXPECT_TRUE(is_on_sentry(infantry[0]));
}

TEST_F(Agent_orders_test, a_sentry_sleeps_until_it_is_cancelled)
{
    static_cast<void>(run({"produce u1 H_Panzer", "sentry u2"}));
    for (int round = 1; round < 20; ++round) {
        const std::string text = next_round();
        EXPECT_TRUE(is_on_sentry(infantry[0])) << round;
        EXPECT_FALSE(has(text, "woke from sentry")) << text;
        EXPECT_TRUE(has(text, "\nunits on sentry: 1, cancel wakes one\n")) << text;
    }
    const std::string text = run({"cancel u2"});
    EXPECT_FALSE(is_on_sentry(infantry[0]));
    EXPECT_FALSE(has(text, "sentry")) << text;
    EXPECT_TRUE(has(text, "\nunits that need an order: u2")) << text;
}

TEST_F(Agent_orders_test, an_enemy_wakes_a_sentry_when_it_comes_near_and_not_again_while_it_stays)
{
    const unit_id_t enemy = add(1, infantry_unit_type, {0, 12}); // 8 away
    const unit_id_t scout = add(0, infantry_unit_type, {0, 10}); // sees it
    connect();
    static_cast<void>(run({"sentry u2"}));
    static_cast<void>(next_round());
    EXPECT_TRUE(is_on_sentry(infantry[0]));
    state.find_unit(enemy)->location = {0, 8}; // 4 away
    std::string text = next_round();
    EXPECT_FALSE(is_on_sentry(infantry[0]));
    EXPECT_TRUE(has(text, "Your u2 woke from sentry: " + to_unit_text(enemy) + " Infantry of P2 came to 0,8 S4.")) << text;

    static_cast<void>(run({"sentry u2"}));
    state.find_unit(enemy)->location = {0, 7};
    text = next_round();
    EXPECT_TRUE(is_on_sentry(infantry[0])) << text;

    state.find_unit(scout)->location = {10, 10};
    state.find_unit(enemy)->location = {10, 12}; // far away, and back
    static_cast<void>(next_round());
    EXPECT_TRUE(is_on_sentry(infantry[0]));
    state.find_unit(enemy)->location = {0, 7};
    static_cast<void>(next_round());
    EXPECT_FALSE(is_on_sentry(infantry[0]));
}

TEST_F(Agent_orders_test, damage_wakes_a_sentry)
{
    static_cast<void>(run({"sentry u2"}));
    state.find_unit(infantry[0])->hit_points = 2;
    session->report();
    const std::string text = tools.get_state(State_detail::changes).text;
    EXPECT_TRUE(has(text, "Your u2 woke from sentry: it was damaged, hp2/5.")) << text;
    EXPECT_FALSE(is_on_sentry(infantry[0]));
}

TEST_F(Agent_orders_test, a_goto_to_an_unexplored_hex_goes_on_through_the_rounds)
{
    state.map.hex_circle({0, 4}, 0, 4, [this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); });
    connect();
    std::string text = run({"goto u2 0,11"});
    EXPECT_TRUE(text.starts_with("1 ok: at 0,6, goes on to 0,11, 5 hexes away and not explored\n")) << text;
    EXPECT_TRUE(has(text, "\nu2 Infantry 0,6 goto 0,11? mp0/30\n")) << text;
    EXPECT_EQ(tools.get_control().get_orders().get_move_to(infantry[0]), (Tile_coordinate{0, 11}));
    for (int round = 0; (round < 4) && tools.get_control().get_orders().get_move_to(infantry[0]).has_value(); ++round) {
        text = next_round();
    }
    EXPECT_EQ(state.find_unit(infantry[0])->location, (Tile_coordinate{0, 11}));
    EXPECT_TRUE(has(text, "\nYour u2 arrived at 0,11.\n")) << text;

    // On an island there is nothing nearer
    const unit_id_t lone = add(0, infantry_unit_type, {10, 12});
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        set_terrain(state.map.neighbor({10, 12}, direction), 1);
    }
    reveal_terrain(get_tiles(), state, *state.find_unit(lone));
    connect();
    text = run({"goto " + to_unit_text(lone) + " 10,7"});
    EXPECT_TRUE(has(text, "hex_not_explored: " + to_unit_text(lone) + " to 10,7. ")) << text;
}

TEST_F(Agent_orders_test, the_nearest_reachable_hex_is_one_where_the_unit_can_stay)
{
    learn_map();
    const unit_id_t other = add(0, infantry_unit_type, {0, 9});
    EXPECT_EQ(find_nearest_reachable(get_tiles(), state, *state.find_unit(infantry[0]), {0, 12}, Path_mode::fewest_move_points), (Tile_coordinate{0, 12}));
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        set_terrain(state.map.neighbor({0, 8}, direction), 1);
    }
    EXPECT_NE(find_nearest_reachable(get_tiles(), state, *state.find_unit(infantry[0]), {0, 8}, Path_mode::fewest_move_points), (Tile_coordinate{0, 8})); // behind water
    EXPECT_NE(find_nearest_reachable(get_tiles(), state, *state.find_unit(infantry[0]), {0, 9}, Path_mode::fewest_move_points), state.find_unit(other)->location);
}

TEST_F(Agent_orders_test, a_goto_goes_around_terrain_that_takes_hit_points)
{
    set_terrain({0, 6}, peak);
    set_terrain({0, 8}, find_city_terrain(2));
    learn_map();
    connect();
    const std::string moves = tools.get_moves("u2").text;
    EXPECT_TRUE(has(moves, "\n0,8 S4 free: goto 0,8, 3 rounds\n")) << moves; // the same way, without damage
    const std::string text = run({"goto u2 0,8"});
    EXPECT_TRUE(text.starts_with("1 ok: at ")) << text;
    EXPECT_FALSE(has(text, "terrain on the way")) << text;
    for (int round = 0; (round < 5) && (state.find_unit(infantry[0])->location != Tile_coordinate{0, 8}); ++round) {
        static_cast<void>(next_round());
    }
    EXPECT_EQ(state.find_unit(infantry[0])->location, (Tile_coordinate{0, 8}));
    for (const Game_command& command : session->commands) {
        EXPECT_NE(std::get<Move_command>(command).target, (Tile_coordinate{0, 6}));
    }
}

TEST_F(Agent_orders_test, the_move_to_of_a_human_goes_straight_through_the_same_terrain)
{
    set_terrain({0, 6}, peak);
    learn_map();
    tools.set_session(nullptr);
    Player_control human{get_tiles()};
    session.emplace(state);
    human.set_session(&session.value());
    session->report();
    human.select_unit(infantry[0]);
    ASSERT_EQ(human.order_move_to(infantry[0], {0, 8}), Path_result::ok);
    const std::vector<Tile_coordinate> way{human.get_move_to_path().begin(), human.get_move_to_path().end()};
    EXPECT_EQ(way, (std::vector<Tile_coordinate>{{0, 5}, {0, 6}, {0, 7}, {0, 8}}));
    for (int i = 0; (i < 10) && session->has_command(); ++i) {
        session->answer();
    }
    human.set_session(nullptr);
}

// A human takes the step that an agent stops before
TEST_F(Agent_orders_test, a_move_to_of_a_human_does_not_stop_before_a_deadly_step)
{
    set_ring({0, 4}, 1, swamp);
    learn_map();
    tools.set_session(nullptr);
    Player_control human{get_tiles()};
    session.emplace(state);
    human.set_session(&session.value());
    session->report();
    ASSERT_EQ(human.order_move_to(infantry[0], {0, 6}), Path_result::ok);
    EXPECT_EQ(session->commands.size(), 1u);
    human.set_session(nullptr);
}

TEST_F(Agent_orders_test, the_answer_to_goto_tells_the_damage_of_its_way)
{
    set_ring({0, 8}, 1, peak);
    learn_map();
    connect();
    const std::string text = run({"goto u2 0,8"});
    EXPECT_TRUE(text.starts_with("1 ok: at 0,6, 2 hexes to go, 2 more rounds, terrain on the way can take up to 4 of its 5 hp\n")) << text;
}

TEST_F(Agent_orders_test, a_goto_stops_before_a_step_that_could_destroy_the_unit)
{
    set_ring({0, 8}, 1, swamp);
    learn_map();
    connect();
    std::string text = run({"goto u2 0,8"});
    EXPECT_TRUE(text.starts_with("1 ok: stopped at 0,6, see news\n")) << text; // without a wait for move points
    EXPECT_TRUE(has(text, "Your u2 gave up its goto 0,8 at 0,6: the terrain of ")) << text;
    EXPECT_TRUE(has(text, " on its way could destroy it, it takes 0-10 hp and the unit has 5.\n")) << text;
    EXPECT_EQ(state.find_unit(infantry[0])->hit_points, 5);
    static_cast<void>(next_round());
    text = run({"move u2 S"});
    EXPECT_TRUE(text.starts_with("1 ok")) << text; // an explicit move goes there
    EXPECT_EQ(std::get<Move_command>(session->commands.back()).target, (Tile_coordinate{0, 7}));
}

TEST_F(Agent_orders_test, a_goto_toward_an_unexplored_hex_takes_no_stage_behind_a_deadly_step)
{
    set_ring({0, 4}, 2, swamp);
    state.map.hex_circle({0, 4}, 0, 4, [this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); });
    connect();
    std::string text = run({"goto u2 0,11"});
    EXPECT_TRUE(text.starts_with("1 ok: stopped at 0,5, see news\n")) << text;
    EXPECT_TRUE(has(text, "Your u2 gave up its goto 0,11 at 0,5: the terrain of ")) << text;
    EXPECT_TRUE(has(text, "could destroy it, it takes 0-10 hp and the unit has 5.\n")) << text;
    const std::size_t command_count = session->commands.size();
    text = run({"goto u2 0,11"}); // where it stands already
    EXPECT_TRUE(text.starts_with("1 ok: stopped at 0,5, see news\n")) << text;
    EXPECT_TRUE(has(text, "could destroy it")) << text;
    EXPECT_EQ(session->commands.size(), command_count);
}

TEST_F(Agent_orders_test, the_unit_limit_is_told_when_it_changes_only)
{
    EXPECT_FALSE(has(tools.get_state(State_detail::full).text, "UNIT LIMIT"));
    std::vector<unit_id_t> added;
    while (state.get_unit_count(0) < near_unit_limit) {
        added.push_back(add(0, infantry_unit_type, {10, 10}));
    }
    session->report();
    std::string text = tools.get_state(State_detail::changes).text;
    EXPECT_TRUE(has(text, "\nUNIT LIMIT: 215 units + 1 cities of 240\n")) << text;

    while (state.get_unit_count(0) < max_unit_count) {
        added.push_back(add(0, infantry_unit_type, {10, 10}));
    }
    state.find_unit(cities[0])->production = infantry_unit_type;
    session->report();
    text = tools.get_state(State_detail::changes).text;
    EXPECT_TRUE(has(text, "\nUNIT LIMIT: 239 units + 1 cities of 240, your cities wait with what is ready until a unit or a city is gone\n")) << text;
    int waiting_row_count = 0;
    for (int round = 0; round < 10; ++round) {
        text = next_round();
        EXPECT_FALSE(has(text, "UNIT LIMIT")) << text;
        waiting_row_count += has(text, "Infantry waits, unit limit") ? 1 : 0;
    }
    EXPECT_EQ(waiting_row_count, 1);
    EXPECT_TRUE(has(tools.get_state(State_detail::full).text, "UNIT LIMIT: 239 units"));

    for (int i = 0; i < 40; ++i) {
        state.remove_unit(added[static_cast<std::size_t>(i)]);
    }
    session->report();
    text = tools.get_state(State_detail::changes).text;
    EXPECT_TRUE(has(text, "\nUNIT LIMIT: 199 units + 1 cities of 240\n")) << text;
    EXPECT_FALSE(has(next_round(), "UNIT LIMIT"));
}

} // namespace hextiles::test
