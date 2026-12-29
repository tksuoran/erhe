#pragma once

#include "coordinate.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace power_deluxe {

class Game_state;
class Map;
class Tiles;
class Unit;

class Travel_seed
{
public:
    Tile_coordinate hex;
    int             cost{0};
};

// Where a search can stop: in the first hex that is so near to the target
class Travel_goal
{
public:
    Tile_coordinate target;
    int             distance{0};
};

enum class Travel_direction : unsigned int {
    from_seeds = 0,
    to_seeds
};

// The neighbors of each hex of a map as indices, which a search needs often
class Hex_neighbors
{
public:
    void update(const Map& map); // does nothing while the size stays

    [[nodiscard]] auto get(std::size_t index) const -> std::span<const std::size_t>
    {
        return std::span<const std::size_t>{m_indices}.subspan(index * static_cast<std::size_t>(direction_count), static_cast<std::size_t>(direction_count));
    }

private:
    int                      m_width {0};
    int                      m_height{0};
    std::vector<std::size_t> m_indices;
};

// One byte for each hex, not 0 where a search does not go
using Closed_hexes = std::vector<uint8_t>;

// Of entering a hex with all move points in normal mode
class Travel_cost
{
public:
    bool can_enter{false}; // not where the terrain could destroy the unit, or where nobody has been
    int  time     {0};
    int  damage   {0};     // what the hit points count that the terrain can take
};

using Travel_costs = std::vector<Travel_cost>; // of each hex

// Clears and fills out_costs. The state is of a Known_state. Only the player, the type, the hit points and the terrain defense of the unit count.
void find_travel_costs(const Tiles& tiles, const Game_state& state, const Unit& unit, Travel_costs& out_costs);

// Where the unit is, with the part of the turn that is over
[[nodiscard]] auto make_travel_start(const Tiles& tiles, const Unit& unit) -> Travel_seed;

// The best ways of a type of unit between all known hexes and some seeds, each with a cost of its own (doc/power_deluxe.md "Transport").
// A seed counts also where the unit could not be.
class Travel_field
{
public:
    static constexpr int turn_cost = 8400; // all numbers of move points divide it
    static constexpr int no_way     = std::numeric_limits<int>::max();

    // Returns the hex in which it stopped for the goal; what lies behind that one is not searched then
    auto run(
        const Map&                   map,
        const Hex_neighbors&         neighbors,
        const Travel_costs&          entering,
        Travel_direction             direction,
        std::span<const Travel_seed> seeds,
        const Closed_hexes&          closed_hexes,
        std::optional<Travel_goal>   goal = {}
    ) -> std::optional<Tile_coordinate>;

    [[nodiscard]] auto get_cost      (Tile_coordinate position) const -> int; // no_way without one
    [[nodiscard]] auto get_step_count(Tile_coordinate position) const -> int; // only with a way, as the next ones
    [[nodiscard]] auto get_seed      (Tile_coordinate position) const -> Tile_coordinate;

    // Clears and fills out_path: the hexes from the seed to the position, or from the position to the seed, without the first one
    void get_path(Tile_coordinate position, std::vector<Tile_coordinate>& out_path) const;

private:
    [[nodiscard]] auto get_index   (Tile_coordinate position) const -> std::size_t;
    [[nodiscard]] auto get_position(std::size_t index) const -> Tile_coordinate;

    Travel_direction         m_direction{Travel_direction::from_seeds};
    std::size_t              m_width    {0};
    std::vector<int>         m_costs;
    std::vector<int>         m_times;      // the costs without damage
    std::vector<std::size_t> m_previous;   // toward the seed, itself for a seed
    std::vector<int>         m_step_counts;
    std::vector<std::pair<int, std::size_t>> m_queue; // scratch, a heap with the lowest cost first
};

} // namespace power_deluxe
