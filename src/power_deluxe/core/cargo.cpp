#include "cargo.hpp"

#include "building.hpp"
#include "game_state.hpp"
#include "movement.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

namespace power_deluxe {

auto get_cargo_size(const Tiles& tiles, const Unit& unit) -> int
{
    return tiles.get_unit_type(unit.type).hit_points / 4;
}

auto unloads_anywhere(const Unit_type& carrier_type) -> bool
{
    return !is_aircraft(carrier_type) || ((carrier_type.flags & (1u << Unit_flags::bit_city_load)) == 0u);
}

auto execute_command(Rule_context& context, const int player, const Load_command& command) -> Command_result
{
    const Tiles&         tiles         = context.tiles;
    Game_state&          state         = context.state;
    Unit*                carrier       = state.find_unit(command.carrier);
    Unit*                unit          = state.find_unit(command.unit);
    const Command_result carrier_check = check_own_unit(carrier, player);
    if (carrier_check != Command_result::ok) {
        return carrier_check;
    }
    const Command_result unit_check = check_own_unit(unit, player);
    if (unit_check != Command_result::ok) {
        return unit_check;
    }
    if ((carrier->carrier != no_unit_id) || (unit->carrier != no_unit_id)) {
        return Command_result::unit_is_carried;
    }
    const Unit_type& carrier_type = tiles.get_unit_type(carrier->type);
    if ((carrier == unit) || ((carrier_type.cargo_types & tiles.get_unit_type(unit->type).move_type_bits) == 0u)) {
        return Command_result::not_cargo_of_carrier;
    }
    if ((unit->location != carrier->location) && !is_neighbor(state.map, carrier->location, unit->location)) {
        return Command_result::target_not_neighbor;
    }
    const bool loads_only_in_city = (carrier_type.flags & (1u << Unit_flags::bit_city_load)) != 0u;
    if (loads_only_in_city && !is_city_terrain(tiles, state.map, carrier->location)) {
        return Command_result::carrier_not_in_city;
    }
    if (carrier->loading_count >= carrier_type.cargo_load_count_per_turn) {
        return Command_result::loading_limit_reached;
    }
    const int cargo_size = get_cargo_size(tiles, *unit);
    if ((carrier->cargo_used + cargo_size) > carrier_type.cargo_space) {
        return Command_result::no_cargo_space;
    }

    end_building(context, *unit, Event_cause::new_order);
    const Tile_coordinate source = unit->location;
    carrier->cargo_used += cargo_size;
    ++carrier->loading_count;
    unit->carrier = carrier->id;
    set_mode(tiles, *unit, Unit_mode::normal);
    set_location(state, *unit, carrier->location);
    destroy_undefended_city(context, source);
    return Command_result::ok;
}

auto execute_command(Rule_context& context, const int player, const Unload_command& command) -> Command_result
{
    const Tiles&         tiles      = context.tiles;
    Game_state&          state      = context.state;
    Unit*                unit       = state.find_unit(command.unit);
    const Command_result unit_check = check_own_unit(unit, player);
    if (unit_check != Command_result::ok) {
        return unit_check;
    }
    if (unit->carrier == no_unit_id) {
        return Command_result::unit_not_carried;
    }
    Unit& carrier = *state.find_unit(unit->carrier);
    if (carrier.carrier != no_unit_id) {
        return Command_result::unit_is_carried;
    }
    const Unit_type& carrier_type = tiles.get_unit_type(carrier.type);
    const bool has_parachute = (tiles.get_unit_type(unit->type).flags & (1u << Unit_flags::bit_has_parachute)) != 0u;
    if (!unloads_anywhere(carrier_type) && !has_parachute && !is_city_terrain(tiles, state.map, carrier.location)) {
        return Command_result::carrier_not_in_city;
    }
    if (carrier.loading_count >= carrier_type.cargo_load_count_per_turn) {
        return Command_result::loading_limit_reached;
    }
    const Command_result enter_check = check_enter_hex(tiles, state, *unit, command.target);
    if (enter_check != Command_result::ok) {
        return enter_check;
    }

    carrier.cargo_used -= get_cargo_size(tiles, *unit);
    ++carrier.loading_count;
    unit->carrier = no_unit_id;
    enter_hex(context, command.unit, command.target);
    return Command_result::ok;
}

} // namespace power_deluxe
