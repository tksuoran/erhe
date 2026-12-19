#pragma once

#include "coordinate.hpp"
#include "game_state.hpp"
#include "path_search.hpp"
#include "region_map.hpp"
#include "types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace hextiles {

class Tiles;
struct Unit_type;

enum class Carrier_way : unsigned int {
    by_ship = 0,
    by_air,      // from an own city to an own city
    by_parachute // from an own city
};

constexpr std::size_t carrier_way_count = 3;

// What closes a way by carrier; a later one is nearer to a way
enum class Carrier_obstacle : unsigned int {
    none = 0,
    target_unknown,
    target_terrain,  // the unit can not enter the target
    no_parachute,
    not_cargo,       // no type could carry the unit
    no_technology,   // for the type that could, and there is no own one with room
    no_shore_here,
    no_common_water, // no shore of the region of the target at a water that this region has too
    no_port,         // neither a ship nor an own city at that water
    no_city_here,
    no_city_there,
    out_of_range     // of the fuel of the aircraft
};

// Whether a carrier could bring a unit to a target
class Carrier_option
{
public:
    Carrier_way      way     {Carrier_way::by_ship};
    Carrier_obstacle obstacle{Carrier_obstacle::none};
    unit_t           type    {0};          // of the carrier, also of one that the technology does not allow yet
    unit_id_t        carrier {no_unit_id}; // an own one; otherwise it has to be made

    // Without an obstacle
    Tile_coordinate  load_hex;   // the shore or the city
    Tile_coordinate  unload_hex; // the shore, the city, or the hex to drop on
};

using Carrier_options = std::array<Carrier_option, carrier_way_count>; // by Carrier_way

// Which carriers could bring a unit to a target, by the regions of the explored terrain and the fuel of the carriers: an estimate without
// rounds and dangers (doc/hextiles.md "Ways")
class Carrier_ways
{
public:
    explicit Carrier_ways(const Tiles& tiles);

    // Again when the state has changed. It is of a Known_state and has to stay until the next start().
    void start(const Game_state& state, int player);

    [[nodiscard]] auto find_option(const Unit& unit, Carrier_way way, Tile_coordinate target) -> Carrier_option;
    [[nodiscard]] auto find_options(const Unit& unit, Tile_coordinate target) -> Carrier_options;

private:
    // The hex of a region that is nearest to a place and from which a ship can be reached
    class Shore
    {
    public:
        int             water   {0}; // the region of the ship
        Tile_coordinate hex;
        int             distance{0};
    };

    // The carrier type that find_option() looks at
    class Carrier
    {
    public:
        unit_t           type{0};
        const Unit_type& info;
        bool             can_be_made{false};
        const Unit*      loaded_one {nullptr}; // has the unit aboard
    };

    [[nodiscard]] auto can_make     (const Unit_type& type) const -> bool;
    [[nodiscard]] auto find_region  (const Unit_type& type, Tile_coordinate position) -> std::optional<int>;
    [[nodiscard]] auto has_room     (const Unit& carrier, const Unit& unit) const -> bool;
    [[nodiscard]] auto find_free_one(const Carrier& carrier, const Unit& unit) const -> unit_id_t;
    void collect_shores       (const Unit& unit, const Unit_type& ship, Tile_coordinate place, std::vector<Shore>& out_shores);
    void collect_region_cities(const Unit& unit, Tile_coordinate place, std::vector<Tile_coordinate>& out_cities);
    void collect_departures   (const Unit& unit, const Carrier& carrier, std::vector<Tile_coordinate>& out_places); // of an aircraft

    // These fill in the hexes and the carrier, and return the obstacle
    [[nodiscard]] auto plan_ship     (const Unit& unit, const Carrier& carrier, Tile_coordinate target, Carrier_option& option) -> Carrier_obstacle;
    [[nodiscard]] auto plan_air      (const Unit& unit, const Carrier& carrier, Tile_coordinate target, Carrier_option& option) -> Carrier_obstacle;
    [[nodiscard]] auto plan_parachute(const Unit& unit, const Carrier& carrier, Tile_coordinate target, Carrier_option& option) -> Carrier_obstacle;

    const Tiles&      m_tiles;
    const Game_state* m_state     {nullptr};
    int               m_player    {0};
    int               m_technology{0};
    Region_map        m_regions;

    // Scratch
    std::vector<Shore>           m_shores_here;
    std::vector<Shore>           m_shores_there;
    std::vector<Tile_coordinate> m_departures;
    std::vector<Tile_coordinate> m_arrivals;
    std::vector<Tile_coordinate> m_path;
    Return_map                   m_flight;
    Return_map                   m_flight_back;
};

} // namespace hextiles
