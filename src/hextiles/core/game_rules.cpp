#include "game_rules.hpp"

#include "game_state.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <vector>

namespace hextiles {

namespace {

auto is_neighbor(const Map& map, const Tile_coordinate from, const Tile_coordinate to) -> bool
{
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        if (map.neighbor(from, direction) == to) {
            return true;
        }
    }
    return false;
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

constexpr int      own_city_stack_limit = 14;
constexpr int      capture_hit_points   =  8;
constexpr uint32_t aircraft_bits        = (1u << Movement_type::bit_air) | (1u << Movement_type::bit_advanced_air);

auto is_aircraft(const Unit_type& unit_type) -> bool
{
    return (unit_type.move_type_bits & aircraft_bits) != 0u;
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

auto check_move(const Tiles& tiles, const Game_state& state, const int player, const Move_command& command) -> Command_result
{
    const Unit*          unit       = state.find_unit(command.unit);
    const Command_result unit_check = check_own_unit(unit, player);
    if (unit_check != Command_result::ok) {
        return unit_check;
    }
    if (is_city(tiles, *unit)) {
        return Command_result::city_can_not_move;
    }
    if (unit->carrier != no_unit_id) {
        return Command_result::unit_is_carried;
    }
    if (!state.map.contains(command.target)) {
        return Command_result::target_not_on_map;
    }
    if (!is_neighbor(state.map, unit->location, command.target)) {
        return Command_result::target_not_neighbor;
    }

    const Unit_type&    unit_type = tiles.get_unit_type(unit->type);
    const Terrain_type& terrain   = get_terrain_type_at(tiles, state.map, command.target);
    if ((terrain.move_type_allow_mask & unit_type.move_type_bits) == 0u) {
        return Command_result::terrain_not_passable;
    }
    const int move_cost = is_aircraft(unit_type) ? 1 : terrain.move_cost;
    if (unit->move_points < move_cost) {
        return Command_result::not_enough_move_points;
    }
    if ((unit_type.fuel > 0) && (unit->fuel <= 0)) {
        return Command_result::out_of_fuel;
    }

    int  hex_unit_count = 0;
    bool has_same_battle_type = false;
    for (const Unit& other : state.units) {
        if ((other.location != command.target) || (other.carrier != no_unit_id)) {
            continue;
        }
        if (other.player != player) {
            return Command_result::target_has_enemy;
        }
        ++hex_unit_count;
        if (tiles.get_unit_type(other.type).battle_type == unit_type.battle_type) {
            has_same_battle_type = true;
        }
    }
    if (has_own_city(tiles, state, player, command.target)) {
        if (hex_unit_count >= own_city_stack_limit) {
            return Command_result::stack_full;
        }
    } else if (has_same_battle_type) {
        return Command_result::battle_type_taken;
    }
    return Command_result::ok;
}

auto execute_command(const Tiles& tiles, Game_state& state, const int player, const Move_command& command) -> Command_result
{
    const Command_result result = check_move(tiles, state, player, command);
    if (result != Command_result::ok) {
        return result;
    }
    Unit*            unit       = state.find_unit(command.unit);
    const Unit_type& unit_type  = tiles.get_unit_type(unit->type);
    const bool       aircraft   = is_aircraft(unit_type);
    const bool       into_city  = has_own_city(tiles, state, player, command.target);
    const int        move_cost  = aircraft ? 1 : get_terrain_type_at(tiles, state.map, command.target).move_cost;
    const int        threat     = get_terrain_type_at(tiles, state.map, command.target).threat;

    unit->location     = command.target;
    unit->moved        = true;
    unit->move_points -= move_cost;
    reveal_terrain(tiles, state, *unit);

    if ((unit_type.fuel > 0) && !into_city) {
        --unit->fuel;
        if (aircraft && (unit->fuel <= 0)) {
            state.remove_unit(unit->id);
            return Command_result::ok;
        }
    }
    if (!aircraft && (threat > unit->terrain_defense)) {
        const int damage = state.random.uniform(threat - unit->terrain_defense);
        if (damage > 0) {
            unit->hit_points -= damage;
            unit->terrain_defense = std::max(0, unit->terrain_defense - 1);
            if (unit->hit_points <= 0) {
                state.remove_unit(unit->id);
            }
        }
    }
    return Command_result::ok;
}

auto check_name(const std::string& name) -> Command_result
{
    return (static_cast<int>(name.size()) > max_name_length) ? Command_result::name_too_long : Command_result::ok;
}

auto execute_command(const Tiles& tiles, Game_state& state, const int player, const Set_production_command& command) -> Command_result
{
    Unit*                unit       = state.find_unit(command.city);
    const Command_result unit_check = check_own_unit(unit, player);
    if (unit_check != Command_result::ok) {
        return unit_check;
    }
    if (!is_city(tiles, *unit)) {
        return Command_result::not_a_city;
    }
    if ((command.type < 0) || (command.type >= static_cast<unit_t>(tiles.get_unit_type_count()))) {
        return Command_result::bad_unit_type;
    }
    if (command.type != Unit_none) {
        const Unit_type& product = tiles.get_unit_type(command.type);
        if ((product.production_time <= 0) || (product.city_size > 0)) {
            return Command_result::production_not_allowed;
        }
        const int technology = (state.players[player].technology * state.parameters.technology_factor) / 10;
        if (product.tech_level > technology) {
            return Command_result::technology_too_low;
        }
    }
    unit->production = command.type;
    return Command_result::ok;
}

auto execute_command(const Tiles& tiles, Game_state& state, const int player, const Capture_command& command) -> Command_result
{
    Unit*                unit       = state.find_unit(command.unit);
    const Command_result unit_check = check_own_unit(unit, player);
    if (unit_check != Command_result::ok) {
        return unit_check;
    }
    if (unit->carrier != no_unit_id) {
        return Command_result::unit_is_carried;
    }
    if (tiles.get_unit_type(unit->type).city_attack_modifier <= 0) {
        return Command_result::unit_can_not_capture;
    }
    const int city_size = get_terrain_type_at(tiles, state.map, unit->location).city_size;
    if (city_size <= 0) {
        return Command_result::not_on_city_terrain;
    }
    if (find_city_unit(tiles, state, unit->location) != nullptr) {
        return Command_result::city_already_here;
    }
    const Command_result name_check = check_name(command.name);
    if (name_check != Command_result::ok) {
        return name_check;
    }

    const unit_t     city_type = tiles.get_city_unit_type(city_size);
    const Unit_type& city_info = tiles.get_unit_type(city_type);
    unit->type                = city_type;
    unit->hit_points          = capture_hit_points;
    unit->terrain_defense     = 0;
    unit->move_points         = 0;
    unit->fuel                = city_info.fuel;
    unit->cargo_used          = 0;
    unit->loading_count       = 0;
    unit->production          = Unit_none;
    unit->production_progress = 0;
    unit->name                = command.name;
    reveal_terrain(tiles, state, *unit);
    return Command_result::ok;
}

auto execute_command(const Tiles& tiles, Game_state& state, const int player, const Rename_city_command& command) -> Command_result
{
    Unit*                unit       = state.find_unit(command.city);
    const Command_result unit_check = check_own_unit(unit, player);
    if (unit_check != Command_result::ok) {
        return unit_check;
    }
    if (!is_city(tiles, *unit)) {
        return Command_result::not_a_city;
    }
    const Command_result name_check = check_name(command.name);
    if (name_check != Command_result::ok) {
        return name_check;
    }
    unit->name = command.name;
    return Command_result::ok;
}

void advance_player(Game_state& state)
{
    const int previous_player = state.current_player;
    do {
        ++state.current_player;
        if (state.current_player == state.get_player_count()) {
            state.current_player = 0;
            ++state.turn;
        }
    } while (
        state.players[state.current_player].eliminated &&
        (state.current_player != previous_player)
    );
}

auto execute_command(const Tiles& tiles, Game_state& state, const int player, const End_round_command&) -> Command_result
{
    ++state.players[player].technology;
    if (state.round < get_round_count(state.parameters, state.turn)) {
        ++state.round;
    } else {
        advance_player(state);
        state.round = 1;
    }
    begin_round(tiles, state);
    return Command_result::ok;
}

}

auto c_str(const Command_result result) -> const char*
{
    switch (result) {
        case Command_result::ok:                  return "OK";
        case Command_result::not_current_player:  return "It is not the turn of the player";
        case Command_result::no_such_unit:        return "There is no such unit";
        case Command_result::not_own_unit:        return "The unit belongs to another player";
        case Command_result::city_can_not_move:   return "A city can not move";
        case Command_result::target_not_on_map:   return "The target is not on the map";
        case Command_result::target_not_neighbor: return "The target is not next to the unit";
        case Command_result::unit_is_carried:     return "A carried unit can not act";
        case Command_result::terrain_not_passable:   return "The unit can not move on that terrain";
        case Command_result::not_enough_move_points: return "The unit has too few move points";
        case Command_result::out_of_fuel:            return "The unit is out of fuel";
        case Command_result::target_has_enemy:       return "An enemy is in the target";
        case Command_result::battle_type_taken:      return "A unit of the same battle type is in the target";
        case Command_result::stack_full:             return "The city is full";
        case Command_result::not_a_city:             return "The unit is not a city";
        case Command_result::bad_unit_type:          return "There is no such unit type";
        case Command_result::production_not_allowed: return "That unit type can not be produced";
        case Command_result::technology_too_low:     return "The technology is too low for that unit type";
        case Command_result::name_too_long:          return "The name is too long";
        case Command_result::unit_can_not_capture:   return "The unit can not capture a city";
        case Command_result::not_on_city_terrain:    return "There is no city here";
        case Command_result::city_already_here:      return "The city has an owner already";
        default:                                  return "?";
    }
}

auto execute(
    const Tiles&        tiles,
    Game_state&         state,
    const int           player,
    const Game_command& command
) -> Command_result
{
    if (state.players.empty() || (player != state.current_player)) {
        return Command_result::not_current_player;
    }
    return std::visit(
        [&tiles, &state, player](const auto& concrete_command) -> Command_result {
            return execute_command(tiles, state, player, concrete_command);
        },
        command
    );
}

auto get_round_count(const Game_parameters& parameters, const int turn) -> int
{
    const int protection = parameters.protection_turn_count;
    return (turn < (protection - 1)) ? ((protection - turn) * 4) : 1;
}

namespace {

// Rule R5: a city that produces completes its product when the progress reaches its time
void produce(const Tiles& tiles, Game_state& state, const unit_id_t city_id)
{
    Unit* city = state.find_unit(city_id);
    ++city->production_progress;

    const int production_time = tiles.get_unit_type(city->production).production_time;
    const int city_size       = tiles.get_unit_type(city->type).city_size;
    const int size_divisor    = 8 + (2 * city_size);
    const int time            = (((production_time * 10) / size_divisor) * state.parameters.production_factor) / 10;
    if (city->production_progress < time) {
        return;
    }
    const bool has_room =
        (count_hex_units(state, city->location) < own_city_stack_limit) &&
        (state.get_unit_count(city->player) < max_unit_count);
    if (!has_room) {
        return;
    }
    const unit_t          product  = city->production;
    const int             player   = city->player;
    const Tile_coordinate location = city->location;
    city->production_progress -= time;
    state.add_unit(tiles, player, product, location);
}

}

void begin_round(const Tiles& tiles, Game_state& state)
{
    // Units made in this loop get no round of their own, so the ids are taken first
    std::vector<unit_id_t> unit_ids;
    for (const Unit& unit : state.units) {
        if (unit.player == state.current_player) {
            unit_ids.push_back(unit.id);
        }
    }

    for (const unit_id_t id : unit_ids) {
        Unit* unit = state.find_unit(id);
        if (unit == nullptr) { // destroyed with its carrier
            continue;
        }
        const Unit_type& unit_type = tiles.get_unit_type(unit->type);
        const bool       city      = unit_type.city_size > 0;
        const bool       resting   =
            (unit->carrier != no_unit_id) ||
            (city ? (unit->production == Unit_none) : has_own_city(tiles, state, unit->player, unit->location));
        if (resting) {
            unit->terrain_defense = std::min(unit_type.terrain_defense, unit->terrain_defense + 2);
            unit->fuel            = std::min(unit_type.fuel,            unit->fuel + unit_type.refuel_per_turn);
            unit->hit_points      = std::min(unit_type.hit_points,      unit->hit_points + unit_type.repair_per_turn);
        } else if (is_aircraft(unit_type) && !unit->moved) {
            --unit->fuel;
            if (unit->fuel <= 0) {
                state.remove_unit(id);
                continue;
            }
        }

        unit->move_points   = unit_type.move_points[0];
        unit->loading_count = 0;
        unit->moved         = false;
        if (((unit->hit_points * 4) < (unit_type.hit_points * 3)) && (state.random.uniform(2) == 0)) {
            ++unit->hit_points;
        }

        if (city && (unit->production != Unit_none)) {
            produce(tiles, state, id);
        }
    }
}

} // namespace hextiles
