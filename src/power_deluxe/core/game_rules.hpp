#pragma once

#include "coordinate.hpp"
#include "game_event.hpp"
#include "types.hpp"

#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace power_deluxe {

class Game_parameters;
class Game_state;
class Map;
class Tiles;
class Unit;
struct Unit_type;

// A recording of an older version gives another game (game_recording.hpp). What only adds commands, parameters or state keeps
// the version: with none of them used, the game and its state hashes are the same.
constexpr int rules_version = 7;

// An attack when an enemy is in the target
class Move_command
{
public:
    unit_id_t       unit{no_unit_id};
    Tile_coordinate target;

    auto operator==(const Move_command& other) const -> bool = default;
};

class End_round_command
{
public:
    auto operator==(const End_round_command& other) const -> bool = default;
};

class Set_production_command
{
public:
    unit_id_t city{no_unit_id};
    unit_t    type{0}; // 0 is none

    auto operator==(const Set_production_command& other) const -> bool = default;
};

// Rule R29: the city makes nothing for some own turns, so that it is repaired, and keeps its product and the progress
class Pause_city_command
{
public:
    unit_id_t city {no_unit_id};
    int       turns{0}; // 0 ends the pause

    auto operator==(const Pause_city_command& other) const -> bool = default;
};

constexpr int max_pause_turn_count = 3;

class Capture_command
{
public:
    unit_id_t   unit{no_unit_id};
    std::string name; // empty: the city keeps the name of the place

    auto operator==(const Capture_command& other) const -> bool = default;
};

class Rename_city_command
{
public:
    unit_id_t   city{no_unit_id};
    std::string name; // empty: the city keeps its name

    auto operator==(const Rename_city_command& other) const -> bool = default;
};

class Load_command
{
public:
    unit_id_t carrier{no_unit_id};
    unit_id_t unit   {no_unit_id};

    auto operator==(const Load_command& other) const -> bool = default;
};

// A move of a carried unit out of its carrier
class Unload_command
{
public:
    unit_id_t       unit{no_unit_id};
    Tile_coordinate target;

    auto operator==(const Unload_command& other) const -> bool = default;
};

// Rules R15 and R21: one shot of the unit at an explored hex. Whoever is there is struck, also unseen; without anyone the terrain can be damaged.
class Ranged_attack_command
{
public:
    unit_id_t       unit{no_unit_id};
    Tile_coordinate target;

    auto operator==(const Ranged_attack_command& other) const -> bool = default;
};

// Rule R16: hides or dives, or comes up
class Set_mode_command
{
public:
    unit_id_t unit{no_unit_id};
    Unit_mode mode{Unit_mode::normal};

    auto operator==(const Set_mode_command& other) const -> bool = default;
};

// Rule R18: the unit is gone, with its cargo
class Disband_command
{
public:
    unit_id_t unit{no_unit_id};

    auto operator==(const Disband_command& other) const -> bool = default;
};

// Rule R17: the unit builds in its hex, at once or in some turns; rule R25: a demolition may target a neighbor hex
class Build_command
{
public:
    unit_id_t                      unit    {no_unit_id};
    Building                       building{Building::none};
    std::optional<Tile_coordinate> target  {}; // empty is the hex of the unit

    auto operator==(const Build_command& other) const -> bool = default;
};

// Rule R14; the only command that is valid outside the own turn
class Resign_command
{
public:
    auto operator==(const Resign_command& other) const -> bool = default;
};

using Game_command = std::variant<
    Move_command,
    End_round_command,
    Set_production_command,
    Capture_command,
    Rename_city_command,
    Load_command,
    Unload_command,
    Resign_command,
    Ranged_attack_command,
    Set_mode_command,
    Disband_command,
    Build_command,
    Pause_city_command
>;

constexpr int max_turn_order_count = 1000; // of one player in its turn, of those with is_free_order()

// The rules bound how many moves, loads, shots, captures and disbands fit in a turn, but not how often a player can change its mind
[[nodiscard]] auto is_free_order(const Game_command& command) -> bool;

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
    target_has_enemy, // for an unload
    protection_in_force,
    battle_type_taken,
    stack_full,
    not_a_city,
    bad_unit_type,
    production_not_allowed,
    product_can_not_leave, // rule R6: no neighbor hex of the city takes the type
    technology_too_low,
    name_not_valid, // see is_valid_city_name()
    unit_can_not_capture,
    not_on_city_terrain,
    city_already_here,
    not_cargo_of_carrier,
    no_cargo_space,
    loading_limit_reached,
    carrier_not_in_city,
    unit_not_carried,
    no_ranged_attack,  // of the unit type
    target_not_in_range,
    no_shot_left,
    out_of_ammunition,
    no_fire_from_city,
    target_not_explored,
    own_unit_in_target,
    no_low_mode,       // of the unit type
    no_low_mode_here,  // on the terrain of the unit
    already_in_mode,
    city_can_not_be_disbanded,
    unit_can_not_build,  // of the unit type
    can_not_build_here,  // on the terrain of the unit
    already_built,
    already_building,
    no_bridge_end,       // no neighbor hex that a bridge connects to
    unit_could_not_stay, // one in the hex could not be on the new terrain
    not_own_hex,         // only a demolition reaches a neighbor hex
    player_is_out, // can not resign
    game_over,
    order_limit_reached, // by the host, not by the rules: see is_free_order()
    bad_pause_length
};

[[nodiscard]] auto c_str(Command_result result) -> const char*;

// Checks the command completely before it changes the state; a refused command changes nothing.
// Clears and fills out_events, which keeps its capacity; a refused command has no events.
[[nodiscard]] auto execute(
    const Tiles&             tiles,
    Game_state&              state,
    int                      player,
    const Game_command&      command,
    std::vector<Game_event>& out_events
) -> Command_result;

// The answer of execute() for a state in which units are missing, so that nobody is eliminated and the turn does not
// go on. The command itself is executed, except for the end of a turn.
[[nodiscard]] auto try_command(
    const Tiles&             tiles,
    Game_state&              state,
    int                      player,
    const Game_command&      command,
    std::vector<Game_event>& out_events
) -> Command_result;

// Rule R6: a type is available from the technology level it has
[[nodiscard]] auto get_usable_technology(int technology, int technology_factor) -> int;
[[nodiscard]] auto can_be_produced      (const Unit_type& unit_type) -> bool;

// The same for a city at the location, which needs a neighbor hex that the type can enter, but for the technology
[[nodiscard]] auto can_be_produced_at(const Tiles& tiles, const Map& map, const Unit_type& unit_type, Tile_coordinate location) -> bool;

// Rule R6: the progress that is left when a city changes its product; Unit_none moves in no way, so it keeps nothing
[[nodiscard]] auto get_kept_progress(const Tiles& tiles, const Unit& city, unit_t product) -> int;

// A neighbor hex has terrain that the type can enter
[[nodiscard]] auto can_leave(const Tiles& tiles, const Map& map, const Unit_type& unit_type, Tile_coordinate location) -> bool;

// Turns a city of this type takes for the product (rule R5)
// Rule R24: fields near a city make it produce faster
constexpr int max_city_field_count = 5;
constexpr int city_field_distance  = 2; // of the farthest field that counts
[[nodiscard]] auto count_city_fields  (const Tiles& tiles, const Map& map, Tile_coordinate city) -> int; // at most max_city_field_count
[[nodiscard]] auto get_production_time(const Tiles& tiles, unit_t city_type, unit_t product, int production_factor, int field_count) -> int;
[[nodiscard]] auto get_production_time(const Tiles& tiles, const Map& map, const Unit& city, unit_t product, int production_factor) -> int;

// Starts a turn of the current player (rule R5), or of the next one when that player loses its last unit in it.
// For setup and execute(); adds to the events.
void begin_turn(const Tiles& tiles, Game_state& state, std::vector<Game_event>& events);

} // namespace power_deluxe
