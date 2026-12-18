#pragma once

#include "battle_oracle.hpp"
#include "game_rules.hpp"
#include "types.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace hextiles {

class Tiles;
struct Terrain_type;
struct Unit_type;

// Where the defender stands
enum class Terrain_class : unsigned int {
    open = 0,
    defensive,
    city,
    water
};
constexpr std::size_t terrain_class_count = 4;

enum class Battle_measure : unsigned int {
    attacker_destroyed = 0,
    defender_destroyed,
    attacker_hit_points, // what is left, 0 when destroyed
    defender_hit_points
};
constexpr std::size_t battle_measure_count = 4;

[[nodiscard]] auto c_str(Terrain_class terrain_class) -> const char*;
[[nodiscard]] auto c_str(Battle_measure measure) -> const char*;

class Measure_result
{
public:
    double exact      {0.0};
    double variance   {0.0}; // exact, of one fight
    double usual_share{0.0}; // the exact probability of the most likely value
    double simulated  {0.0};
};

// One type attacks another, both as new units
class Matchup
{
public:
    Terrain_class                                    terrain_class     {Terrain_class::open};
    unit_t                                           attacker          {0};
    unit_t                                           defender          {0};
    terrain_t                                        attacker_terrain  {0};
    terrain_t                                        defender_terrain  {0};
    Command_result                                   rule              {Command_result::ok}; // of the attack with the move points of a new unit
    bool                                             defender_can_stand{false};
    std::array<Measure_result, battle_measure_count> measures;
    Production_loss                                  attacker_loss; // exact
    Production_loss                                  defender_loss;
};

class Matchups
{
public:
    [[nodiscard]] auto find(Terrain_class terrain_class, unit_t attacker, unit_t defender) const -> const Matchup*;

    uint64_t                                   seed       {0};
    int                                        fight_count{0}; // for each matchup
    std::array<terrain_t, terrain_class_count> terrains   {};  // of units; a city stands on the terrain of its size
    std::vector<unit_t>                        types;          // that can be produced
    std::vector<unit_t>                        city_types;     // defenders only
    std::vector<Matchup>                       matchups;       // ordered by terrain class, attacker, defender
};

[[nodiscard]] auto can_stand(const Unit_type& unit_type, const Terrain_type& terrain_type) -> bool;

// Open land, or open water for a type that can not enter it
[[nodiscard]] auto get_open_terrain_class(const Tiles& tiles, const Matchups& matchups, unit_t type) -> Terrain_class;

// Every type against every type on each class of terrain: the prediction of the oracle, and fights by execute()
[[nodiscard]] auto run_matchups(const Tiles& tiles, int fight_count, uint64_t seed) -> Matchups;

[[nodiscard]] auto make_matchups_json(const Tiles& tiles, const Matchups& matchups) -> std::string;

} // namespace hextiles
