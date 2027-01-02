#pragma once

#include <cstdint>

namespace power_deluxe {

using pixel_t        = int;
using coordinate_t   = int16_t;
using direction_t    = int;
using terrain_t      = int;
using unit_t         = int;      // unit type
using unit_id_t      = uint32_t; // one unit of a game, never used again
using terrain_tile_t = uint16_t;
using unit_tile_t    = uint16_t;

// Whether the players are told the style of a bot
enum class Style_display : unsigned int {
    shown = 0,
    by_seed // only that the seed has decided it; the recording has it
};

// Who plays a seat, as its client says
enum class Seat_kind : unsigned int {
    human = 0,
    agent,
    bot
};

enum class Host_role : unsigned int {
    player = 0, // the host is player 0
    observer    // the host has no seat and can watch the game (Host_session::get_live_recording())
};

// Rule R16: the level of a unit. Low is hidden on land and dived at sea.
enum class Unit_mode : unsigned int {
    normal = 0,
    low
};

// Rule R17: what a unit can make of the terrain of its hex
enum class Building : unsigned int {
    none = 0,
    plain,
    road,
    field,
    fortress,
    bridge,
    demolition // rule R25: the terrain of the hex becomes its damaged version
};

// What the start cities of the players make in a new game
enum class Start_production : unsigned int {
    none = 0,
    by_site // T.Boat where a ship can leave the city, else Mech Inf
};

// Rule R22: whether the players see the hit points of the enemy units in sight
enum class Enemy_health : unsigned int {
    hidden = 0,
    shown
};

constexpr unit_id_t no_unit_id = 0;
constexpr int       no_player  = -1;

constexpr int max_name_length  =  32;
constexpr int max_message_characters = 200; // rule R20
constexpr int max_city_count   = 100;
constexpr int max_unit_count   = 240;
constexpr int max_player_count = 4;
constexpr int max_biome_count  = 32;
constexpr int highest_max_turn_count = 1000; // rule R19
constexpr int highest_turn           = 10'000'000;     // no rule ends a game; until here the technology fits an int (game_setup.cpp)
constexpr int lowest_hit_points      = -1'000'000'000; // of a defended city, which the rules do not limit; leaves room to calculate

} // namespace power_deluxe

