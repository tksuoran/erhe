#pragma once

#include "coordinate.hpp"
#include "types.hpp"

#include <string>
#include <variant>

namespace hextiles {

class Game_parameters;
class Game_state;
class Tiles;

class Move_command
{
public:
    unit_id_t       unit{no_unit_id};
    Tile_coordinate target;
};

class End_round_command
{
};

class Set_production_command
{
public:
    unit_id_t city{no_unit_id};
    unit_t    type{0}; // 0 is none
};

class Capture_command
{
public:
    unit_id_t   unit{no_unit_id};
    std::string name; // empty: the city has no name
};

class Rename_city_command
{
public:
    unit_id_t   city{no_unit_id};
    std::string name;
};

using Game_command = std::variant<
    Move_command,
    End_round_command,
    Set_production_command,
    Capture_command,
    Rename_city_command
>;

enum class Command_result : unsigned int {
    ok = 0,
    not_current_player,
    no_such_unit,
    not_own_unit,
    city_can_not_move,
    target_not_on_map,
    target_not_neighbor,
    unit_is_carried,
    terrain_not_passable,
    not_enough_move_points,
    out_of_fuel,
    target_has_enemy, // step 4 replaces this refusal by the attack
    battle_type_taken,
    stack_full,
    not_a_city,
    bad_unit_type,
    production_not_allowed,
    technology_too_low,
    name_too_long,
    unit_can_not_capture,
    not_on_city_terrain,
    city_already_here
};

[[nodiscard]] auto c_str(Command_result result) -> const char*;

// Checks the command completely before it changes the state; a refused command changes nothing.
[[nodiscard]] auto execute(
    const Tiles&        tiles,
    Game_state&         state,
    int                 player,
    const Game_command& command
) -> Command_result;

// How many rounds each player has in the turn
[[nodiscard]] auto get_round_count(const Game_parameters& parameters, int turn) -> int;

// Starts a round of the current player (rule R5). For setup and execute().
void begin_round(const Tiles& tiles, Game_state& state);

} // namespace hextiles
