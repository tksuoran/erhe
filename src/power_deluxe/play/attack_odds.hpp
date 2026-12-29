#pragma once

#include "battle_oracle.hpp"
#include "combat.hpp"
#include "coordinate.hpp"
#include "game_rules.hpp"
#include "game_state.hpp"
#include "random.hpp"
#include "types.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace power_deluxe {

class Enemy_memory;
class Tiles;

// What an attack or a shot of a unit on a hex with visible enemies would do, as far as the player can know (doc/power_deluxe.md "Attack odds")
class Attack_odds
{
public:
    Tile_coordinate target{0, 0};
    unit_id_t       unit{no_unit_id}; // the attacker
    Duel            duel;             // the attacker against the strongest enemy, with what is assumed of it
    int             attacker_count{1};
    int             defender_count{1};
    bool            is_estimate{false}; // a close attack with several units on one side
    bool            is_adjacent{true};
    Command_result  now{Command_result::ok}; // what the rules say to the attack now
    int             shots_left{0};      // of a ranged attack, in this turn

    double attacker_destroyed{0.0}; // probability that every unit of the side is lost
    double defender_destroyed{0.0}; // the same; for a shot that the unit of the duel is lost
    double attacker_left{0.0};      // expected hit points of the units of the duel
    double defender_left{0.0};
    double attacker_loss{0.0};      // expected production time, of all units of the side
    double defender_loss{0.0};

    // Made with the numbers, so that showing them allocates nothing
    std::string              chance_text;
    std::string              left_text;
    std::string              loss_text;       // only with several units in a hex
    std::string              shots_text;      // of a ranged attack only
    std::string              assumption_text;
    std::vector<std::string> notes; // why not now, not adjacent, estimate; the most important first
};

// What a shot at a hex without an enemy in sight can do to its terrain (rule R21)
class Terrain_odds
{
public:
    Tile_coordinate target{0, 0};
    unit_id_t       unit  {no_unit_id};
    double          chance{0.0};
    Command_result  now   {Command_result::ok};

    // Made with the numbers
    std::string chance_text;
    std::string shots_text;
    std::string note;
};

// False when the hex is out of the range of the unit or not explored, or has an own unit or an enemy in sight
[[nodiscard]] auto calculate_terrain_odds(
    const Tiles&      tiles,
    const Game_state& state,
    const Unit&       unit,
    Tile_coordinate   target,
    Command_result    now,
    Terrain_odds&     out_odds
) -> bool;

enum class Odds_tone : unsigned int {
    neutral = 0, // nobody can be expected to lose anything
    good,
    bad
};

// For the attacker: by the chances, and when nobody has one by the production time that each side is expected to lose
[[nodiscard]] auto get_tone(const Attack_odds& odds) -> Odds_tone;

// Keeps the working memory of the oracle and the random generator of its own, so that the numbers shown do not flicker
// and the game is not touched
class Attack_odds_calculator
{
public:
    explicit Attack_odds_calculator(const Tiles& tiles);

    // now: what the rules say to the command of the kind. False when the unit can not attack or no visible enemy is in the target.
    [[nodiscard]] auto calculate(
        const Game_state&   state,
        const Enemy_memory& memory,
        const Unit&         unit,
        Tile_coordinate     target,
        Attack_kind         kind,
        Command_result      now,
        Attack_odds&        out_odds
    ) -> bool;

    static constexpr int sample_count = 500;

private:
    void predict   (std::size_t attacker_index, std::size_t defender_index, Attack_odds& out_odds);
    void make_texts(Attack_odds& out_odds) const;
    void add_notes (Attack_odds& out_odds) const;

    const Tiles&             m_tiles;
    Battle_oracle            m_oracle;
    Duel_prediction          m_prediction;
    Battle_estimate          m_estimate;
    Battle_side_estimate     m_shot;
    std::vector<Battle_unit> m_attackers;
    std::vector<Battle_unit> m_defenders;
};

} // namespace power_deluxe
