#pragma once

#include "combat.hpp"
#include "game_event.hpp"
#include "game_state.hpp"
#include "random.hpp"
#include "types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace power_deluxe {

class Tiles;

[[nodiscard]] auto make_new_battle_unit(const Tiles& tiles, unit_t type) -> Battle_unit;

// One unit that attacks one unit: nobody else is in the two hexes. For a ranged attack the distance is taken to be right.
class Duel
{
public:
    Battle_unit attacker;
    Battle_unit defender;
    terrain_t   attacker_terrain{0};
    terrain_t   defender_terrain{0};
    Attack_kind kind {Attack_kind::close};
    int         shots{1}; // of a ranged attack, one after another
    City_state  attacker_city{City_state::owned};
    City_state  defender_city{City_state::owned};
};

// In production time. A destroyed unit costs all of its production time, also when it was damaged before; a survivor
// costs the share of its type's hit points that it lost in this battle. A city has no production time.
class Production_loss
{
public:
    [[nodiscard]] auto get_total() const -> double;

    double destroyed{0.0};
    double damaged  {0.0};
};

// One side after a battle round
class Duel_side_state
{
public:
    double              destroyed          {0.0}; // probability
    double              expected_hit_points{0.0}; // a destroyed unit has none
    std::vector<double> hit_points;               // the probability of each number of hit points; 0 is destroyed
};

class Duel_round_state
{
public:
    Duel_side_state attacker;
    Duel_side_state defender;
};

class Strike_prediction
{
public:
    bool                can_strike{false};
    Strike_factors      factors;
    Strike_values       values;
    std::vector<double> damage; // the probability of each damage of one strike
};

class Duel_prediction
{
public:
    [[nodiscard]] auto get_rounds() const -> std::span<const Duel_round_state>; // after each battle round, or each shot
    [[nodiscard]] auto get_result() const -> const Duel_round_state&;           // after the last one

    Strike_prediction             attacker_strike;
    Strike_prediction             defender_strike; // none against a ranged attack
    std::vector<Duel_round_state> round_storage;   // of all predictions so far, so that it keeps its capacity
    std::size_t                   round_count{0};
    Production_loss               attacker_loss;
    Production_loss               defender_loss;
};

// Everyone in one hex, without carried units
class Battle_side
{
public:
    std::span<const Battle_unit> units;
    terrain_t                    terrain{0};
};

class Battle_unit_estimate
{
public:
    double          destroyed          {0.0}; // probability
    double          expected_hit_points{0.0};
    Production_loss loss;
};

class Battle_side_estimate
{
public:
    double                            destroyed{0.0}; // probability that no unit is left
    Production_loss                   loss;
    std::vector<Battle_unit_estimate> units;          // in the order of Battle_side::units
};

class Battle_estimate
{
public:
    Battle_side_estimate attacker;
    Battle_side_estimate defender;
};

// Predicts attacks (rule R8). Keeps its working memory, so that predict() does not allocate again: one for each thread.
class Battle_oracle
{
public:
    explicit Battle_oracle(const Tiles& tiles);

    // Exact. The result keeps its capacity.
    void predict(const Duel& duel, Duel_prediction& out_prediction);

    // Exact: one shot, that strikes everyone in the target hex once (rule R15). The result keeps its capacity.
    void predict_shot(const Battle_unit& attacker, terrain_t attacker_terrain, City_state attacker_city, const Battle_side& target, Battle_side_estimate& out_estimate);

    // A close attack: runs the rule itself sample_count times, with its own copy of the random generator
    void estimate(
        const Battle_side& attacker,
        const Battle_side& defender,
        int                sample_count,
        Random             random,
        Battle_estimate&   out_estimate
    );

private:
    // How a shot can have gone up to one of the units that it strikes
    class Shot_state
    {
    public:
        int    experience  {0};    // of the attacker, which rises with what it destroys
        bool   is_hex_empty{true}; // but for the city
        bool   is_city_down{false};
        double probability {0.0};
    };

    void predict_strike(
        const Battle_unit& striker,
        const Battle_unit& target,
        terrain_t          striker_terrain,
        City_state         striker_city,
        terrain_t          target_terrain,
        Attack_kind        kind,
        Strike_prediction& out
    );
    static void add_shot_state(const Shot_state& state, std::vector<Shot_state>& states);

    const Tiles&            m_tiles;
    std::vector<int64_t>    m_attack_counts;
    std::vector<int64_t>    m_defense_counts;
    std::vector<double>     m_attacker_alive; // the probability of each number of hit points above 0
    std::vector<double>     m_defender_alive;
    std::vector<double>     m_attacker_stopped; // the same, of a battle that has ended
    std::vector<double>     m_defender_stopped;
    Strike_prediction       m_strike;           // for predict_shot()
    std::vector<Shot_state> m_shot_states;
    std::vector<Shot_state> m_next_shot_states;
    Game_state              m_state;          // two hexes, for estimate()
    std::vector<Unit>       m_units;
    std::vector<Game_event> m_events;
};

} // namespace power_deluxe
