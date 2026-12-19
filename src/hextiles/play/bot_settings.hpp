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

// Rule R16
enum class Stealth_policy : unsigned int {
    never = 0,
    when_it_pays // hides from stronger enemies, and attacks in the mode that the oracle prefers
};

// Rule R18
enum class Disband_policy : unsigned int {
    never = 0,
    at_unit_limit // units that are worth little make room for better ones
};

// Rule R21
enum class Shelling_policy : unsigned int {
    never = 0,
    bridges // that the enemies need more than the own units, with shots that have no other use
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
    Stealth_policy    stealth          {Stealth_policy::when_it_pays};
    Disband_policy    disband          {Disband_policy::at_unit_limit};
    Shelling_policy   shelling         {Shelling_policy::bridges};
    double            city_worth       {40.0};
    double            last_unit_worth  {40.0}; // added to the only unit that a player has left
    double            least_value      {0.5};  // an attack or a group of them has to promise more than this
    double            least_shot_value {0.1};  // the same for the shots of a round, that cost ammunition only
    int               sample_count     {24};   // of an estimate with a stack
    int               gather_distance  {4};    // own units this near to a target count on each other
    int               gather_rounds    {2};    // with Target_policy::by_way added to the rounds of the way to an enemy
    int               wait_distance    {3};    // from an enemy that does not pay to attack yet
    int               threat_distance  {6};    // an enemy this near makes a city keep a defender
    int               mode_rounds      {3};    // a unit that has hidden looks around after so many rounds, then after twice as many
    int               remembered_turns {3};    // an enemy that was seen this many turns ago counts for where the enemies need a bridge
    double            disband_ratio    {1.5};  // a product has to be worth more than this many of the unit that makes room for it
    double            delay_worth      {0.1};  // of the production time of a unit, for each round that its way becomes longer
    int               shell_limit      {12};   // shots at one bridge in a game
};

// The bot that never hides, disbands a unit or damages terrain
[[nodiscard]] inline auto make_plain_settings() -> Bot_settings
{
    return Bot_settings{.stealth = Stealth_policy::never, .disband = Disband_policy::never, .shelling = Shelling_policy::never};
}

// The plain bot that measures distances and not ways
[[nodiscard]] inline auto make_distance_settings() -> Bot_settings
{
    Bot_settings settings = make_plain_settings();
    settings.path_mode = Path_mode::fewest_move_points;
    settings.target    = Target_policy::by_distance;
    settings.home      = Home_policy::by_distance;
    return settings;
}

// The same without the oracle
[[nodiscard]] inline auto make_nearest_attack_settings() -> Bot_settings
{
    Bot_settings settings = make_distance_settings();
    settings.attack     = Attack_policy::nearest;
    settings.production = Production_policy::attack_per_time;
    settings.fire       = Fire_policy::never;
    return settings;
}

} // namespace hextiles
