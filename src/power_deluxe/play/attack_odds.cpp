#include "attack_odds.hpp"

#include "enemy_memory.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstddef>

namespace power_deluxe {

namespace {

constexpr uint64_t odds_seed       = 0x0dd5;
constexpr double   smallest_chance = 0.005; // is shown as 1 %
constexpr double   smallest_loss   = 0.05;  // is shown as 0.1

[[nodiscard]] auto describe_shots(const Unit_type& type, const Unit& unit) -> std::string
{
    std::string text = fmt::format("Shots left: {} of {}", get_shots_left(type, unit), type.ranged_attack_count_per_turn);
    if (type.ranged_attack_ammo > 0) {
        text += fmt::format(", ammunition {} of {}", unit.ammunition, type.ranged_attack_ammo);
    }
    return text;
}

}

auto calculate_terrain_odds(
    const Tiles&          tiles,
    const Game_state&     state,
    const Unit&           unit,
    const Tile_coordinate target,
    const Command_result  now,
    Terrain_odds&         out_odds
) -> bool
{
    const Unit_type& type = tiles.get_unit_type(unit.type);
    if (
        (unit.carrier != no_unit_id) ||
        !is_in_firing_range(type, unit.mode, state.map.distance(unit.location, target)) ||
        !state.known_terrain[static_cast<std::size_t>(unit.player)].is_known(target) ||
        std::any_of(state.units.begin(), state.units.end(), [target](const Unit& other) -> bool { return other.location == target; })
    ) {
        return false;
    }
    const terrain_t     terrain      = tiles.get_terrain_from_tile(state.map.get_terrain_tile(target));
    const Terrain_type& terrain_type = tiles.get_terrain_type(terrain);
    out_odds.target      = target;
    out_odds.unit        = unit.id;
    out_odds.now         = now;
    out_odds.chance      = get_terrain_damage_chance(tiles, type, unit.experience, terrain);
    out_odds.chance_text = (out_odds.chance > 0.0)
        ? fmt::format(
            "One shot turns the {} into {}: {:.0f}%",
            describe_terrain(terrain_type), describe_terrain(tiles.get_terrain_type(terrain_type.damaged_version)), 100.0 * out_odds.chance
        )
        : fmt::format("A shot of this unit cannot damage the {}", describe_terrain(terrain_type));
    out_odds.shots_text  = describe_shots(type, unit);
    out_odds.note        = (now != Command_result::ok)
        ? fmt::format("Not now: {}", c_str(now))
        : "No enemy is seen there; one that is there unseen is struck in place of the terrain";
    return true;
}

auto get_tone(const Attack_odds& odds) -> Odds_tone
{
    if (std::max(odds.attacker_destroyed, odds.defender_destroyed) >= smallest_chance) {
        return (odds.defender_destroyed >= odds.attacker_destroyed) ? Odds_tone::good : Odds_tone::bad;
    }
    if (std::max(odds.attacker_loss, odds.defender_loss) >= smallest_loss) {
        return (odds.defender_loss >= odds.attacker_loss) ? Odds_tone::good : Odds_tone::bad;
    }
    return Odds_tone::neutral;
}

Attack_odds_calculator::Attack_odds_calculator(const Tiles& tiles)
    : m_tiles {tiles}
    , m_oracle{tiles}
{
}

auto Attack_odds_calculator::calculate(
    const Game_state&     state,
    const Enemy_memory&   memory,
    const Unit&           unit,
    const Tile_coordinate target,
    const Attack_kind     kind,
    const Command_result  now,
    Attack_odds&          out_odds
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
            m_attackers.push_back(to_battle_unit(other));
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
        m_defenders.push_back(Battle_unit{.type = enemy.type, .experience = initial_experience, .hit_points = hit_points, .mode = enemy.mode});
    }
    if (m_defenders.empty()) {
        return false;
    }

    const Unit_type& attacker_type = m_tiles.get_unit_type(unit.type);
    const bool       is_ranged     = kind == Attack_kind::ranged;
    out_odds.target         = target;
    out_odds.unit           = unit.id;
    out_odds.attacker_count = is_ranged ? 1 : static_cast<int>(m_attackers.size());
    out_odds.defender_count = static_cast<int>(m_defenders.size());
    out_odds.is_estimate    = !is_ranged && ((m_attackers.size() > 1) || (m_defenders.size() > 1));
    out_odds.is_adjacent    = is_neighbor(state.map, unit.location, target);
    out_odds.now            = now;
    out_odds.shots_left     = is_ranged ? get_shots_left(attacker_type, unit) : 0;
    out_odds.duel = Duel{
        .attacker         = m_attackers[unit_index],
        .defender         = m_defenders[strongest_index],
        .attacker_terrain = m_tiles.get_terrain_from_tile(state.map.get_terrain_tile(unit.location)),
        .defender_terrain = m_tiles.get_terrain_from_tile(state.map.get_terrain_tile(target)),
        .kind             = kind,
        .attacker_city    = get_city_state(m_tiles, state, unit.location),
        .defender_city    = get_city_state(m_tiles, state, target)
    };
    predict(unit_index, strongest_index, out_odds);
    make_texts(out_odds);
    out_odds.assumption_text = (state.parameters.enemy_health == Enemy_health::shown)
        ? "Assumed: the experience of new enemy units"
        : has_damage
        ? "Assumed: new enemy units, less the damage you have seen"
        : "Assumed: new enemy units, no damage seen";
    out_odds.shots_text.clear();
    if (is_ranged) {
        out_odds.shots_text = describe_shots(attacker_type, unit);
    }
    add_notes(out_odds);
    return true;
}

void Attack_odds_calculator::predict(const std::size_t attacker_index, const std::size_t defender_index, Attack_odds& out_odds)
{
    const Duel& duel = out_odds.duel;
    if (duel.kind == Attack_kind::ranged) {
        m_oracle.predict_shot(duel.attacker, duel.attacker_terrain, duel.attacker_city, Battle_side{.units = m_defenders, .terrain = duel.defender_terrain}, m_shot);
        out_odds.attacker_destroyed = 0.0;
        out_odds.defender_destroyed = m_shot.units[defender_index].destroyed;
        out_odds.attacker_left      = static_cast<double>(duel.attacker.hit_points);
        out_odds.defender_left      = m_shot.units[defender_index].expected_hit_points;
        out_odds.attacker_loss      = 0.0;
        out_odds.defender_loss      = m_shot.loss.get_total();
        return;
    }
    if (out_odds.is_estimate) {
        m_oracle.estimate(
            Battle_side{.units = m_attackers, .terrain = duel.attacker_terrain},
            Battle_side{.units = m_defenders, .terrain = duel.defender_terrain},
            sample_count,
            Random{odds_seed},
            m_estimate
        );
        out_odds.attacker_destroyed = m_estimate.attacker.destroyed;
        out_odds.defender_destroyed = m_estimate.defender.destroyed;
        out_odds.attacker_left      = m_estimate.attacker.units[attacker_index].expected_hit_points;
        out_odds.defender_left      = m_estimate.defender.units[defender_index].expected_hit_points;
        out_odds.attacker_loss      = m_estimate.attacker.loss.get_total();
        out_odds.defender_loss      = m_estimate.defender.loss.get_total();
        return;
    }
    m_oracle.predict(duel, m_prediction);
    const Duel_round_state& result = m_prediction.get_result();
    out_odds.attacker_destroyed = result.attacker.destroyed;
    out_odds.defender_destroyed = result.defender.destroyed;
    out_odds.attacker_left      = result.attacker.expected_hit_points;
    out_odds.defender_left      = result.defender.expected_hit_points;
    out_odds.attacker_loss      = m_prediction.attacker_loss.get_total();
    out_odds.defender_loss      = m_prediction.defender_loss.get_total();
}

void Attack_odds_calculator::make_texts(Attack_odds& out_odds) const
{
    const Unit_type& attacker_type = m_tiles.get_unit_type(out_odds.duel.attacker.type);
    const Unit_type& defender_type = m_tiles.get_unit_type(out_odds.duel.defender.type);
    out_odds.loss_text.clear();
    if (out_odds.duel.kind == Attack_kind::ranged) {
        out_odds.chance_text = fmt::format("One shot destroys {}: {:.0f}%   Nobody strikes back", defender_type.name, 100.0 * out_odds.defender_destroyed);
        out_odds.left_text   = fmt::format("Left: {} {:.1f} of {}", defender_type.name, out_odds.defender_left, defender_type.hit_points);
        if (out_odds.defender_count > 1) {
            out_odds.loss_text = fmt::format("Production time lost: enemy {:.1f}", out_odds.defender_loss);
        }
        return;
    }
    if (out_odds.is_estimate) {
        out_odds.chance_text = fmt::format(
            "Destroy all {}: {:.0f}%   Lose all {}: {:.0f}%",
            out_odds.defender_count, 100.0 * out_odds.defender_destroyed, out_odds.attacker_count, 100.0 * out_odds.attacker_destroyed
        );
        out_odds.loss_text = fmt::format("Production time lost: enemy {:.1f}, own {:.1f}", out_odds.defender_loss, out_odds.attacker_loss);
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
}

void Attack_odds_calculator::add_notes(Attack_odds& out_odds) const
{
    out_odds.notes.clear();
    if ((out_odds.now != Command_result::ok) && (out_odds.now != Command_result::target_not_neighbor)) {
        out_odds.notes.push_back(fmt::format("Not now: {}", c_str(out_odds.now)));
    }
    if (out_odds.duel.kind == Attack_kind::ranged) {
        if (out_odds.defender_count > 1) {
            out_odds.notes.push_back(fmt::format("A shot strikes each of the {} units there once, shown for the strongest", out_odds.defender_count));
        }
        return;
    }
    if (!out_odds.is_adjacent) {
        out_odds.notes.push_back("Not next to the unit: as from the terrain it stands on");
    }
    if (out_odds.is_estimate) {
        out_odds.notes.push_back(fmt::format("Estimate: {} against {} units, shown for the strongest enemy", out_odds.attacker_count, out_odds.defender_count));
    }
}

} // namespace power_deluxe
