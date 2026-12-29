#pragma once

#include "path_search.hpp"

namespace power_deluxe {

enum class Attack_policy : unsigned int {
    nearest = 0, // every unit attacks the nearest enemy it can hurt
    oracle       // attacks that the battle oracle expects to pay
};

enum class Production_policy : unsigned int {
    attack_per_time = 0, // the most attack against a city per production time
    counters             // the best results against the enemies seen, with defenders for the cities
};

enum class Production_plan : unsigned int {
    per_city = 0, // each city counts the own units, and not what the other cities make
    all_cities    // what the other cities make counts as own units, so that the cities build a mixed army together
};

enum class Product_change_policy : unsigned int {
    any_better = 0, // a city changes its product for any better score
    clearly_better  // only for one that scores product_keep_ratio times as much, and never when no type scores
};

// What the plans of the bot want comes first (doc/power_deluxe.md "Bot")
enum class Demand_policy : unsigned int {
    per_city = 0, // each city decides alone what it needs
    by_plan       // the plans state demands, and the cities that fill them soonest take them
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

// Rule R17
enum class Digging_policy : unsigned int {
    never = 0,
    when_waiting // a unit that stays in the open in reach of stronger enemies builds a fortress
};

enum class Road_policy : unsigned int {
    never = 0,
    on_ways_of_many // road builders build roads, and every unit plains, where the own units go to the enemies
};

// Rule R24
enum class Field_policy : unsigned int {
    never = 0,
    near_cities // a builder near an own city with room for fields builds one
};

enum class Bridge_policy : unsigned int {
    never = 0,
    for_heavy_units // where a bridge opens or shortens their ways
};

enum class Crossing_policy : unsigned int {
    never = 0,
    when_land_is_taken // ships and aircraft carry units to other land when the own one has no city left to take
};

enum class Carrier_policy : unsigned int {
    never = 0,
    air_base // aircraft fly from carriers and come back to them, carriers stay near the enemies, cities build them
};

enum class Escort_policy : unsigned int {
    never = 0,
    warships // a ship that carries units of a transport, and an air base, has a warship next to it
};

enum class Siege_policy : unsigned int {
    never = 0,
    groups // groups gather, ring an enemy city, fire at it and take it (doc/power_deluxe.md "Bot")
};

enum class Gun_position_policy : unsigned int {
    nearest = 0,  // the firing hex with the shortest way
    safe_and_far  // a siege gun fires at a city from out of reach, as far as it can (doc/power_deluxe.md "Siege groups")
};

enum class Gun_use_policy : unsigned int {
    like_capturers = 0, // siege guns take cities and wait where the other units do
    kept_back           // siege guns take only an empty city next to them, wait out of reach, idle in own cities (doc/power_deluxe.md "Siege groups")
};

enum class Scout_policy : unsigned int {
    never = 0,
    fast_and_far // a few cheap fast units with good vision look where the bot has not looked for longest, out of reach of the enemies (doc/power_deluxe.md "Bot")
};

enum class Staging_policy : unsigned int {
    near_city = 0, // siege groups gather 4 hexes from the city
    out_of_sight   // where no remembered enemy sees or reaches them, as near to the city as that allows, and they go in together (doc/power_deluxe.md "Bot")
};

// Which hex beside unknown ones a land unit goes to
enum class Explore_policy : unsigned int {
    nearest = 0, // one of the three with the shortest way
    outward      // away from the own cities and from where other units explore, as ships and aircraft do
};

// Which cities keep a unit that strikes for them
enum class Garrison_policy : unsigned int {
    when_threatened = 0, // a city with an enemy near, or where a landing is expected
    after_contact,       // every city, once the bot has seen an enemy
    always               // every city
};

// The type that a city makes to take a city without an owner
enum class Capturer_policy : unsigned int {
    best_fighter = 0, // the capturer with the best results against the enemies seen
    cheapest          // the one with the shortest production time, since the city uses it up
};

// How long a goal keeps other units from the same city to take or hex to explore
enum class Goal_policy : unsigned int {
    kept = 0, // also the goal of a unit that is gone or does something else
    pursued   // only while its unit lives and followed it in this turn or the last one
};

// Which unit goes to a city without an owner that several could take
enum class Claim_policy : unsigned int {
    first_come = 0, // the one that chose it first, which is the oldest unit
    nearest         // a unit that is nearer than the one that goes there takes its place, and so does any unit when that one is gone
};

// How a Bot decides (doc/power_deluxe.md "Bot"). Worths are in production time.
class Bot_settings
{
public:
    Attack_policy     attack           {Attack_policy::oracle};
    Production_policy production       {Production_policy::counters};
    Production_plan   production_plan  {Production_plan::all_cities};
    Product_change_policy product_change{Product_change_policy::clearly_better};
    Demand_policy     demands          {Demand_policy::by_plan};
    Fire_policy       fire             {Fire_policy::when_it_pays};
    Path_mode         path_mode        {Path_mode::avoid_terrain_damage}; // also stops before a step that could destroy the unit
    Target_policy     target           {Target_policy::by_way};
    Home_policy       home             {Home_policy::by_way};
    Stealth_policy    stealth          {Stealth_policy::when_it_pays};
    Disband_policy    disband          {Disband_policy::at_unit_limit};
    Shelling_policy   shelling         {Shelling_policy::bridges};
    Digging_policy    digging          {Digging_policy::when_waiting};
    Road_policy       roads            {Road_policy::on_ways_of_many};
    Bridge_policy     bridges          {Bridge_policy::for_heavy_units};
    Field_policy      fields           {Field_policy::near_cities};
    Crossing_policy   crossing         {Crossing_policy::when_land_is_taken};
    Carrier_policy    carriers         {Carrier_policy::never};
    Escort_policy     escorts          {Escort_policy::never};
    Siege_policy      siege            {Siege_policy::groups};
    Gun_position_policy gun_position   {Gun_position_policy::safe_and_far};
    Gun_use_policy    gun_use          {Gun_use_policy::kept_back};
    Scout_policy      scouts           {Scout_policy::fast_and_far};
    Staging_policy    staging          {Staging_policy::out_of_sight};
    Goal_policy       goals            {Goal_policy::pursued};
    Claim_policy      claims           {Claim_policy::nearest};
    Capturer_policy   capturers        {Capturer_policy::best_fighter};
    Garrison_policy   garrison         {Garrison_policy::when_threatened};
    Explore_policy    exploring        {Explore_policy::nearest};
    double            city_worth       {40.0};
    double            last_unit_worth  {40.0}; // added to the only unit that a player has left
    double            least_value      {0.5};  // an attack or a group of them has to promise more than this
    double            least_shot_value {0.1};  // the same for the shots of a turn, that cost ammunition only
    double            product_spread   {2.0};  // with Production_plan::all_cities a score is divided by 1 + this times the share of the other cities that make the type
    double            product_keep_ratio{1.25}; // with Product_change_policy::clearly_better
    double            least_shot_share {0.05}; // of the hit points of a unit in the target hex; a shot that takes less from each wastes its ammunition
    int               sample_count     {24};   // of an estimate with a stack
    int               gather_distance  {4};    // own units this near to a target count on each other
    int               gather_turns     {2};    // with Target_policy::by_way added to the turns of the way to an enemy
    int               wait_distance    {3};    // from an enemy that does not pay to attack yet
    int               threat_distance  {6};    // an enemy this near makes a city keep a defender
    int               mode_turns       {3};    // a unit that has hidden looks around after so many turns, then after twice as many
    int               remembered_turns {3};    // an enemy that was seen this many turns ago counts for where the enemies need a bridge
    double            disband_ratio    {1.5};  // a product has to be worth more than this many of the unit that makes room for it
    double            delay_worth      {0.1};  // of the production time of a unit, for each turn that its way becomes longer
    int               shell_limit      {12};   // shots at one bridge in a game
    int               road_turns        {20};   // of production that a city is expected to send over a road
    double            least_road_value  {0.3};  // turns saved times worth, of a hex
    double            least_bridge_value{4.0}; // the same for a bridge
    double            builder_ratio     {1.5};  // the work has to be worth this many of the production time of who does it
    int               cities_per_builder{4};   // of roads
    int               builder_turns     {20};   // between two builders that the cities begin
    int               bridge_turns      {12};   // after which a bridge that nobody has begun is planned again
    double            crowded_worth    {0.2};  // of an own unit while products wait for a place among the units, with Crossing_policy::when_land_is_taken
    double            crossing_risk    {0.5};  // the most chance to lose a carrier on its way, or a unit where it lands
    double            crowded_risk     {0.8};  // the same while products wait for a place among the units
    int               siege_groups     {1};    // at the same time
    int               siege_fighters   {4};    // land units that a group asks the cities for
    int               siege_guns       {2};    // the same of siege guns
    double            siege_force_ratio{1.5};  // of the worth of the gathered members to the garrison, before the ring
    int               cities_per_scout {4};    // one scout for so many own cities, at least one
    int               most_scouts      {3};
    int               staging_distance {10};   // the farthest gathering place from the city, with Staging_policy::out_of_sight
    double            air_bias         {1.0};  // the score of a product is multiplied by the bias of its kind: aircraft,
    double            sea_bias         {1.0};  // ships and submarines,
    double            gun_bias         {1.0};  // siege guns,
    double            armor_bias       {1.0};  // other land units that only go where heavy ones go,
    double            infantry_bias    {1.0};  // and the land units that go everywhere
    int               field_distance   {0};    // a builder goes so far to an own city with room for fields that no enemy is near; 3 hexes at least
    int               explorers        {0};    // capturers without a city to take that the cities make while land in reach lies beside unknown hexes

    auto operator==(const Bot_settings& other) const -> bool = default;
};

// The bot whose oldest unit goes to a city without an owner, and whose units keep their goals for good
[[nodiscard]] inline auto make_settings_without_claims() -> Bot_settings
{
    return Bot_settings{.goals = Goal_policy::kept, .claims = Claim_policy::first_come};
}

// The bot without scouts
[[nodiscard]] inline auto make_settings_without_scouts() -> Bot_settings
{
    return Bot_settings{.scouts = Scout_policy::never};
}

// The bot whose siege groups gather near the city, in sight of it
[[nodiscard]] inline auto make_settings_without_staging() -> Bot_settings
{
    return Bot_settings{.staging = Staging_policy::near_city};
}

// The bot without siege groups
[[nodiscard]] inline auto make_settings_without_siege() -> Bot_settings
{
    return Bot_settings{.siege = Siege_policy::never};
}

// The bot that stays on its land
[[nodiscard]] inline auto make_settings_without_crossing() -> Bot_settings
{
    return Bot_settings{.crossing = Crossing_policy::never};
}

// The bot whose cities decide alone, without the demands of its plans
[[nodiscard]] inline auto make_settings_without_production_plan() -> Bot_settings
{
    return Bot_settings{.demands = Demand_policy::per_city};
}

// The bot that builds nothing but units
[[nodiscard]] inline auto make_settings_without_building() -> Bot_settings
{
    return Bot_settings{.digging = Digging_policy::never, .roads = Road_policy::never, .bridges = Bridge_policy::never, .fields = Field_policy::never};
}

// The same that never hides, disbands a unit, damages terrain or crosses water
[[nodiscard]] inline auto make_plain_settings() -> Bot_settings
{
    Bot_settings settings = make_settings_without_building();
    settings.crossing = Crossing_policy::never;
    settings.stealth  = Stealth_policy::never;
    settings.disband  = Disband_policy::never;
    settings.shelling = Shelling_policy::never;
    return settings;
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

} // namespace power_deluxe
