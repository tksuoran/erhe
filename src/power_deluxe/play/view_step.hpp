#pragma once

#include "coordinate.hpp"
#include "player_view.hpp"
#include "types.hpp"

#include <span>
#include <vector>

namespace power_deluxe {

class Game_event;
class Game_state;
class Map;
class Player_vision;
class Tiles;

enum class Step_kind : unsigned int {
    next = 0, // follows the step before it
    jump      // any other place in the game: nothing leads there
};

// A unit that stands on the map, a city too; a carried unit has no place of its own
class Unit_place
{
public:
    unit_id_t       id      {no_unit_id};
    int             player  {no_player};
    unit_t          type    {0};
    Tile_coordinate location{0, 0};
    Unit_mode       mode    {Unit_mode::normal};
};

// What Map_animation needs of a view: the places of the units and the events that led to it
class View_step
{
public:
    [[nodiscard]] auto is_visible(Tile_coordinate position) const -> bool;
    [[nodiscard]] auto find_unit (unit_id_t id) const -> const Unit_place*;

    int                      player        {no_player}; // whose view; no_player for the whole map
    const Map*               terrain       {nullptr};   // valid until the source of the step changes
    bool                     is_all_visible{false};
    std::vector<bool>        visible;                   // for each hex, unless all are
    std::vector<Unit_place>  units;                     // that the view shows, in the order of their ids
    std::vector<Known_event> events;
};

// Both clear and fill out_step, which keeps its capacity
void make_view_step(const Player_view& view, View_step& out_step);

// The same from a state, without making the view; vision is scratch memory
void make_view_step(
    const Tiles&                tiles,
    const Game_state&           state,
    int                         player,
    std::span<const Game_event> events,
    Player_vision&              vision,
    View_step&                  out_step
);

[[nodiscard]] auto find_place(std::span<const Unit_place> units, unit_id_t id) -> const Unit_place*; // in the order of their ids

} // namespace power_deluxe
