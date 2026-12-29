#pragma once

#include "coordinate.hpp"
#include "types.hpp"

#include <map>

namespace power_deluxe {

class Player_view;
class Tiles;

class Enemy_note
{
public:
    Tile_coordinate location;
    unit_t          type  {0};
    int             player{no_player};
    Unit_mode       mode  {Unit_mode::normal};
    int             turn  {0}; // when it was seen last
    int             damage{0}; // hit points that events of the view took from it, less what it can have repaired; exact for a unit in sight under rule R22
};

// What a bot remembers of the enemy units its views have shown
class Enemy_memory
{
public:
    // At the start of an own turn
    void repair(const Tiles& tiles, const Player_view& view);

    // Where each enemy was seen last; an enemy that is no longer where it was seen is forgotten
    void update(const Tiles& tiles, const Player_view& view);

    // For the events of an update that was not given before; before update(), which has the exact damage under rule R22
    void add_damage(const Player_view& view);

    [[nodiscard]] auto get_notes     () const -> const std::map<unit_id_t, Enemy_note>&;
    [[nodiscard]] auto get_hit_points(const Tiles& tiles, unit_id_t id, unit_t type) const -> int; // those of a new unit less the damage; at least 1, but for a city
    [[nodiscard]] auto has_lost_all  (const Tiles& tiles, unit_id_t id, unit_t type) const -> bool; // the damage is as much as the hit points of a new unit

private:
    std::map<unit_id_t, Enemy_note> m_notes;
};

} // namespace power_deluxe
