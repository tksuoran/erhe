#include "game_fixture.hpp"

#include "state_hash.hpp"

#include <cstdint>
#include <set>

namespace hextiles::test {

class State_hash : public Game_fixture
{
};

TEST_F(State_hash, is_the_same_for_the_same_state)
{
    const Game_state copy = state;
    EXPECT_EQ(get_state_hash(copy), get_state_hash(state));
}

// So that a change of the hash, which makes recordings unreadable, is seen; the game does not depend on the definition files
TEST(State_hash_value, is_the_same_on_every_platform)
{
    Game_state state;
    state.map.reset(2, 1);
    state.map.set_terrain_tile(Tile_coordinate{1, 0}, 300);
    state.players.push_back(Player{.name = "A", .technology = 33});
    state.units.push_back(Unit{.id = 1, .type = 2, .location = Tile_coordinate{1, 0}, .hit_points = -1, .name = "B"});
    state.known_terrain.emplace_back().reset(2, 1);
    state.random = Random{0x123456789abcdef0u};
    state.parameters.production_rule = Production_rule::any_type; // as in the recordings of older programs
    state.parameters.progress_rule   = Progress_rule::keeps_all;
    state.parameters.city_name_rule  = City_name_rule::start_cities;
    EXPECT_EQ(get_state_hash(state), 0x13c63f58195bf6f6u);
}

TEST_F(State_hash, changes_with_every_field)
{
    const uint64_t     original = get_state_hash(state);
    std::set<uint64_t> hashes{original};
    const auto check = [this, &hashes, original](auto& field, const auto& other_value, const int index) -> void {
        const auto before = field;
        field = other_value;
        EXPECT_TRUE(hashes.insert(get_state_hash(state)).second) << "field " << index;
        field = before;
        EXPECT_EQ(get_state_hash(state), original) << "field " << index;
    };
    const auto check_numbers = [&check](const int first_index, auto&... fields) -> void {
        int index = first_index;
        (check(fields, fields + 1, index++), ...);
    };
    Game_parameters& p = state.parameters;
    check_numbers(
        0, p.seed, p.coastal_city_count, p.land_city_count, p.minimum_city_distance, p.starting_city_count, p.protection_turn_count,
        p.starting_technology, p.technology_factor, p.production_factor
    );
    check(p.max_turn_count, 40, 9);
    check(p.enemy_health, Enemy_health::shown, 10);
    check(p.production_rule, Production_rule::any_type, 11);
    check(p.progress_rule,   Progress_rule::keeps_all,  12);
    check(p.city_name_rule,  City_name_rule::start_cities, 13);
    check_numbers(100, state.next_unit_id, state.turn, state.round, state.current_player, state.winner);
    Unit& u = state.units[1];
    check_numbers(
        200, u.id, u.player, u.type, u.location.x, u.location.y, u.experience, u.hit_points, u.terrain_defense, u.fuel, u.move_points,
        u.carrier, u.cargo_used, u.loading_count, u.production, u.production_progress, u.ammunition, u.shots_fired
    );
    check(u.moved, !u.moved, 300);
    check(u.name,  "Name",   301);
    check(u.mode,  Unit_mode::low, 312);
    u.building = Building::fortress;
    EXPECT_NE(get_state_hash(state), original);
    u.building = Building::none;
    Player& player = state.players[1];
    check(player.name,       "Name",                302);
    check(player.technology, player.technology + 1, 303);
    check(player.eliminated, true,                  304);
    check(state.random,      Random{77},            305);

    Map changed_map = state.map;
    changed_map.set_terrain_tile(Tile_coordinate{19, 15}, 1);
    check(state.map, changed_map,         306);
    check(state.map, make_map(16, 20, 1), 307);
    check(state.map, make_map(20, 16, 1), 308);
    Known_terrain changed_terrain = state.known_terrain[1];
    changed_terrain.terrain.set_terrain_tile(Tile_coordinate{19, 15}, 1);
    check(state.known_terrain[1], changed_terrain, 309);
    changed_terrain = state.known_terrain[1];
    changed_terrain.known.back() = !changed_terrain.known.back();
    check(state.known_terrain[1], changed_terrain, 310);

    changed_terrain = state.known_terrain[1];
    changed_terrain.city_names = {City_name{.location = Tile_coordinate{1, 2}, .name = "Oulu"}};
    check(state.known_terrain[1], changed_terrain, 316);

    std::vector<Unit> fewer_units = state.units;
    fewer_units.pop_back();
    check(state.units, fewer_units, 311);
    check(state.city_names, std::vector<City_name>{{.location = Tile_coordinate{1, 2}, .name = "Oulu"}}, 313);
    check(state.city_names, std::vector<City_name>{{.location = Tile_coordinate{2, 1}, .name = "Oulu"}}, 314);
    check(state.city_names, std::vector<City_name>{{.location = Tile_coordinate{1, 2}, .name = "Kemi"}}, 315);
}

} // namespace hextiles::test
