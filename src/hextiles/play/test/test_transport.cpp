#include "transport_fixture.hpp"

#include "random.hpp"
#include "rule_helpers.hpp"

#include <algorithm>
#include <array>
#include <map>

namespace hextiles::test {

class Transport_test : public Transport_fixture
{
protected:
    void expect_promise(const Transport_run& result)
    {
        EXPECT_EQ(result.end, Transport_end::arrived) << result.text;
        EXPECT_EQ(result.landing_round, result.first_plan.landing_rounds);
        EXPECT_EQ(result.rounds, result.first_plan.rounds);
        EXPECT_EQ(result.refused_count, 0);
        EXPECT_TRUE(result.left_behind.empty());
    }

    [[nodiscard]] auto has_wait(const Transport_run& result, const Transport_wait wait) const -> bool
    {
        return std::find(result.waits.begin(), result.waits.end(), std::string{c_str(wait)}) != result.waits.end();
    }

    Transport_run result;
};

TEST_F(Transport_test, a_ship_loads_from_the_neighbor_hex_and_lands_beside_the_water)
{
    const unit_id_t unit = add(0, infantry_unit_type, {3, 8});
    const unit_id_t ship = add(0, ship_type, {9, 3});
    ASSERT_NO_FATAL_FAILURE(run(ship, {unit}, target, result));
    expect_promise(result);
    EXPECT_EQ(result.first_plan.way, Transport_way::by_ship);
    EXPECT_EQ(state.find_unit(unit)->location, target);
    EXPECT_FALSE(is_city_terrain(get_tiles(), state.map, result.first_plan.load_hex));
    EXPECT_TRUE(has_wait(result, Transport_wait::units_on_their_way));
}

TEST_F(Transport_test, the_map_wraps)
{
    const unit_id_t unit = add(0, infantry_unit_type, {0, 8});
    const unit_id_t ship = add(0, ship_type, {19, 8});
    ASSERT_NO_FATAL_FAILURE(run(ship, {unit}, {15, 8}, result));
    expect_promise(result);
    EXPECT_GE(result.first_plan.unload_hex.x, 16);
    EXPECT_LE(result.rounds, 2);
}

TEST_F(Transport_test, the_loading_limit_splits_the_loading)
{
    static_cast<void>(add_city(0, {6, 8}));
    std::vector<unit_id_t> ids;
    for (int i = 0; i < 8; ++i) {
        ids.push_back(add(0, infantry_unit_type, {6, 8}));
    }
    const unit_id_t ship = add(0, ship_type, {6, 8}); // 6 in a round
    ASSERT_NO_FATAL_FAILURE(run(ship, ids, target, result));
    EXPECT_EQ(result.end, Transport_end::arrived) << result.text;
    EXPECT_TRUE(has_wait(result, Transport_wait::loading_limit));
    EXPECT_EQ(result.first_plan.units_per_trip, 8);
    EXPECT_EQ(result.first_plan.trip_count, 1);
    EXPECT_NEAR(result.landing_round, result.first_plan.landing_rounds, 1);
    EXPECT_GE(result.rounds, result.first_plan.rounds);
    for (const unit_id_t id : ids) {
        EXPECT_LE(state.map.distance(state.find_unit(id)->location, target), 2);
    }
}

TEST_F(Transport_test, more_units_than_a_trip_holds)
{
    static_cast<void>(add_city(0, {6, 8}));
    std::vector<unit_id_t> ids;
    for (int i = 0; i < 3; ++i) {
        ids.push_back(add(0, 24, {6, 8})); // Heavy AA, as large as a helicopter
    }
    static_cast<void>(add_city(0, {14, 8}));
    const unit_id_t helicopter = add(0, helicopter_type, {6, 8});
    ASSERT_NO_FATAL_FAILURE(run(helicopter, ids, {13, 8}, result));
    EXPECT_EQ(result.end, Transport_end::arrived) << result.text;
    EXPECT_EQ(result.first_plan.units_per_trip, 1);
    EXPECT_EQ(result.first_plan.trip_count, 3);
    EXPECT_NEAR(result.landing_round, result.first_plan.landing_rounds, 1);
    EXPECT_TRUE(result.left_behind.empty());
    for (const unit_id_t id : ids) {
        EXPECT_GT(state.find_unit(id)->location.x, 10);
    }
}

TEST_F(Transport_test, by_air_from_city_to_city)
{
    static_cast<void>(add_city(0, {13, 3}));
    const unit_id_t unit     = add(0, infantry_unit_type, {5, 8});
    const unit_id_t aircraft = add(0, aircraft_type, home_city);
    ASSERT_NO_FATAL_FAILURE(run(aircraft, {unit}, {13, 5}, result));
    expect_promise(result);
    EXPECT_EQ(result.first_plan.way, Transport_way::by_air);
    EXPECT_EQ(result.first_plan.load_hex, home_city);
    EXPECT_EQ(result.first_plan.unload_hex, (Tile_coordinate{13, 3}));
    EXPECT_EQ(state.find_unit(unit)->location, (Tile_coordinate{13, 5}));
}

TEST_F(Transport_test, by_parachute_to_a_hex_without_shore_and_city)
{
    const unit_id_t unit     = add(0, parachute_type, home_city);
    const unit_id_t aircraft = add(0, aircraft_type, home_city);
    ASSERT_NO_FATAL_FAILURE(run(aircraft, {unit}, target, result));
    EXPECT_EQ(result.end, Transport_end::arrived) << result.text;
    EXPECT_EQ(result.first_plan.way, Transport_way::by_parachute);
    EXPECT_EQ(result.landing_round, result.first_plan.landing_rounds);
    EXPECT_EQ(result.first_plan.landing_hex, target);
    EXPECT_EQ(state.find_unit(unit)->location, target);
    EXPECT_EQ(state.find_unit(aircraft)->location, home_city); // it flew back
}

TEST_F(Transport_test, a_helicopter_with_a_heavy_unit)
{
    static_cast<void>(add_city(0, {13, 3}));
    const unit_id_t unit       = add(0, artillery_type, home_city);
    const unit_id_t helicopter = add(0, helicopter_type, {3, 3});
    ASSERT_NO_FATAL_FAILURE(run(helicopter, {unit}, {13, 6}, result));
    expect_promise(result);
    EXPECT_EQ(state.find_unit(unit)->location, (Tile_coordinate{13, 6}));
}

// The target is out of the range of the aircraft from its city
TEST_F(Transport_test, an_aircraft_carrier_as_a_base)
{
    make_islands(60, 30, [](const Tile_coordinate position) -> bool { return position.x < 3; });
    static_cast<void>(add_city(0, {2, 8}));
    const unit_id_t first  = add(0, at_fighter_type, {2, 8});
    const unit_id_t second = add(0, at_fighter_type, {2, 8});
    const unit_id_t ship   = add(0, base_ship_type, {3, 8});
    const unit_id_t enemy  = add(1, get_tiles().get_city_unit_type(4), {30, 15});
    set_terrain({30, 15}, find_city_terrain(4));
    learn_all();
    ASSERT_NO_FATAL_FAILURE(run(ship, {first, second}, {30, 15}, result));
    EXPECT_EQ(result.end, Transport_end::arrived) << result.text;
    ASSERT_NE(state.find_unit(first), nullptr);
    EXPECT_EQ(state.map.distance(state.find_unit(first)->location, {30, 15}), 1);
    look();
    EXPECT_LT(planner.get_steps_home(*state.find_unit(first), state.find_unit(first)->location).value(), state.find_unit(first)->fuel);
    EXPECT_NE(state.find_unit(enemy), nullptr);
}

TEST_F(Transport_test, heavy_ships_do_not_enter_light_water)
{
    make_islands(40, 16, [](const Tile_coordinate position) -> bool { return position.x < 5; }, light_water);
    static_cast<void>(add_city(0, {4, 8}));
    const unit_id_t aircraft = add(0, at_fighter_type, {4, 8});
    static_cast<void>(add(0, base_ship_type, {4, 8}));
    expect_obstacle(Transport_way::by_ship, aircraft, {24, 8}, Transport_obstacle::no_shore_there);
}

TEST_F(Transport_test, the_ship_fuels_before_it_goes_too_far)
{
    static_cast<void>(add_city(0, {6, 3}));
    const unit_id_t unit = add(0, infantry_unit_type, {6, 8});
    const unit_id_t ship = add(0, ship_type, {7, 8});
    state.find_unit(ship)->fuel = 5;
    ASSERT_NO_FATAL_FAILURE(run(ship, {unit}, target, result));
    EXPECT_EQ(result.end, Transport_end::arrived) << result.text;
    EXPECT_TRUE(has_wait(result, Transport_wait::refueling));
    EXPECT_NEAR(result.rounds, result.first_plan.rounds, 2);
    look();
    EXPECT_GE(state.find_unit(ship)->fuel, planner.get_steps_home(*state.find_unit(ship), state.find_unit(ship)->location).value());
}

TEST_F(Transport_test, the_units_stop_beside_an_enemy_in_the_target)
{
    const unit_id_t enemy = add(1, 1, target);
    const unit_id_t unit  = add(0, panzer_type, {6, 8});
    const unit_id_t ship  = add(0, ship_type, {7, 8});
    ASSERT_NO_FATAL_FAILURE(run(ship, {unit}, target, result));
    expect_promise(result);
    EXPECT_EQ(state.map.distance(state.find_unit(unit)->location, target), 1);
    EXPECT_EQ(state.find_unit(enemy)->hit_points, 15);
}

// What can go wrong on the way

TEST_F(Transport_test, the_carrier_is_lost)
{
    const unit_id_t first  = add(0, infantry_unit_type, {6, 8});
    const unit_id_t second = add(0, infantry_unit_type, {6, 9});
    const unit_id_t ship   = add(0, ship_type, {7, 3});
    ASSERT_NO_FATAL_FAILURE(run(ship, {first, second}, target, result, [this, ship](const int round) -> void { if (round == 2) { state.remove_unit(ship); } }));
    EXPECT_EQ(result.end, Transport_end::carrier_lost);
    EXPECT_EQ(result.text, "The carrier is lost");
}

TEST_F(Transport_test, a_unit_is_lost)
{
    const unit_id_t first  = add(0, infantry_unit_type, {6, 8});
    const unit_id_t second = add(0, infantry_unit_type, {2, 8});
    const unit_id_t ship   = add(0, ship_type, {7, 8});
    ASSERT_NO_FATAL_FAILURE(run(ship, {first, second}, target, result, [this, second](const int round) -> void { if (round == 2) { state.remove_unit(second); } }));
    EXPECT_EQ(result.end, Transport_end::arrived) << result.text;
    EXPECT_EQ(state.find_unit(first)->location, target);

    const unit_id_t third = add(0, infantry_unit_type, {6, 8});
    ASSERT_NO_FATAL_FAILURE(run(ship, {third}, {12, 3}, result, [this, third](const int round) -> void { if (round == 2) { state.remove_unit(third); } }));
    EXPECT_EQ(result.end, Transport_end::units_lost);
}

TEST_F(Transport_test, the_places_to_load_and_to_land_are_taken)
{
    const unit_id_t unit = add(0, infantry_unit_type, {2, 8});
    const unit_id_t ship = add(0, ship_type, {9, 8});
    ASSERT_NO_FATAL_FAILURE(
        run(
            ship, {unit}, target, result,
            [this, ship](const int round) -> void {
                // Own units come to where it wants to go
                const Tile_coordinate load_hex = result.first_plan.load_hex;
                if ((round == 2) && (state.find_unit(ship)->location != load_hex)) {
                    static_cast<void>(add(0, ship_type, load_hex));
                }
                if (round == 3) {
                    for (coordinate_t y = 6; y <= 10; ++y) {
                        static_cast<void>(add(0, infantry_unit_type, {11, y}));
                    }
                }
            }
        )
    );
    EXPECT_EQ(result.end, Transport_end::arrived) << result.text;
    EXPECT_EQ(state.find_unit(unit)->location, target);
}

TEST_F(Transport_test, an_enemy_appears_where_the_unit_would_land)
{
    const unit_id_t unit = add(0, infantry_unit_type, {6, 8});
    const unit_id_t ship = add(0, ship_type, {7, 8});
    bool            has_appeared = false;
    ASSERT_NO_FATAL_FAILURE(
        run(
            ship, {unit}, {13, 2}, result,
            [this, &has_appeared](const int) -> void {
                if (!has_appeared) {
                    has_appeared = true;
                    static_cast<void>(add(1, panzer_type, result.first_plan.landing_hex));
                }
            },
            0.9
        )
    );
    EXPECT_TRUE((result.end == Transport_end::arrived) || (result.obstacle == Transport_obstacle::too_dangerous)) << result.text;
    EXPECT_EQ(result.refused_count, 0);
}

TEST_F(Transport_test, a_fleet_closes_the_water)
{
    const unit_id_t unit = add(0, infantry_unit_type, {6, 8});
    const unit_id_t ship = add(0, ship_type, {7, 3});
    ASSERT_NO_FATAL_FAILURE(
        run(
            ship, {unit}, target, result,
            [this](const int round) -> void {
                if (round == 2) {
                    for (const coordinate_t y : {coordinate_t{2}, coordinate_t{6}, coordinate_t{10}, coordinate_t{14}}) {
                        static_cast<void>(add(1, cruiser_type, {10, y}));
                        static_cast<void>(add(1, cruiser_type, {17, y}));
                    }
                }
            },
            0.1
        )
    );
    EXPECT_EQ(result.end, Transport_end::closed);
    EXPECT_EQ(result.text, "The way is too dangerous");
}

TEST_F(Transport_test, the_city_to_unload_in_falls_and_the_aircraft_comes_back)
{
    make_islands(40, 16, [](const Tile_coordinate position) -> bool { return (position.x < 6) || ((position.x > 14) && (position.x < 20)); });
    static_cast<void>(add_city(0, home_city));
    const unit_id_t city     = add_city(0, {16, 8});
    const unit_id_t unit     = add(0, infantry_unit_type, home_city);
    const unit_id_t aircraft = add(0, aircraft_type, home_city);
    ASSERT_NO_FATAL_FAILURE(
        run(
            aircraft, {unit}, {18, 8}, result,
            [this, city](const int round) -> void {
                if (round == 2) {
                    state.remove_unit(city);
                    static_cast<void>(add(1, get_tiles().get_city_unit_type(4), {16, 8}));
                }
            }
        )
    );
    EXPECT_EQ(result.end, Transport_end::closed);
    EXPECT_EQ(result.text, "There is no city that leads to the target");
    EXPECT_EQ(result.left_behind.size(), 1u);
    ASSERT_NE(state.find_unit(aircraft), nullptr);
    EXPECT_EQ(state.find_unit(aircraft)->location, home_city);
    EXPECT_EQ(state.find_unit(unit)->carrier, aircraft);
}

TEST_F(Transport_test, a_hidden_unit_comes_up_first)
{
    set_terrain({6, 8}, 41);
    learn_all();
    const unit_id_t unit = add(0, infantry_unit_type, {4, 8});
    set_terrain({4, 8}, 41);
    learn_all();
    state.find_unit(unit)->mode = Unit_mode::low;
    const unit_id_t ship = add(0, ship_type, {7, 8});
    ASSERT_NO_FATAL_FAILURE(run(ship, {unit}, target, result));
    EXPECT_EQ(result.end, Transport_end::arrived) << result.text;
    EXPECT_EQ(state.find_unit(unit)->mode, Unit_mode::normal);
}

// The host refuses a command, as for an enemy that nobody has seen
TEST_F(Transport_test, a_refused_hex_is_not_tried_again)
{
    const unit_id_t unit = add(0, infantry_unit_type, {6, 8});
    const unit_id_t ship = add(0, ship_type, {7, 8});
    Transport       transport{get_tiles(), ship, {unit}, target, 0.5};
    Tile_coordinate refused_hex{0, 0};
    bool            has_refused = false;
    for (int count = 0; count < 100; ++count) {
        look();
        const Transport_step step = transport.next(planner);
        if (!step.command.has_value()) {
            ASSERT_EQ(step.end, Transport_end::none);
            ASSERT_NO_FATAL_FAILURE(end_turn());
            continue;
        }
        const Unload_command* const unload = std::get_if<Unload_command>(&step.command.value());
        if ((unload != nullptr) && !has_refused) {
            has_refused = true;
            refused_hex = unload->target;
            transport.on_refused(planner);
            continue;
        }
        ASSERT_EQ(execute(get_tiles(), state, 0, step.command.value(), events), Command_result::ok);
        if (unload != nullptr) {
            EXPECT_NE(unload->target, refused_hex);
            return;
        }
    }
    FAIL() << "it did not land";
}

// Nothing happens on the way, so the plan tells when the unit is there
TEST_F(Transport_test, the_plan_for_one_unit_is_right_on_random_islands)
{
    Random             random{99};
    std::array<int, 3> way_counts{};
    int                closed_count = 0;
    int                exact_count  = 0;
    for (int game = 0; game < 400; ++game) {
        SCOPED_TRACE("game " + std::to_string(game));
        const std::vector<Tile_coordinate> centers = make_random_islands(random);
        const unit_id_t                    unit    = add(0, (random.uniform(2) == 0) ? infantry_unit_type : parachute_type, centers[0]);
        const unit_id_t                    carrier = add_random_carrier(random, centers[0]);
        ASSERT_NO_FATAL_FAILURE(run(carrier, {unit}, centers[2], result));
        if (result.end == Transport_end::closed) {
            ++closed_count;
            EXPECT_NE(result.obstacle, Transport_obstacle::none);
            continue;
        }
        EXPECT_EQ(result.end, Transport_end::arrived) << result.text;
        EXPECT_LE(result.first_round, result.first_plan.rounds); // a later plan can find a better way
        exact_count += (result.first_round == result.first_plan.rounds) ? 1 : 0;
        ++way_counts[static_cast<std::size_t>(result.first_plan.way)];
    }
    GTEST_LOG_(INFO) << way_counts[0] << " by ship, " << way_counts[1] << " by air, " << way_counts[2] << " by parachute, " << closed_count << " closed, " << exact_count << " as promised";
    EXPECT_GE(exact_count, ((way_counts[0] + way_counts[1] + way_counts[2]) * 97) / 100);
    for (const int way_count : way_counts) {
        EXPECT_GT(way_count, 20);
    }
}

// Units and enemies come and go by chance: every transport ends, and no command is refused
TEST_F(Transport_test, random_transports_end_without_a_refused_command)
{
    Random                     random{4711};
    std::map<std::string, int> ends;
    std::map<int, int>         differences; // rounds that groups took less those promised, when nothing happened
    for (int game = 0; game < 400; ++game) {
        SCOPED_TRACE("game " + std::to_string(game));
        const std::vector<Tile_coordinate> centers    = make_random_islands(random);
        const int                          unit_count = 1 + random.uniform(5);
        std::vector<unit_id_t>             ids;
        for (int i = 0; i < unit_count; ++i) {
            ids.push_back(add(0, (random.uniform(3) == 0) ? infantry_unit_type : parachute_type, centers[0]));
        }
        const unit_id_t carrier  = add_random_carrier(random, centers[0]);
        const auto      pick_hex = [&random]() -> Tile_coordinate {
            return Tile_coordinate{static_cast<coordinate_t>(random.uniform(30)), static_cast<coordinate_t>(random.uniform(20))};
        };
        const auto add_somewhere = [this, &pick_hex](const int player, const unit_t type) -> void {
            const Tile_coordinate position     = pick_hex();
            const bool            can_be_there = (get_terrain_type_at(get_tiles(), state.map, position).move_type_allow_mask & get_tiles().get_unit_type(type).move_type_bits) != 0u;
            if (can_be_there && (count_hex_units(state, position) == 0)) {
                static_cast<void>(add(player, type, position));
            }
        };
        const bool is_calm = random.uniform(3) == 0;
        for (int i = is_calm ? 3 : random.uniform(4); i < 3; ++i) {
            add_somewhere(1, (random.uniform(2) == 0) ? panzer_type : cruiser_type);
        }
        const auto disturb = [&](const int) -> void {
            switch (is_calm ? 99 : random.uniform(12)) {
                case 0: add_somewhere(1, cruiser_type); break;
                case 1: add_somewhere(1, panzer_type);  break;
                case 2: state.remove_unit(ids[static_cast<std::size_t>(random.uniform(unit_count))]); break;
                case 3: add_somewhere(0, ship_type); break;
                case 4: add_somewhere(0, infantry_unit_type); break;
                case 5: {
                    const Unit* const city = find_city_unit(get_tiles(), state, centers[static_cast<std::size_t>(random.uniform(2))]);
                    if ((city != nullptr) && (random.uniform(3) == 0)) {
                        state.remove_unit(city->id);
                    }
                    break;
                }
                case 6: {
                    if (random.uniform(6) == 0) {
                        state.remove_unit(carrier);
                    }
                    break;
                }
                default: break;
            }
        };
        ASSERT_NO_FATAL_FAILURE(run(carrier, ids, centers[2], result, disturb, 0.7));
        EXPECT_EQ(result.refused_count, 0);
        EXPECT_NE(result.end, Transport_end::takes_too_long);
        ++ends[(result.end == Transport_end::closed) ? ("Closed: " + result.text) : result.text];
        if (is_calm && (result.end == Transport_end::arrived)) {
            EXPECT_LE(result.first_round, result.first_plan.first_rounds + 4); // they get in the way of each other
            ++differences[result.rounds - result.first_plan.rounds];
        }
        if (HasFailure()) {
            return;
        }
    }
    for (const std::pair<const std::string, int>& entry : ends) {
        GTEST_LOG_(INFO) << entry.second << " x " << entry.first;
    }
    for (const std::pair<const int, int>& entry : differences) {
        GTEST_LOG_(INFO) << entry.second << " x " << entry.first << " rounds more than promised for the whole group";
    }
    EXPECT_GT(ends[c_str(Transport_end::arrived)], 100);
}

} // namespace hextiles::test
