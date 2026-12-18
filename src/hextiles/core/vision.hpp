#pragma once

#include "coordinate.hpp"
#include "types.hpp"

#include <vector>

namespace hextiles {

class Game_state;
class Tiles;

// What a player sees now (rule R12 of doc/plans/hextiles_mvp.md)
class Player_vision
{
public:
    [[nodiscard]] auto is_visible(Tile_coordinate position) const -> bool;
    [[nodiscard]] auto is_enemy_visible(unit_id_t id) const -> bool;

    int                    width  {0};
    int                    height {0};
    std::vector<bool>      visible;       // for each hex
    std::vector<unit_id_t> enemy_units;   // in the order of their ids
};

// Clears and fills out_vision, which keeps its capacity
void compute_vision(const Tiles& tiles, const Game_state& state, int player, Player_vision& out_vision);

} // namespace hextiles
