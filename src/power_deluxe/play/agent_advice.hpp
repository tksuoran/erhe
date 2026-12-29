#pragma once

#include "game_rules.hpp"
#include "path_search.hpp"
#include "protocol.hpp"

#include <string>

namespace power_deluxe {

class Agent_names;
class Game_state;
class Tiles;
class Unit;
class Unit_orders;

// What a tool for agents answers when the rules were not asked
enum class Tool_error : unsigned int {
    not_in_game = 0,
    not_connected,
    connection_lost,     // during a batch
    the_game_is_over,
    you_are_out,
    not_your_turn,
    turn_over,           // during a batch
    no_commands,
    too_many_commands,
    batch_running,
    unknown_command,
    missing_argument,
    extra_argument,
    bad_unit,
    unknown_unit,
    enemy_unit,
    bad_direction,
    bad_hex,
    hex_not_on_map,
    hex_not_explored,
    enemy_in_hex,
    hex_taken,
    no_way,
    terrain_closed,
    own_unit_in_way,
    enemy_in_way,
    way_not_explored,
    unit_is_hidden,      // and has too few move points for the way
    no_way_back,         // in the fuel of an aircraft
    already_there,
    unknown_type,
    ambiguous_type,
    unknown_building,
    bad_name,
    bad_radius,
    orders_missing,
    not_for_city,
    city_must_produce,
    bad_player,
    bad_message,
    turn_message_limit,
    game_message_limit,
    not_sent             // the last one
};

// The name of the result as in the code, and what to do next. Every value has an advice, also ok.
[[nodiscard]] auto get_name  (Command_result result) -> const char*;
[[nodiscard]] auto get_advice(Command_result result) -> const char*;
[[nodiscard]] auto get_name  (Tool_error error) -> const char*;
[[nodiscard]] auto get_advice(Tool_error error) -> const char*;

[[nodiscard]] auto get_error(Path_result result) -> Tool_error; // not for ok
[[nodiscard]] auto get_error(Way_obstacle obstacle) -> Tool_error;

[[nodiscard]] auto get_error(Message_result result) -> Tool_error; // not for ok

// What is in the way of the unit, with the order of an own unit that is
[[nodiscard]] auto describe_cause(const No_way_cause& cause, const Unit& unit, const Unit_orders& orders) -> std::string;

// "name: values; advice", without the values when there are none
[[nodiscard]] auto describe_error(Tool_error error, const std::string& values = {}) -> std::string;

// The same for a command that the rules refused. The values come from the state, which is of a Known_state.
[[nodiscard]] auto describe_refusal(
    const Tiles&        tiles,
    const Agent_names&  names,
    const Game_state&   state,
    int                 player,
    const Game_command& command,
    Command_result      result
) -> std::string;

// The values alone, or empty
[[nodiscard]] auto describe_values(
    const Tiles&        tiles,
    const Agent_names&  names,
    const Game_state&   state,
    int                 player,
    const Game_command& command,
    Command_result      result
) -> std::string;

} // namespace power_deluxe
