#pragma once

#include "battle_oracle.hpp"
#include "coordinate.hpp"
#include "game_rules.hpp"
#include "game_state.hpp"
#include "random.hpp"
#include "types.hpp"

#include <string>
#include <vector>

namespace hextiles {

class Enemy_memory;
class Tiles;

// What an attack of a unit on a hex with visible enemies would do, as far as the player can know (doc/hextiles.md "Attack odds")
class Attack_odds
{
public:
    Tile_coordinate target{0, 0};
    unit_id_t       unit{no_unit_id}; // the attacker
    Duel            duel;             // the attacker against the strongest enemy, with what is assumed of it
    int             attacker_count{1};
    int             defender_count{1};
    bool            is_estimate{false}; // one side has several units
    bool            is_adjacent{true};
    Command_result  now{Command_result::ok}; // what the rules say to the attack now

    double attacker_destroyed{0.0}; // probability that every unit of the side is lost
    double defender_destroyed{0.0};
    double attacker_left{0.0};      // expected hit points of the units of the duel
    double defender_left{0.0};

    // Made with the numbers, so that showing them allocates nothing
    std::string              chance_text;
    std::string              left_text;
    std::string              assumption_text;
    std::vector<std::string> notes; // why not now, not adjacent, estimate; the most important first
};

// Keeps the working memory of the oracle and the random generator of its own, so that the numbers shown do not flicker
// and the game is not touched
class Attack_odds_calculator
{
public:
    explicit Attack_odds_calculator(const Tiles& tiles);

    // False when the unit can not attack or no visible enemy is in the target
    [[nodiscard]] auto calculate(
        const Game_state&   state,
        const Enemy_memory& memory,
        const Unit&         unit,
        Tile_coordinate     target,
        Command_result      now,
        Attack_odds&        out_odds
    ) -> bool;

    static constexpr int sample_count = 500;

private:
    const Tiles&             m_tiles;
    Battle_oracle            m_oracle;
    Duel_prediction          m_prediction;
    Battle_estimate          m_estimate;
    std::vector<Battle_unit> m_attackers;
    std::vector<Battle_unit> m_defenders;
};

} // namespace hextiles
