#include "game_rules.hpp"
#include "city_names.hpp"
#include "game_fixture.hpp"
#include "player_view.hpp"

#include <algorithm>
#include <array>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace power_deluxe::test {

namespace {

const std::array<std::string, 3> player_names{"Ann", "Ben", "Cas"};

constexpr terrain_t coast_terrain = 6;
constexpr terrain_t water_terrain = 5;
constexpr terrain_t plain_terrain = 30;

// West half plain, east half water, coast between them on both sides
auto make_setup_map() -> Map
{
    Map map = make_map(40, 40, Terrain_default);
    map.for_each_tile(
        [&map](const Tile_coordinate position) -> void {
            if (position.x >= 20) {
                map.set_terrain_tile(position, ((position.x == 20) || (position.x == 39)) ? coast_terrain : water_terrain);
            }
        }
    );
    return map;
}

auto make_parameters() -> Game_parameters
{
    Game_parameters parameters;
    parameters.coastal_city_count    = 5;
    parameters.land_city_count       = 6;
    parameters.minimum_city_distance = 7;
    parameters.starting_city_count   = 1;
    return parameters;
}

}

TEST(Game_setup, same_seed_same_game)
{
    const Map       map        = make_setup_map();
    Game_parameters parameters = make_parameters();
    Game_state      first;
    Game_state      second;
    ASSERT_EQ(create_game(get_tiles(), map, parameters, player_names, first ), Setup_result::ok);
    ASSERT_EQ(create_game(get_tiles(), map, parameters, player_names, second), Setup_result::ok);
    EXPECT_TRUE(first == second);

    ++parameters.seed;
    ASSERT_EQ(create_game(get_tiles(), map, parameters, player_names, second), Setup_result::ok);
    EXPECT_FALSE(first.map == second.map);
}

TEST(Game_setup, a_start_city_makes_a_boat_where_one_can_leave_it_else_mech_inf)
{
    const Tiles&    tiles      = get_tiles();
    const Map       map        = make_setup_map();
    Game_parameters parameters = make_parameters();
    parameters.starting_city_count = 3;

    Game_state idle;
    ASSERT_EQ(create_game(tiles, map, parameters, player_names, idle), Setup_result::ok);
    for (const Unit& unit : idle.units) {
        EXPECT_EQ(unit.production, Unit_none) << "without the parameter, as in older recordings";
    }

    parameters.start_production = Start_production::by_site;
    Game_state state;
    ASSERT_EQ(create_game(tiles, map, parameters, player_names, state), Setup_result::ok);
    int boats = 0;
    int infantry = 0;
    for (const Unit& unit : state.units) {
        if (!is_city(tiles, unit)) {
            EXPECT_EQ(unit.production, Unit_none);
            continue;
        }
        const bool can_leave = can_be_produced_at(tiles, state.map, tiles.get_unit_type(Unit_t_boat), unit.location);
        EXPECT_EQ(unit.production, can_leave ? Unit_t_boat : Unit_mech_inf);
        (can_leave ? boats : infantry) += 1;
    }
    EXPECT_GT(boats,    0);
    EXPECT_GT(infantry, 0);
}

TEST(Game_setup, city_layout)
{
    const Map             map        = make_setup_map();
    const Game_parameters parameters = make_parameters();
    City_layout           layout;
    ASSERT_EQ(make_city_layout(get_tiles(), map, parameters, 3, layout), Setup_result::ok);
    EXPECT_EQ(layout.coastal_city_count, 5);
    EXPECT_EQ(layout.land_city_count,    6);
    ASSERT_EQ(layout.cities.size(), 11u);
    for (std::size_t i = 0; i < layout.cities.size(); ++i) {
        const uint32_t flag_bit = (i < 5) ? Terrain_flags::bit_can_place_coastal_city : Terrain_flags::bit_can_place_land_city;
        EXPECT_NE(get_terrain_type_at(get_tiles(), map, layout.cities[i]).flags & (1u << flag_bit), 0u);
        for (std::size_t j = 0; j < i; ++j) {
            EXPECT_GE(map.distance(layout.cities[i], layout.cities[j]), parameters.minimum_city_distance);
        }
    }
    ASSERT_EQ(layout.start_cities.size(), 3u);
    EXPECT_GE(layout.minimum_start_city_distance, parameters.minimum_city_distance);
}

// Rule R28
TEST(Game_setup, a_city_has_land_beside_it_and_a_coastal_one_water_too)
{
    Map             map        = make_map(40, 40, water_terrain);
    Game_parameters parameters = make_parameters();
    City_layout     layout;
    const auto count_placed = [&]() -> std::pair<int, int> {
        static_cast<void>(make_city_layout(get_tiles(), map, parameters, 2, layout));
        return {layout.coastal_city_count, layout.land_city_count};
    };
    const Tile_coordinate site{10, 10};
    const Tile_coordinate north = map.neighbor(site, direction_north);
    map.set_terrain_tile(site, coast_terrain);
    EXPECT_EQ(count_placed(), std::make_pair(0, 0)); // only water around it
    map.set_terrain_tile(north, plain_terrain);
    EXPECT_EQ(count_placed(), std::make_pair(0, 0)); // one hex of land, and that has none beside it
    map.set_terrain_tile(map.neighbor(site, direction_north_east), plain_terrain);
    EXPECT_EQ(count_placed(), std::make_pair(1, 0));
    EXPECT_EQ(layout.cities.at(0), site);

    map.for_each_tile([&map](const Tile_coordinate position) -> void { map.set_terrain_tile(position, plain_terrain); });
    map.set_terrain_tile(site, coast_terrain);
    EXPECT_EQ(count_placed().first, 0); // no water
}

// Rule R28
TEST(Game_setup, a_start_city_has_land_around_it)
{
    // A continent and four islands of 3 hexes
    Map map = make_map(40, 40, water_terrain);
    const auto put = [&map](const Tile_coordinate center, const int radius) -> void {
        map.hex_circle(center, 0, radius, [&map](const Tile_coordinate position) -> void { map.set_terrain_tile(position, plain_terrain); });
    };
    put(Tile_coordinate{10, 20}, 7);
    std::vector<Tile_coordinate> islands{{30, 5}, {30, 15}, {30, 25}, {30, 35}};
    for (const Tile_coordinate island : islands) {
        put(island, 0);
        put(map.neighbor(island, direction_north), 0);
        put(map.neighbor(island, direction_north_east), 0);
    }
    Game_parameters parameters = make_parameters();
    parameters.coastal_city_count    = 0;
    parameters.land_city_count       = 12;
    parameters.minimum_city_distance = 4;
    for (parameters.seed = 1; parameters.seed <= 20; ++parameters.seed) {
        City_layout layout;
        ASSERT_EQ(make_city_layout(get_tiles(), map, parameters, 2, layout), Setup_result::ok);
        EXPECT_TRUE(std::any_of(layout.cities.begin(), layout.cities.end(), [](const Tile_coordinate city) -> bool { return city.x >= 28; }));
        for (const std::size_t city : layout.start_cities) {
            EXPECT_LT(layout.cities[city].x, 20) << "seed " << parameters.seed;
        }
    }

    // Without the continent the islands have to do
    map.for_each_tile([&map](const Tile_coordinate position) -> void { if (position.x < 20) { map.set_terrain_tile(position, water_terrain); } });
    City_layout layout;
    ASSERT_EQ(make_city_layout(get_tiles(), map, parameters, 2, layout), Setup_result::ok);
    EXPECT_EQ(layout.start_cities.size(), 2u);
}

TEST(Game_setup, start_state)
{
    const Tiles&          tiles      = get_tiles();
    const Map             map        = make_setup_map();
    const Game_parameters parameters = make_parameters();
    City_layout           layout;
    Game_state            state;
    ASSERT_EQ(make_city_layout(tiles, map, parameters, 3, layout), Setup_result::ok);
    ASSERT_EQ(create_game(tiles, map, parameters, player_names, state), Setup_result::ok);

    EXPECT_EQ(state.turn,           1);
    EXPECT_EQ(state.current_player, 0);
    EXPECT_TRUE(state.parameters == parameters);
    for (const Tile_coordinate city : layout.cities) {
        EXPECT_GT(get_terrain_type_at(tiles, state.map, city).city_size, 0);
    }

    ASSERT_EQ(state.players.size(), 3u);
    ASSERT_EQ(state.units.size(),   6u); // cities nobody owns are terrain only
    std::set<unit_id_t> ids;
    for (int player = 0; player < 3; ++player) {
        EXPECT_EQ(state.players[player].name,       player_names[player]);
        EXPECT_EQ(state.players[player].technology, 33);

        const Unit&           city     = state.units[2 * player];
        const Unit&           settler  = state.units[(2 * player) + 1];
        const Tile_coordinate location = layout.cities[layout.start_cities[player]];
        EXPECT_TRUE(is_city(tiles, city));
        EXPECT_EQ(tiles.get_unit_type(city.type).city_size, get_terrain_type_at(tiles, state.map, location).city_size);
        EXPECT_EQ(tiles.get_unit_type(settler.type).name, "Settler");
        EXPECT_EQ(get_terrain_type_at(tiles, state.map, location).city_size, 4); // the largest, so the starts are equal
        EXPECT_EQ(tiles.get_unit_type(city.type).city_size, 4);
        EXPECT_TRUE(state.known_terrain.at(player).is_known(location));
        for (const Unit* unit : { &city, &settler }) {
            const Unit_type& unit_type = tiles.get_unit_type(unit->type);
            EXPECT_EQ  (unit->player, player);
            EXPECT_TRUE(unit->location == location);
            EXPECT_EQ  (unit->experience,      10);
            EXPECT_EQ  (unit->hit_points,      unit_type.hit_points);
            EXPECT_EQ  (unit->fuel,            unit_type.fuel);
            EXPECT_EQ  (unit->terrain_defense, unit_type.terrain_defense);
            EXPECT_NE  (unit->id,              no_unit_id);
            EXPECT_TRUE(ids.insert(unit->id).second);
        }
    }
}

TEST(Game_setup, other_cities_may_be_smaller)
{
    // With 11 cities and 3 players, 8 cities are nobody's; some seed gives one of them a smaller size
    const Map       map        = make_setup_map();
    Game_parameters parameters = make_parameters();
    bool            found      = false;
    for (uint64_t seed = 1; (seed <= 30) && !found; ++seed) {
        parameters.seed = seed;
        City_layout layout;
        Game_state  state;
        ASSERT_EQ(make_city_layout(get_tiles(), map, parameters, 3, layout), Setup_result::ok);
        ASSERT_EQ(create_game(get_tiles(), map, parameters, player_names, state), Setup_result::ok);
        for (const Tile_coordinate city : layout.cities) {
            found = found || (get_terrain_type_at(get_tiles(), state.map, city).city_size < 4);
        }
    }
    EXPECT_TRUE(found);
}

TEST(Game_setup, more_start_cities_are_the_nearest_free_ones)
{
    const Map       map        = make_setup_map();
    Game_parameters parameters = make_parameters();
    parameters.starting_city_count = 3;
    City_layout layout;
    Game_state  state;
    ASSERT_EQ(make_city_layout(get_tiles(), map, parameters, 2, layout), Setup_result::ok);
    ASSERT_EQ(create_game(get_tiles(), map, parameters, std::span{player_names}.first(2), state), Setup_result::ok);
    EXPECT_EQ(state.get_unit_count(0), 6);
    EXPECT_EQ(state.get_unit_count(1), 6);

    std::set<Tile_coordinate> taken;
    for (const Unit& unit : state.units) {
        if (is_city(get_tiles(), unit)) {
            EXPECT_TRUE(taken.insert(unit.location).second);
            EXPECT_EQ(get_tiles().get_unit_type(unit.type).city_size, 4);
        }
    }
    const Tile_coordinate other_start_city = layout.cities[layout.start_cities[1]];
    const Tile_coordinate start_city       = layout.cities[layout.start_cities[0]];
    int                   farthest_own     = 0;
    for (const Unit& unit : state.units) {
        if (unit.player == 0) {
            farthest_own = std::max(farthest_own, map.distance(start_city, unit.location));
        }
    }
    for (const Tile_coordinate city : layout.cities) {
        const bool is_own = std::any_of(
            state.units.begin(),
            state.units.end(),
            [city](const Unit& unit) -> bool { return (unit.player == 0) && (unit.location == city); }
        );
        if (!is_own && (city != other_start_city)) {
            EXPECT_GE(map.distance(start_city, city), farthest_own);
        }
    }
}

// All names of the cities, in the order of the units
[[nodiscard]] static auto get_city_names(const Game_state& state) -> std::vector<std::string>
{
    std::vector<std::string> names;
    for (const Unit& unit : state.units) {
        if (is_city(get_tiles(), unit)) {
            names.push_back(unit.name);
        }
    }
    return names;
}

TEST(Game_setup, the_cities_have_different_names)
{
    const Map       map        = make_setup_map();
    Game_parameters parameters = make_parameters();
    parameters.starting_city_count = 3;
    Game_state state;
    ASSERT_EQ(create_game(get_tiles(), map, parameters, player_names, state), Setup_result::ok);
    const std::vector<std::string> names = get_city_names(state);
    ASSERT_EQ(names.size(), 9u);
    EXPECT_EQ(std::set<std::string>(names.begin(), names.end()).size(), 9u);
    for (const Unit& unit : state.units) {
        EXPECT_EQ(unit.name.empty(), !is_city(get_tiles(), unit));
        EXPECT_LE(unit.name.size(), static_cast<std::size_t>(max_name_length));
    }

    Game_state same;
    ASSERT_EQ(create_game(get_tiles(), map, parameters, player_names, same), Setup_result::ok);
    EXPECT_EQ(get_city_names(same), names);
    ++parameters.seed;
    ASSERT_EQ(create_game(get_tiles(), map, parameters, player_names, same), Setup_result::ok);
    EXPECT_NE(get_city_names(same), names);
}

TEST(Game_setup, the_free_cities_have_names_too)
{
    const Tiles&    tiles      = get_tiles();
    const Map       map        = make_setup_map();
    Game_parameters parameters = make_parameters();
    Game_state      state;
    ASSERT_EQ(create_game(tiles, map, parameters, player_names, state), Setup_result::ok);
    std::set<std::string> names;
    int                   city_count = 0;
    state.map.for_each_tile(
        [&](const Tile_coordinate position) -> void {
            const std::string* const name = find_city_name(state.city_names, position);
            ASSERT_EQ(name != nullptr, get_terrain_type_at(tiles, state.map, position).city_size > 0);
            if (name != nullptr) {
                ++city_count;
                EXPECT_FALSE(name->empty());
                names.insert(*name);
            }
        }
    );
    EXPECT_GT(city_count, state.get_player_count() * parameters.starting_city_count);
    EXPECT_EQ(names.size(), static_cast<std::size_t>(city_count));
    for (const Unit& unit : state.units) {
        if (is_city(tiles, unit)) {
            EXPECT_EQ(unit.name, *find_city_name(state.city_names, unit.location));
        }
    }
}

TEST(Game_setup, there_are_names_for_all_cities_of_a_game)
{
    Random                         random{1};
    const std::vector<std::string> names = draw_city_names(random, max_city_count);
    EXPECT_EQ(std::set<std::string>(names.begin(), names.end()).size(), static_cast<std::size_t>(max_city_count));
}

TEST(Game_setup, refusals)
{
    const Tiles&     tiles = get_tiles();
    const Map        map   = make_setup_map();
    Game_state       state;
    const Game_state before;

    Game_parameters parameters = make_parameters();
    EXPECT_EQ(create_game(tiles, map, parameters, std::span{player_names}.first(1), state), Setup_result::bad_player_count);

    const Map odd_map = make_map(21, 20, Terrain_default);
    EXPECT_EQ(create_game(tiles, odd_map, parameters, player_names, state), Setup_result::odd_map_width);

    const Map water_map = make_map(20, 20, terrain_t{1});
    EXPECT_EQ(create_game(tiles, water_map, parameters, player_names, state), Setup_result::too_few_cities);

    parameters.starting_city_count = 4;
    EXPECT_EQ(create_game(tiles, map, parameters, player_names, state), Setup_result::too_few_cities);

    parameters = make_parameters();
    parameters.land_city_count = max_city_count;
    EXPECT_EQ(create_game(tiles, map, parameters, player_names, state), Setup_result::bad_parameters);

    // A turn with attacks comes before the turn limit
    for (const int max_turn_count : {-1, 1, parameters.protection_turn_count, 1001}) {
        parameters = make_parameters();
        parameters.max_turn_count = max_turn_count;
        EXPECT_EQ(create_game(tiles, map, parameters, player_names, state), Setup_result::bad_parameters) << max_turn_count;
    }

    EXPECT_TRUE(state == before);
    parameters.max_turn_count = parameters.protection_turn_count + 1;
    EXPECT_EQ(create_game(tiles, map, parameters, player_names, state), Setup_result::ok);
}

TEST(Parameter_ranges, the_last_value_is_valid_and_the_next_one_is_not)
{
    class Range
    {
    public:
        const char* name;
        int Public_parameters::* field;
        int min_value;
        int max_value;
    };
    const std::vector<Range> ranges{
        {"coastal_city_count",    &Public_parameters::coastal_city_count,    0, max_city_count},
        {"land_city_count",       &Public_parameters::land_city_count,       0, max_city_count},
        {"minimum_city_distance", &Public_parameters::minimum_city_distance, 1, Map::max_tile_count},
        {"starting_city_count",   &Public_parameters::starting_city_count,   1, max_city_count},
        {"protection_turn_count", &Public_parameters::protection_turn_count, 0, 100},
        {"starting_technology",   &Public_parameters::starting_technology,   0, 100},
        {"technology_factor",     &Public_parameters::technology_factor,     1, 100},
        {"production_factor",     &Public_parameters::production_factor,     1, 100},
        {"max_turn_count",        &Public_parameters::max_turn_count,        0, highest_max_turn_count}
    };
    Public_parameters valid = get_public_parameters(Game_parameters{});
    valid.coastal_city_count = 0;
    valid.land_city_count    = 0;
    ASSERT_TRUE(are_valid(valid));
    for (const Range& range : ranges) {
        Public_parameters parameters = valid;
        for (const int value : {range.min_value, range.max_value}) {
            parameters.*range.field = value;
            EXPECT_TRUE(are_in_range(parameters)) << range.name << " " << value;
            EXPECT_TRUE(are_valid   (parameters)) << range.name << " " << value;
        }
        for (const int value : {range.min_value - 1, range.max_value + 1}) {
            parameters.*range.field = value;
            EXPECT_FALSE(are_in_range(parameters)) << range.name << " " << value;
            EXPECT_FALSE(are_valid   (parameters)) << range.name << " " << value;
        }
    }

    // In range and not possible together
    Public_parameters parameters = valid;
    parameters.coastal_city_count = 50;
    parameters.land_city_count    = 51;
    EXPECT_TRUE (are_in_range(parameters));
    EXPECT_FALSE(are_valid   (parameters));
    parameters = valid;
    parameters.max_turn_count = parameters.protection_turn_count;
    EXPECT_TRUE (are_in_range(parameters));
    EXPECT_FALSE(are_valid   (parameters));
}

// No game is lost by the limit of the distance
TEST(Parameter_ranges, no_two_hexes_of_a_map_are_as_far_apart_as_the_highest_city_distance)
{
    for (const Tile_coordinate size : {Tile_coordinate{2, 12800}, Tile_coordinate{160, 160}, Tile_coordinate{25600, 1}}) {
        const Map map = make_map(size.x, size.y, Terrain_default);
        int       farthest = 0;
        map.for_each_tile([&map, &farthest](const Tile_coordinate position) -> void { farthest = std::max(farthest, map.distance(Tile_coordinate{0, 0}, position)); });
        EXPECT_LT(farthest, Map::max_tile_count) << size.x;
    }
}

} // namespace power_deluxe::test
