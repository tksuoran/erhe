#include "duel_details.hpp"

#include "battle_terrain.hpp"
#include "combat.hpp"
#include "movement.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <fmt/format.h>

namespace power_deluxe {

namespace {

const Tile_coordinate attacker_hex{0, 0};
const Tile_coordinate defender_hex{0, 1};

constexpr double tenths = 0.1;

auto make_factor(const int factor, std::string reason) -> Strike_entry
{
    const bool is_neutral = factor == Strike_factors::neutral_modifier;
    return Strike_entry{.value = fmt::format("x {:.1f}", tenths * factor), .reason = is_neutral ? std::string{} : std::move(reason), .is_neutral = is_neutral};
}

auto make_experience(const Battle_unit& unit) -> Strike_entry
{
    Strike_entry entry = make_factor(unit.experience, fmt::format("experience {}", unit.experience));
    if (entry.is_neutral) {
        entry.reason = "as a new unit";
    }
    return entry;
}

}

auto exchange_sides(const Duel& duel) -> Duel
{
    return Duel{
        .attacker         = duel.defender,
        .defender         = duel.attacker,
        .attacker_terrain = duel.defender_terrain,
        .defender_terrain = duel.attacker_terrain,
        .kind             = duel.kind,
        .shots            = duel.shots,
        .attacker_city    = duel.defender_city,
        .defender_city    = duel.attacker_city
    };
}

auto Duel_issues::is_possible() const -> bool
{
    return
        !attacker_can_not_stand && !defender_can_not_stand && !attacker_is_city && !attacker_lacks_move_points &&
        !attacker_has_no_range && !attacker_is_silent_in_city && !attacker_can_not_hide && !defender_can_not_hide;
}

Duel_checker::Duel_checker(const Tiles& tiles)
    : m_tiles{tiles}
{
    m_state.map.reset(2, 2);
}

auto Duel_checker::check(const Duel& duel) -> Duel_issues
{
    const Unit_type& attacker_type = m_tiles.get_unit_type(duel.attacker.type);
    Duel_issues      issues;
    issues.attacker_can_not_stand = !can_stand(attacker_type, m_tiles.get_terrain_type(duel.attacker_terrain));
    issues.defender_can_not_stand = !can_stand(m_tiles.get_unit_type(duel.defender.type), m_tiles.get_terrain_type(duel.defender_terrain));
    const auto can_not_hide = [this](const Battle_unit& unit, const terrain_t terrain) -> bool {
        return (unit.mode == Unit_mode::low) && !can_be_low(m_tiles.get_unit_type(unit.type), m_tiles.get_terrain_type(terrain));
    };
    issues.attacker_can_not_hide = can_not_hide(duel.attacker, duel.attacker_terrain);
    issues.defender_can_not_hide = can_not_hide(duel.defender, duel.defender_terrain);
    if (duel.kind == Attack_kind::ranged) {
        issues.attacker_has_no_range      = !has_ranged_attack(attacker_type, duel.attacker.mode);
        issues.attacker_is_silent_in_city = !issues.attacker_has_no_range && !can_strike(attacker_type, m_tiles.get_terrain_type(duel.attacker_terrain), duel.attacker_city);
        return issues;
    }
    issues.attacker_is_city = attacker_type.city_size > 0;
    if (!issues.attacker_is_city) {
        m_state.map.set_terrain_tile(defender_hex, m_tiles.get_terrain_tile_from_terrain(duel.defender_terrain));
        const Unit attacker{.type = duel.attacker.type, .location = attacker_hex};
        issues.attacker_lacks_move_points = get_mode_values(attacker_type, duel.attacker.mode).move_points < get_move_cost(m_tiles, m_state, attacker, defender_hex);
    }
    return issues;
}

auto get_issue_texts(const Tiles& tiles, const Duel& duel, const Duel_issues& issues) -> std::vector<std::string>
{
    const std::string&       attacker         = tiles.get_unit_type(duel.attacker.type).name;
    const std::string&       defender         = tiles.get_unit_type(duel.defender.type).name;
    const std::string&       attacker_terrain = tiles.get_terrain_type(duel.attacker_terrain).name;
    const std::string&       defender_terrain = tiles.get_terrain_type(duel.defender_terrain).name;
    std::vector<std::string> texts;
    if (issues.attacker_is_city) {
        texts.push_back(fmt::format("{} never attacks, it only strikes back", attacker));
    }
    if (issues.attacker_can_not_stand) {
        texts.push_back(fmt::format("{} cannot stand on {}", attacker, attacker_terrain));
    }
    if (issues.defender_can_not_stand) {
        texts.push_back(fmt::format("{} cannot stand on {}", defender, defender_terrain));
    }
    if (issues.attacker_lacks_move_points) {
        texts.push_back(fmt::format("{} has too few move points to attack into {}", attacker, defender_terrain));
    }
    if (issues.attacker_has_no_range) {
        texts.push_back(fmt::format("{} has no ranged attack", attacker));
    }
    if (issues.attacker_is_silent_in_city) {
        texts.push_back(fmt::format("{} does not fire from an owned city", attacker));
    }
    if (issues.attacker_can_not_hide) {
        texts.push_back(fmt::format("{} cannot hide on {}", attacker, attacker_terrain));
    }
    if (issues.defender_can_not_hide) {
        texts.push_back(fmt::format("{} cannot hide on {}", defender, defender_terrain));
    }
    return texts;
}

auto c_str(const Strike_row row) -> const char*
{
    switch (row) {
        case Strike_row::attack:             return "Attack";
        case Strike_row::attack_experience:  return "Experience";
        case Strike_row::light_ground:       return "Light ground target";
        case Strike_row::city:               return "Target in a city";
        case Strike_row::ranged:             return "Ranged attack";
        case Strike_row::attack_mode:        return "Hidden striker";
        case Strike_row::attack_value:       return "Attack value";
        case Strike_row::defense:            return "Defense of the target";
        case Strike_row::defense_experience: return "Its experience";
        case Strike_row::terrain:            return "Its terrain";
        case Strike_row::defense_mode:       return "Hidden target";
        case Strike_row::defense_value:      return "Defense value";
        case Strike_row::hit_chance:         return "Strikes that do damage";
        case Strike_row::average_damage:     return "Damage of a strike";
        default:                             return "?";
    }
}

auto explain_strike(
    const Tiles&             tiles,
    const Battle_unit&       striker,
    const Battle_unit&       target,
    const terrain_t          target_terrain,
    const Attack_kind        kind,
    const Strike_prediction& strike
) -> Strike_explanation
{
    const Unit_type&      striker_type = tiles.get_unit_type(striker.type);
    const Unit_type&      target_type  = tiles.get_unit_type(target.type);
    const Strike_factors& factors      = strike.factors;
    Strike_explanation    explanation;
    explanation.can_strike = strike.can_strike;
    const auto set = [&explanation](const Strike_row row, Strike_entry entry) -> void {
        explanation.entries[static_cast<std::size_t>(row)] = std::move(entry);
    };
    set(Strike_row::attack,             Strike_entry{.value = fmt::format("{}", factors.attack),  .reason = fmt::format("against {}", Battle_type::c_str(target_type.battle_type))});
    set(Strike_row::attack_experience,  make_experience(striker));
    set(Strike_row::light_ground,       make_factor(factors.light_ground_modifier, fmt::format("{} is light ground", target_type.name)));
    set(Strike_row::city,               make_factor(factors.city_modifier, fmt::format("{} is in a city", target_type.name)));
    set(Strike_row::ranged,             make_factor(factors.ranged_modifier, fmt::format("{} fires", striker_type.name)));
    set(Strike_row::attack_mode,        make_factor(factors.attack_mode_modifier, fmt::format("{} is hidden", striker_type.name)));
    set(Strike_row::defense,            Strike_entry{.value = fmt::format("{}", factors.defense), .reason = fmt::format("against {}", Battle_type::c_str(striker_type.battle_type))});
    set(Strike_row::defense_experience, make_experience(target));
    set(Strike_row::terrain,            make_factor(factors.terrain_modifier, tiles.get_terrain_type(target_terrain).name));
    set(Strike_row::defense_mode,       make_factor(factors.defense_mode_modifier, fmt::format("{} is hidden", target_type.name)));
    if (is_aircraft(target_type)) {
        explanation.entries[static_cast<std::size_t>(Strike_row::terrain)].reason = "does not help aircraft";
    }

    const double attack_value  = static_cast<double>(strike.values.attack_numerator ) / strike.values.attack_denominator;
    const double defense_value = static_cast<double>(strike.values.defense_numerator) / strike.values.defense_denominator;
    double       average       = 0.0;
    for (std::size_t damage = 0; damage < strike.damage.size(); ++damage) {
        average += static_cast<double>(damage) * strike.damage[damage];
    }
    set(Strike_row::attack_value,  Strike_entry{.value = fmt::format("= {:.1f}", attack_value)});
    set(Strike_row::defense_value, Strike_entry{.value = fmt::format("= {:.1f}", defense_value)});
    if (strike.can_strike) {
        set(Strike_row::hit_chance,     Strike_entry{.value = fmt::format("{:.0f} %", 100.0 * (1.0 - strike.damage.front()))});
        set(Strike_row::average_damage, Strike_entry{.value = fmt::format("{:.1f}", average), .reason = fmt::format("at most {}", strike.damage.size() - 1)});
    } else {
        const bool has_no_range = (kind == Attack_kind::ranged) && !has_ranged_attack(striker_type, striker.mode);
        set(Strike_row::hit_chance,     Strike_entry{.value = "none", .reason = has_no_range ? "has no ranged attack" : "does not strike from an owned city"});
        set(Strike_row::average_damage, Strike_entry{.value = "0"});
    }
    return explanation;
}

} // namespace power_deluxe
