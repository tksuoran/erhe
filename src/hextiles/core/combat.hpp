#pragma once

#include "coordinate.hpp"
#include "types.hpp"

namespace hextiles {

constexpr int max_experience = 15;

class Map;
class Random;
class Rule_context;
class Tiles;
class Unit;

// The exact values A and D of one strike (rule R8) as fractions
class Strike_values
{
public:
    static constexpr int attack_denominator  = 10 * 10 * 10; // experience and two modifiers
    static constexpr int defense_denominator = 10 * 10;      // experience and the terrain

    int attack_numerator {0};
    int defense_numerator{0};
};

[[nodiscard]] auto get_strike_values(const Tiles& tiles, const Map& map, const Unit& striker, const Unit& target) -> Strike_values;

// The integer part of a uniform draw from [1/4 v, v), v = numerator / denominator. A zero value draws nothing.
[[nodiscard]] auto roll(Random& random, int numerator, int denominator) -> int;

// Everyone in the hex of the unit fights everyone in the target hex; the caller has checked that the unit may attack
void attack(Rule_context& context, unit_id_t unit, Tile_coordinate target);

} // namespace hextiles
