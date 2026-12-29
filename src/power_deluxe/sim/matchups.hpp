#pragma once

#include "battle_oracle.hpp"
#include "battle_terrain.hpp"
#include "game_rules.hpp"
#include "types.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace power_deluxe {

class Tiles;

enum class Battle_measure : unsigned int {
    attacker_destroyed = 0,
    defender_destroyed,
    attacker_hit_points, // what is left, 0 when destroyed
    defender_hit_points
};
constexpr std::size_t battle_measure_count = 4;

[[nodiscard]] auto c_str(Battle_measure measure) -> const char*;

class Measure_result
{
public:
    double exact      {0.0};
    double variance   {0.0}; // exact, of one fight
    double usual_share{0.0}; // the exact probability of the most likely value
    double simulated  {0.0};
};

// One type attacks another, both as new units; with ranged attacks all shots of one turn
class Matchup
{
public:
    Terrain_class                                    terrain_class     {Terrain_class::open};
    unit_t                                           attacker          {0};
    unit_t                                           defender          {0};
    terrain_t                                        attacker_terrain  {0};
    terrain_t                                        defender_terrain  {0};
    int                                              shots             {0}; // 0: a close attack
    Command_result                                   rule              {Command_result::ok}; // of the attack with the move points of a new unit
    bool                                             defender_can_stand{false};
    std::array<Measure_result, battle_measure_count> measures;
    Production_loss                                  attacker_loss; // exact
    Production_loss                                  defender_loss;
};

class Matchups
{
public:
    [[nodiscard]] auto find       (Terrain_class terrain_class, unit_t attacker, unit_t defender) const -> const Matchup*;
    [[nodiscard]] auto find_ranged(Terrain_class terrain_class, unit_t attacker, unit_t defender) const -> const Matchup*;

    uint64_t                                   seed       {0};
    int                                        fight_count{0}; // for each matchup
    Battle_terrains                            terrains   {};  // of units; a city stands on the terrain of its size
    std::vector<unit_t>                        types;          // that can be produced
    std::vector<unit_t>                        city_types;     // defenders only
    std::vector<unit_t>                        ranged_types;   // of these the ones that can fire
    std::vector<Matchup>                       matchups;       // ordered by terrain class, attacker, defender
    std::vector<Matchup>                       ranged_matchups; // the same
};

// Every type against every type on each class of terrain: the prediction of the oracle, and fights by execute()
[[nodiscard]] auto run_matchups(const Tiles& tiles, int fight_count, uint64_t seed) -> Matchups;

[[nodiscard]] auto make_matchups_json(const Tiles& tiles, const Matchups& matchups) -> std::string;

} // namespace power_deluxe
