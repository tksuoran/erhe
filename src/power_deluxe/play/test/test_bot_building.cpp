#include "game_fixture.hpp"

#include "bot.hpp"
#include "bridge_planner.hpp"
#include "building.hpp"
#include "player_view.hpp"
#include "rule_helpers.hpp"
#include "way_traffic.hpp"

#include <algorithm>
#include <variant>
#include <vector>

namespace power_deluxe::test {

// Decisions about building. Only the units that a test adds and the cities are there, and player 0 knows the map.
class Bot_building : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        state.turn = state.parameters.protection_turn_count + 1;
        for (const unit_id_t unit : infantry) {
            state.remove_unit(unit);
        }
        state.remove_unit(cities[1]);
        set_terrain(get_city_location(1), Terrain_default);
        state.map.for_each_tile([this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); });
        // Far away, and player 0 does not know that there is a city
        set_terrain(enemy_city, find_city_terrain(4));
        static_cast<void>(add(1, get_tiles().get_city_unit_type(4), enemy_city));
    }

    void set_known_terrain(const Tile_coordinate position, const terrain_t terrain)
    {
        set_terrain(position, terrain);
        state.known_terrain[0].learn(position, state.map.get_terrain_tile(position));
    }

    auto add_resting(const unit_t type, const Tile_coordinate position) -> unit_id_t
    {
        const unit_id_t unit = add(0, type, position);
        state.find_unit(unit)->move_points = 0;
        return unit;
    }

    auto add_city(const int player, const Tile_coordinate position) -> unit_id_t
    {
        set_known_terrain(position, find_city_terrain(4));
        return add(player, get_tiles().get_city_unit_type(4), position);
    }

    // The turn of player 0, and then that of player 1 without commands. What the cities have made is taken away.
    [[nodiscard]] auto play_turn(Bot& bot) -> std::vector<Game_command>
    {
        std::vector<Game_command>    commands;
        const std::vector<Unit>      before = state.units;
        Player_view                  view;
        for (int i = 0; i < 1000; ++i) {
            make_player_view(get_tiles(), state, 0, events, view);
            bot.on_view(view);
            const Game_command   command = bot.next_command(view);
            const Command_result result  = execute(get_tiles(), state, 0, command, events);
            EXPECT_EQ(result, Command_result::ok) << c_str(result);
            bot.on_result(result);
            if (std::holds_alternative<End_round_command>(command)) {
                break;
            }
            commands.push_back(command);
        }
        EXPECT_EQ(execute(get_tiles(), state, 1, End_round_command{}, events), Command_result::ok);
        for (const Unit& unit : std::vector<Unit>{state.units}) {
            if (std::none_of(before.begin(), before.end(), [&unit](const Unit& other) -> bool { return other.id == unit.id; })) {
                state.remove_unit(unit.id);
            }
        }
        return commands;
    }

    [[nodiscard]] auto count_builds(const std::vector<Game_command>& commands, const Building building) -> int
    {
        return static_cast<int>(
            std::count_if(
                commands.begin(), commands.end(),
                [building](const Game_command& command) -> bool {
                    const Build_command* const build = std::get_if<Build_command>(&command);
                    return (build != nullptr) && (build->building == building);
                }
            )
        );
    }

    [[nodiscard]] auto count_builds_in_turn(const Building building, const Bot_settings& settings = Bot_settings{}) -> int
    {
        Bot              bot{get_tiles(), 1, 0, settings};
        const Game_state start = state;
        const int        count = count_builds(play_turn(bot), building);
        state = start;
        return count;
    }

    [[nodiscard]] auto get_terrain(const Tile_coordinate position) const -> terrain_t
    {
        return get_tiles().get_terrain_from_tile(state.map.get_terrain_tile(position));
    }

    [[nodiscard]] auto count_terrain(const Building building) const -> int
    {
        int       count     = 0;
        const int move_cost = get_tiles().get_terrain_type(get_building_info(building).terrain).move_cost;
        state.map.for_each_tile(
            [this, &count, move_cost](const Tile_coordinate position) -> void {
                count += (get_terrain_type_at(get_tiles(), state.map, position).move_cost == move_cost) ? 1 : 0;
            }
        );
        return count;
    }

    static constexpr terrain_t water        = 1;
    static constexpr terrain_t coast        = 6;
    static constexpr terrain_t forest       = 41;
    static constexpr terrain_t desert       = 51; // 25 move points
    static constexpr unit_t    settler      = 1;
    static constexpr unit_t    anti_tank    = 4;
    static constexpr unit_t    engineers    = 5;
    static constexpr unit_t    panzer       = 7;
    static constexpr unit_t    heavy_panzer = 8;
    static constexpr unit_t    fighter      = 10;
    static constexpr unit_t    artillery    = 25;

    const Tile_coordinate enemy_city {10, 4};
    const Tile_coordinate above_enemy{10, 7}; // sees the city
    const Tile_coordinate field      {10, 12};
    const Tile_coordinate two_south  {10, 14};
};

TEST_F(Bot_building, a_waiting_unit_digs_in_where_a_stronger_enemy_can_come)
{
    const unit_id_t unit = add_resting(infantry_unit_type, field);
    static_cast<void>(add(1, heavy_panzer, two_south));
    EXPECT_EQ(count_builds_in_turn(Building::fortress), 1);
    EXPECT_EQ(count_builds_in_turn(Building::fortress, make_settings_without_building()), 0);

    Bot bot{get_tiles(), 1, 0};
    EXPECT_EQ(count_builds(play_turn(bot), Building::fortress), 1);
    int count = 0;
    for (int turn = 0; turn < 6; ++turn) {
        count += static_cast<int>(play_turn(bot).size());
    }
    EXPECT_LE(count, 2); // the production of the city
    EXPECT_EQ(state.find_unit(unit)->location, field);
    EXPECT_EQ(get_terrain(field), Terrain_fortress);
}

TEST_F(Bot_building, nobody_digs_in_without_a_reason)
{
    static_cast<void>(add(0, anti_tank, field));
    EXPECT_EQ(count_builds_in_turn(Building::fortress), 0);
    const Game_state start = state;

    static_cast<void>(add(1, settler, two_south)); // loses against it
    EXPECT_EQ(count_builds_in_turn(Building::fortress), 0);

    state = start;
    static_cast<void>(add(1, heavy_panzer, two_south));
    state.turn = state.parameters.protection_turn_count - 1; // nobody attacks before the next turn of the unit
    EXPECT_EQ(count_builds_in_turn(Building::fortress), 0);
}

TEST_F(Bot_building, a_unit_that_can_hide_hides_and_a_gun_fires)
{
    static_cast<void>(add(1, heavy_panzer, two_south));
    const Game_state start = state;
    static_cast<void>(add_resting(anti_tank, field));
    set_known_terrain(field, forest);
    EXPECT_EQ(count_builds_in_turn(Building::fortress), 0);
    state = start;
    set_known_terrain(field, Terrain_default);
    const unit_id_t gun = add_resting(artillery, field);
    state.find_unit(gun)->shots_fired = get_tiles().get_unit_type(artillery).ranged_attack_count_per_turn;
    EXPECT_EQ(count_builds_in_turn(Building::fortress), 0);
}

// An enemy that comes and goes
TEST_F(Bot_building, a_unit_does_not_begin_again_and_again)
{
    for (const int period : {1, 2, 3, 5}) {
        const Game_state start = state;
        const unit_id_t unit  = add_resting(anti_tank, field);
        const unit_id_t enemy = add(1, heavy_panzer, two_south);
        Bot             bot{get_tiles(), 1, 0};
        int             count = 0;
        for (int turn = 0; turn < 40; ++turn) {
            if ((state.find_unit(enemy) == nullptr) || (state.find_unit(unit) == nullptr)) {
                break; // it attacked
            }
            state.find_unit(enemy)->location = ((turn / period) % 2 == 0) ? two_south : Tile_coordinate{10, 1};
            count += count_builds(play_turn(bot), Building::fortress);
        }
        EXPECT_LE(count, 8) << period;
        GTEST_LOG_(INFO) << "period " << period << ": " << count << " fortresses begun in 40 turns";
        state = start;
    }
}

TEST_F(Bot_building, a_unit_razes_the_fortress_that_it_leaves_to_the_enemy)
{
    set_known_terrain(field, Terrain_fortress);
    const unit_id_t unit = add(0, anti_tank, field);
    state.find_unit(unit)->hit_points = 2; // goes home
    const Game_state start = state;
    static_cast<void>(add(1, heavy_panzer, two_south));
    EXPECT_EQ(count_builds_in_turn(Building::plain), 1);
    EXPECT_EQ(count_builds_in_turn(Building::plain, make_settings_without_building()), 0);

    state = start;
    static_cast<void>(add_resting(fighter, {10, 9}));
    static_cast<void>(add(1, heavy_panzer, {13, 9})); // sees and threatens it, and is not near the fortress
    EXPECT_EQ(count_builds_in_turn(Building::plain), 0);
}

class Bot_roads : public Bot_building
{
protected:
    // A land of desert, and an enemy city that the bot knows of
    void SetUp() override
    {
        Bot_building::SetUp();
        state.map.for_each_tile(
            [this](const Tile_coordinate position) -> void {
                if (!is_city_terrain(get_tiles(), state.map, position)) {
                    set_known_terrain(position, desert);
                }
            }
        );
        static_cast<void>(add_resting(fighter, above_enemy));
    }
};

TEST_F(Bot_roads, a_settler_lays_a_road_from_the_city_toward_the_enemy)
{
    static_cast<void>(add(0, settler, get_city_location(0)));
    const Game_state start = state;
    Bot bot{get_tiles(), 1, 0, Bot_settings{.fields = Field_policy::never}};
    for (int turn = 0; turn < 15; ++turn) {
        static_cast<void>(play_turn(bot));
        for (Unit& unit : state.units) {
            unit.fuel = std::max(unit.fuel, 5); // the eyes stay in the air
        }
    }
    const int road_count = count_terrain(Building::road);
    EXPECT_GE(road_count, 2);
    EXPECT_LE(road_count, 8); // and not all over the land
    Tile_coordinate next_to_city = get_city_location(0);
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate neighbor = state.map.neighbor(get_city_location(0), direction);
        next_to_city = (get_terrain_type_at(get_tiles(), state.map, neighbor).move_cost == 10) ? neighbor : next_to_city;
    }
    EXPECT_NE(next_to_city, get_city_location(0));

    state = start;
    Bot without{get_tiles(), 1, 0, make_settings_without_building()};
    for (int turn = 0; turn < 5; ++turn) {
        EXPECT_EQ(count_builds(play_turn(without), Building::road), 0);
    }
}

// Rule R24
TEST_F(Bot_roads, a_settler_builds_the_fields_of_its_city_first_and_no_road_over_them)
{
    static_cast<void>(add(0, settler, get_city_location(0)));
    EXPECT_EQ(count_city_fields(get_tiles(), state.map, get_city_location(0)), 0);
    const Game_state start = state;
    Bot bot{get_tiles(), 1, 0, make_settings_without_scouts()};
    for (int turn = 0; turn < 15; ++turn) {
        static_cast<void>(play_turn(bot));
        for (Unit& unit : state.units) {
            unit.fuel = std::max(unit.fuel, 5); // the eyes stay in the air
        }
    }
    EXPECT_EQ(count_city_fields(get_tiles(), state.map, get_city_location(0)), max_city_field_count);

    state = start;
    Bot without{get_tiles(), 1, 0, make_settings_without_building()};
    for (int turn = 0; turn < 5; ++turn) {
        EXPECT_EQ(count_builds(play_turn(without), Building::field), 0);
    }
}

TEST_F(Bot_roads, a_settler_connects_free_cities_and_builds_no_road_to_nowhere)
{
    for (const Unit& unit : std::vector<Unit>{state.units}) { // nobody sees the enemy
        if (unit.type == fighter) {
            state.remove_unit(unit.id);
        }
    }
    const Game_state start = state;
    static_cast<void>(add(0, settler, get_city_location(0)));
    Bot connecting_bot{get_tiles(), 1, 0}; // the city that it remembers looks like a free one, so a road connects it
    EXPECT_GE(count_builds(play_turn(connecting_bot), Building::road), 1);

    state = start;
    state.known_terrain[0].learn(enemy_city, get_tiles().get_terrain_tile_from_terrain(desert));
    static_cast<void>(add(0, settler, get_city_location(0)));
    Bot bot{get_tiles(), 1, 0};
    for (int turn = 0; turn < 8; ++turn) {
        const std::vector<Game_command> commands = play_turn(bot);
        EXPECT_EQ(count_builds(commands, Building::road) + count_builds(commands, Building::plain), 0);
    }
}

TEST_F(Bot_roads, traffic_is_worth_a_road_on_the_own_half_of_the_way_only)
{
    const Tile_coordinate home = get_city_location(0);
    const Tile_coordinate goal{static_cast<coordinate_t>(home.x + 8), home.y};
    Way_traffic           traffic{get_tiles()};
    const Travelers       travelers{
        .units = {Traveler{.location = home, .move_type_bits = 1u << Movement_type::bit_light_ground, .move_points = 30, .worth = 3.0}},
        .goals = {goal}
    };
    traffic.start(state, 0, travelers, std::vector<Tile_coordinate>{home});
    double first = 0.0;
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        first = std::max(first, traffic.get_value(state.map.neighbor(home, direction), 15));
    }
    EXPECT_GT(first, 0.5);
    EXPECT_LT(first, 1.5); // half a turn of a unit worth 3
    state.map.hex_circle(goal, 0, 3, [&traffic](const Tile_coordinate position) -> void { EXPECT_EQ(traffic.get_value(position, 15), 0.0); });
    EXPECT_EQ(traffic.get_value({home.x, static_cast<coordinate_t>(home.y + 6)}, 15), 0.0); // nobody goes there
}

TEST_F(Bot_roads, a_city_makes_one_settler_for_the_roads_unless_an_enemy_is_near)
{
    for (const coordinate_t y : std::initializer_list<coordinate_t>{1, 7, 10, 13}) {
        static_cast<void>(add_city(0, {0, y}));
    }
    const auto count_settlers = [this](const Bot_settings& settings, const std::vector<Tile_coordinate>& enemies) -> int {
        Bot              bot{get_tiles(), 1, 0, settings};
        const Game_state start = state;
        int              count = 0;
        for (int turn = 0; turn < 25; ++turn) {
            for (const Unit& unit : std::vector<Unit>{state.units}) { // the lost ones are replaced
                if (unit.type == panzer) {
                    state.remove_unit(unit.id);
                }
            }
            for (const Tile_coordinate enemy : enemies) {
                static_cast<void>(add(1, panzer, enemy));
            }
            static_cast<void>(play_turn(bot));
            count = std::max(count, static_cast<int>(std::count_if(state.units.begin(), state.units.end(), [](const Unit& unit) -> bool { return unit.production == settler; })));
            for (Unit& unit : state.units) {
                unit.fuel = std::max(unit.fuel, 5);
            }
        }
        state = start;
        return count;
    };
    EXPECT_EQ(count_settlers(make_settings_without_building(), {}), 0);
    EXPECT_EQ(count_settlers(Bot_settings{}, {}), 1);
    EXPECT_EQ(count_settlers(Bot_settings{}, {{3, 2}, {3, 8}, {3, 12}}), 0); // each city has one within 6 hexes
}

// The production plan wants one builder for each 4 cities with room for fields (rule R24), and begins one at a time
TEST_F(Bot_roads, the_production_plan_wants_one_builder_for_four_cities)
{
    for (const coordinate_t y : std::initializer_list<coordinate_t>{1, 4, 7, 10, 13}) {
        static_cast<void>(add_city(0, {0, y}));
        static_cast<void>(add_city(0, {2, static_cast<coordinate_t>(y + 1)}));
    }
    const int city_count = static_cast<int>(std::count_if(state.units.begin(), state.units.end(), [](const Unit& unit) -> bool { return (unit.player == 0) && is_city(get_tiles(), unit); }));
    ASSERT_EQ(city_count, 11);
    const auto count_builders = [this](const Bot_settings& settings) -> int {
        Bot              bot{get_tiles(), 1, 0, settings};
        const Game_state start = state;
        int              most  = 0;
        for (int turn = 0; turn < 50; ++turn) {
            static_cast<void>(play_turn(bot));
            most = std::max(most, static_cast<int>(std::count_if(state.units.begin(), state.units.end(), [](const Unit& unit) -> bool { return unit.production == settler; })));
            for (Unit& unit : state.units) {
                unit.fuel = std::max(unit.fuel, 5);
            }
        }
        state = start;
        return most;
    };
    EXPECT_EQ(count_builders(Bot_settings{.roads = Road_policy::never}), 2); // for the fields alone
    EXPECT_EQ(count_builders(make_settings_without_building()), 0);
}

// Two channels of shallow water around the world with the enemy city between them
class Bot_bridges : public Bot_building
{
protected:
    void SetUp() override
    {
        Bot_building::SetUp();
        state.map.for_each_tile(
            [this](const Tile_coordinate position) -> void {
                if ((position.x == 5) || (position.x == 15)) {
                    set_known_terrain(position, coast);
                }
            }
        );
        static_cast<void>(add_resting(fighter, above_enemy));
    }
};

TEST_F(Bot_bridges, engineers_bridge_the_water_that_stops_the_heavy_units)
{
    static_cast<void>(add(0, engineers, get_city_location(0)));
    for (const coordinate_t y : std::initializer_list<coordinate_t>{2, 7}) {
        static_cast<void>(add_resting(panzer, {1, y}));
    }
    const Game_state start = state;
    for (const bool is_building : {true, false}) {
        state = start;
        Bot_settings settings = is_building ? Bot_settings{} : make_settings_without_building();
        settings.scouts       = Scout_policy::never;
        Bot bot{get_tiles(), 1, 0, settings};
        for (int turn = 0; turn < 25; ++turn) {
            static_cast<void>(play_turn(bot));
            for (Unit& unit : state.units) {
                unit.fuel = std::max(unit.fuel, 5);
            }
        }
        int bridge_count = 0;
        for (const terrain_t bridge : {Terrain_bridge, Terrain_bridges[0], Terrain_bridges[1], Terrain_bridges[2]}) {
            state.map.for_each_tile([this, &bridge_count, bridge](const Tile_coordinate position) -> void { bridge_count += (get_terrain(position) == bridge) ? 1 : 0; });
        }
        EXPECT_EQ(bridge_count, is_building ? 1 : 0);
    }
}

TEST_F(Bot_bridges, a_bridge_is_planned_only_where_it_helps)
{
    Bridge_planner planner{get_tiles()};
    const Traveler traveler{.location = get_city_location(0), .move_type_bits = 1u << Movement_type::bit_heavy_ground, .move_points = 35, .worth = 1.6};
    const std::optional<Bridge_project> project = planner.find(state, 0, Travelers{.units = {traveler}, .goals = {enemy_city}});
    ASSERT_TRUE(project.has_value());
    EXPECT_EQ(project->hexes.size(), 1u);
    EXPECT_TRUE((project->hexes.front().x == 5) || (project->hexes.front().x == 15));
    EXPECT_EQ(state.map.distance(project->bank, project->hexes.front()), 1);
    EXPECT_GT(project->value, 0.0);

    Traveler walker = traveler; // crosses the shallow water
    walker.move_type_bits = 1u << Movement_type::bit_light_ground;
    EXPECT_FALSE(planner.find(state, 0, Travelers{.units = {walker}, .goals = {enemy_city}}).has_value());
    EXPECT_FALSE(planner.find(state, 0, Travelers{.units = {traveler}, .goals = {Tile_coordinate{2, 9}}}).has_value()); // on the same side
    state.map.for_each_tile(
        [this](const Tile_coordinate position) -> void {
            if ((position.x == 5) || (position.x == 15)) {
                set_known_terrain(position, water);
            }
        }
    );
    EXPECT_FALSE(planner.find(state, 0, Travelers{.units = {traveler}, .goals = {enemy_city}}).has_value()); // too deep
}

} // namespace power_deluxe::test
