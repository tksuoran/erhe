#include "order_aim.hpp"

#include "attack_odds.hpp"
#include "game_state.hpp"
#include "movement.hpp"
#include "player_control.hpp"
#include "route_planner.hpp"
#include "rule_helpers.hpp"
#include "terrain_type.hpp"
#include "tiles.hpp"

#include <fmt/format.h>

namespace power_deluxe {

namespace {

void add_line(std::string& text, const std::string& line)
{
    if (line.empty()) {
        return;
    }
    if (!text.empty()) {
        text += '\n';
    }
    text += line;
}

[[nodiscard]] auto describe_enemies(const Tiles& tiles, const Attack_odds& odds) -> std::string
{
    return (odds.defender_count > 1) ? fmt::format("{} units", odds.defender_count) : tiles.get_unit_type(odds.duel.defender.type).name;
}

}

auto c_str(const Order_mode mode) -> const char*
{
    switch (mode) {
        case Order_mode::none:     return "none";
        case Order_mode::attack:   return "attack";
        case Order_mode::go_to:    return "go_to";
        case Order_mode::fire:     return "fire";
        case Order_mode::demolish: return "demolish";
        case Order_mode::unload:   return "unload";
        case Order_mode::load:     return "load";
        default:                   return "?";
    }
}

auto c_str(const Direction_use use) -> const char*
{
    switch (use) {
        case Direction_use::blocked: return "blocked";
        case Direction_use::move:    return "move";
        case Direction_use::load:    return "load";
        case Direction_use::unload:  return "unload";
        case Direction_use::attack:  return "attack";
        default:                     return "?";
    }
}

auto c_str(const Step_risk risk) -> const char*
{
    switch (risk) {
        case Step_risk::none:           return "none";
        case Step_risk::terrain_damage: return "terrain_damage";
        case Step_risk::fuel:           return "fuel";
        default:                        return "?";
    }
}

void describe_attack(const Tiles& tiles, const Attack_odds& odds, Order_preview& out_preview)
{
    out_preview.is_possible = odds.now == Command_result::ok;
    out_preview.title       = fmt::format(
        "Attack {}: win {:.0f} %, lose {:.0f} %", describe_enemies(tiles, odds), 100.0 * odds.defender_destroyed, 100.0 * odds.attacker_destroyed
    );
    out_preview.detail = odds.left_text;
    for (const std::string& note : odds.notes) {
        add_line(out_preview.detail, note);
    }
}

void describe_shot(const Tiles& tiles, const Attack_odds& odds, Order_preview& out_preview)
{
    out_preview.is_possible = odds.now == Command_result::ok;
    out_preview.title       = fmt::format("Fire at {}: destroys {:.0f} %", tiles.get_unit_type(odds.duel.defender.type).name, 100.0 * odds.defender_destroyed);
    out_preview.detail      = odds.left_text;
    add_line(out_preview.detail, odds.shots_text);
    for (const std::string& note : odds.notes) {
        add_line(out_preview.detail, note);
    }
}

void describe_shot(const Terrain_odds& odds, Order_preview& out_preview)
{
    out_preview.is_possible = odds.now == Command_result::ok;
    out_preview.title       = odds.chance_text;
    out_preview.detail      = odds.shots_text;
    add_line(out_preview.detail, odds.note);
}

void describe_demolition(const Demolition_preview& demolition, Order_preview& out_preview)
{
    out_preview.is_possible = demolition.now == Command_result::ok;
    out_preview.title       = demolition.text;
    out_preview.detail      = out_preview.is_possible ? std::string{"At once, for no move points"} : std::string{c_str(demolition.now)};
}

void describe_way(
    const Tiles&          tiles,
    const Game_state&     state,
    const Unit&           unit,
    const Route&          route,
    const Tile_coordinate target,
    const std::string&    place_name,
    Order_preview&        out_preview
)
{
    if (route.result != Path_result::ok) {
        describe_refusal(c_str(route.result), out_preview);
        return;
    }
    const std::string place = place_name.empty()
        ? fmt::format("{} ({}, {})", describe_terrain(get_terrain_type_at(tiles, state.map, target)), target.x, target.y)
        : place_name;
    out_preview.is_possible = true;
    out_preview.title       = (route.progress.turns <= 1)
        ? fmt::format("Go to {}: in this turn", place)
        : fmt::format("Go to {}: {} turns", place, route.progress.turns);
    out_preview.detail.clear();
    if (route.damage.stop_hex.has_value()) {
        const Tile_coordinate hex = route.damage.stop_hex.value();
        out_preview.detail = fmt::format("It can stop before ({}, {}), whose terrain could destroy it", hex.x, hex.y);
    } else if (route.damage.max_damage > 0) {
        out_preview.detail = fmt::format("The terrain can take up to {} hit points", route.damage.max_damage);
    }
    if (route.can_return) {
        return;
    }
    if (!is_aircraft(tiles.get_unit_type(unit.type))) {
        add_line(out_preview.detail, "It would arrive with too little fuel for the way back");
    } else if (route.return_hex.has_value()) { // Fuel_rule::keep_way_back
        const Tile_coordinate hex = route.return_hex.value();
        add_line(out_preview.detail, fmt::format("It stops near ({}, {}), from where its fuel brings it back", hex.x, hex.y));
    } else {
        add_line(out_preview.detail, "It stops as soon as its fuel would not bring it back");
    }
}

void describe_unloading(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate target, Order_preview& out_preview)
{
    out_preview.is_possible = true;
    out_preview.title       = fmt::format("Unload {} on {}", tiles.get_unit_type(unit.type).name, describe_terrain(get_terrain_type_at(tiles, state.map, target)));
    const int damage = get_max_terrain_damage(tiles, state, unit, target);
    out_preview.detail = (damage > 0) ? fmt::format("The terrain can take up to {} hit points", damage) : std::string{};
}

void describe_refusal(const char* const reason, Order_preview& out_preview)
{
    out_preview.is_possible = false;
    out_preview.title       = reason;
    out_preview.detail.clear();
}

} // namespace power_deluxe
