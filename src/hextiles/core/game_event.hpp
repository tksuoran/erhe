#pragma once

#include "coordinate.hpp"
#include "types.hpp"

#include <cstdint>

namespace hextiles {

enum class Event_type : unsigned int {
    attack = 0,          // unit at location attacks other_location
    unit_damaged,        // amount hit points lost, for an attack the sum of it
    unit_destroyed,
    city_captured,       // unit is the new city
    production_finished, // unit is the product
    player_eliminated,
    game_won
};

// Why a unit was damaged or destroyed
enum class Event_cause : unsigned int {
    none = 0,
    combat,
    terrain,
    out_of_fuel,
    carrier_destroyed,
    city_undefended, // the last other unit left a city without hit points
    resigned
};

// Something a command caused. unit_type and the locations stay valid after the unit is gone.
class Game_event
{
public:
    Event_type      type          {Event_type::attack};
    Event_cause     cause         {Event_cause::none};
    int             player        {no_player};  // the owner of the unit, or whom the event is about
    int             other_player  {no_player};  // the opponent in combat
    unit_id_t       unit          {no_unit_id};
    unit_t          unit_type     {0};
    Tile_coordinate location      {0, 0};
    Tile_coordinate other_location{0, 0};
    int             amount        {0};
    uint32_t        seen_by       {0};          // a bit for each player who saw the unit at the moment of the event

    auto operator==(const Game_event& other) const -> bool = default;
};

[[nodiscard]] auto c_str(Event_cause cause) -> const char*;

// The player takes part in the event or saw it
[[nodiscard]] auto is_known_to(const Game_event& event, int player) -> bool;

} // namespace hextiles
