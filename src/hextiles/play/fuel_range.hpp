#pragma once

#include "coordinate.hpp"
#include "route_planner.hpp"
#include "types.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace hextiles {

class Game_state;
class Tiles;
class Unit;

// What the fuel of a unit is enough for, one way
enum class Fuel_zone : unsigned char {
    out_of_reach = 0,
    reach,   // the unit comes there, and not back
    way_back // and with what is left to an own city or an own carrier that has room
};

// A side of a hex where an area ends
class Area_edge
{
public:
    Tile_coordinate position; // in the area
    direction_t     side{direction_first};
};

// The areas that a unit with a fuel tank reaches with the fuel that it has, by its ways over explored terrain
// (doc/hextiles.md "Ways"). A hex where another unit stands now counts, and what is behind it only by a way around it.
class Fuel_range
{
public:
    void set_tiles(std::shared_ptr<const Tiles> tiles); // of the game of the units, before update(); clears the areas

    void clear ();
    void update(const Game_state& state, const Unit& unit); // state is of a Known_state; cleared for a type without a tank

    [[nodiscard]] auto get_unit        () const -> unit_id_t; // no_unit_id when cleared
    [[nodiscard]] auto get_zone        (Tile_coordinate position) const -> Fuel_zone;
    [[nodiscard]] auto get_reach_count () const -> int;       // the hexes of both areas, without that of the unit
    [[nodiscard]] auto get_return_count() const -> int;       // those with a way back, without that of the unit
    [[nodiscard]] auto get_reach_edges () const -> std::span<const Area_edge>; // around both
    [[nodiscard]] auto get_return_edges() const -> std::span<const Area_edge>;

private:
    [[nodiscard]] auto get_index(Tile_coordinate position) const -> std::size_t;
    [[nodiscard]] auto find_zone(const Game_state& state, const Unit& unit, Tile_coordinate position) -> Fuel_zone;

    std::shared_ptr<const Tiles> m_tiles;
    std::optional<Route_planner> m_planner; // for m_tiles
    unit_id_t              m_unit        {no_unit_id};
    std::size_t            m_width       {0};
    int                    m_reach_count {0};
    int                    m_return_count{0};
    std::vector<Fuel_zone> m_zones; // for each hex
    std::vector<Area_edge> m_reach_edges;
    std::vector<Area_edge> m_return_edges;
};

} // namespace hextiles
