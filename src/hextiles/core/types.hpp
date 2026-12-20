#pragma once

#include <cstdint>

namespace hextiles {

using pixel_t        = int;
using coordinate_t   = int16_t;
using direction_t    = int;
using terrain_t      = int;
using unit_t         = int;      // unit type
using unit_id_t      = uint32_t; // one unit of a game, never used again
using terrain_tile_t = uint16_t;
using unit_tile_t    = uint16_t;
//using tile_t         = unsigned int;

//constexpr terrain_t    default_terrain  = 2;
//constexpr unit_t       no_unit          = 0;
//constexpr unit_shape_t no_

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
    bridge
};

// Rule R22: whether the players see the hit points of the enemy units in sight
enum class Enemy_health : unsigned int {
    hidden = 0,
    shown
};

// Rule R6: what a city can produce
enum class Production_rule : unsigned int {
    any_type = 0, // of games that were recorded before there was the other one
    can_leave     // only types that can move to a neighbor hex of the city
};

// Rule R6: what a city keeps of its progress when its product changes
enum class Progress_rule : unsigned int {
    keeps_all = 0, // of games that were recorded before there was the other one
    by_move_type   // half of it for a product that moves in the same way (air, ground, sea, underwater), else nothing
};

// Which cities have a name from the start of the game
enum class City_name_rule : unsigned int {
    start_cities = 0, // only those of the players, of games that were recorded before there was the other one
    all_cities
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

} // namespace hextiles

