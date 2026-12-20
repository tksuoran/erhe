#pragma once

#include "coordinate.hpp"

#include <span>
#include <string>
#include <vector>

namespace hextiles {

class Random;

// The name that a place has from the start of the game; a player who renames the own city changes only Unit::name
class City_name
{
public:
    Tile_coordinate location{0, 0};
    std::string     name;

    auto operator==(const City_name& other) const -> bool = default;
};

// The order of lists of City_name
[[nodiscard]] auto is_location_before(Tile_coordinate lhs, Tile_coordinate rhs) -> bool;

// In such a list; nullptr when the place has no name
[[nodiscard]] auto find_city_name(std::span<const City_name> city_names, Tile_coordinate location) -> const std::string*;

// Different names for the cities of a new game; count is at most max_city_count
[[nodiscard]] auto draw_city_names(Random& random, int count) -> std::vector<std::string>;

} // namespace hextiles
