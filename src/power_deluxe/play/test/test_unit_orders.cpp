#include "game_fixture.hpp"

#include "path_search.hpp"
#include "unit_orders.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace power_deluxe::test {

class Unit_orders_test : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        state.map.for_each_tile(
            [this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); }
        );
        update();
    }

    void update()
    {
        orders.update(get_tiles(), state, 0);
    }

    // Carries out steps until none is left; returns how many there were
    auto take_all_steps() -> int
    {
        int step_count = 0;
        for (;;) {
            const std::optional<Move_command> step = orders.take_step(get_tiles(), state, reason);
            if (!step.has_value()) {
                return step_count;
            }
            EXPECT_EQ(send(0, step.value()), Command_result::ok);
            EXPECT_EQ(count_events(Event_type::attack), 0);
            ++step_count;
            update();
        }
    }

    void end_round()
    {
        ASSERT_EQ(send(0, End_round_command{}), Command_result::ok);
        ASSERT_EQ(send(1, End_round_command{}), Command_result::ok);
        orders.start_turn();
        update();
    }

    Unit_orders orders;
    std::string reason;
};

TEST_F(Unit_orders_test, units_wait_until_they_are_skipped_or_on_sentry)
{
    const unit_id_t second = add(0, infantry_unit_type, {10, 10});
    const unit_id_t third  = add(0, infantry_unit_type, {12, 10});
    update();
    EXPECT_EQ(orders.get_waiting_count(), 3); // not the city
    EXPECT_EQ(orders.find_waiting(no_unit_id,  Search_direction::next),     infantry[0]);
    EXPECT_EQ(orders.find_waiting(infantry[0], Search_direction::next),     second);
    EXPECT_EQ(orders.find_waiting(third,       Search_direction::next),     infantry[0]);
    EXPECT_EQ(orders.find_waiting(infantry[0], Search_direction::previous), third);

    orders.skip(second);
    EXPECT_EQ(orders.find_waiting(infantry[0], Search_direction::next), third);
    orders.toggle_sentry(third);
    EXPECT_EQ(orders.get_waiting_count(), 1);
    EXPECT_EQ(orders.find_waiting(infantry[0], Search_direction::next), infantry[0]);

    orders.start_turn(); // only sentries stay
    EXPECT_TRUE(orders.is_waiting(second));
    EXPECT_FALSE(orders.is_waiting(third));
    orders.wake(third);
    EXPECT_TRUE(orders.is_waiting(third));

    state.find_unit(second)->move_points = 0;
    update();
    EXPECT_FALSE(orders.is_waiting(second));
}

TEST_F(Unit_orders_test, the_next_one_can_be_an_idle_city)
{
    update();
    const unit_id_t unit = infantry[0];
    const unit_id_t city = cities[0];
    EXPECT_EQ(orders.find_next(unit, Search_direction::next),     city);
    EXPECT_EQ(orders.find_next(unit, Search_direction::previous), city);
    EXPECT_EQ(orders.find_next(city, Search_direction::next),     unit);
    EXPECT_EQ(orders.get_waiting_count(), 1); // of the units alone
    orders.skip(unit);
    EXPECT_EQ(orders.find_next(unit, Search_direction::next), city);

    ASSERT_EQ(send(0, Pause_city_command{.city = city, .turns = 1}), Command_result::ok);
    update();
    EXPECT_EQ(orders.find_next(unit, Search_direction::next), no_unit_id);
    ASSERT_EQ(send(0, Pause_city_command{.city = city, .turns = 0}), Command_result::ok);
    state.find_unit(city)->production = infantry_unit_type;
    update();
    EXPECT_EQ(orders.find_next(unit, Search_direction::next), no_unit_id);
}

TEST_F(Unit_orders_test, the_next_one_can_be_a_city_that_has_finished_a_unit)
{
    const unit_id_t unit = infantry[0];
    const unit_id_t city = cities[0];
    const auto start_turn = [this, city](const int progress) -> void {
        state.find_unit(city)->production          = infantry_unit_type;
        state.find_unit(city)->production_progress = progress;
        orders.start_turn();
        update();
    };
    start_turn(1); // on its way to the next unit
    orders.skip(unit);
    EXPECT_EQ(orders.find_next(unit, Search_direction::next), no_unit_id);

    start_turn(0);
    orders.skip(unit);
    EXPECT_EQ(orders.find_next(unit, Search_direction::next), city);
    update(); // after another command it still waits
    EXPECT_EQ(orders.find_next(unit, Search_direction::next), city);
    orders.look_at(city);
    update();
    EXPECT_EQ(orders.find_next(unit, Search_direction::next),     no_unit_id); // once in a turn
    EXPECT_EQ(orders.find_next(unit, Search_direction::previous), city);       // and back to it

    state.find_unit(city)->production_progress = 1; // a city that had to wait for room keeps some
    orders.start_turn();
    orders.add_finished_production(state.find_unit(city)->location);
    update();
    orders.skip(unit);
    EXPECT_EQ(orders.find_next(unit, Search_direction::next), city);

    start_turn(0);
    orders.skip(unit);
    state.find_unit(city)->production = Unit_none;
    update();
    state.find_unit(city)->production = infantry_unit_type; // the player has decided
    update();
    EXPECT_EQ(orders.find_next(unit, Search_direction::next), no_unit_id);

    start_turn(0);
    orders.skip(unit);
    state.find_unit(city)->pause_turns_left = 1;
    update();
    EXPECT_EQ(orders.find_next(unit, Search_direction::next), no_unit_id);
}

TEST_F(Unit_orders_test, a_move_to_goes_on_in_the_next_turn_until_it_arrives)
{
    const Tile_coordinate target{4, 8};
    orders.set_move_to(state, infantry[0], target);
    EXPECT_FALSE(orders.is_waiting(infantry[0]));
    const int distance   = state.map.distance(get_city_location(0), target);
    int       step_count = take_all_steps();
    EXPECT_EQ(step_count, 2); // 30 move points, 15 for a hex
    while (orders.get_move_to(infantry[0]).has_value() && (state.turn < 10)) {
        end_round();
        step_count += take_all_steps();
    }
    EXPECT_EQ(step_count, distance);
    EXPECT_EQ(state.turn, (distance + 1) / 2);
    EXPECT_EQ(state.find_unit(infantry[0])->location, target);
    EXPECT_TRUE(reason.empty()) << reason;
}

TEST_F(Unit_orders_test, a_move_to_stops_when_an_enemy_comes_next_to_the_unit)
{
    state.turn = 10; // attacks are allowed
    orders.set_move_to(state, infantry[0], {0, 10});
    const unit_id_t enemy = add(1, infantry_unit_type, {1, 6});
    EXPECT_EQ(take_all_steps(), 1);
    EXPECT_FALSE(orders.get_move_to(infantry[0]).has_value());
    EXPECT_NE(reason.find("an enemy is next to it"), std::string::npos) << reason;
    EXPECT_EQ(state.map.distance(state.find_unit(infantry[0])->location, state.find_unit(enemy)->location), 1);

    // An enemy that was there before does not keep the unit from leaving
    reason.clear();
    state.find_unit(infantry[0])->move_points = 30;
    orders.set_move_to(state, infantry[0], {0, 1});
    EXPECT_GT(take_all_steps(), 0);
    EXPECT_TRUE(reason.empty()) << reason;
}

TEST_F(Unit_orders_test, a_unit_that_is_loaded_has_no_orders_left)
{
    const unit_id_t other = add(0, infantry_unit_type, {12, 10});
    orders.set_sentry(infantry[0]);
    orders.skip(other);
    orders.set_move_to(state, other, {14, 10});
    update();
    ASSERT_TRUE(orders.is_on_sentry(infantry[0]));
    state.find_unit(infantry[0])->carrier = other; // as a load leaves it in the view
    state.find_unit(other)->carrier       = infantry[0];
    update();
    EXPECT_FALSE(orders.is_on_sentry(infantry[0]));
    EXPECT_FALSE(orders.is_skipped(other));
    EXPECT_FALSE(orders.get_move_to(other).has_value());

    orders.set_sentry(infantry[0]); // a carried unit can be put on sentry again
    update();
    EXPECT_TRUE(orders.is_on_sentry(infantry[0]));
}

// A way of one hex width over land, water elsewhere but in the cities
class Move_to_corridor_test : public Unit_orders_test
{
protected:
    void SetUp() override
    {
        Unit_orders_test::SetUp();
        const Unit walker = *state.find_unit(infantry[0]);
        Unit       probe  = walker;
        probe.location    = {4, 10};
        ASSERT_EQ(find_path(get_tiles(), state, probe, {14, 10}, Path_mode::fewest_move_points, corridor), Path_result::ok);
        corridor.insert(corridor.begin(), probe.location);
        state.map.for_each_tile(
            [this](const Tile_coordinate position) -> void {
                const bool is_city = (position == get_city_location(0)) || (position == get_city_location(1));
                if (!is_city && (std::find(corridor.begin(), corridor.end(), position) == corridor.end())) {
                    set_terrain(position, 1);
                }
            }
        );
    }

    std::vector<Tile_coordinate> corridor; // from its start to its end
};

TEST_F(Move_to_corridor_test, a_move_to_waits_for_the_unit_in_front_and_follows_it)
{
    const Tile_coordinate end   = corridor.back();
    const Tile_coordinate stop  = corridor[corridor.size() - 2];
    const unit_id_t       back  = add(0, infantry_unit_type, corridor[0]);
    const unit_id_t       front = add(0, infantry_unit_type, corridor[1]);
    update();
    orders.set_move_to(state, back, stop); // first, though it can only follow
    orders.set_move_to(state, front, end);
    const std::optional<Move_command> first = orders.take_step(get_tiles(), state, reason);
    ASSERT_TRUE(first.has_value()) << reason;
    EXPECT_EQ(first.value().unit, front) << "the unit in front moves first";
    EXPECT_EQ(orders.get_blocker(back), front);
    ASSERT_EQ(send(0, first.value()), Command_result::ok);
    update();
    for (int round = 0; (round < 12) && (orders.get_move_to(back).has_value() || orders.get_move_to(front).has_value()); ++round) {
        static_cast<void>(take_all_steps());
        ASSERT_NO_FATAL_FAILURE(end_round());
    }
    EXPECT_EQ(state.find_unit(front)->location, end);
    EXPECT_EQ(state.find_unit(back)->location, stop);
    EXPECT_TRUE(reason.empty()) << reason;
}

TEST_F(Move_to_corridor_test, units_that_wait_for_each_other_do_not_wait_forever)
{
    const unit_id_t left  = add(0, infantry_unit_type, corridor[1]);
    const unit_id_t right = add(0, infantry_unit_type, corridor[2]);
    update();
    orders.set_move_to(state, left,  corridor[4]);
    orders.set_move_to(state, right, corridor[0]);
    for (int round = 0; (round < 12) && (orders.get_move_to(left).has_value() || orders.get_move_to(right).has_value()); ++round) {
        static_cast<void>(take_all_steps());
        ASSERT_NO_FATAL_FAILURE(end_round());
    }
    EXPECT_FALSE(orders.get_move_to(left).has_value() && orders.get_move_to(right).has_value()) << "one of them has given up";
    EXPECT_FALSE(reason.empty());
}

TEST_F(Unit_orders_test, a_move_to_never_takes_the_last_fuel_of_an_aircraft)
{
    const unit_id_t fighter = add(0, 10, {10, 10});
    state.find_unit(fighter)->fuel = 3;
    update();
    orders.set_move_to(state, fighter, {10, 5});
    EXPECT_EQ(take_all_steps(), 2);
    ASSERT_NE(state.find_unit(fighter), nullptr);
    EXPECT_EQ(state.find_unit(fighter)->fuel, 1);
    EXPECT_NE(reason.find("out of fuel"), std::string::npos) << reason;
}

// The player knows only what the infantry has seen; the steps reveal the rest
class Unexplored_test : public Unit_orders_test
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        update();
    }

    void order(const Tile_coordinate target)
    {
        const Unit&           unit  = *state.find_unit(infantry[0]);
        const Tile_coordinate stage = find_nearest_reachable(get_tiles(), state, unit, target, Path_mode::fewest_move_points);
        ASSERT_FALSE(state.known_terrain[0].is_known(target));
        ASSERT_NE(stage, unit.location);
        orders.set_move_toward(state, infantry[0], target, stage);
    }

    // Until the order has ended; each stop is nearer to the target than the one before
    void play(const Tile_coordinate target)
    {
        for (int turn = 0; (turn < 20) && orders.get_move_to(infantry[0]).has_value(); ++turn) {
            EXPECT_EQ(orders.get_move_to(infantry[0]), target);
            static_cast<void>(take_all_steps());
            if (orders.get_move_to(infantry[0]).has_value()) {
                ASSERT_NO_FATAL_FAILURE(end_round());
            }
        }
        EXPECT_FALSE(orders.get_move_to(infantry[0]).has_value());
        orders.take_ends(ends);
    }

    // Water around the hex, at the given distance
    void set_water_ring(const Tile_coordinate center, const int distance)
    {
        state.map.hex_circle(center, distance, distance, [this](const Tile_coordinate position) -> void { set_terrain(position, 1); });
    }

    std::vector<Order_end> ends;
};

TEST_F(Unexplored_test, a_move_toward_an_unexplored_hex_goes_on_until_it_arrives)
{
    const Tile_coordinate target{0, 12};
    ASSERT_NO_FATAL_FAILURE(order(target));
    ASSERT_NO_FATAL_FAILURE(play(target));
    EXPECT_EQ(state.find_unit(infantry[0])->location, target);
    ASSERT_EQ(ends.size(), 1u);
    EXPECT_TRUE(ends[0].reason.empty()) << ends[0].reason;
}

TEST_F(Unexplored_test, it_ends_where_it_can_come_no_nearer)
{
    const Tile_coordinate target{0, 12};
    set_water_ring(target, 4); // farther from the target than the unit sees
    ASSERT_NO_FATAL_FAILURE(order(target));
    ASSERT_NO_FATAL_FAILURE(play(target));
    ASSERT_EQ(ends.size(), 1u);
    EXPECT_EQ(ends[0].target, target);
    EXPECT_EQ(state.map.distance(state.find_unit(infantry[0])->location, target), 5);
    EXPECT_NE(ends[0].reason.find("it can come no nearer"), std::string::npos) << ends[0].reason;
}

TEST_F(Unexplored_test, it_ends_when_the_hex_turns_out_to_be_impassable)
{
    const Tile_coordinate target{0, 12};
    set_terrain(target, 1);
    ASSERT_NO_FATAL_FAILURE(order(target));
    ASSERT_NO_FATAL_FAILURE(play(target));
    ASSERT_EQ(ends.size(), 1u);
    EXPECT_NE(ends[0].reason.find("explored now: the unit cannot enter its terrain"), std::string::npos) << ends[0].reason;
}

TEST_F(Unexplored_test, it_ends_when_the_hex_turns_out_to_be_behind_water)
{
    const Tile_coordinate target{0, 12};
    set_water_ring(target, 1);
    ASSERT_NO_FATAL_FAILURE(order(target));
    ASSERT_NO_FATAL_FAILURE(play(target));
    ASSERT_EQ(ends.size(), 1u);
    EXPECT_NE(ends[0].reason.find("explored now: the explored hexes do not connect"), std::string::npos) << ends[0].reason;
}

TEST_F(Unexplored_test, a_stage_that_another_unit_took_is_replaced_by_a_nearer_one_only)
{
    const Tile_coordinate target{0, 12};
    const Tile_coordinate stage = find_nearest_reachable(get_tiles(), state, *state.find_unit(infantry[0]), target, Path_mode::fewest_move_points);
    ASSERT_NO_FATAL_FAILURE(order(target));
    static_cast<void>(add(0, infantry_unit_type, stage));
    ASSERT_NO_FATAL_FAILURE(play(target));
    ASSERT_EQ(ends.size(), 1u);
    EXPECT_TRUE(ends[0].reason.empty()) << ends[0].reason; // the way there has shown nearer ones
}

TEST_F(Unexplored_test, it_ends_when_its_stage_is_taken_and_none_is_nearer)
{
    const Tile_coordinate target{0, 12};
    const Tile_coordinate stage = find_nearest_reachable(get_tiles(), state, *state.find_unit(infantry[0]), target, Path_mode::fewest_move_points);
    set_water_ring(target, state.map.distance(stage, target) - 1);
    ASSERT_NO_FATAL_FAILURE(order(target));
    static_cast<void>(add(0, infantry_unit_type, stage));
    ASSERT_NO_FATAL_FAILURE(play(target));
    ASSERT_EQ(ends.size(), 1u);
    EXPECT_NE(ends[0].reason.find("its way is blocked"), std::string::npos) << ends[0].reason;
}

TEST_F(Unit_orders_test, orders_end_with_the_unit)
{
    orders.set_move_to(state, infantry[0], {0, 10});
    orders.toggle_sentry(infantry[0]);
    state.remove_unit(infantry[0]);
    update();
    EXPECT_FALSE(orders.get_move_to(infantry[0]).has_value());
    EXPECT_FALSE(orders.is_on_sentry(infantry[0]));
    EXPECT_EQ(take_all_steps(), 0);
}

TEST_F(Unit_orders_test, a_unit_with_a_shot_waits_only_while_it_has_a_target)
{
    constexpr unit_t artillery = 25; // range 8
    const unit_id_t  gun       = add(0, artillery, {10, 12});
    state.turn                        = state.parameters.protection_turn_count + 1;
    state.find_unit(gun)->move_points = 0;
    update();
    EXPECT_FALSE(orders.is_waiting(gun));

    static_cast<void>(add(1, infantry_unit_type, {10, 8}));
    update();
    EXPECT_TRUE(orders.is_waiting(gun));
    orders.skip(gun);
    EXPECT_FALSE(orders.is_waiting(gun));
    orders.wake(gun);

    std::vector<Tile_coordinate> targets;
    static_cast<void>(add(1, infantry_unit_type, {10, 11})); // next to it
    find_fire_targets(get_tiles(), state, *state.find_unit(gun), targets);
    EXPECT_EQ(targets, (std::vector<Tile_coordinate>{{10, 8}}));

    state.find_unit(gun)->shots_fired = 3;
    update();
    EXPECT_FALSE(orders.is_waiting(gun));
    state.find_unit(gun)->shots_fired = 0;
    state.turn                        = state.parameters.protection_turn_count;
    update();
    EXPECT_FALSE(orders.is_waiting(gun));
}

} // namespace power_deluxe::test
