#pragma once

#include "path_search.hpp"

namespace hextiles {

enum class Attack_policy : unsigned int {
    nearest = 0, // every unit attacks the nearest enemy it can hurt
    oracle       // attacks that the battle oracle expects to pay
};

enum class Production_policy : unsigned int {
    attack_per_time = 0, // the most attack against a city per production time
    counters             // the best results against the enemies seen, with defenders for the cities
};

enum class Fire_policy : unsigned int {
    never = 0,
    when_it_pays // ranged attacks, with Attack_policy::oracle and Production_policy::counters
};

enum class Target_policy : unsigned int {
    by_distance = 0,
    by_way // the ways of the unit decide which target is the nearest, and a target without a way is none
};

// How a unit finds its own city, and a unit with a tank the last hex to turn back from
enum class Home_policy : unsigned int {
    by_distance = 0,
    by_way
};

// How a Bot decides (doc/hextiles.md "Bot"). Worths are in production time.
class Bot_settings
{
public:
    Attack_policy     attack           {Attack_policy::oracle};
    Production_policy production       {Production_policy::counters};
    Fire_policy       fire             {Fire_policy::when_it_pays};
    Path_mode         path_mode        {Path_mode::avoid_terrain_damage}; // also stops before a step that could destroy the unit
    Target_policy     target           {Target_policy::by_way};
    Home_policy       home             {Home_policy::by_way};
    double            city_worth       {40.0};
    double            last_unit_worth  {40.0}; // added to the only unit that a player has left
    double            least_value      {0.5};  // an attack or a group of them has to promise more than this
    double            least_shot_value {0.1};  // the same for the shots of a round, that cost ammunition only
    int               sample_count     {24};   // of an estimate with a stack
    int               gather_distance  {4};    // own units this near to a target count on each other
    int               gather_rounds    {2};    // with Target_policy::by_way added to the rounds of the way to an enemy
    int               wait_distance    {3};    // from an enemy that does not pay to attack yet
    int               threat_distance  {6};    // an enemy this near makes a city keep a defender
};

// The bot without the oracle
[[nodiscard]] inline auto make_nearest_attack_settings() -> Bot_settings
{
    return Bot_settings{
        .attack = Attack_policy::nearest, .production = Production_policy::attack_per_time, .fire = Fire_policy::never,
        .path_mode = Path_mode::fewest_move_points, .target = Target_policy::by_distance, .home = Home_policy::by_distance
    };
}

// The bot that measures distances and not ways
[[nodiscard]] inline auto make_distance_settings() -> Bot_settings
{
    return Bot_settings{.path_mode = Path_mode::fewest_move_points, .target = Target_policy::by_distance, .home = Home_policy::by_distance};
}

} // namespace hextiles
