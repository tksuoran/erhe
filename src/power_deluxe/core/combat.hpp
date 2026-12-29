#pragma once

#include "coordinate.hpp"
#include "game_rules.hpp"
#include "types.hpp"

#include <cstdint>
#include <vector>

namespace power_deluxe {

constexpr int max_experience     = 15;
constexpr int battle_round_count = 6;

class Game_state;
class Map;
class Random;
class Rule_context;
class Tiles;
class Unit;
struct Terrain_type;
struct Unit_type;

// What a battle needs to know of a unit
class Battle_unit
{
public:
    unit_t type      {0};
    int    experience{0};
    int    hit_points{0};

    Unit_mode mode{Unit_mode::normal};

    auto operator==(const Battle_unit& other) const -> bool = default;
};

enum class Attack_kind : unsigned int {
    close = 0, // rule R8
    ranged     // rule R15
};

[[nodiscard]] auto to_battle_unit(const Unit& unit) -> Battle_unit;

// Everything that makes A and D of one strike (rules R8, R15 and R16); modifiers and experience are in tenths
class Strike_factors
{
public:
    static constexpr int neutral_modifier = 10;

    int attack               {0};
    int attack_experience    {0};
    int light_ground_modifier{neutral_modifier};
    int city_modifier        {neutral_modifier};
    int ranged_modifier      {neutral_modifier};
    int attack_mode_modifier {neutral_modifier}; // of a striker in low mode
    int defense              {0};
    int defense_experience   {0};
    int terrain_modifier     {neutral_modifier};
    int defense_mode_modifier{neutral_modifier}; // of a target in low mode
};

// The exact values A and D of one strike (rule R8) as fractions
class Strike_values
{
public:
    // Without the factors that are left out when they are neutral: the ranged one and those of the mode
    static constexpr int base_attack_denominator  = 10 * 10 * 10; // experience and two modifiers
    static constexpr int base_defense_denominator = 10 * 10;      // experience and the terrain

    int attack_numerator   {0};
    int attack_denominator {base_attack_denominator};
    int defense_numerator  {0};
    int defense_denominator{base_defense_denominator};
};

[[nodiscard]] auto get_strike_factors(
    const Tiles&        tiles,
    const Battle_unit&  striker,
    const Battle_unit&  target,
    const Terrain_type& target_terrain,
    Attack_kind         kind = Attack_kind::close
) -> Strike_factors;
[[nodiscard]] auto get_strike_values(const Strike_factors& factors) -> Strike_values;
[[nodiscard]] auto get_strike_values(
    const Tiles& tiles,
    const Map&   map,
    const Unit&  striker,
    const Unit&  target,
    Attack_kind  kind = Attack_kind::close
) -> Strike_values;

// What city terrain is; says nothing about other terrain
enum class City_state : unsigned int {
    owned = 0, // a city unit is there
    free       // nobody has captured it
};
[[nodiscard]] auto get_city_state(const Tiles& tiles, const Game_state& state, Tile_coordinate position) -> City_state;

// A unit without city defense does not strike from an owned city; from a free one it does
[[nodiscard]] auto can_strike     (const Unit_type& striker_type, const Terrain_type& striker_terrain, City_state striker_city) -> bool;
[[nodiscard]] auto can_strike_from(const Tiles& tiles, const Game_state& state, const Unit_type& striker_type, Tile_coordinate position) -> bool;

// Rule R15
[[nodiscard]] auto has_ranged_attack (const Unit_type& unit_type, Unit_mode mode) -> bool;
[[nodiscard]] auto is_in_firing_range(const Unit_type& unit_type, Unit_mode mode, int distance) -> bool;
[[nodiscard]] auto get_shots_left    (const Unit_type& unit_type, const Unit& unit) -> int;      // in this turn, with its ammunition
[[nodiscard]] auto get_shots_in_turn(const Unit_type& unit_type, Unit_mode mode) -> int;         // with full ammunition

// Whether the unit can fire now, whatever the target is
[[nodiscard]] auto check_fire(const Tiles& tiles, const Game_state& state, const Unit& unit) -> Command_result;

// The integer part of a uniform draw from [1/4 v, v), v = numerator / denominator. A zero value draws nothing.
[[nodiscard]] auto roll(Random& random, int numerator, int denominator) -> int;

// How many of the equally likely draws of roll() give each result; clears and fills out_counts
void count_rolls(int numerator, int denominator, std::vector<int64_t>& out_counts);

// Everyone in the hex of the unit fights everyone in the target hex; the caller has checked that the unit may attack
void attack(Rule_context& context, unit_id_t unit, Tile_coordinate target);

// Rule R21: a uniform draw from [0, get_terrain_attack()) that is not below get_terrain_strength() damages the terrain; both are in tenths
[[nodiscard]] auto get_terrain_attack       (const Unit_type& unit_type, int experience) -> int;
[[nodiscard]] auto get_terrain_strength     (const Tiles& tiles, terrain_t terrain) -> int; // 0: it can not be damaged
[[nodiscard]] auto get_terrain_damage_chance(const Tiles& tiles, const Unit_type& unit_type, int experience, terrain_t terrain) -> double; // of one shot at a hex without units

// Rule R15: the unit alone strikes everyone in the target hex once. Rule R21: without anyone there it can damage the terrain.
[[nodiscard]] auto execute_command(Rule_context& context, int player, const Ranged_attack_command& command) -> Command_result;

} // namespace power_deluxe
