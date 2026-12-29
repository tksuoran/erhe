#pragma once

#include "coordinate.hpp"
#include "danger_map.hpp"
#include "game_state.hpp"
#include "path_search.hpp"
#include "travel_field.hpp"
#include "types.hpp"

#include <array>
#include <cstddef>
#include <deque>
#include <optional>
#include <span>
#include <vector>

namespace power_deluxe {

class Enemy_memory;
class Tiles;
struct Unit_type;

enum class Transport_way : unsigned int {
    by_ship = 0,
    by_air,      // from an own city to a city, own or without an owner
    by_parachute // from an own city to any hex: units with parachutes, or any cargo of an aircraft that unloads anywhere (rule R26)
};

constexpr std::size_t transport_way_count = 3;

// What closes a way; a later one is nearer to a way
enum class Transport_obstacle : unsigned int {
    none = 0,
    no_units,
    target_unknown,
    target_terrain,   // a unit can not enter the target
    no_parachute,     // of one of the units
    aboard_another,   // a unit is aboard a carrier that may not be used
    not_cargo,        // no type of carrier takes all of the units
    no_carrier,       // such a type exists, and none that may be used
    no_shore_here,    // no place where all of the units come to a ship
    no_city_here,     // of the player, that all of the units come to
    no_shore_there,   // no place to land that leads to the target
    no_city_there,    // that leads to the target
    no_connection,    // that is known, from here to there
    no_way_for_carrier, // to the place to load
    not_enough_fuel,
    too_dangerous     // there is a way; the plan has its values
};

[[nodiscard]] auto c_str(Transport_way way) -> const char*;
[[nodiscard]] auto c_str(Transport_obstacle obstacle) -> const char*;

// One that may be used: an own unit, or one that a city would have to make
class Transport_carrier
{
public:
    unit_id_t       unit  {no_unit_id};
    unit_t          type  {0};
    Tile_coordinate city;     // without a unit: where it is made
    int             turns{0}; // until it is made
};

class Transport_request
{
public:
    std::span<const Unit>              units;    // of the player, in the order in which they go; also ones that are not made yet
    Tile_coordinate                    target;   // the units go next to it when an enemy is there
    std::span<const Transport_carrier> carriers;
    double                             max_risk{0.5};
    std::optional<Tile_coordinate>     load_hex; // the only one that counts, when there is one
};

class Transport_plan
{
public:
    Transport_way      way     {Transport_way::by_ship};
    Transport_obstacle obstacle{Transport_obstacle::none};
    Transport_carrier  carrier;

    // Without an obstacle, or when it is too dangerous
    Tile_coordinate    load_hex;          // of the carrier
    Tile_coordinate    unload_hex;        // of the carrier
    Tile_coordinate    landing_hex;       // of the first unit, next to unload_hex
    int                units_per_trip{0}; // how many of the units the first trip takes
    int                trip_count    {0};
    int                landing_turns{0}; // until the last unit is ashore; 1 is this turn
    int                first_turns   {0}; // until the first unit is at the target
    int                turns         {0}; // until the last one is, when none has to wait for another one on land
    double             risk          {0.0}; // the chance to lose the carrier on a trip, or the first unit where it lands; the higher one
    int                carrier_damage{0}; // the most that the terrain can do to the carrier on a trip
    int                unit_damage   {0}; // and to the first unit after it has landed
    bool               can_return    {true}; // false only for a ship without any port in its water
};

using Transport_plans = std::array<Transport_plan, transport_way_count>; // by Transport_way

// The one without an obstacle that has the fewest turns, and then the least risk; nullptr when all are closed
[[nodiscard]] auto find_best(const Transport_plans& plans) -> const Transport_plan*;

// Ways of units to a target with the help of carriers, by what the player knows (doc/power_deluxe.md "Transport"). It keeps its searches while
// the turn, the enemies, the own cities and the known terrain stay the same.
class Transport_planner
{
public:
    explicit Transport_planner(const Tiles& tiles);

    // After each change of the state, which is of a Known_state. Both have to stay until the next update().
    void update(const Game_state& state, int player, const Enemy_memory& enemies);

    // Clears and fills out_carriers: the own ones that are free, or the one that has units aboard already, and all that the cities can make
    void find_carriers(std::span<const Unit> units, std::vector<Transport_carrier>& out_carriers) const;

    [[nodiscard]] auto plan    (const Transport_request& request, Transport_way way) -> Transport_plan;
    [[nodiscard]] auto plan_all(const Transport_request& request) -> Transport_plans;

    // For a transport in progress; these look at where the own units are now
    class Place
    {
    public:
        bool has_way {false}; // the hex can be reached at all, whoever stands in the way
        bool is_there{false};
    };

    [[nodiscard]] auto get_state   () const -> const Game_state&;
    [[nodiscard]] auto get_revision() const -> int; // another one when the searches are made anew, so that a way can be old

    // The way to the free hex that is nearest to the target, or to one next to the carrier that loads in load_hex; an empty one when the unit stands there
    [[nodiscard]] auto find_way_to_target(const Unit& unit, Tile_coordinate target, std::vector<Tile_coordinate>& out_path) -> Place;
    [[nodiscard]] auto find_way_to_load  (const Unit& unit, Tile_coordinate load_hex, std::vector<Tile_coordinate>& out_path) -> Place;

    // To where the carrier sets the units down that it has aboard; mates have landed and can go on
    [[nodiscard]] auto find_way_to_unload(
        const Unit&                   carrier,
        std::span<const Unit>         units,
        Tile_coordinate               target,
        double                        max_risk,
        std::span<const unit_id_t>    mates,
        Tile_coordinate               planned_hex, // of the last plan
        std::vector<Tile_coordinate>& out_path
    ) -> Transport_obstacle;

    // The best hex next to the carrier, as it is now; empty when all are taken or too dangerous
    [[nodiscard]] auto find_landing(const Unit& carrier, const Unit& unit, Tile_coordinate target, double max_risk) -> std::optional<Tile_coordinate>;

    [[nodiscard]] auto find_way_of_carrier(const Unit& carrier, Tile_coordinate hex, double max_risk, std::vector<Tile_coordinate>& out_path) -> Transport_obstacle;
    [[nodiscard]] auto find_way_home      (const Unit& carrier, std::vector<Tile_coordinate>& out_path) -> bool; // to fuel
    [[nodiscard]] auto get_steps_home     (const Unit& carrier, Tile_coordinate from) -> std::optional<int>;
    [[nodiscard]] auto get_flight_fuel    (const Unit& aircraft, Tile_coordinate landing, Tile_coordinate target) -> std::optional<int>; // to the target and back to the ship or a city
    [[nodiscard]] auto is_open            (const Unit& unit, Tile_coordinate position) const -> bool; // it could stay there
    [[nodiscard]] auto has_enemy          (Tile_coordinate position) const -> bool;

    void close_hex(Tile_coordinate position); // in this turn, since the host refused a command there

private:
    using Costs = std::vector<int>; // of each hex, Travel_field::no_way where there is none

    class Cached_field
    {
    public:
        std::vector<int> key;
        Travel_field     field;
    };

    class Cached_costs
    {
    public:
        std::vector<int> key;
        Costs            costs;
    };

    class Cached_entering
    {
    public:
        std::vector<int> key;
        Travel_costs     costs;
    };

    class Cached_path
    {
    public:
        std::vector<int>             key;
        std::vector<Tile_coordinate> path;
    };

    class Cached_closed
    {
    public:
        std::vector<int> key;
        Closed_hexes     hexes;
    };

    class Cached_home
    {
    public:
        std::vector<int> key;
        bool             has_place{false};
        Return_map       map;
    };

    // A carrier of the request, or all that the cities can make of one type
    class Carrier_case
    {
    public:
        Unit                     unit; // where it starts
        bool                     is_made{false};
        std::vector<Travel_seed> starts;
    };

    class Passenger
    {
    public:
        Unit unit;
        int  turn{1}; // in which it is ready to be loaded, and then the one in which it was
    };

    class Choice
    {
    public:
        Transport_obstacle obstacle{Transport_obstacle::none};
        Tile_coordinate    load_hex;
        Tile_coordinate    unload_hex;
    };

    enum class Unload_places : unsigned int {
        by_unit = 0, // with a parachute everywhere
        cities,
        anywhere     // the carrier sets every unit down everywhere (rule R26)
    };

    [[nodiscard]] auto get_index (Tile_coordinate position) const -> std::size_t;
    [[nodiscard]] auto get_hex   (std::size_t index) const -> Tile_coordinate;
    [[nodiscard]] auto is_ship   (const Unit_type& type) const -> bool;
    [[nodiscard]] auto can_take  (const Unit_type& carrier, const Unit& unit) const -> bool;
    [[nodiscard]] auto is_own_city(Tile_coordinate position) const -> bool;
    [[nodiscard]] auto can_load_in(const Unit_type& carrier, Tile_coordinate position) const -> bool;

    // Cached searches. A level is a risk in thousandths; with any_risk the danger closes nothing.
    static constexpr int any_risk = 2000;
    [[nodiscard]] static auto get_level(double max_risk) -> int;
    [[nodiscard]] auto get_way_level(double max_risk, const Unit& carrier) -> int; // not less than where it is now, so that it can leave
    [[nodiscard]] auto get_closed   (unit_t type, int level) -> const Closed_hexes&;
    [[nodiscard]] auto get_ways_from(const Unit& unit, int level) -> const Travel_field&;
    [[nodiscard]] auto get_ways_to  (const Unit& unit, Tile_coordinate target) -> const Travel_field&;
    [[nodiscard]] auto get_entering (const Unit& unit) -> const Travel_costs&;
    [[nodiscard]] auto can_enter    (const Unit& unit, Tile_coordinate position) -> bool;
    [[nodiscard]] static auto get_cost(const Travel_cost& cost) -> int; // no_way where the unit can not enter
    [[nodiscard]] auto get_home     (const Unit& carrier) -> const Cached_home&;
    [[nodiscard]] auto get_gathering(std::span<const Unit> units) -> const Costs&; // until all of them are next to a hex
    [[nodiscard]] auto get_landing  (const Unit& carrier, std::span<const Unit> units, Tile_coordinate target, Unload_places places, int level) -> const Costs&;

    // Seeds of m_seeds: the hexes next to the one where the carrier loads
    void collect_load_places(const Unit& unit, Tile_coordinate load_hex);

    // From where a unit is set down: the least of entering a hex next to the carrier and of the way from there
    void add_landing(
        const Unit&                unit,
        Tile_coordinate            target,
        Unload_places              places,
        bool                       is_from_aircraft,
        int                        level,
        std::span<const unit_id_t> mates,
        Costs&                     out_costs
    );

    [[nodiscard]] auto find_place     (const Unit& unit, const Travel_field& ways, std::vector<Tile_coordinate>& out_path) -> Place;
    [[nodiscard]] auto check_request  (const Transport_request& request, Transport_way way) -> Transport_obstacle;
    [[nodiscard]] auto plan_case      (const Transport_request& request, Transport_way way, Carrier_case& carrier, int level) -> Transport_plan;
    [[nodiscard]] auto choose_by_ship (const Transport_request& request, const Carrier_case& carrier, int level) -> Choice;
    [[nodiscard]] auto choose_by_air  (const Transport_request& request, Transport_way way, const Carrier_case& carrier, int level) -> Choice;
    [[nodiscard]] auto get_carrier_ways(const Carrier_case& carrier, int level) -> const Travel_field&;
    [[nodiscard]] auto measure        (const Transport_request& request, Carrier_case& carrier, int level, Transport_plan& plan) -> bool; // false when the fuel is too little
    [[nodiscard]] auto find_landing_hex(const Unit& unit, Tile_coordinate unload_hex, Tile_coordinate target, int level, std::span<const unit_id_t> own_places) -> std::optional<Tile_coordinate>;

    // Of measure(): the carrier goes on in time, with the fuel to come back
    [[nodiscard]] auto travel(Unit& carrier, int& turn, int& loading_count, Tile_coordinate goal, int spare_fuel, int level) -> bool;
    void               rest  (Unit& carrier, int& turn, int& loading_count);

    [[nodiscard]] auto get_terrain_risk(const Unit& unit, std::span<const Tile_coordinate> path) -> double;
    void               find_last_way   (const Unit& unit, Tile_coordinate target, std::vector<Tile_coordinate>& out_path);
    void               fill_own_blocks (const Unit& unit, Closed_hexes& closed_hexes) const;

    const Tiles&        m_tiles;
    const Game_state*   m_state  {nullptr};
    const Enemy_memory* m_enemies{nullptr};
    int                 m_player {0};

    // What the searches were made for
    std::vector<int> m_signature;
    std::vector<int> m_new_signature; // scratch
    Known_terrain    m_terrain;
    int              m_revision{0};

    // Of the last update(), for each hex
    std::vector<uint8_t>         m_enemy_hexes;
    std::vector<uint8_t>         m_own_masks;  // battle types
    std::vector<uint8_t>         m_own_counts;
    std::vector<uint8_t>         m_city_hexes; // with an own city
    std::vector<Tile_coordinate> m_own_cities;
    std::vector<Tile_coordinate> m_refused_hexes;

    Danger_map    m_dangers;
    Hex_neighbors m_neighbors;

    // Of each the first ones are in use; the others keep their memory
    std::deque<Cached_field>    m_fields;
    std::deque<Cached_costs>    m_costs;
    std::deque<Cached_path>     m_paths;
    std::deque<Cached_entering> m_entering;
    std::deque<Cached_closed>   m_closed;
    std::deque<Cached_home>     m_homes;
    std::size_t                 m_field_count   {0};
    std::size_t                 m_cost_count    {0};
    std::size_t                 m_path_count    {0};
    std::size_t                 m_entering_count{0};
    std::size_t                 m_closed_count  {0};
    std::size_t                 m_home_count    {0};

    // Scratch
    std::vector<int>             m_key;
    Travel_field                 m_field;
    Closed_hexes                 m_closed_hexes;
    Costs                        m_landing;
    Costs                        m_unit_costs;
    std::vector<Travel_seed>     m_seeds;
    std::vector<unit_t>          m_types;
    std::vector<unit_id_t>       m_ids;
    std::vector<Unit>            m_waiting;
    std::vector<Passenger>       m_passengers;
    std::vector<Passenger>       m_trip;
    std::vector<Tile_coordinate> m_path;
    std::vector<Tile_coordinate> m_carrier_path;
    std::vector<double>          m_chances;
    std::vector<std::pair<int, Tile_coordinate>> m_departures;
    Carrier_case                 m_case;
};

} // namespace power_deluxe
