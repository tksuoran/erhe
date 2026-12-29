#include "agent_batch_fixture.hpp"
#include "agent_orders.hpp"
#include "movement.hpp"
#include "path_search.hpp"
#include "player_control.hpp"
#include "player_view.hpp"

#include <algorithm>
#include <sstream>
#include <string>
#include <variant>
#include <vector>

namespace power_deluxe::test {

class Agent_orders_test : public Agent_batch_fixture
{
protected:
    void learn_map()
    {
        state.map.for_each_tile([this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); });
    }

    void end_own_turn_by_host()
    {
        std::vector<Game_event> turn_events;
        ASSERT_EQ(execute(get_tiles(), state, 0, End_round_command{}, turn_events), Command_result::ok);
        session->show(turn_events);
    }

    // The other player plays, and the next own turn begins
    auto next_turn() -> std::string
    {
        end_own_turn_by_host();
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
    EXPECT_TRUE(has(text, "units that need an order: u2 " + to_unit_text(second) + " " + to_unit_text(third) + "\n")) << text; // a skip is for one turn
    EXPECT_FALSE(has(text, "cities that make nothing")) << text;
}

TEST_F(Agent_orders_test, a_hidden_unit_has_an_order_for_the_turn_and_keeps_its_sentry)
{
    set_terrain({10, 10}, swamp);
    const std::string id = to_unit_text(add(0, infantry_unit_type, {10, 10}));
    connect();
    EXPECT_TRUE(has(tools.get_moves(id).text, "\npossible now: hide " + id + ", then mp20 vision 1, seen from 1, attack x1.0, defense x1.5\n")) << tools.get_moves(id).text;
    std::string text = run({"skip u2", "produce u1 Infantry", "hide " + id, "end_round"});
    EXPECT_TRUE(text.starts_with("1 ok\n2 ok\n3 ok\n4 ok\n")) << text;
    EXPECT_TRUE(has(text, "\n" + id + " Infantry 10,10 hidden")) << text;

    end_turn_of_other();
    poll();
    text = tools.get_state(State_detail::changes).text;
    EXPECT_TRUE(has(text, "units that need an order: u2 " + id + "\n")) << text; // the order was for one turn
    EXPECT_TRUE(has(tools.get_moves(id).text, ", mp20/20, hidden\npossible now: surface " + id + "\n")) << tools.get_moves(id).text;
    text = run({"sentry " + id + " u2", "end_round"});
    EXPECT_TRUE(text.starts_with("1 ok\n2 ok\n")) << text;
    end_turn_of_other();
    poll();
    EXPECT_EQ(state.find_unit(*parse_unit(id))->mode, Unit_mode::low);
    EXPECT_TRUE(is_on_sentry(*parse_unit(id)));

    // Both ways the sentry goes on
    EXPECT_TRUE(run({"surface " + id}).starts_with("1 ok\n"));
    EXPECT_TRUE(is_on_sentry(*parse_unit(id)));
    EXPECT_EQ(state.find_unit(*parse_unit(id))->mode, Unit_mode::normal);
    EXPECT_TRUE(run({"hide " + id}).starts_with("1 ok\n"));
    EXPECT_TRUE(is_on_sentry(*parse_unit(id)));
}

TEST_F(Agent_orders_test, a_goto_of_a_hidden_unit_tells_that_it_has_to_come_up)
{
    const unit_id_t unit = add(0, infantry_unit_type, {10, 10});
    set_terrain({10, 10}, swamp);
    set_ring({10, 10}, 1, 41); // forest, which costs 30
    learn_map();
    connect();
    const std::string id   = to_unit_text(unit);
    const std::string text = run({"hide " + id, "goto " + id + " 10,5", "move " + id + " N"});
    EXPECT_TRUE(has(text, "\n2 REFUSED 'goto " + id + " 10,5' unit_is_hidden: " + id + " to 10,5, the unit is hidden. Hidden it has too few")) << text;
    EXPECT_TRUE(has(text, "\n3 REFUSED 'move " + id + " N' not_enough_move_points: " + id + " has 20 of 20, ")) << text;
    EXPECT_TRUE(has(text, "more than it ever has while it is hidden: surface " + id + " first")) << text;
}

TEST_F(Agent_orders_test, a_unit_that_builds_needs_no_other_order_until_it_is_done)
{
    const unit_id_t   settler = add(0, Unit_settler, {10, 10});
    const std::string id      = to_unit_text(settler);
    connect();
    EXPECT_TRUE(has(tools.get_moves(id).text, "\npossible now: build " + id + " with one of: road, field (1 turn), fortress (2 turns)\n")) << tools.get_moves(id).text;
    std::string text = run({"build " + id + " road", "build " + id + " castle", "build " + id + " bridge", "build " + id + " road", "build " + id + " fortress", "skip u2", "produce u1 Infantry", "end_round"});
    EXPECT_TRUE(text.starts_with("1 ok\n2 REFUSED 'build " + id + " castle' unknown_building: 'castle'")) << text;
    EXPECT_TRUE(has(text, "\n3 REFUSED 'build " + id + " bridge' unit_can_not_build: " + id + " Settler is on ")) << text;
    EXPECT_TRUE(has(text, "\n4 REFUSED 'build " + id + " road' already_built: ")) << text;
    EXPECT_TRUE(has(text, "\n5 ok: the fortress is there after 2 more turns\n6 ok\n7 ok\n8 ok\n")) << text;
    EXPECT_TRUE(has(text, "\n" + id + " Settler 10,10 builds fortress t7")) << text;

    end_turn_of_other();
    poll();
    text = tools.get_state(State_detail::changes).text;
    EXPECT_TRUE (has(text, "units that need an order: u2\n")) << text;
    EXPECT_FALSE(has(text, id)) << text; // the row stays the same
    EXPECT_TRUE(has(tools.get_moves(id).text, ", builds a fortress, turns left 1\n")) << tools.get_moves(id).text;
    EXPECT_TRUE(run({"move u2 S", "end_round"}).starts_with("1 ok\n2 ok\n"));
    end_turn_of_other();
    poll();
    text = tools.get_state(State_detail::changes).text;
    EXPECT_TRUE(has(text, "Your " + id + " Settler at 10,10 has built a fortress.\n")) << text;
    EXPECT_TRUE(has(text, "units that need an order: u2 " + id + "\n")) << text;

    text = run({"build " + id + " field", "goto " + id + " 10,5"});
    EXPECT_TRUE(has(text, "Your " + id + " Settler at 10,10 no longer builds a field: it got another order.")) << text;
}

// Rule R25
TEST_F(Agent_orders_test, a_demolition_with_a_direction_takes_the_neighbor_hex)
{
    constexpr unit_t      engineers_type = 5;
    const unit_id_t       engineers      = add(0, engineers_type, {10, 10});
    const std::string     id             = to_unit_text(engineers);
    const Tile_coordinate north          = state.map.neighbor({10, 10}, direction_north);
    set_terrain(north, Terrain_road);
    connect();
    EXPECT_TRUE(has(tools.get_moves(id).text, " demolition N")) << tools.get_moves(id).text;
    const std::string text = run({"build " + id + " demolition N", "build " + id + " fortress N", "build " + id + " demolition Q"});
    EXPECT_TRUE(text.starts_with("1 ok: " + to_text(north) + " is ")) << text;
    EXPECT_TRUE(has(text, "\n2 REFUSED 'build " + id + " fortress N' not_own_hex: ")) << text;
    EXPECT_TRUE(has(text, "\n3 REFUSED 'build " + id + " demolition Q' bad_direction: ")) << text;
    EXPECT_NE(state.map.get_terrain_tile(north), Terrain_road);
}

// Rule R21: the text of a shot is the same whether a hidden unit was struck or nobody was there
TEST_F(Agent_orders_test, a_shot_at_terrain_tells_what_the_player_sees)
{
    const unit_id_t   gun = add(0, 25, {10, 13});
    const std::string id  = to_unit_text(gun);
    set_terrain({10, 9}, 41);                                // forest
    static_cast<void>(add(0, infantry_unit_type, {10, 11})); // sees the target
    connect();
    EXPECT_TRUE(has(tools.get_moves(id).text, "\na shot where nobody is can damage terrain, the nearest of each kind: Plain2 at ")) << tools.get_moves(id).text;
    EXPECT_TRUE(has(tools.get_moves(id).text, " Forest at 10,9 38% to Plain")) << tools.get_moves(id).text;
    const Game_state         before = state;
    std::vector<std::string> misses;
    std::string              hit;
    for (uint64_t seed = 1; seed < 20; ++seed) {
        state        = before;
        state.random = Random{seed};
        connect();
        const std::string text = run({"fire " + id + " 10,9"});
        if (get_tiles().get_terrain_from_tile(state.map.get_terrain_tile({10, 9})) == 41) {
            misses.push_back(text);
        } else {
            hit = text;
        }
    }
    ASSERT_FALSE(misses.empty());
    EXPECT_TRUE(misses.front().starts_with("1 ok: 10,9 is Forest as before\n")) << misses.front();
    EXPECT_TRUE(has(misses.front(), "Your " + id + " Artillery at 10,13 fired at the terrain at 10,9.")) << misses.front();
    EXPECT_TRUE(hit.starts_with("1 ok: 10,9 is Plain")) << hit;
    EXPECT_TRUE(has(hit, "The terrain at 10,9 was damaged by your shot and is a broken plain now.")) << hit;
    EXPECT_FALSE(has(hit, "as before")) << hit;

    state = before;
    const unit_id_t hidden = add(1, infantry_unit_type, {10, 9});
    state.find_unit(hidden)->mode       = Unit_mode::low;
    state.find_unit(hidden)->hit_points = 100;
    connect();
    EXPECT_EQ(run({"fire " + id + " 10,9"}), misses.front());
    EXPECT_LT(state.find_unit(hidden)->hit_points, 101);

    state = before;
    state.find_unit(gun)->location = {10, 12};
    state.units.back().location    = {12, 14}; // out of sight of the target
    connect();
    const std::string unseen = run({"fire " + id + " 10,9"});
    EXPECT_TRUE(unseen.starts_with("1 ok: you do not see 10,9 now, so the effect is not known\n")) << unseen;
    EXPECT_TRUE(has(run({"fire " + id + " 12,14"}), "1 REFUSED 'fire " + id + " 12,14' own_unit_in_target: ")) ;
}

TEST_F(Agent_orders_test, disband_takes_many_and_names_those_that_stay)
{
    const unit_id_t   transport = add(0, 21, {10, 10});
    const unit_id_t   cargo     = add(0, infantry_unit_type, {10, 10});
    const unit_id_t   enemy     = add(1, infantry_unit_type, {10, 12});
    const std::string a = to_unit_text(transport);
    const std::string b = to_unit_text(cargo);
    load(transport, cargo);
    connect();
    std::string text = run({"disband " + a + " " + b + " u1 " + to_unit_text(enemy) + " u999", "disband u1", "produce u1 Infantry", "disband u2", "end_round"});
    EXPECT_TRUE(text.starts_with("1 ok: but not for ")) << text;
    EXPECT_TRUE(has(text, "'" + b + "' ")) << text; // it went with its carrier
    EXPECT_TRUE(has(text, "'u1' (city_can_not_be_disbanded)")) << text;
    EXPECT_TRUE(has(text, "'u999' ")) << text;
    EXPECT_TRUE(has(text, "\n2 REFUSED 'disband u1' city_can_not_be_disbanded: Only units")) << text;
    EXPECT_TRUE(has(text, "\n4 ok\n5 ok\n")) << text;
    EXPECT_TRUE(has(text, "Your u2 Infantry at 0,4 was disbanded.")) << text;
    EXPECT_EQ(state.find_unit(transport), nullptr);
    EXPECT_EQ(state.find_unit(cargo),     nullptr);
    EXPECT_EQ(state.find_unit(infantry[0]), nullptr);
}

// The agent is player 0 here, and the enemy hides
TEST_F(Agent_orders_test, a_unit_that_hides_is_in_no_text_for_an_enemy_that_lost_sight_of_it)
{
    set_terrain({0, 7}, swamp);
    const unit_id_t   enemy = add(1, infantry_unit_type, {0, 7}); // 3 from the city, which sees 4
    const std::string id    = to_unit_text(enemy);
    connect();
    EXPECT_TRUE(has(tools.get_state(State_detail::full).text, id + " Infantry P2 0,7")) << tools.get_state(State_detail::full).text;
    static_cast<void>(run({"skip u2", "produce u1 Infantry", "end_round"}));
    std::vector<Game_event> other_events;
    ASSERT_EQ(execute(get_tiles(), state, 1, Set_mode_command{.unit = enemy, .mode = Unit_mode::low}, other_events), Command_result::ok);
    session->show(other_events);
    std::string text = tools.get_state(State_detail::changes).text;
    EXPECT_TRUE(has(text, "ENEMIES gone or out of sight: " + id + "\n")) << text;
    end_turn_of_other();
    poll();
    text = tools.get_state(State_detail::full).text + tools.get_moves("u2").text + tools.look("0,7", 3).text + run({"goto u2 0,1"});
    EXPECT_FALSE(has(text, id)) << text;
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

TEST_F(Agent_orders_test, a_unit_that_is_skipped_in_two_turns_in_a_row_goes_on_sentry)
{
    const std::string second = to_unit_text(add(0, infantry_unit_type, {10, 10}));
    connect();
    EXPECT_TRUE(run({"skip u2 " + second, "skip u2"}).starts_with("1 ok\n2 ok\n")); // twice in one turn is one
    EXPECT_FALSE(is_on_sentry(infantry[0]));
    static_cast<void>(next_turn());
    std::string text = run({"move " + second + " S", "skip u2 " + second});
    EXPECT_TRUE(text.starts_with("1 ok\n2 ok: skipped in two turns in a row, so now on sentry: u2; cancel <unit> undoes it\n")) << text;
    EXPECT_TRUE(is_on_sentry(infantry[0]));
    text = next_turn();
    EXPECT_TRUE(has(text, "\nunits that need an order: " + second + "\n")) << text;

    // The wake-up starts the count again
    static_cast<void>(run({"cancel u2", "skip u2"}));
    EXPECT_FALSE(is_on_sentry(infantry[0]));
    static_cast<void>(next_turn());
    text = run({"skip u2 u1"});
    EXPECT_TRUE(text.starts_with("1 ok: but not for 'u1' (city_must_produce); skipped in two turns in a row, so now on sentry: all; cancel <unit> undoes it\n")) << text;
}

TEST_F(Agent_orders_test, a_turn_without_a_skip_starts_the_count_again)
{
    static_cast<void>(run({"skip u2"}));
    static_cast<void>(next_turn());
    static_cast<void>(next_turn()); // no order in the turn between
    EXPECT_TRUE(run({"skip u2"}).starts_with("1 ok\n"));
    static_cast<void>(next_turn());
    static_cast<void>(run({"cancel u2", "skip u2"}));
    EXPECT_FALSE(is_on_sentry(infantry[0]));

    // A goto that runs is an order, and a skip does not end it
    learn_map();
    connect();
    static_cast<void>(run({"goto u2 0,12", "skip u2"}));
    static_cast<void>(next_turn());
    EXPECT_TRUE(run({"skip u2"}).starts_with("1 ok\n"));
    EXPECT_TRUE(tools.get_control().get_orders().get_move_to(infantry[0]).has_value());
    EXPECT_FALSE(is_on_sentry(infantry[0]));
}

TEST_F(Agent_orders_test, a_sentry_sleeps_until_it_is_cancelled)
{
    static_cast<void>(run({"produce u1 H_Panzer", "sentry u2"}));
    for (int turn = 1; turn < 20; ++turn) {
        const std::string text = next_turn();
        EXPECT_TRUE(is_on_sentry(infantry[0])) << turn;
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
    static_cast<void>(next_turn());
    EXPECT_TRUE(is_on_sentry(infantry[0]));
    state.find_unit(enemy)->location = {0, 8}; // 4 away
    std::string text = next_turn();
    EXPECT_FALSE(is_on_sentry(infantry[0]));
    EXPECT_TRUE(has(text, "Your u2 woke from sentry: " + to_unit_text(enemy) + " Infantry of P2 came to 0,8 S4.")) << text;

    static_cast<void>(run({"sentry u2"}));
    state.find_unit(enemy)->location = {0, 7};
    text = next_turn();
    EXPECT_TRUE(is_on_sentry(infantry[0])) << text;

    state.find_unit(scout)->location = {10, 10};
    state.find_unit(enemy)->location = {10, 12}; // far away, and back
    static_cast<void>(next_turn());
    EXPECT_TRUE(is_on_sentry(infantry[0]));
    state.find_unit(enemy)->location = {0, 7};
    static_cast<void>(next_turn());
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

TEST_F(Agent_orders_test, a_goto_to_an_unexplored_hex_goes_on_through_the_turns)
{
    state.map.hex_circle({0, 4}, 0, 4, [this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); });
    connect();
    std::string text = run({"goto u2 0,11"});
    EXPECT_TRUE(text.starts_with("1 ok: at 0,6, goes on to 0,11, 5 hexes away and not explored\n")) << text;
    EXPECT_TRUE(has(text, "\nu2 Infantry 0,6 goto 0,11? mp0/30\n")) << text;
    EXPECT_EQ(tools.get_control().get_orders().get_move_to(infantry[0]), (Tile_coordinate{0, 11}));
    for (int turn = 0; (turn < 4) && tools.get_control().get_orders().get_move_to(infantry[0]).has_value(); ++turn) {
        text = next_turn();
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
    EXPECT_TRUE(has(moves, "\n0,8 S4 free: goto 0,8, 3 turns\n")) << moves; // the same way, without damage
    const std::string text = run({"goto u2 0,8"});
    EXPECT_TRUE(text.starts_with("1 ok: at ")) << text;
    EXPECT_FALSE(has(text, "terrain on the way")) << text;
    for (int turn = 0; (turn < 5) && (state.find_unit(infantry[0])->location != Tile_coordinate{0, 8}); ++turn) {
        static_cast<void>(next_turn());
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
    Player_control human;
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
    Player_control human;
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
    EXPECT_TRUE(text.starts_with("1 ok: at 0,6, 2 hexes to go, 2 more turns, terrain on the way can take up to 4 of its 5 hp\n")) << text;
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
    static_cast<void>(next_turn());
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

TEST_F(Agent_orders_test, many_units_sent_to_one_hex_end_around_it)
{
    learn_map();
    std::vector<unit_id_t> units;
    std::string            ids;
    for (coordinate_t y = 2; y < 12; ++y) {
        units.push_back(add(0, infantry_unit_type, {11, y}));
        ids += " " + to_unit_text(units.back());
    }
    connect();
    std::string text = run({"goto" + ids + " u1 u99 u98 15,8"});
    EXPECT_TRUE(has(text, "1 ok: 10 on the way with ")) << text;
    EXPECT_TRUE(has(text, " more turns; not for 'u99' 'u98' (unknown_unit) 'u1' (city_can_not_move)\n")) << text;
    std::string news;
    const auto  count_running = [this, &units]() -> int {
        return static_cast<int>(std::count_if(units.begin(), units.end(), [this](const unit_id_t unit) -> bool { return tools.get_control().get_orders().get_move_to(unit).has_value(); }));
    };
    for (int turn = 0; (turn < 12) && (count_running() > 0); ++turn) {
        news += next_turn();
    }
    EXPECT_EQ(count_running(), 0);
    int at_distance[3] = {0, 0, 0};
    for (const unit_id_t unit : units) {
        const int distance = state.map.distance(state.find_unit(unit)->location, {15, 8});
        ASSERT_LE(distance, 2) << news;
        ++at_distance[distance];
    }
    EXPECT_EQ(at_distance[0], 1);
    EXPECT_EQ(at_distance[1], 6) << news;
    EXPECT_EQ(at_distance[2], 3) << news;
    EXPECT_TRUE(has(news, " arrived at 15,8.\n")) << news;
    EXPECT_TRUE(has(news, "\n15,8 was taken, so your units ended their goto on the nearest free hex that they can reach: u")) << news;
    EXPECT_FALSE(has(news, "gave up")) << news;
}

// The one in the middle has no way until the others have gone
TEST_F(Agent_orders_test, a_goto_of_many_tries_the_blocked_ones_again)
{
    learn_map();
    const unit_id_t middle = add(0, infantry_unit_type, {11, 8});
    std::string     ids    = " " + to_unit_text(middle);
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        ids += " " + to_unit_text(add(0, infantry_unit_type, state.map.neighbor({11, 8}, direction)));
    }
    connect();
    EXPECT_TRUE(has(run({"goto " + to_unit_text(middle) + " 17,8"}), " own_unit_in_way: "));
    const std::string text = run({"goto" + ids + " 17,8"});
    EXPECT_TRUE(text.starts_with("1 ok: 7 on the way with ")) << text;
    EXPECT_FALSE(has(text, "not for")) << text;
}

// The only way for infantry is the column 10 from 10,2 to 10,13
class Corridor_test : public Agent_orders_test
{
protected:
    void SetUp() override
    {
        Agent_orders_test::SetUp();
        state.map.for_each_tile([this](const Tile_coordinate position) -> void { set_terrain(position, 1); });
        for (coordinate_t y = 2; y <= 13; ++y) {
            set_terrain({10, y}, Terrain_default);
        }
        state.remove_unit(infantry[0]);
        back  = add(0, infantry_unit_type, {10, 4});
        front = add(0, infantry_unit_type, {10, 6});
        learn_map();
        connect();
    }

    [[nodiscard]] auto has_goto(const unit_id_t unit) const -> bool { return tools.get_control().get_orders().get_move_to(unit).has_value(); }

    unit_id_t back {no_unit_id};
    unit_id_t front{no_unit_id};
};

TEST_F(Corridor_test, a_goto_names_the_own_unit_in_its_way)
{
    const std::string order = "goto " + to_unit_text(back) + " 10,12";
    const std::string who   = "REFUSED '" + order + "' own_unit_in_way: " + to_unit_text(back) + " to 10,12, your " + to_unit_text(front) + " at 10,6 is in the way, ";
    EXPECT_TRUE(run({order}).starts_with("1 " + who + "without a goto. Move that unit away first, also from sentry, or take another target.\n"));
    EXPECT_TRUE(has(run({"sentry " + to_unit_text(front), order}), "2 " + who + "on sentry. Move that unit away"));
    const unit_id_t     third = add(0, infantry_unit_type, {10, 3});
    session->report();
    const std::string text = run({"goto " + to_unit_text(back) + " " + to_unit_text(third) + " 10,12"});
    EXPECT_TRUE(has(text, "none can go: '" + to_unit_text(back) + "' (own_unit_in_way " + to_unit_text(front) + " at 10,6) '" + to_unit_text(third) + "' (own_unit_in_way " + to_unit_text(back) + " at 10,4)")) << text;
    EXPECT_TRUE(session->commands.empty());
}

TEST_F(Corridor_test, a_goto_waits_for_an_own_unit_that_is_on_its_way)
{
    state.find_unit(front)->move_points = 0;
    session->report();
    std::string text = run({"goto " + to_unit_text(front) + " 10,13", "goto " + to_unit_text(back) + " 10,12"});
    EXPECT_TRUE(has(text, "\n2 ok: at 10,5, 7 hexes to go, 3 more turns, waits for your " + to_unit_text(front) + " in the next hex, which is on its way\n")) << text;
    std::string news;
    for (int turn = 0; (turn < 10) && has_goto(back); ++turn) {
        news += next_turn();
    }
    EXPECT_EQ(state.find_unit(back )->location, (Tile_coordinate{10, 12})) << news;
    EXPECT_EQ(state.find_unit(front)->location, (Tile_coordinate{10, 13})) << news;
    EXPECT_FALSE(has(news, "gave up")) << news;
}

// Two units that want to pass each other: both orders end
TEST_F(Corridor_test, a_goto_does_not_wait_forever)
{
    state.find_unit(front)->move_points = 0;
    session->report();
    const std::string text = run({"goto " + to_unit_text(front) + " 10,13", "goto " + to_unit_text(back) + " 10,12", "goto " + to_unit_text(front) + " 10,2"});
    EXPECT_TRUE(has(text, "waits for your")) << text;
    ASSERT_TRUE(has_goto(back) && has_goto(front)) << text;
    int         turn = 0;
    std::string news;
    for (; (turn < 30) && (has_goto(back) || has_goto(front)); ++turn) {
        news += next_turn();
    }
    EXPECT_LE(turn, max_blocked_count + 2) << news;
    EXPECT_TRUE(has(news, " is in the way, ")) << news;
    EXPECT_TRUE(has(news, ". Move that unit away first, also from sentry, or take another target.\n")) << news;
}

TEST_F(Corridor_test, a_goto_into_the_unexplored_names_the_own_unit_too)
{
    state.known_terrain[0].reset(state.map.width(), state.map.height());
    reveal_terrain(get_tiles(), state, *state.find_unit(front));
    reveal_terrain(get_tiles(), state, *state.find_unit(back));
    state.find_unit(back)->location = {10, 5};
    connect();
    const std::string order = "goto " + to_unit_text(back) + " 10,11";
    std::string       text  = run({order});
    EXPECT_TRUE(text.starts_with("1 REFUSED '" + order + "' own_unit_in_way: " + to_unit_text(back) + " to 10,11, your " + to_unit_text(front) + " at 10,6 is in the way, without a goto.")) << text;
    state.find_unit(front)->move_points = 0;
    session->report();
    text = run({"goto " + to_unit_text(front) + " 10,12", order});
    EXPECT_TRUE(has(text, "\n2 ok: at 10,5, goes on to 10,11, 6 hexes away and not explored, waits for your " + to_unit_text(front))) << text;
    for (int turn = 0; (turn < 10) && has_goto(back); ++turn) {
        text = next_turn();
    }
    EXPECT_EQ(state.find_unit(back)->location, (Tile_coordinate{10, 11})) << text;
}

TEST_F(Corridor_test, a_goto_tells_the_other_causes)
{
    const std::string id = to_unit_text(front);
    EXPECT_TRUE(run({"goto " + id + " 11,10"}).starts_with("1 ok: at 10,8, 1 hexes to go, 1 more turns; it cannot enter 11,10 and goes to 10,9, the nearest hex that it can\n"));
    EXPECT_TRUE(has(run({"goto " + id + " 11,9"}), " terrain_closed: " + id + " to 11,9, the unit cannot enter its terrain, and can come no nearer. Take another target or use a carrier.\n"));
    state.find_unit(front)->location = {10, 6};
    set_terrain({15, 10}, Terrain_default);
    const unit_id_t enemy = add(1, infantry_unit_type, {10, 8});
    learn_map();
    connect();
    EXPECT_TRUE(has(run({"goto " + id + " 15,10"}), " no_way: " + id + " to 15,10, terrain that the unit cannot enter is between. Take another target or use a carrier.\n"));
    EXPECT_TRUE(has(run({"goto " + id + " 10,13"}), " enemy_in_way: " + id + " to 10,13, enemy " + to_unit_text(enemy) + " at 10,8 is in the way. Attack it or take another target.\n"));
    state.remove_unit(enemy);
    state.known_terrain[0].known[static_cast<std::size_t>(10 + (11 * state.map.width()))] = false;
    connect();
    EXPECT_TRUE(has(run({"goto " + id + " 10,13"}), " way_not_explored: " + id + " to 10,13, the explored hexes do not connect, the first unexplored one on the way is 10,11. Explore there first or take another target.\n"));
}

TEST_F(Agent_orders_test, a_goto_to_an_enemy_ends_next_to_it_without_an_attack)
{
    const unit_id_t enemy = add(1, infantry_unit_type, {0, 10});
    const unit_id_t scout = add(0, infantry_unit_type, {2, 10});
    learn_map();
    connect();
    std::string text = run({"goto u2 0,10"});
    EXPECT_TRUE(text.starts_with("1 ok: at 0,6, ")) << text;
    for (int turn = 0; (turn < 6) && tools.get_control().get_orders().get_move_to(infantry[0]).has_value(); ++turn) {
        text = next_turn();
    }
    EXPECT_EQ(state.map.distance(state.find_unit(infantry[0])->location, {0, 10}), 1);
    EXPECT_TRUE(has(text, "Your u2 gave up its goto 0,10 at ")) << text;
    EXPECT_TRUE(has(text, ": an enemy is next to it.")) << text;
    EXPECT_EQ(state.find_unit(enemy)->hit_points, 5);
    EXPECT_NE(state.find_unit(scout), nullptr);

    // When enemies can not be reached, the goto ends on the near side
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        set_terrain(state.map.neighbor({0, 10}, direction), 1);
    }
    state.find_unit(infantry[0])->location = {0, 4};
    learn_map();
    connect();
    text = run({"goto u2 0,10"});
    for (int turn = 0; (turn < 6) && tools.get_control().get_orders().get_move_to(infantry[0]).has_value(); ++turn) {
        text = next_turn();
    }
    EXPECT_EQ(state.map.distance(state.find_unit(infantry[0])->location, {0, 10}), 2);
    EXPECT_TRUE(has(text, "0,10 was taken, so your units ended their goto on the nearest free hex that they can reach: u2 at 0,8.\n")) << text;
    for (const Game_command& command : session->commands) {
        EXPECT_NE(std::get<Move_command>(command).target, (Tile_coordinate{0, 10}));
    }
}

TEST_F(Agent_orders_test, a_goto_to_a_taken_hex_takes_no_deadly_step_and_is_refused_where_it_ends)
{
    static_cast<void>(add(0, infantry_unit_type, {0, 9}));
    set_ring({0, 9}, 1, swamp);
    learn_map();
    connect();
    std::string text = run({"goto u2 0,9"});
    for (int turn = 0; (turn < 6) && tools.get_control().get_orders().get_move_to(infantry[0]).has_value(); ++turn) {
        text = next_turn();
    }
    EXPECT_EQ(state.find_unit(infantry[0])->hit_points, 5);
    EXPECT_EQ(state.map.distance(state.find_unit(infantry[0])->location, {0, 9}), 2);
    EXPECT_TRUE(has(text, "0,9 was taken, so your units ended")) << text;
    const std::size_t command_count = session->commands.size();
    text = run({"goto u2 0,9"});
    EXPECT_TRUE(text.starts_with("1 REFUSED 'goto u2 0,9' hex_taken: u2 to 0,9. ")) << text;
    EXPECT_EQ(session->commands.size(), command_count);
}

// The places around the target are taken and left again and again by others: the order ends all the same
TEST_F(Agent_orders_test, a_goto_to_a_taken_hex_ends_while_its_places_change)
{
    static_cast<void>(add(0, infantry_unit_type, {10, 8}));
    const unit_id_t walker = add(0, infantry_unit_type, {15, 8});
    const unit_id_t other  = add(0, infantry_unit_type, {10, 12});
    learn_map();
    connect();
    static_cast<void>(run({"goto " + to_unit_text(other) + " 10,8"}));
    int turn = 0;
    for (; (turn < 60) && tools.get_control().get_orders().get_move_to(other).has_value(); ++turn) {
        // The walker stands in the hex that the next step would enter
        std::vector<Tile_coordinate> path;
        static_cast<void>(tools.get_control().get_orders().find_way(get_tiles(), tools.get_control().get_known_state(), other, path));
        state.find_unit(walker)->location = (path.size() == 1) ? path.front() : Tile_coordinate{15, 8};
        static_cast<void>(next_turn());
    }
    EXPECT_LT(turn, 25);
}

TEST_F(Agent_orders_test, the_answer_to_many_tells_the_terrain_on_the_way)
{
    set_ring({0, 9}, 1, peak);
    learn_map();
    const std::string second = to_unit_text(add(0, infantry_unit_type, {2, 4}));
    connect();
    std::string text = run({"goto u2 " + second + " 0,9"});
    EXPECT_TRUE(text.starts_with("1 ok: 2 on the way with ")) << text;
    EXPECT_TRUE(has(text, "; terrain on the way can take hp of 2, up to 4 of one\n")) << text;
    text = run({"goto u1 u98 0,9", "goto u2 u2 0,9", "goto u2 " + second});
    EXPECT_TRUE(text.starts_with("1 REFUSED 'goto u1 u98 0,9' none can go: 'u98' (unknown_unit) 'u1' (city_can_not_move). The first one: city_can_not_move: ")) << text;
    EXPECT_TRUE(has(text, "\n2 ok: at ")) << text; // the same unit twice is one
    EXPECT_TRUE(has(text, " bad_hex: ")) << text;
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
    EXPECT_TRUE(has(text, "\nUNIT LIMIT: 215 units + 1 cities of 240: 215 Infantry\n")) << text;

    while (state.get_unit_count(0) < max_unit_count) {
        added.push_back(add(0, infantry_unit_type, {10, 10}));
    }
    state.find_unit(cities[0])->production = infantry_unit_type;
    session->report();
    text = tools.get_state(State_detail::changes).text;
    EXPECT_TRUE(has(text, "\nUNIT LIMIT: 239 units + 1 cities of 240: 239 Infantry. What is ready waits in your cities. Send units to fight, which frees places: goto u7 u9 u12 <x,y> brings many to an enemy; or give up weak ones: disband u7 u9\n")) << text;
    int waiting_row_count = 0;
    int limit_row_count   = 0;
    for (int turn = 0; turn < 6; ++turn) {
        text = next_turn();
        const bool is_waiting = has(text, "Infantry waits, unit limit");
        EXPECT_EQ(has(text, "UNIT LIMIT"), is_waiting) << text;
        EXPECT_EQ(has(text, " Waiting cities that make Infantry: 1 of 1. Its attack on a city is 6, that of AntiTank 12: change them with produce\n"), is_waiting) << text;
        waiting_row_count += is_waiting ? 1 : 0;
        limit_row_count   += has(text, "UNIT LIMIT") ? 1 : 0;
    }
    EXPECT_EQ(waiting_row_count, 1);
    EXPECT_EQ(limit_row_count, 1);
    EXPECT_TRUE(has(tools.get_state(State_detail::full).text, "UNIT LIMIT: 239 units"));

    for (int i = 0; i < 40; ++i) {
        state.remove_unit(added[static_cast<std::size_t>(i)]);
    }
    session->report();
    text = tools.get_state(State_detail::changes).text;
    EXPECT_TRUE(has(text, "\nUNIT LIMIT: 199 units + 1 cities of 240: 199 Infantry\n")) << text;
    EXPECT_FALSE(has(next_turn(), "UNIT LIMIT"));
}

// A fight changes the counts in every turn, which is nothing to act on
TEST_F(Agent_orders_test, the_unit_limit_is_not_told_for_other_counts)
{
    constexpr unit_t panzer = 7;
    std::vector<unit_id_t> added;
    while (state.get_unit_count(0) < max_unit_count) {
        added.push_back(add(0, ((added.size() % 4) == 0) ? panzer : infantry_unit_type, {10, 10}));
    }
    session->report();
    EXPECT_TRUE(has(tools.get_state(State_detail::changes).text, " units + 1 cities of 240: 179 Infantry, 60 Panzer. What is ready"));
    for (int turn = 0; turn < 4; ++turn) {
        for (int i = 0; i < 10; ++i) {
            state.remove_unit(added.back());
            added.pop_back();
        }
        session->report();
        EXPECT_FALSE(has(tools.get_state(State_detail::changes).text, "UNIT LIMIT")) << (state.get_unit_count(0));
        while (state.get_unit_count(0) < max_unit_count) {
            added.push_back(add(0, infantry_unit_type, {10, 10}));
        }
        session->report();
        EXPECT_FALSE(has(tools.get_state(State_detail::changes).text, "UNIT LIMIT"));
    }
}

// Only a much better type makes a product outdated, and another better type is told again
TEST_F(Agent_orders_test, the_unit_limit_names_an_outdated_product_once_for_each_better_type)
{
    constexpr unit_t panzer = 7;
    while (state.get_unit_count(0) < max_unit_count) {
        static_cast<void>(add(0, infantry_unit_type, {10, 10}));
    }
    Unit& city = *state.find_unit(cities[0]);
    city.production          = panzer;
    city.production_progress = 100;
    session->report();
    EXPECT_FALSE(has(tools.get_state(State_detail::changes).text, "Waiting cities"));
    city.production = infantry_unit_type;
    session->report();
    EXPECT_TRUE(has(tools.get_state(State_detail::changes).text, "that of AntiTank 12"));
    session->report();
    EXPECT_FALSE(has(tools.get_state(State_detail::changes).text, "Waiting cities"));
    state.players[0].technology = 43;
    session->report();
    EXPECT_TRUE(has(tools.get_state(State_detail::changes).text, "that of Bomber 14"));
}

TEST_F(Agent_orders_test, a_type_that_the_technology_newly_allows_is_news_once)
{
    EXPECT_FALSE(has(tools.get_state(State_detail::full).text, "You can make"));
    state.players[0].technology = 39;
    session->report();
    std::string text = tools.get_state(State_detail::changes).text;
    EXPECT_TRUE(has(text, "\nYou can make Submarine now: ")) << text; // 35
    EXPECT_TRUE(has(text, "\nYou can make Fighter now: "))   << text; // 38
    EXPECT_FALSE(has(text, "Artillery"))                     << text;

    text = next_turn();
    EXPECT_TRUE(has(
        text,
        "\nYou can make Artillery now: attack air 1 ground 4 sea 3 sub 3 city 4, fires 3 a turn up to 8 hexes with attack x3, "
        "defense against ground 5, 10 turns in a City4; your best land or air type against cities, 12 by fire.\n"
    )) << text;
    EXPECT_FALSE(has(text, "You can make Fighter")) << text;
    EXPECT_FALSE(has(next_turn(), "You can make")); // 41 allows nothing new

    connect(); // a rejoin
    EXPECT_FALSE(has(tools.get_state(State_detail::full).text, "You can make"));
    EXPECT_TRUE(has(next_turn(), "\nYou can make Coast_Gun now: ")); // 42
}

// An aircraft that has used most of its fuel, 6 hexes from the only own city at 0,4
class Aircraft_goto_test : public Agent_orders_test
{
protected:
    void SetUp() override
    {
        Agent_orders_test::SetUp();
        state.turn = state.parameters.protection_turn_count + 1;
        aircraft   = add(0, 10, {0, 10});
        state.find_unit(aircraft)->fuel = 9;
        learn_map();
        connect();
        id = to_unit_text(aircraft);
    }

    unit_id_t   aircraft{no_unit_id};
    std::string id;
};

TEST_F(Aircraft_goto_test, is_refused_when_it_could_not_come_back)
{
    std::string text = run({"goto " + id + " 0,12", "goto " + id + " 10,10"});
    EXPECT_TRUE(has(
        text, "1 REFUSED 'goto " + id + " 0,12' no_way_back: " + id + " to 0,12, fuel 7 of 22 at the end, 8 needed to your city at 0,4; "
        "the farthest hex on the way from where it can come back is 0,11. Take a nearer hex, or send it for good: goto! <unit> <x,y>.\n"
    )) << text;
    EXPECT_TRUE(has(text, "its fuel 9 is used up at ")) << text;
    EXPECT_TRUE(session->commands.empty());
    set_terrain({0, 13}, find_city_terrain(2)); // free
    learn_map();
    connect();
    EXPECT_TRUE(has(tools.get_moves(id).text, ", no fuel to come back\n")) << tools.get_moves(id).text;
    EXPECT_TRUE(run({"goto " + id + " 0,11"}).starts_with("1 ok: arrived"));

    EXPECT_TRUE(run({"goto! " + id + " 0,12"}).starts_with("1 ok: arrived"));
    EXPECT_TRUE(run({"goto " + id + " 0,15"}).starts_with("1 ok: ")); // it can not come back from where it is
}

TEST_F(Aircraft_goto_test, into_the_unexplored_ends_where_it_would_not_come_back)
{
    state.find_unit(aircraft)->fuel = 13;
    state.known_terrain[0].known.assign(state.known_terrain[0].known.size(), false);
    for (const Unit& unit : std::vector<Unit>{state.units}) {
        if (unit.player == 0) {
            reveal_terrain(get_tiles(), state, unit);
        }
    }
    connect();
    std::string text = run({"goto " + id + " 10,12"});
    for (int turn = 0; (turn < 5) && tools.get_control().get_orders().get_move_to(aircraft).has_value(); ++turn) {
        text = next_turn();
    }
    EXPECT_TRUE(has(text, "farther on its fuel would not bring it back to an own city or carrier")) << text;
    ASSERT_NE(state.find_unit(aircraft), nullptr);
    EXPECT_GE(state.find_unit(aircraft)->fuel, state.map.distance(state.find_unit(aircraft)->location, get_city_location(0)));
    EXPECT_TRUE(run({"goto " + id + " 0,4"}).starts_with("1 ok: "));
}

} // namespace power_deluxe::test
