#pragma once

#include "coordinate.hpp"
#include "game_state.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <vector>

namespace power_deluxe {

class Map;
class Public_parameters;
class Tiles;

enum class Setup_result : unsigned int {
    ok = 0,
    bad_player_count,
    bad_parameters,
    odd_map_width,
    too_few_cities
};

[[nodiscard]] auto c_str(Setup_result result) -> const char*;

// The one list of the ranges of the parameters, for the setup of a game and for what a host sends
[[nodiscard]] auto are_in_range(const Public_parameters& parameters) -> bool;

// In range and possible together; a game has no others
[[nodiscard]] auto are_valid(const Public_parameters& parameters) -> bool;

// Where the cities of a new game are
class City_layout
{
public:
    std::vector<Tile_coordinate> cities;                      // coastal cities first
    int                          coastal_city_count         {0};
    int                          land_city_count            {0};
    std::vector<std::size_t>     start_cities;                // for each player, index to cities
    int                          minimum_start_city_distance{0};

    auto operator==(const City_layout& other) const -> bool = default;
};

// Can place fewer cities than asked for, when the map has no room for them.
[[nodiscard]] auto make_city_layout(
    const Tiles&           tiles,
    const Map&             map,
    const Game_parameters& parameters,
    int                    player_count,
    City_layout&           out_layout
) -> Setup_result;

// Uses the layout make_city_layout() gives for the same parameters. Changes out_state only when it returns ok.
[[nodiscard]] auto create_game(
    const Tiles&                 tiles,
    const Map&                   map,
    const Game_parameters&       parameters,
    std::span<const std::string> player_names,
    Game_state&                  out_state
) -> Setup_result;

} // namespace power_deluxe
