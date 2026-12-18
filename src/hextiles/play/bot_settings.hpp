#pragma once

namespace hextiles {

enum class Attack_policy : unsigned int {
    nearest = 0, // every unit attacks the nearest enemy it can hurt
    oracle       // attacks that the battle oracle expects to pay
};

enum class Production_policy : unsigned int {
    attack_per_time = 0, // the most attack against a city per production time
    counters             // the best results against the enemies seen, with defenders for the cities
};

// How a Bot decides (doc/hextiles.md "Bot"). Worths are in production time.
class Bot_settings
{
public:
    Attack_policy     attack           {Attack_policy::oracle};
    Production_policy production       {Production_policy::counters};
    double            city_worth       {40.0};
    double            last_unit_worth  {40.0}; // added to the only unit that a player has left
    double            least_value      {0.5};  // an attack or a group of them has to promise more than this
    int               sample_count     {24};   // of an estimate with a stack
    int               gather_distance  {4};    // own units this near to a target count on each other
    int               wait_distance    {3};    // from an enemy that does not pay to attack yet
    int               threat_distance  {6};    // an enemy this near makes a city keep a defender
};

// The bot without the oracle
[[nodiscard]] inline auto make_nearest_attack_settings() -> Bot_settings
{
    return Bot_settings{.attack = Attack_policy::nearest, .production = Production_policy::attack_per_time};
}

} // namespace hextiles
