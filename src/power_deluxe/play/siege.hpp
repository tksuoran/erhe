#pragma once

#include "coordinate.hpp"
#include "types.hpp"

#include <vector>

namespace power_deluxe {

enum class Siege_phase : unsigned int {
    gathering = 0, // out of reach of the city
    ring           // on the neighbor hexes of the city, the guns in range
};

// What a member does for its group
enum class Siege_role : unsigned int {
    fighter = 0, // takes a neighbor hex of the city, attacks where the odds pay and takes the city when it is empty
    gun,         // fires at the garrison (is_siege_gun())
    carrier      // carries guns whose way is long (rule R26)
};

class Siege_member
{
public:
    unit_id_t  unit{no_unit_id};
    unit_t     type{Unit_none};
    Siege_role role{Siege_role::fighter};
};

// Units of a Bot that take one enemy city together (doc/power_deluxe.md "Bot")
class Siege_group
{
public:
    Tile_coordinate           target;
    int                       target_player{no_player};
    Tile_coordinate           gather;            // where the group gathers
    Siege_phase               phase{Siege_phase::gathering};
    int                       start_serial{0};   // of the turn
    int                       phase_serial{0};   // when the phase began
    double                    worth{0.0};        // of the city
    double                    cost {0.0};        // to take it, when it was chosen
    double                    lost {0.0};        // production time of the members lost
    bool                      wants_carrier{false}; // a gun has a long way
    int                       ring_turns{0};     // of the slowest fighter near the ring, with Staging_policy::out_of_sight; the others wait for it
    std::vector<Siege_member> members;
};

// How the sieges of a Bot ended
class Siege_counts
{
public:
    int started {0};
    int ringed  {0}; // reached the ring phase
    int taken   {0};
    int given_up{0}; // the losses passed the worth of the city
    int dropped {0}; // never ready, no way, or too long
};

} // namespace power_deluxe
