#pragma once

#include "types.hpp"

#include <string>

namespace power_deluxe {

class Agent_names;
class Tiles;
struct Unit_type;

constexpr int largest_city_size = 4;

// What a new unit brings against a city, by fire when that is more or the same (doc/power_deluxe.md "Texts for agents")
class City_attack
{
public:
    static constexpr int denominator = 100;

    int  numerator{0}; // attack against ground, times the city factor and the power of fire in tenths
    bool is_fired {false};
};

[[nodiscard]] auto get_city_attack     (const Unit_type& type) -> City_attack;
[[nodiscard]] auto describe_city_attack(const Unit_type& type) -> std::string; // "8.8"

// The land or air type with the most attack against a city; Unit_none when the technology allows none
[[nodiscard]] auto find_best_city_attacker(const Tiles& tiles, int technology) -> unit_t;

// Whether the best type that the technology allows has at least twice the attack against a city
[[nodiscard]] auto is_outdated(const Tiles& tiles, unit_t type, int technology) -> bool;

// One sentence for the news: a type that can be produced from now on
[[nodiscard]] auto describe_new_type(const Tiles& tiles, const Agent_names& names, unit_t type, int production_factor, int technology) -> std::string;

} // namespace power_deluxe
