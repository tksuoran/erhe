#pragma once

#include "battle_oracle.hpp"
#include "bot_settings.hpp"
#include "combat.hpp"
#include "random.hpp"
#include "types.hpp"

#include <compare>
#include <cstddef>
#include <map>
#include <span>
#include <vector>

namespace power_deluxe {

class Tiles;

// Damage on a unit in a city of its owner is repaired each turn (rule R5)
enum class Repair : unsigned int {
    none = 0,
    in_own_city
};

class Valued_unit
{
public:
    Battle_unit unit;
    double      worth{0.0}; // what losing it costs, in production time
};

// Everyone of one side in one hex
class Force
{
public:
    std::vector<Valued_unit> units;
    terrain_t                terrain{0};
    Repair                   repair {Repair::none};
    City_state               city   {City_state::owned};
};

// A unit of one of the forces that can attack the target, or fire at it
class Attacker
{
public:
    std::size_t force       {0};
    std::size_t unit        {0}; // in the force
    int         attack_count{1}; // as many as its move points or its shots allow
    Attack_kind kind        {Attack_kind::close};
};

class Group_value
{
public:
    double      value       {0.0}; // production time destroyed less lost, with the best number of attacks
    std::size_t first       {0};   // the attacker to begin with
    int         attack_count{0};   // 0: not attacking is best
};

// What attacks are worth, by the battle oracle. Keeps the results of a turn (doc/power_deluxe.md "Bot").
class Attack_valuation
{
public:
    Attack_valuation(const Tiles& tiles, const Bot_settings& settings, Random random);

    void start_turn();

    // Whether a shot of the unit takes at least least_shot_share of a unit of the target
    [[nodiscard]] auto can_hurt(const Force& force, const Attacker& shooter, const Force& target) -> bool;

    // The attackers one after another, first the shots and then the attacks, the best first, against a target that keeps its
    // damage until the end of the turn; a single attack is a group of one.
    [[nodiscard]] auto evaluate(std::span<const Force> forces, std::span<const Attacker> attackers, const Force& target) -> Group_value;

private:
    class Outcome
    {
    public:
        double destroyed      {0.0}; // probability
        double lost_hit_points{0.0}; // the expected ones of a survivor
    };

    class Battle_outcome
    {
    public:
        std::vector<Outcome> attackers; // none for a shot
        std::vector<Outcome> defenders;
    };

    // A unit while a group is played through
    class State
    {
    public:
        Valued_unit valued;
        double      damage{0.0}; // by this group
        double      lost  {0.0}; // production time, of the chance that it is destroyed
        bool        alive {true};
    };

    class Force_state
    {
    public:
        std::vector<State> units;
        terrain_t          terrain{0};
        Repair             repair {Repair::none};
        City_state         city   {City_state::owned};
    };

    class Order_entry
    {
    public:
        bool        is_close{false};
        double      loss    {0.0}; // what the attacker loses less what it destroys
        std::size_t index   {0};

        auto operator<=>(const Order_entry& other) const = default;
    };

    [[nodiscard]] auto get_outcome  (const Force_state& force, const Attacker& attacker, const Force_state& defender) -> const Battle_outcome&;
    [[nodiscard]] auto get_battle   (const Force_state& attacker, const Force_state& defender) -> const Battle_outcome&;
    [[nodiscard]] auto get_shot     (const Force_state& force, std::size_t shooter, const Force_state& defender) -> const Battle_outcome&;
    [[nodiscard]] auto is_harmless  (const Battle_outcome& outcome, const Force_state& defender) const -> bool; // less than least_shot_share of each unit
    [[nodiscard]] auto get_loss     (const Force_state& force) const -> double;
    static void        add_outcomes (const std::vector<Battle_unit>& units, const Battle_side_estimate& side, std::vector<Outcome>& out_outcomes);
    static void        start        (const Force& force, Force_state& out_state);
    void               apply        (std::span<const Outcome> outcomes, Force_state& force) const;
    static auto        has_survivors(const Force_state& force) -> bool;
    static void        add_to_key   (const Force_state& force, std::vector<int>& key);
    static void        get_alive    (const Force_state& force, std::vector<Battle_unit>& out_units);

    const Tiles&  m_tiles;
    Bot_settings  m_settings;
    Random        m_random;
    Battle_oracle m_oracle;

    std::map<std::vector<int>, Battle_outcome> m_outcomes; // of this turn, by everything that a battle depends on

    // Scratch
    std::vector<int>            m_key;
    Duel_prediction             m_prediction;
    Battle_estimate             m_estimate;
    Battle_side_estimate        m_shot;
    std::vector<Battle_unit>    m_attacker_units;
    std::vector<Battle_unit>    m_defender_units;
    std::vector<Force_state>    m_forces;
    Force_state                 m_target;
    Force_state                 m_first_attack;
    std::vector<Order_entry>    m_order;
};

} // namespace power_deluxe
