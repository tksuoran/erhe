#include "game_rules.hpp"

#include "game_state.hpp"
#include "tiles.hpp"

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
    if (!state.map.contains(command.target)) {
        return Command_result::target_not_on_map;
    }
    if (!is_neighbor(state.map, unit->location, command.target)) {
        return Command_result::target_not_neighbor;
    }
    return Command_result::ok;
}

auto execute_command(const Tiles& tiles, Game_state& state, const int player, const Move_command& command) -> Command_result
{
    const Command_result result = check_move(tiles, state, player, command);
    if (result != Command_result::ok) {
        return result;
    }
    Unit* unit = state.find_unit(command.unit);
    unit->location = command.target;
    unit->moved    = true;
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

auto execute_command(const Tiles&, Game_state& state, const int player, const End_round_command&) -> Command_result
{
    ++state.players[player].technology;
    if (state.round < get_round_count(state.parameters, state.turn)) {
        ++state.round;
    } else {
        advance_player(state);
        state.round = 1;
    }
    begin_round(state);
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

void begin_round(Game_state& state)
{
    // Rule R5 of doc/plans/hextiles_mvp.md reads the moved flags, so it belongs before this loop
    for (Unit& unit : state.units) {
        if (unit.player == state.current_player) {
            unit.moved = false;
        }
    }
}

} // namespace hextiles
