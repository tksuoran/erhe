#include "game_setup.hpp"

#include "city_names.hpp"
#include "core_log.hpp"
#include "game_rules.hpp"
#include "map.hpp"
#include "player_view.hpp"
#include "random.hpp"
#include "tiles.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <limits>
#include <numeric>

namespace power_deluxe {

namespace {

constexpr int start_city_attempt_count = 1000;
constexpr int field_radius             = 4;
constexpr int least_neighbor_land      = 2;  // rule R28, hexes
constexpr int start_land_radius        = 3;
constexpr int least_start_land         = 12;

constexpr int highest_protection_turn_count = 100;
constexpr int highest_starting_technology   = 100;
constexpr int highest_factor                = 100; // ten times as fast or as slow

// Each turn adds 1 to the technology, and get_usable_technology() multiplies it by the factor
static_assert(highest_turn <= ((std::numeric_limits<int>::max() / highest_factor) - highest_starting_technology));

auto check_parameters(const Map& map, const Game_parameters& parameters, const int player_count) -> Setup_result
{
    if ((player_count < 2) || (player_count > max_player_count)) {
        return Setup_result::bad_player_count;
    }
    if (!are_valid(get_public_parameters(parameters))) {
        return Setup_result::bad_parameters;
    }
    // Columns alternate, so they match over the edge only when their number is even
    if ((map.width() % 2) != 0) {
        return Setup_result::odd_map_width;
    }
    return Setup_result::ok;
}

auto is_too_close_to_city(
    const Map&                          map,
    const std::vector<Tile_coordinate>& cities,
    const Tile_coordinate               position,
    const int                           minimum_distance
) -> bool
{
    return std::any_of(
        cities.begin(),
        cities.end(),
        [&map, position, minimum_distance](const Tile_coordinate city) -> bool {
            return map.distance(city, position) < minimum_distance;
        }
    );
}

// Dry land: the start unit can enter it, and it is no coast
auto is_land(const Tiles& tiles, const Terrain_type& terrain_type) -> bool
{
    const uint32_t start_unit_bits = tiles.get_unit_type(tiles.get_start_unit_type()).move_type_bits;
    return
        ((terrain_type.move_type_allow_mask & start_unit_bits) != 0u) &&
        ((terrain_type.flags & (1u << Terrain_flags::bit_can_place_coastal_city)) == 0u);
}

auto count_land(const Tiles& tiles, const Map& map, const Tile_coordinate center, const int radius) -> int
{
    int count = 0;
    map.hex_circle(
        center, 1, radius,
        [&tiles, &map, &count](const Tile_coordinate position) -> void {
            count += is_land(tiles, get_terrain_type_at(tiles, map, position)) ? 1 : 0;
        }
    );
    return count;
}

// Deeper than coast, so that every kind of ship has a way out
auto has_water_neighbor(const Tiles& tiles, const Map& map, const Tile_coordinate position) -> bool
{
    const uint32_t start_unit_bits = tiles.get_unit_type(tiles.get_start_unit_type()).move_type_bits;
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const uint32_t allowed = get_terrain_type_at(tiles, map, map.neighbor(position, direction)).move_type_allow_mask;
        if ((allowed != 0u) && ((allowed & start_unit_bits) == 0u)) {
            return true;
        }
    }
    return false;
}

// Rule R28
auto is_city_site(const Tiles& tiles, const Map& map, const uint32_t terrain_flag_bit, const Tile_coordinate position) -> bool
{
    return
        (count_land(tiles, map, position, 1) >= least_neighbor_land) &&
        ((terrain_flag_bit != Terrain_flags::bit_can_place_coastal_city) || has_water_neighbor(tiles, map, position));
}

// Rule R28: the cities with enough land around them, or when these are too few those with the most
auto get_start_city_candidates(const Tiles& tiles, const Map& map, const int player_count, const std::vector<Tile_coordinate>& cities) -> std::vector<std::size_t>
{
    std::vector<std::size_t> candidates;
    std::vector<int>         land_counts;
    for (std::size_t i = 0; i < cities.size(); ++i) {
        land_counts.push_back(count_land(tiles, map, cities[i], start_land_radius));
        if (land_counts.back() >= least_start_land) {
            candidates.push_back(i);
        }
    }
    if (candidates.size() >= static_cast<std::size_t>(player_count)) {
        return candidates;
    }
    candidates.resize(cities.size());
    std::iota(candidates.begin(), candidates.end(), std::size_t{0});
    std::stable_sort(
        candidates.begin(), candidates.end(),
        [&land_counts](const std::size_t lhs, const std::size_t rhs) -> bool { return land_counts[lhs] > land_counts[rhs]; }
    );
    candidates.resize(std::min(candidates.size(), static_cast<std::size_t>(player_count)));
    return candidates;
}

// Returns how many cities were placed
auto place_cities(
    const Tiles&                  tiles,
    const Map&                    map,
    const uint32_t                terrain_flag_bit,
    const int                     count,
    const int                     minimum_distance,
    Random&                       random,
    std::vector<Tile_coordinate>& cities
) -> int
{
    std::vector<Tile_coordinate> candidates;
    map.for_each_tile(
        [&tiles, &map, terrain_flag_bit, &candidates](const Tile_coordinate position) -> void {
            const Terrain_type& terrain_type = get_terrain_type_at(tiles, map, position);
            if ((terrain_type.flags & (1u << terrain_flag_bit)) != 0u) {
                candidates.push_back(position);
            }
        }
    );

    int placed_count = 0;
    while ((placed_count < count) && !candidates.empty()) {
        const std::size_t     index    = static_cast<std::size_t>(random.uniform(static_cast<int>(candidates.size())));
        const Tile_coordinate position = candidates[index];
        candidates[index] = candidates.back();
        candidates.pop_back();
        if (!is_too_close_to_city(map, cities, position, minimum_distance) && is_city_site(tiles, map, terrain_flag_bit, position)) {
            cities.push_back(position);
            ++placed_count;
        }
    }
    return placed_count;
}

// Keeps the attempt that has the start cities farthest from each other
void select_start_cities(const Tiles& tiles, const Map& map, const int player_count, Random& random, City_layout& layout)
{
    const std::vector<std::size_t> candidates = get_start_city_candidates(tiles, map, player_count, layout.cities);
    std::vector<std::size_t> attempt;
    for (int i = 0; i < start_city_attempt_count; ++i) {
        attempt.clear();
        int minimum_distance = std::numeric_limits<int>::max();
        for (int player = 0; player < player_count; ++player) {
            const std::size_t city = candidates[static_cast<std::size_t>(random.uniform(static_cast<int>(candidates.size())))];
            for (const std::size_t other_city : attempt) {
                minimum_distance = std::min(minimum_distance, map.distance(layout.cities[city], layout.cities[other_city]));
            }
            attempt.push_back(city);
        }
        if (minimum_distance > layout.minimum_start_city_distance) {
            layout.minimum_start_city_distance = minimum_distance;
            layout.start_cities                = attempt;
        }
    }
}

auto make_city_layout(
    const Tiles&           tiles,
    const Map&             map,
    const Game_parameters& parameters,
    const int              player_count,
    Random&                random,
    City_layout&           layout
) -> Setup_result
{
    layout = City_layout{};
    const Setup_result parameter_check = check_parameters(map, parameters, player_count);
    if (parameter_check != Setup_result::ok) {
        return parameter_check;
    }

    const int minimum_distance = parameters.minimum_city_distance;
    layout.coastal_city_count = place_cities(
        tiles, map, Terrain_flags::bit_can_place_coastal_city, parameters.coastal_city_count, minimum_distance, random, layout.cities
    );
    layout.land_city_count = place_cities(
        tiles, map, Terrain_flags::bit_can_place_land_city, parameters.land_city_count, minimum_distance, random, layout.cities
    );
    if (static_cast<int>(layout.cities.size()) < (player_count * parameters.starting_city_count)) {
        return Setup_result::too_few_cities;
    }
    select_start_cities(tiles, map, player_count, random, layout);
    return layout.start_cities.empty() ? Setup_result::too_few_cities : Setup_result::ok;
}

// The start cities of the players get the largest city size, so the starts are equal
void add_city_terrains(
    const Tiles&                        tiles,
    Random&                             random,
    const std::vector<Tile_coordinate>& cities,
    const std::vector<Tile_coordinate>& player_cities,
    Map&                                map
)
{
    std::vector<terrain_t> city_terrains;
    const terrain_t terrain_count = static_cast<terrain_t>(tiles.get_terrain_type_count());
    for (terrain_t terrain = 0; terrain < terrain_count; ++terrain) {
        if (tiles.get_terrain_type(terrain).city_size > 0) {
            city_terrains.push_back(terrain);
        }
    }
    ERHE_VERIFY(!city_terrains.empty());
    const terrain_t largest_city_terrain = *std::max_element(
        city_terrains.begin(),
        city_terrains.end(),
        [&tiles](const terrain_t lhs, const terrain_t rhs) -> bool {
            return tiles.get_terrain_type(lhs).city_size < tiles.get_terrain_type(rhs).city_size;
        }
    );

    for (const Tile_coordinate city : cities) {
        const terrain_t random_terrain = city_terrains[random.uniform(static_cast<int>(city_terrains.size()))];
        const bool      is_player_city = std::find(player_cities.begin(), player_cities.end(), city) != player_cities.end();
        const terrain_t city_terrain   = is_player_city ? largest_city_terrain : random_terrain;
        map.set_terrain_tile(city, tiles.get_terrain_tile_from_terrain(city_terrain));

        // A bigger city has more fields around it
        int field_count = tiles.get_terrain_type(city_terrain).city_size;
        map.hex_circle(
            city,
            1,
            field_radius,
            [&tiles, &map, &field_count](const Tile_coordinate position) -> void {
                if (field_count == 0) {
                    return;
                }
                const Terrain_type& terrain_type = get_terrain_type_at(tiles, map, position);
                if ((terrain_type.flags & (1u << Terrain_flags::bit_can_place_field)) != 0u) {
                    map.set_terrain_tile(position, tiles.get_terrain_tile_from_terrain(Terrain_field));
                    --field_count;
                }
            }
        );
    }
}

// The city makes T.Boat when a ship can leave it, else Mech Inf; nothing when the definitions have neither
[[nodiscard]] auto get_start_product(const Tiles& tiles, const Map& map, const Tile_coordinate location) -> unit_t
{
    for (const unit_t type : {Unit_t_boat, Unit_mech_inf}) {
        if (type >= static_cast<unit_t>(tiles.get_unit_type_count())) {
            continue;
        }
        const Unit_type& product = tiles.get_unit_type(type);
        if (can_be_produced(product) && (product.tech_level == 0) && can_be_produced_at(tiles, map, product, location)) {
            return type;
        }
    }
    return Unit_none;
}

void add_start_units(const Tiles& tiles, const int player, const Tile_coordinate location, const std::string& city_name, Game_state& state)
{
    const int       city_size = get_terrain_type_at(tiles, state.map, location).city_size;
    const unit_id_t city_id   = state.add_unit(tiles, player, tiles.get_city_unit_type(city_size), location);
    state.find_unit(city_id)->name = city_name;
    if (state.parameters.start_production == Start_production::by_site) {
        state.find_unit(city_id)->production = get_start_product(tiles, state.map, location);
    }
    state.add_unit(tiles, player, tiles.get_start_unit_type(), location);
}

// The start city of each player and then the nearest free cities. Every start city is taken first,
// so that no player gets the start city of another.
auto choose_player_cities(const Map& map, const City_layout& layout, const Game_parameters& parameters) -> std::vector<std::vector<Tile_coordinate>>
{
    std::vector<Tile_coordinate> free_cities;
    for (std::size_t i = 0; i < layout.cities.size(); ++i) {
        if (std::find(layout.start_cities.begin(), layout.start_cities.end(), i) == layout.start_cities.end()) {
            free_cities.push_back(layout.cities[i]);
        }
    }

    std::vector<std::vector<Tile_coordinate>> player_cities;
    for (const std::size_t start_index : layout.start_cities) {
        const Tile_coordinate start_city = layout.cities[start_index];
        player_cities.push_back({start_city});
        for (int i = 1; i < parameters.starting_city_count; ++i) {
            const std::vector<Tile_coordinate>::iterator nearest = std::min_element(
                free_cities.begin(),
                free_cities.end(),
                [&map, start_city](const Tile_coordinate lhs, const Tile_coordinate rhs) -> bool {
                    return map.distance(start_city, lhs) < map.distance(start_city, rhs);
                }
            );
            ERHE_VERIFY(nearest != free_cities.end());
            player_cities.back().push_back(*nearest);
            free_cities.erase(nearest);
        }
    }
    return player_cities;
}

void share_cities(
    const Tiles&                                     tiles,
    const std::vector<std::vector<Tile_coordinate>>& player_cities,
    const std::vector<std::string>&                  city_names,
    Game_state&                                      state
)
{
    std::size_t city_index = 0;
    for (int player = 0; player < state.get_player_count(); ++player) {
        for (const Tile_coordinate city : player_cities[player]) {
            add_start_units(tiles, player, city, city_names[city_index], state);
            ++city_index;
        }
    }
}

}

auto c_str(const Setup_result result) -> const char*
{
    switch (result) {
        case Setup_result::ok:               return "OK";
        case Setup_result::bad_player_count: return "The number of players is not supported";
        case Setup_result::bad_parameters:   return "A parameter is out of its range";
        case Setup_result::odd_map_width:    return "The width of the map is odd";
        case Setup_result::too_few_cities:   return "The map has too few cities for the players";
        default:                             return "?";
    }
}

auto are_in_range(const Public_parameters& parameters) -> bool
{
    const auto is_within = [](const int value, const int min_value, const int max_value) -> bool { return (value >= min_value) && (value <= max_value); };
    return
        is_within(parameters.coastal_city_count,    0, max_city_count) &&
        is_within(parameters.land_city_count,       0, max_city_count) &&
        is_within(parameters.minimum_city_distance, 1, Map::max_tile_count) && // no two hexes of any map are so far apart, so more never leaves room for a second city
        is_within(parameters.starting_city_count,   1, max_city_count) &&
        is_within(parameters.protection_turn_count, 0, highest_protection_turn_count) &&
        is_within(parameters.starting_technology,   0, highest_starting_technology) &&
        is_within(parameters.technology_factor,     1, highest_factor) &&
        is_within(parameters.production_factor,     1, highest_factor) &&
        is_within(parameters.max_turn_count,        0, highest_max_turn_count);
}

auto are_valid(const Public_parameters& parameters) -> bool
{
    return
        are_in_range(parameters) &&
        ((parameters.coastal_city_count + parameters.land_city_count) <= max_city_count) &&
        ((parameters.max_turn_count == 0) || (parameters.max_turn_count > parameters.protection_turn_count)); // a turn with attacks comes first
}

auto make_city_layout(
    const Tiles&           tiles,
    const Map&             map,
    const Game_parameters& parameters,
    const int              player_count,
    City_layout&           out_layout
) -> Setup_result
{
    Random random{parameters.seed};
    return make_city_layout(tiles, map, parameters, player_count, random, out_layout);
}

auto create_game(
    const Tiles&                       tiles,
    const Map&                         map,
    const Game_parameters&             parameters,
    const std::span<const std::string> player_names,
    Game_state&                        out_state
) -> Setup_result
{
    Random             random{parameters.seed};
    City_layout        layout;
    const Setup_result result = make_city_layout(tiles, map, parameters, static_cast<int>(player_names.size()), random, layout);
    if (result != Setup_result::ok) {
        log_game->warn("Cannot create a game: {}", c_str(result));
        return result;
    }

    Game_state state;
    state.parameters = parameters;
    state.map        = map;
    for (const std::string& name : player_names) {
        state.players.push_back(
            Player{
                .name       = name,
                .technology = parameters.starting_technology
            }
        );
    }
    const std::vector<std::vector<Tile_coordinate>> player_cities = choose_player_cities(state.map, layout, parameters);
    std::vector<Tile_coordinate>                    all_player_cities;
    for (const std::vector<Tile_coordinate>& cities : player_cities) {
        all_player_cities.insert(all_player_cities.end(), cities.begin(), cities.end());
    }
    add_city_terrains(tiles, random, layout.cities, all_player_cities, state.map);
    std::vector<Tile_coordinate> named_cities = all_player_cities;
    for (const Tile_coordinate city : layout.cities) {
        if (std::find(all_player_cities.begin(), all_player_cities.end(), city) == all_player_cities.end()) {
            named_cities.push_back(city);
        }
    }
    const std::vector<std::string> city_names = draw_city_names(random, static_cast<int>(named_cities.size()));
    for (std::size_t i = 0; i < named_cities.size(); ++i) {
        state.city_names.push_back(City_name{.location = named_cities[i], .name = city_names[i]});
    }
    std::sort(
        state.city_names.begin(),
        state.city_names.end(),
        [](const City_name& lhs, const City_name& rhs) -> bool { return is_location_before(lhs.location, rhs.location); }
    );
    share_cities(tiles, player_cities, city_names, state); // after the names, which the new units see
    state.random = random;
    std::vector<Game_event> events; // nothing happens to the new units
    begin_turn(tiles, state, events);

    out_state = std::move(state);
    log_game->info("New game: seed {}, {} cities, {} players", parameters.seed, layout.cities.size(), player_names.size());
    return Setup_result::ok;
}

} // namespace power_deluxe
