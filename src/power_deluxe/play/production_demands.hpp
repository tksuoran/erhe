#pragma once

#include "bot_settings.hpp"
#include "building.hpp"
#include "coordinate.hpp"
#include "types.hpp"
#include "unit_type.hpp"

#include <cstddef>
#include <optional>
#include <vector>

namespace power_deluxe {

class Game_state;
class Region_map;
class Tiles;
class Unit;
struct Unit_type;

// What kind of type fills a demand, and which products already fill it; the more specific ones first
enum class Demand_need : unsigned int {
    type = 0,  // exactly Production_demand::type
    builder,   // builds Production_demand::building
    siege_gun, // fires at cities from a distance
    ship,      // a ship without cargo space
    defender,  // strikes from inside a city
    capturer,  // takes cities
    ground,    // any land unit; Production_demand::type is the one to make
    counter    // any type that fights
};

// Which plan of the bot states a demand; for the reports and for B4
enum class Demand_source : unsigned int {
    defense = 0,
    transport,
    capture,
    explore,
    building,
    siege,
    scout,
    other
};

// Whether a city may give up progress for the demand (rule R6)
enum class Demand_change : unsigned int {
    without_loss = 0,
    at_once
};

// Units that a plan of the bot wants (doc/power_deluxe.md "Bot")
class Production_demand
{
public:
    Demand_need                    need    {Demand_need::type};
    unit_t                         type    {Unit_none};     // with Demand_need::type the one, with other needs the preferred one
    Building                       building{Building::none}; // with Demand_need::builder
    int                            count   {1};             // more than the own units that fill it already
    std::optional<Tile_coordinate> place;                   // where the units are wanted; the way there counts and has to exist
    double                         priority{0.0};           // the higher one is filled first
    unit_id_t                      city    {no_unit_id};    // only this city fills it
    std::optional<std::size_t>     land;                    // only cities on this land of the caller fill it
    Demand_change                  change  {Demand_change::without_loss};
    Demand_source                  source  {Demand_source::other};
};

// The type that a city makes for a demand, from the plans of the bot
class IProduction_chooser
{
public:
    virtual ~IProduction_chooser() noexcept = default;

    // Unit_none when the city can not fill the demand
    [[nodiscard]] virtual auto choose (const Unit& city, const Production_demand& demand) -> unit_t = 0;
    [[nodiscard]] virtual auto accepts(const Unit& city, const Production_demand& demand) -> bool   = 0; // the constraints of the caller, such as land
};

// A city and the demand that it fills
class Demand_assignment
{
public:
    unit_id_t   city  {no_unit_id};
    std::size_t demand{0};
    unit_t      type  {Unit_none};
    int         turns {0};     // until the unit is made and at the place
    bool        is_new{false}; // the city changes its product for it
};

// The production plan of a bot: the demands of its plans, and the cities that fill them
class Production_demands
{
public:
    void clear();
    void add  (const Production_demand& demand);

    // Cities that make what a demand needs keep it; then each demand, the highest priority first, takes the free city that fills it soonest
    void fill(const Tiles& tiles, const Game_state& state, int player, Region_map& regions, IProduction_chooser& chooser, Gun_use_policy gun_use);

    [[nodiscard]] auto get_demands    () const -> const std::vector<Production_demand>&;
    [[nodiscard]] auto get_assignments() const -> const std::vector<Demand_assignment>&;
    [[nodiscard]] auto find_assignment(unit_id_t city) const -> const Demand_assignment*; // nullptr for a city that no demand took
    [[nodiscard]] auto count_filling  (std::size_t demand) const -> int;                  // cities that make units for it

private:
    [[nodiscard]] auto get_turns(
        const Tiles& tiles, const Game_state& state, int player, Region_map& regions, const Unit& city, const Production_demand& demand, unit_t type
    ) const -> std::optional<int>;

    std::vector<Production_demand> m_demands;
    std::vector<Demand_assignment> m_assignments;

    // Scratch
    std::vector<std::size_t>       m_order;       // of the demands, by priority
    std::vector<const Unit*>       m_cities;
    std::vector<Demand_assignment> m_candidates;
};

// A type that fills the need of the demand
[[nodiscard]] auto serves_demand(const Tiles& tiles, unit_t type, const Production_demand& demand, Gun_use_policy gun_use) -> bool;

// Fires at cities from a distance and takes more from them than from units
[[nodiscard]] auto is_siege_gun(const Unit_type& unit_type) -> bool;

// How well a type scouts: the hexes it sees and the square of the hexes it moves in a turn, for its production time; 0 for a type
// that makes no scout (doc/power_deluxe.md "Bot")
[[nodiscard]] auto get_scout_score(const Unit_type& unit_type) -> double;

// The type that the technology of the player allows with the best get_scout_score(); Unit_none for none
[[nodiscard]] auto choose_scout_type(const Tiles& tiles, const Game_state& state, int player) -> unit_t;

// The siege gun that the city makes that takes the most from a city for its production time; Unit_none for none
[[nodiscard]] auto choose_siege_gun(const Tiles& tiles, const Game_state& state, int player, const Unit& city) -> unit_t;

} // namespace power_deluxe
