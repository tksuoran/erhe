#pragma once

#include "coordinate.hpp"
#include "land_regions.hpp"
#include "transport.hpp"
#include "transport_planner.hpp"
#include "types.hpp"

#include <cstddef>
#include <list>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace power_deluxe {

class Tiles;

enum class Crossing_goal : unsigned int {
    unload = 0, // units that are aboard without a transport
    colonize,   // cities without an owner
    reinforce,  // an own city on land where enemies are
    invade,     // the land of the enemies
    come_nearer, // an own city from where other ways are shorter
    siege        // guns of a siege group to its gathering place
};

enum class Transport_kind : unsigned int {
    any = 0,
    ship,
    aircraft
};

// Units on their way over water with one carrier
class Expedition
{
public:
    Transport              transport;
    Crossing_goal          goal{Crossing_goal::colonize};
    unit_id_t              carrier{no_unit_id};
    Tile_coordinate        start;
    Tile_coordinate        target;
    std::vector<unit_id_t> units;             // that have not landed yet
    bool                   is_waiting{false}; // in this turn
};

// Units that could go to one of some targets on the same land
class Crossing_option
{
public:
    Tile_coordinate              start;               // the port, or where the carrier is
    Crossing_goal                goal   {Crossing_goal::colonize};
    std::vector<Tile_coordinate> targets;
    std::vector<unit_id_t>       units;
    int                          wanted_count{0};
    unit_id_t                    carrier{no_unit_id}; // the only one that can take them, when there is one
    int                          score  {0};
};

// A city that makes a carrier
class Carrier_order
{
public:
    Tile_coordinate city;
    unit_t          type         {0};
    int             serial       {0}; // of the turn
    int             carrier_count{0}; // that were there
};

// What a Bot has under way over water (doc/power_deluxe.md "Bot")
class Crossings
{
public:
    explicit Crossings(const Tiles& tiles)
        : land   {tiles}
        , planner{tiles}
    {
    }

    Land_regions      land;    // as at the start of the turn
    Transport_planner planner;

    std::list<Expedition>          expeditions;
    std::optional<Carrier_order>   order;
    std::vector<Tile_coordinate>   ports;          // where units gather, one for each land that has more than it needs
    std::vector<unit_id_t>         cargo;          // units that have nothing to do on their land, as at the start of the turn
    std::map<std::pair<Tile_coordinate, Tile_coordinate>, int> closed_targets; // by the port and the target, the turn in which the way was closed
    std::map<std::pair<Tile_coordinate, Tile_coordinate>, int> closed_orders;  // the same, of carriers that can be made
    std::map<unit_id_t, int>       loaded_serials; // since when a carrier has units aboard without a transport
    std::map<Tile_coordinate, int> ready_serials;  // since when units are ready, by the port

    // The question that is asked next: one in each command
    std::vector<Crossing_option>  options;
    std::size_t                   option{0};
    std::size_t                   target{0};
    std::optional<Transport_plan> best;
    Tile_coordinate               best_target;
    bool                          has_order_question{false}; // which carrier to make, after the options

    std::map<Tile_coordinate, unit_t> land_counters; // of the turn, what to make against the enemies at a place

    int                        serial      {0};           // of the turn
    int                        start_command{0};          // of the turn, the one in which it was started
    int                        launch_count{0};           // in the turn
    bool                       is_crowded  {false};       // as at the start of the turn
    bool                       has_retried {false};       // who waited, at the end of the turn
    Expedition*                pending     {nullptr};     // the one of the command that is on its way
    std::vector<Transport_carrier> carriers;  // scratch
    std::vector<Unit>              units;     // scratch
};

} // namespace power_deluxe
