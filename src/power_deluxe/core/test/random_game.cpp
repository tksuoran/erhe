#include "random_game.hpp"

#include "building.hpp"

#include "game_fixture.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace power_deluxe::test {

namespace {

constexpr terrain_t coast_terrain = 6;
constexpr terrain_t water_terrain = 5;
constexpr terrain_t swamp_terrain = 8; // threat 25

auto find_near_unit(const Game_state& state, const Unit& unit, Random& random) -> unit_id_t
{
    std::vector<unit_id_t> units;
    for (const Unit& other : state.units) {
        if ((other.player == unit.player) && (state.map.distance(other.location, unit.location) <= 1)) {
            units.push_back(other.id);
        }
    }
    return units[random.uniform(static_cast<int>(units.size()))];
}

// Often out of range or out of sight
auto find_near_enemy_hex(const Game_state& state, const Unit& unit, const int max_distance, Random& random) -> Tile_coordinate
{
    std::vector<Tile_coordinate> hexes;
    for (const Unit& other : state.units) {
        if ((other.player != unit.player) && (state.map.distance(other.location, unit.location) <= max_distance)) {
            hexes.push_back(other.location);
        }
    }
    return hexes.empty() ? unit.location : hexes[random.uniform(static_cast<int>(hexes.size()))];
}

auto find_neighbor_toward_enemy(const Game_state& state, const Unit& unit) -> Tile_coordinate
{
    Tile_coordinate enemy_location = unit.location;
    int             enemy_distance = 1000;
    for (const Unit& other : state.units) {
        const int distance = state.map.distance(other.location, unit.location);
        if ((other.player != unit.player) && (distance < enemy_distance)) {
            enemy_location = other.location;
            enemy_distance = distance;
        }
    }
    Tile_coordinate best = unit.location;
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate neighbor = state.map.neighbor(unit.location, direction);
        if (state.map.distance(neighbor, enemy_location) < state.map.distance(best, enemy_location)) {
            best = neighbor;
        }
    }
    return best;
}

}

// Stripes of plain and coast, with some swamp
auto make_random_game_map(const Start start) -> Map
{
    Map map = make_map(20, 20, Terrain_default);
    map.for_each_tile(
        [&map, start](const Tile_coordinate position) -> void {
            if ((start == Start::with_city) && ((position.x % 10) == 6) && ((position.y % 3) == 0)) {
                map.set_terrain_tile(position, get_tiles().get_terrain_tile_from_terrain(water_terrain)); // for the coastal cities (rule R28)
            } else if ((start == Start::with_city) && ((position.x % 10) >= 5)) {
                map.set_terrain_tile(position, get_tiles().get_terrain_tile_from_terrain(coast_terrain));
            } else if (((position.x + (3 * position.y)) % 7) == 0) {
                map.set_terrain_tile(position, get_tiles().get_terrain_tile_from_terrain(swamp_terrain));
            }
        }
    );
    return map;
}

auto make_random_game_parameters(const uint64_t seed, const Start start) -> Game_parameters
{
    Game_parameters parameters;
    parameters.seed                  = seed;
    parameters.coastal_city_count    = (start == Start::with_city) ? 6 : 0;
    parameters.land_city_count       = 4;
    parameters.minimum_city_distance = 4;
    parameters.starting_city_count   = 1;
    parameters.protection_turn_count = 2;
    parameters.starting_technology   = 60;
    parameters.production_factor     = 10;
    return parameters;
}

auto make_random_game_state(const uint64_t seed, const int player_count, const Start start) -> Game_state
{
    std::vector<std::string> names;
    for (int player = 0; player < player_count; ++player) {
        names.push_back("Player " + std::to_string(player + 1));
    }
    Game_state state;
    EXPECT_EQ(create_game(get_tiles(), make_random_game_map(start), make_random_game_parameters(seed, start), names, state), Setup_result::ok);
    for (int player = 0; player < player_count; ++player) {
        const Unit* city = std::find_if(
            state.units.data(),
            state.units.data() + state.units.size(),
            [player](const Unit& unit) -> bool { return unit.player == player; }
        );
        const unit_id_t       city_id  = city->id;
        const Tile_coordinate location = city->location;
        std::vector<Tile_coordinate> hexes;
        state.map.hex_circle(location, 0, 2, [&hexes](const Tile_coordinate position) -> void { hexes.push_back(position); });
        std::size_t used_hex_count = 0;
        for (const unit_t type : {7, 7, 11, 11, 14, 15, 19, 21, 23, 23}) { // panzers, bombers, carriers and light cargo
            if ((start == Start::without_city) && ((type == 19) || (type == 21))) {
                continue; // ships can not move on a map without water
            }
            const std::size_t index = (start == Start::with_city) ? 0 : ++used_hex_count; // the settler is in the first hex
            state.add_unit(get_tiles(), player, type, hexes[index]);
        }
        if (start == Start::without_city) {
            state.remove_unit(city_id);
        }
    }
    return state;
}

auto make_random_command(const Game_state& state, const Start start, Random& random) -> Game_command
{
    std::vector<const Unit*> own_units;
    for (const Unit& unit : state.units) {
        if (unit.player == state.current_player) {
            own_units.push_back(&unit);
        }
    }
    const int   own_count = static_cast<int>(own_units.size());
    const Unit& unit      = *own_units[random.uniform(own_count)];
    if (random.uniform(4 + (3 * own_count)) == 0) {
        return End_round_command{};
    }
    const Tile_coordinate neighbor = state.map.neighbor(unit.location, random.uniform(direction_count));
    if (is_city(get_tiles(), unit)) {
        const bool keeps_product = (unit.production != Unit_none) && (random.uniform(10) != 0); // else a change loses the progress, and nothing is completed
        return Set_production_command{.city = unit.id, .type = keeps_product ? unit.production : (1 + random.uniform(28))};
    }
    if ((unit.carrier != no_unit_id) && (random.uniform(4) == 0)) {
        return Unload_command{.unit = unit.id, .target = neighbor};
    }
    if ((get_tiles().get_unit_type(unit.type).cargo_space > 0) && (random.uniform(4) != 0)) {
        return Load_command{.carrier = unit.id, .unit = find_near_unit(state, unit, random)};
    }
    const int range = get_mode_values(get_tiles(), unit).range;
    if ((range > 0) && (random.uniform(3) == 0)) {
        return Ranged_attack_command{.unit = unit.id, .target = find_near_enemy_hex(state, unit, range + 1, random)};
    }
    if ((start == Start::with_city) && (random.uniform(6) == 0)) {
        return Capture_command{.unit = unit.id, .name = "City"};
    }
    return Move_command{.unit = unit.id, .target = (random.uniform(3) == 0) ? neighbor : find_neighbor_toward_enemy(state, unit)};
}

auto make_random_command_of_any_kind(const Game_state& state, const Start start, Random& random) -> Game_command
{
    const Unit& unit = state.units[static_cast<std::size_t>(random.uniform(static_cast<int>(state.units.size())))];
    if ((unit.player == state.current_player) && !is_city(get_tiles(), unit)) {
        if (has_low_mode(get_tiles().get_unit_type(unit.type)) && (random.uniform(3) == 0)) {
            return Set_mode_command{.unit = unit.id, .mode = (unit.mode == Unit_mode::low) ? Unit_mode::normal : Unit_mode::low};
        }
        const Building building = static_cast<Building>(1 + random.uniform(building_count));
        if (can_build(get_tiles().get_unit_type(unit.type), building) && (random.uniform(3) == 0)) {
            return Build_command{.unit = unit.id, .building = building};
        }
        const int range = get_mode_values(get_tiles(), unit).range;
        if ((range > 1) && (random.uniform(4) == 0)) { // often at a hex without units, or where nothing is seen
            Tile_coordinate target = unit.location;
            for (int i = 0; i < 2 + random.uniform(range - 1); ++i) {
                target = state.map.neighbor(target, random.uniform(direction_count));
            }
            return Ranged_attack_command{.unit = unit.id, .target = target};
        }
        if (random.uniform(300) == 0) {
            return Disband_command{.unit = unit.id};
        }
    }
    return make_random_command(state, start, random);
}

} // namespace power_deluxe::test
