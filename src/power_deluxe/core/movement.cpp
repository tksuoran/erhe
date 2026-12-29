#include "movement.hpp"

#include "building.hpp"
#include "combat.hpp"
#include "game_state.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>

namespace power_deluxe {

namespace {

auto has_enemy_unit(const Game_state& state, const int player, const Tile_coordinate position) -> bool
{
    return std::any_of(
        state.units.begin(),
        state.units.end(),
        [player, position](const Unit& unit) -> bool {
            return (unit.location == position) && (unit.carrier == no_unit_id) && (unit.player != player);
        }
    );
}

}

void set_location(Game_state& state, Unit& unit, const Tile_coordinate location)
{
    unit.location = location;
    for (Unit& other : state.units) {
        if (other.carrier == unit.id) {
            set_location(state, other, location);
        }
    }
}

auto get_move_cost(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate target) -> int
{
    return is_aircraft(tiles.get_unit_type(unit.type)) ? 1 : get_terrain_type_at(tiles, state.map, target).move_cost;
}

auto get_terrain_excess(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate target) -> int
{
    return is_aircraft(tiles.get_unit_type(unit.type)) ? 0 : std::max(0, get_terrain_type_at(tiles, state.map, target).threat - unit.terrain_defense);
}

auto get_max_terrain_damage(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate target) -> int
{
    return std::max(0, get_terrain_excess(tiles, state, unit, target) - 1);
}

auto check_enter_hex(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate target) -> Command_result
{
    if (!state.map.contains(target)) {
        return Command_result::target_not_on_map;
    }
    if (!is_neighbor(state.map, unit.location, target)) {
        return Command_result::target_not_neighbor;
    }

    const Unit_type&    unit_type = tiles.get_unit_type(unit.type);
    const Terrain_type& terrain   = get_terrain_type_at(tiles, state.map, target);
    const bool          has_enemy = has_enemy_unit(state, unit.player, target);
    // An attack does not enter the hex, so ships can strike at units on the shore
    if (((terrain.move_type_allow_mask & unit_type.move_type_bits) == 0u) && !has_enemy) {
        return Command_result::terrain_not_passable;
    }
    if (unit.move_points < get_move_cost(tiles, state, unit, target)) {
        return Command_result::not_enough_move_points;
    }
    if ((unit_type.fuel > 0) && (unit.fuel <= 0)) {
        return Command_result::out_of_fuel;
    }
    if (has_enemy) {
        return Command_result::target_has_enemy;
    }

    int  hex_unit_count       = 0;
    bool has_same_battle_type = false;
    for (const Unit& other : state.units) {
        if ((other.location != target) || (other.carrier != no_unit_id)) {
            continue;
        }
        ++hex_unit_count;
        if (tiles.get_unit_type(other.type).battle_type == unit_type.battle_type) {
            has_same_battle_type = true;
        }
    }
    if (has_own_city(tiles, state, unit.player, target)) {
        if (hex_unit_count >= own_city_stack_limit) {
            return Command_result::stack_full;
        }
    } else if (has_same_battle_type) {
        return Command_result::battle_type_taken;
    }
    return Command_result::ok;
}

void enter_hex(Rule_context& context, const unit_id_t id, const Tile_coordinate target)
{
    const Tiles&     tiles     = context.tiles;
    Game_state&      state     = context.state;
    Unit*            unit      = state.find_unit(id);
    const Unit_type& unit_type = tiles.get_unit_type(unit->type);
    const bool       aircraft  = is_aircraft(unit_type);
    const bool       into_city = has_own_city(tiles, state, unit->player, target);

    unit->move_points -= get_move_cost(tiles, state, *unit, target);
    unit->moved        = true;
    set_location(state, *unit, target);
    set_mode(tiles, *unit, get_mode_on(unit_type, get_terrain_type_at(tiles, state.map, target), unit->mode));
    reveal_terrain(tiles, state, *unit);

    if ((unit_type.fuel > 0) && !into_city) {
        --unit->fuel;
        if (aircraft && (unit->fuel <= 0)) {
            destroy_unit(context, id, Event_cause::out_of_fuel, no_player);
            return;
        }
    }
    const int terrain_excess = get_terrain_excess(tiles, state, *unit, target);
    if (terrain_excess > 0) {
        const int damage = state.random.uniform(terrain_excess);
        if (damage > 0) {
            unit->hit_points -= damage;
            unit->terrain_defense = std::max(0, unit->terrain_defense - 1);
            if (unit->hit_points <= 0) {
                destroy_unit(context, id, Event_cause::terrain, no_player);
                return;
            }
            Game_event& event = add_unit_event(context, Event_type::unit_damaged, *unit);
            event.cause  = Event_cause::terrain;
            event.amount = damage;
        }
    }
}

auto execute_command(Rule_context& context, const int player, const Move_command& command) -> Command_result
{
    Game_state&          state      = context.state;
    Unit*                unit       = state.find_unit(command.unit);
    const Command_result unit_check = check_own_unit(unit, player);
    if (unit_check != Command_result::ok) {
        return unit_check;
    }
    if (is_city(context.tiles, *unit)) {
        return Command_result::city_can_not_move;
    }
    if (unit->carrier != no_unit_id) {
        return Command_result::unit_is_carried;
    }
    const Command_result enter_check = check_enter_hex(context.tiles, state, *unit, command.target);
    if (enter_check == Command_result::target_has_enemy) {
        if (state.turn <= state.parameters.protection_turn_count) {
            return Command_result::protection_in_force;
        }
        end_building(context, *unit, Event_cause::new_order);
        attack(context, command.unit, command.target);
        return Command_result::ok;
    }
    if (enter_check != Command_result::ok) {
        return enter_check;
    }
    end_building(context, *unit, Event_cause::new_order);
    const Tile_coordinate source = unit->location;
    enter_hex(context, command.unit, command.target);
    destroy_undefended_city(context, source);
    return Command_result::ok;
}

} // namespace power_deluxe
