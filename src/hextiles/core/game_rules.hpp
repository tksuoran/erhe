#pragma once

#include "coordinate.hpp"
#include "types.hpp"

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

using Game_command = std::variant<Move_command, End_round_command>;

enum class Command_result : unsigned int {
    ok = 0,
    not_current_player,
    no_such_unit,
    not_own_unit,
    city_can_not_move,
    target_not_on_map,
    target_not_neighbor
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

// Starts a round of the current player. For setup and execute().
void begin_round(Game_state& state);

} // namespace hextiles
