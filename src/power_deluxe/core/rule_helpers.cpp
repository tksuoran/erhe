#include "rule_helpers.hpp"

#include "game_state.hpp"
#include "tiles.hpp"
#include "vision.hpp"

#include <algorithm>

namespace power_deluxe {

namespace {

constexpr uint32_t aircraft_bits = (1u << Movement_type::bit_air) | (1u << Movement_type::bit_advanced_air);

void add_destroyed_events(Rule_context& context, const Unit& unit, const Event_cause cause, const int opponent)
{
    Game_event& event = add_unit_event(context, Event_type::unit_destroyed, unit);
    event.cause        = cause;
    event.other_player = opponent;
    for (const Unit& other : context.state.units) {
        if (other.carrier == unit.id) {
            add_destroyed_events(context, other, Event_cause::carrier_destroyed, no_player);
        }
    }
}

}

auto check_own_unit(const Unit* unit, const int player) -> Command_result
{
    if (unit == nullptr) {
        return Command_result::no_such_unit;
    }
    if (unit->player != player) {
        return Command_result::not_own_unit;
    }
    return Command_result::ok;
}

auto is_neighbor(const Map& map, const Tile_coordinate from, const Tile_coordinate to) -> bool
{
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        if (map.neighbor(from, direction) == to) {
            return true;
        }
    }
    return false;
}

auto is_aircraft(const Unit_type& unit_type) -> bool
{
    return (unit_type.move_type_bits & aircraft_bits) != 0u;
}

auto is_city_terrain(const Tiles& tiles, const Map& map, const Tile_coordinate position) -> bool
{
    return get_terrain_type_at(tiles, map, position).city_size > 0;
}

auto count_hex_units(const Game_state& state, const Tile_coordinate position) -> int
{
    return static_cast<int>(
        std::count_if(
            state.units.begin(),
            state.units.end(),
            [position](const Unit& unit) -> bool { return (unit.location == position) && (unit.carrier == no_unit_id); }
        )
    );
}

auto find_city_unit(const Tiles& tiles, const Game_state& state, const Tile_coordinate position) -> const Unit*
{
    for (const Unit& unit : state.units) {
        if ((unit.location == position) && is_city(tiles, unit)) {
            return &unit;
        }
    }
    return nullptr;
}

auto has_own_city(const Tiles& tiles, const Game_state& state, const int player, const Tile_coordinate position) -> bool
{
    const Unit* city = find_city_unit(tiles, state, position);
    return (city != nullptr) && (city->player == player);
}

auto is_besieged(const Tiles& tiles, const Game_state& state, const int player, const Tile_coordinate position) -> bool
{
    return std::any_of(
        state.units.begin(),
        state.units.end(),
        [&tiles, &state, player, position](const Unit& unit) -> bool {
            const Unit_type& type = tiles.get_unit_type(unit.type);
            return
                (unit.player != player) &&
                (unit.carrier == no_unit_id) &&
                !is_aircraft(type) &&
                (type.city_size == 0) &&
                is_neighbor(state.map, position, unit.location);
        }
    );
}

auto can_be_low(const Unit_type& unit_type, const Terrain_type& terrain) -> bool
{
    return has_low_mode(unit_type) && ((terrain.move_type_level_mask & unit_type.move_type_bits) != 0u);
}

auto get_mode_on(const Unit_type& unit_type, const Terrain_type& terrain, const Unit_mode mode) -> Unit_mode
{
    return can_be_low(unit_type, terrain) ? mode : Unit_mode::normal;
}

void set_mode(const Tiles& tiles, Unit& unit, const Unit_mode mode)
{
    unit.mode        = mode;
    unit.move_points = std::min(unit.move_points, get_mode_values(tiles, unit).move_points);
}

auto add_unit_event(Rule_context& context, const Event_type type, const Unit& unit) -> Game_event&
{
    context.events.push_back(
        Game_event{
            .type      = type,
            .player    = unit.player,
            .unit      = unit.id,
            .unit_type = unit.type,
            .location  = unit.location,
            .seen_by   = get_witness_mask(context.tiles, context.state, unit)
        }
    );
    return context.events.back();
}

void destroy_unit(Rule_context& context, const unit_id_t id, const Event_cause cause, const int opponent)
{
    add_destroyed_events(context, *context.state.find_unit(id), cause, opponent);
    context.state.remove_unit(id);
}

auto find_undefended_city(const Tiles& tiles, const Game_state& state, const Tile_coordinate position) -> const Unit*
{
    const Unit* city = find_city_unit(tiles, state, position);
    if ((city == nullptr) || (city->hit_points > 0)) {
        return nullptr;
    }
    const bool is_defended = std::any_of(
        state.units.begin(),
        state.units.end(),
        [city](const Unit& unit) -> bool {
            return
                (unit.id != city->id) &&
                (unit.player == city->player) &&
                (unit.location == city->location) &&
                (unit.carrier == no_unit_id);
        }
    );
    return is_defended ? nullptr : city;
}

void destroy_undefended_city(Rule_context& context, const Tile_coordinate position)
{
    const Unit* city = find_undefended_city(context.tiles, context.state, position);
    if (city != nullptr) {
        destroy_unit(context, city->id, Event_cause::city_undefended, no_player);
    }
}

} // namespace power_deluxe
