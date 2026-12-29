#include "attack_valuation.hpp"

#include "tiles.hpp"

#include <algorithm>
#include <cmath>

namespace power_deluxe {

namespace {

constexpr int shot_key = -2; // no terrain, which is what the key of a battle begins with

}

Attack_valuation::Attack_valuation(const Tiles& tiles, const Bot_settings& settings, const Random random)
    : m_tiles   {tiles}
    , m_settings{settings}
    , m_random  {random}
    , m_oracle  {tiles}
{
}

void Attack_valuation::start_turn()
{
    m_outcomes.clear();
}

void Attack_valuation::start(const Force& force, Force_state& out_state)
{
    out_state.units.clear();
    for (const Valued_unit& unit : force.units) {
        out_state.units.push_back(State{.valued = unit});
    }
    out_state.terrain = force.terrain;
    out_state.repair  = force.repair;
    out_state.city    = force.city;
}

auto Attack_valuation::has_survivors(const Force_state& force) -> bool
{
    return std::any_of(force.units.begin(), force.units.end(), [](const State& state) -> bool { return state.alive; });
}

void Attack_valuation::add_to_key(const Force_state& force, std::vector<int>& key)
{
    key.push_back(static_cast<int>(force.terrain));
    key.push_back(static_cast<int>(force.city));
    for (const State& state : force.units) {
        if (state.alive) {
            key.push_back(static_cast<int>(state.valued.unit.type));
            key.push_back(state.valued.unit.experience);
            key.push_back(state.valued.unit.hit_points);
            key.push_back(static_cast<int>(state.valued.unit.mode));
        }
    }
    key.push_back(-1);
}

void Attack_valuation::get_alive(const Force_state& force, std::vector<Battle_unit>& out_units)
{
    out_units.clear();
    for (const State& state : force.units) {
        if (state.alive) {
            out_units.push_back(state.valued.unit);
        }
    }
}

auto Attack_valuation::get_outcome(const Force_state& force, const Attacker& attacker, const Force_state& defender) -> const Battle_outcome&
{
    return (attacker.kind == Attack_kind::ranged) ? get_shot(force, attacker.unit, defender) : get_battle(force, defender);
}

auto Attack_valuation::get_shot(const Force_state& force, const std::size_t shooter, const Force_state& defender) -> const Battle_outcome&
{
    const Battle_unit& unit = force.units[shooter].valued.unit;
    m_key.assign({shot_key, static_cast<int>(force.terrain), static_cast<int>(force.city), static_cast<int>(unit.type), unit.experience, static_cast<int>(unit.mode)});
    add_to_key(defender, m_key);
    const std::map<std::vector<int>, Battle_outcome>::const_iterator i = m_outcomes.find(m_key);
    if (i != m_outcomes.end()) {
        return i->second;
    }
    get_alive(defender, m_defender_units);
    m_oracle.predict_shot(unit, force.terrain, force.city, Battle_side{.units = m_defender_units, .terrain = defender.terrain}, m_shot);
    Battle_outcome& outcome = m_outcomes[m_key];
    add_outcomes(m_defender_units, m_shot, outcome.defenders);
    return outcome;
}

auto Attack_valuation::is_harmless(const Battle_outcome& outcome, const Force_state& defender) const -> bool
{
    std::size_t index = 0;
    for (const State& state : defender.units) {
        if (!state.alive) {
            continue;
        }
        const Outcome& unit       = outcome.defenders[index++];
        const double   hit_points = static_cast<double>(m_tiles.get_unit_type(state.valued.unit.type).hit_points);
        if ((unit.destroyed + (unit.lost_hit_points / hit_points)) >= m_settings.least_shot_share) {
            return false;
        }
    }
    return true;
}

auto Attack_valuation::can_hurt(const Force& force, const Attacker& shooter, const Force& target) -> bool
{
    m_forces.resize(std::max<std::size_t>(m_forces.size(), 1));
    start(force,  m_forces[0]);
    start(target, m_target);
    return !is_harmless(get_shot(m_forces[0], shooter.unit, m_target), m_target);
}

auto Attack_valuation::get_battle(const Force_state& attacker, const Force_state& defender) -> const Battle_outcome&
{
    m_key.clear();
    add_to_key(attacker, m_key);
    add_to_key(defender, m_key);
    const std::map<std::vector<int>, Battle_outcome>::const_iterator i = m_outcomes.find(m_key);
    if (i != m_outcomes.end()) {
        return i->second;
    }

    get_alive(attacker, m_attacker_units);
    get_alive(defender, m_defender_units);
    Battle_outcome& outcome = m_outcomes[m_key];
    if ((m_attacker_units.size() == 1) && (m_defender_units.size() == 1)) {
        const Duel duel{
            .attacker         = m_attacker_units.front(),
            .defender         = m_defender_units.front(),
            .attacker_terrain = attacker.terrain,
            .defender_terrain = defender.terrain,
            .attacker_city    = attacker.city,
            .defender_city    = defender.city
        };
        m_oracle.predict(duel, m_prediction);
        const auto add = [](const Battle_unit& unit, const Duel_side_state& state, std::vector<Outcome>& out) -> void {
            const double survivor_hit_points = static_cast<double>(unit.hit_points) * (1.0 - state.destroyed);
            out.push_back(Outcome{.destroyed = state.destroyed, .lost_hit_points = std::max(0.0, survivor_hit_points - state.expected_hit_points)});
        };
        add(duel.attacker, m_prediction.get_result().attacker, outcome.attackers);
        add(duel.defender, m_prediction.get_result().defender, outcome.defenders);
        return outcome;
    }
    m_oracle.estimate(
        Battle_side{.units = m_attacker_units, .terrain = attacker.terrain},
        Battle_side{.units = m_defender_units, .terrain = defender.terrain},
        m_settings.sample_count,
        Random{m_random.next()},
        m_estimate
    );
    add_outcomes(m_attacker_units, m_estimate.attacker, outcome.attackers);
    add_outcomes(m_defender_units, m_estimate.defender, outcome.defenders);
    return outcome;
}

void Attack_valuation::add_outcomes(const std::vector<Battle_unit>& units, const Battle_side_estimate& side, std::vector<Outcome>& out_outcomes)
{
    for (std::size_t unit = 0; unit < units.size(); ++unit) {
        const Battle_unit_estimate& estimate            = side.units[unit];
        const double                survivor_hit_points = static_cast<double>(units[unit].hit_points) * (1.0 - estimate.destroyed);
        out_outcomes.push_back(
            Outcome{.destroyed = estimate.destroyed, .lost_hit_points = std::max(0.0, survivor_hit_points - estimate.expected_hit_points)}
        );
    }
}

// A unit goes on with its expected hit points, or not at all when it is more likely destroyed than not
void Attack_valuation::apply(const std::span<const Outcome> outcomes, Force_state& force) const
{
    std::size_t index = 0;
    for (State& state : force.units) {
        if (!state.alive) {
            continue;
        }
        const Outcome& outcome = outcomes[index++];
        state.lost         += state.valued.worth * outcome.destroyed;
        state.valued.worth *= 1.0 - outcome.destroyed;
        if (outcome.destroyed >= 0.5) {
            state.alive = false;
            continue;
        }
        const double lost_hit_points = outcome.lost_hit_points / (1.0 - outcome.destroyed);
        state.damage                += lost_hit_points;
        const int least_hit_points   = (m_tiles.get_unit_type(state.valued.unit.type).city_size > 0) ? 0 : 1; // a city fights on at 0 (rule R9)
        state.valued.unit.hit_points = std::max(std::min(least_hit_points, state.valued.unit.hit_points), state.valued.unit.hit_points - static_cast<int>(std::lround(lost_hit_points)));
    }
}

auto Attack_valuation::get_loss(const Force_state& force) const -> double
{
    double loss = 0.0;
    for (const State& state : force.units) {
        loss += state.lost;
        if (state.alive) {
            const Unit_type& type        = m_tiles.get_unit_type(state.valued.unit.type);
            const bool       is_repaired = (force.repair == Repair::in_own_city) && (type.city_size == 0);
            const double     damage      = is_repaired ? std::max(0.0, state.damage - static_cast<double>(type.repair_per_turn)) : state.damage;
            loss += state.valued.worth * damage / static_cast<double>(type.hit_points);
        }
    }
    return loss;
}

auto Attack_valuation::evaluate(const std::span<const Force> forces, const std::span<const Attacker> attackers, const Force& target) -> Group_value
{
    m_forces.resize(std::max(m_forces.size(), forces.size()));
    for (std::size_t i = 0; i < forces.size(); ++i) {
        start(forces[i], m_forces[i]);
    }

    m_order.clear();
    for (std::size_t i = 0; i < attackers.size(); ++i) {
        const Force_state&    force   = m_forces[attackers[i].force];
        start(target, m_target);
        const Battle_outcome& outcome  = get_outcome(force, attackers[i], m_target);
        const bool            is_close = attackers[i].kind == Attack_kind::close;
        if (!is_close && is_harmless(outcome, m_target)) {
            continue;
        }
        m_first_attack = force;
        apply(outcome.defenders, m_target);
        if (is_close) {
            apply(outcome.attackers, m_first_attack);
        }
        m_order.push_back(Order_entry{.is_close = is_close, .loss = get_loss(m_first_attack) - get_loss(m_target), .index = i});
    }
    std::sort(m_order.begin(), m_order.end());

    Group_value best;
    start(target, m_target);
    int attack_count = 0;
    for (const Order_entry& entry : m_order) {
        const Attacker& attacker = attackers[entry.index];
        Force_state&    force    = m_forces[attacker.force];
        for (int attack = 0; (attack < attacker.attack_count) && force.units[attacker.unit].alive && has_survivors(m_target); ++attack) {
            const Battle_outcome& outcome = get_outcome(force, attacker, m_target);
            apply(outcome.defenders, m_target);
            if (attacker.kind == Attack_kind::close) {
                apply(outcome.attackers, force);
            }
            ++attack_count;
            double value = get_loss(m_target);
            for (std::size_t i = 0; i < forces.size(); ++i) {
                value -= get_loss(m_forces[i]);
            }
            if (value > best.value) {
                best = Group_value{.value = value, .first = m_order.front().index, .attack_count = attack_count};
            }
        }
    }
    return best;
}

} // namespace power_deluxe
