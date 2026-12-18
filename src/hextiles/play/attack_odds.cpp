#include "attack_odds.hpp"

#include "enemy_memory.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <fmt/format.h>

#include <cstddef>

namespace hextiles {

namespace {

constexpr uint64_t odds_seed = 0x0dd5;

}

Attack_odds_calculator::Attack_odds_calculator(const Tiles& tiles)
    : m_tiles {tiles}
    , m_oracle{tiles}
{
}

auto Attack_odds_calculator::calculate(
    const Game_state&   state,
    const Enemy_memory& memory,
    const Unit&         unit,
    const Tile_coordinate target,
    const Command_result  now,
    Attack_odds&        out_odds
) -> bool
{
    if ((unit.carrier != no_unit_id) || is_city(m_tiles, unit)) {
        return false;
    }
    // Everyone of a hex fights (rule R8)
    m_attackers.clear();
    std::size_t unit_index = 0;
    for (const Unit& other : state.units) {
        if ((other.player == unit.player) && (other.location == unit.location) && (other.carrier == no_unit_id)) {
            if (other.id == unit.id) {
                unit_index = m_attackers.size();
            }
            m_attackers.push_back(Battle_unit{.type = other.type, .experience = other.experience, .hit_points = other.hit_points});
        }
    }
    m_defenders.clear();
    std::size_t strongest_index = 0;
    bool        has_damage      = false;
    int         strongest_time  = -1;
    int         strongest_hp    = -1;
    for (const Unit& enemy : state.units) {
        if ((enemy.player == unit.player) || (enemy.location != target) || (enemy.carrier != no_unit_id)) {
            continue;
        }
        const Unit_type& type       = m_tiles.get_unit_type(enemy.type);
        const int        hit_points = memory.get_hit_points(m_tiles, enemy.id, enemy.type);
        has_damage = has_damage || (hit_points < type.hit_points);
        if ((type.production_time > strongest_time) || ((type.production_time == strongest_time) && (hit_points > strongest_hp))) {
            strongest_index = m_defenders.size();
            strongest_time  = type.production_time;
            strongest_hp    = hit_points;
        }
        m_defenders.push_back(Battle_unit{.type = enemy.type, .experience = initial_experience, .hit_points = hit_points});
    }
    if (m_defenders.empty()) {
        return false;
    }

    out_odds.target         = target;
    out_odds.unit           = unit.id;
    out_odds.attacker_count = static_cast<int>(m_attackers.size());
    out_odds.defender_count = static_cast<int>(m_defenders.size());
    out_odds.is_estimate    = (m_attackers.size() > 1) || (m_defenders.size() > 1);
    out_odds.is_adjacent    = is_neighbor(state.map, unit.location, target);
    out_odds.now            = now;
    out_odds.duel = Duel{
        .attacker         = m_attackers[unit_index],
        .defender         = m_defenders[strongest_index],
        .attacker_terrain = m_tiles.get_terrain_from_tile(state.map.get_terrain_tile(unit.location)),
        .defender_terrain = m_tiles.get_terrain_from_tile(state.map.get_terrain_tile(target))
    };
    if (out_odds.is_estimate) {
        m_oracle.estimate(
            Battle_side{.units = m_attackers, .terrain = out_odds.duel.attacker_terrain},
            Battle_side{.units = m_defenders, .terrain = out_odds.duel.defender_terrain},
            sample_count,
            Random{odds_seed},
            m_estimate
        );
        out_odds.attacker_destroyed = m_estimate.attacker.destroyed;
        out_odds.defender_destroyed = m_estimate.defender.destroyed;
        out_odds.attacker_left      = m_estimate.attacker.units[unit_index].expected_hit_points;
        out_odds.defender_left      = m_estimate.defender.units[strongest_index].expected_hit_points;
    } else {
        m_oracle.predict(out_odds.duel, m_prediction);
        const Duel_round_state& result = m_prediction.get_result();
        out_odds.attacker_destroyed = result.attacker.destroyed;
        out_odds.defender_destroyed = result.defender.destroyed;
        out_odds.attacker_left      = result.attacker.expected_hit_points;
        out_odds.defender_left      = result.defender.expected_hit_points;
    }

    const Unit_type& attacker_type = m_tiles.get_unit_type(out_odds.duel.attacker.type);
    const Unit_type& defender_type = m_tiles.get_unit_type(out_odds.duel.defender.type);
    if (out_odds.is_estimate) {
        out_odds.chance_text = fmt::format(
            "Destroy all {}: {:.0f}%   Lose all {}: {:.0f}%",
            out_odds.defender_count, 100.0 * out_odds.defender_destroyed, out_odds.attacker_count, 100.0 * out_odds.attacker_destroyed
        );
    } else {
        out_odds.chance_text = fmt::format(
            "Destroy: {:.0f}%   Be destroyed: {:.0f}%", 100.0 * out_odds.defender_destroyed, 100.0 * out_odds.attacker_destroyed
        );
    }
    out_odds.left_text = fmt::format(
        "Left: {} {:.1f} of {}, {} {:.1f} of {}",
        attacker_type.name, out_odds.attacker_left, attacker_type.hit_points,
        defender_type.name, out_odds.defender_left, defender_type.hit_points
    );
    out_odds.assumption_text = has_damage
        ? "Assumed: new enemy units, less the damage you have seen"
        : "Assumed: new enemy units, no damage seen";

    out_odds.notes.clear();
    if ((now != Command_result::ok) && (now != Command_result::target_not_neighbor)) {
        out_odds.notes.push_back(fmt::format("Not now: {}", c_str(now)));
    }
    if (!out_odds.is_adjacent) {
        out_odds.notes.push_back("Not next to the unit: as from the terrain it stands on");
    }
    if (out_odds.is_estimate) {
        out_odds.notes.push_back(fmt::format("Estimate: {} against {} units, shown for the strongest enemy", out_odds.attacker_count, out_odds.defender_count));
    }
    return true;
}

} // namespace hextiles
