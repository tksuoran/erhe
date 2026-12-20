#include "state_hash.hpp"

#include "definition_hash.hpp"
#include "game_state.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace hextiles {

namespace {

void add_value(Content_hash& hash, const uint64_t value)
{
    hash.add(value);
}

void add_value(Content_hash& hash, const uint32_t value)
{
    hash.add(value);
}

void add_value(Content_hash& hash, const int value)
{
    hash.add(value);
}

void add_value(Content_hash& hash, const bool value)
{
    hash.add(value ? 1 : 0);
}

void add_value(Content_hash& hash, const std::string& value)
{
    hash.add(value);
}

void add_value(Content_hash& hash, const Tile_coordinate& value)
{
    const auto& [x, y] = value;
    hash.add(x);
    hash.add(y);
}

void add_value(Content_hash& hash, const Map& value)
{
    value.add_to_hash(hash);
}

void add_value(Content_hash& hash, const Random& value)
{
    value.add_to_hash(hash);
}

void add_value(Content_hash& hash, const std::vector<bool>& values)
{
    hash.add(static_cast<uint32_t>(values.size()));
    for (const bool value : values) {
        add_value(hash, value);
    }
}

// Declared before they are used, since a list finds them only here
void add_value(Content_hash& hash, const Game_parameters& parameters);
void add_value(Content_hash& hash, const Unit&            unit);
void add_value(Content_hash& hash, const Player&          player);
void add_value(Content_hash& hash, const Known_terrain&   known_terrain);
void add_value(Content_hash& hash, const City_name&       city_name);

template <typename T>
void add_value(Content_hash& hash, const std::vector<T>& values)
{
    hash.add(static_cast<uint32_t>(values.size()));
    for (const T& value : values) {
        add_value(hash, value);
    }
}

template <typename... T>
void add_all(Content_hash& hash, const T&... values)
{
    (add_value(hash, values), ...);
}

// The bindings name every field, so a new field does not compile until it is added here
void add_value(Content_hash& hash, const Game_parameters& parameters)
{
    const auto& [
        seed, coastal_city_count, land_city_count, minimum_city_distance, starting_city_count, protection_turn_count,
        starting_technology, technology_factor, production_factor, max_turn_count, enemy_health, production_rule, progress_rule, city_name_rule
    ] = parameters;
    add_all(
        hash,
        seed, coastal_city_count, land_city_count, minimum_city_distance, starting_city_count, protection_turn_count,
        starting_technology, technology_factor, production_factor
    );
    if (max_turn_count != 0) { // the hash of a game without one is that of older recordings
        hash.add(max_turn_count);
    }
    if (enemy_health != Enemy_health::hidden) {
        add_all(hash, 0, static_cast<uint32_t>(enemy_health)); // 0 is no turn limit, so this is not taken for one
    }
    if (production_rule != Production_rule::any_type) {
        add_all(hash, 0, 0, static_cast<uint32_t>(production_rule)); // the second 0 is no shown health
    }
    if (progress_rule != Progress_rule::keeps_all) {
        add_all(hash, 0, 0, 0, static_cast<uint32_t>(progress_rule));
    }
    if (city_name_rule != City_name_rule::start_cities) {
        add_all(hash, 0, 0, 0, 0, static_cast<uint32_t>(city_name_rule));
    }
}

void add_value(Content_hash& hash, const Unit& unit)
{
    const auto& [
        id, player, type, location, experience, hit_points, terrain_defense, fuel, move_points, moved, ammunition, shots_fired,
        carrier, cargo_used, loading_count, production, production_progress, name, mode, building, build_rounds_left
    ] = unit;
    add_all(
        hash,
        id, player, type, location, experience, hit_points, terrain_defense, fuel, move_points, moved, ammunition, shots_fired,
        carrier, cargo_used, loading_count, production, production_progress, name
    );
    if (mode != Unit_mode::normal) { // the hash of a game without the mode and without buildings is the one of older recordings
        hash.add(static_cast<uint32_t>(mode));
    }
    if (building != Building::none) {
        add_all(hash, static_cast<uint32_t>(building), build_rounds_left);
    }
}

void add_value(Content_hash& hash, const Player& player)
{
    const auto& [name, technology, eliminated] = player;
    add_all(hash, name, technology, eliminated);
}

void add_value(Content_hash& hash, const Known_terrain& known_terrain)
{
    const auto& [terrain, known, city_names] = known_terrain;
    add_all(hash, terrain, known);
    if (!city_names.empty()) { // older recordings have none
        add_value(hash, city_names);
    }
}

void add_value(Content_hash& hash, const City_name& city_name)
{
    const auto& [location, name] = city_name;
    add_all(hash, location, name);
}

}

auto get_state_hash(const Game_state& state) -> uint64_t
{
    const auto& [
        parameters, map, players, units, known_terrain, next_unit_id, turn, round, current_player, winner, random, city_names
    ] = state;
    Content_hash hash;
    add_all(hash, parameters, map, players, units, known_terrain, next_unit_id, turn, round, current_player, winner, random);
    if (!city_names.empty()) { // older recordings have none
        add_value(hash, city_names);
    }
    return hash.get();
}

} // namespace hextiles
