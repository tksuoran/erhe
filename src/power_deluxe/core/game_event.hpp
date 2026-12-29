#pragma once

#include "coordinate.hpp"
#include "types.hpp"

#include <cstdint>
#include <vector>

namespace power_deluxe {

enum class Event_type : unsigned int {
    attack = 0,          // unit at location attacks other_location
    unit_damaged,        // amount hit points lost, for an attack the sum of it
    unit_destroyed,
    city_captured,       // unit is the new city
    production_finished, // unit is the product
    player_eliminated,
    game_won,
    ranged_attack,       // unit at location fires at other_location
    building_finished,   // unit has changed the terrain at location after some turns; amount is the Building
    building_ended,      // without a result; cause tells why
    terrain_damaged      // by a shot of the player at the hex at location, which is the terrain type amount now; about no unit
};

constexpr int event_type_count = 11;

// Why a unit was damaged or destroyed, or does not go on building
enum class Event_cause : unsigned int {
    none = 0,
    combat,
    terrain,
    out_of_fuel,
    carrier_destroyed,
    city_undefended, // the last other unit left a city without hit points
    resigned,
    ranged_attack,
    disbanded,
    new_order,
    no_bridge_end,
    unit_could_not_stay, // on the new terrain
    turn_limit           // of a game that was won by it
};

constexpr int event_cause_count = 13;

enum class Battle_side_index : unsigned int {
    attacker = 0, // in the hex of the unit that attacks
    defender      // in the target hex
};

// A unit that strikes or can be struck in an attack, as it was when the attack began
class Battle_participant
{
public:
    unit_id_t         unit     {no_unit_id};
    unit_t            unit_type{0};
    Battle_side_index side     {Battle_side_index::attacker};
    uint32_t          seen_by  {0}; // as in Game_event; 0 in what a player is told

    auto operator==(const Battle_participant& other) const -> bool = default;
};

constexpr int unseen_participant = -1;
constexpr int unknown_damage     = -1;

// One unit strikes another one; both are indices into the participants of the event
class Strike
{
public:
    int striker{unseen_participant};
    int target {0};
    int damage {0}; // 0 for a strike without effect

    auto operator==(const Strike& other) const -> bool = default;
};

constexpr int max_stack_size               = 14; // units in one hex
constexpr int max_battle_participant_count = 2 * max_stack_size;
constexpr int max_strike_count             = 6 * 2 * max_stack_size * max_stack_size; // battle rounds, sides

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
    uint32_t        seen_by       {0};          // a bit for each player who saw the unit, or the damaged terrain, at the moment of the event
    uint32_t        other_seen_by {0};          // the same for the opponent, when the cause is a ranged attack, or for who damaged the terrain

    // Of an attack and a ranged attack only: who took part, and every strike in order
    std::vector<Battle_participant> participants;
    std::vector<Strike>             strikes;

    auto operator==(const Game_event& other) const -> bool = default;
};

// An attack of either kind: the events that have strikes
[[nodiscard]] auto is_battle(Event_type type) -> bool;

[[nodiscard]] auto c_str(Event_cause cause) -> const char*;

// The player takes part in the event or saw its unit, or the damaged terrain
[[nodiscard]] auto is_known_to(const Game_event& event, int player) -> bool;

} // namespace power_deluxe
