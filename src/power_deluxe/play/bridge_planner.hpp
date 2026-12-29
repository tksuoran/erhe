#pragma once

#include "coordinate.hpp"
#include "delay_valuation.hpp"
#include "goal_costs.hpp"
#include "types.hpp"

#include <optional>
#include <vector>

namespace power_deluxe {

class Game_state;
class Tiles;

// Bridges one behind the other from a bank to the next one
class Bridge_project
{
public:
    double                       value{0.0}; // worth times the turns saved
    Tile_coordinate              bank;       // on the side from where the units come; the first bridge needs an end there
    std::vector<Tile_coordinate> hexes;      // of the bridges, the one at the bank first
};

// Where a bridge shortens the ways of heavy land units to their goals, or opens one (doc/power_deluxe.md "Bot")
class Bridge_planner
{
public:
    explicit Bridge_planner(const Tiles& tiles);

    // Empty when no bridge helps. The state is of a Known_state.
    [[nodiscard]] auto find(const Game_state& state, int player, const Travelers& travelers) -> std::optional<Bridge_project>;

    // A bridge can be built in the explored hex, and units on foot can get into it
    [[nodiscard]] auto can_build_on(const Game_state& state, int player, Tile_coordinate position) const -> bool;

private:
    const Tiles&                 m_tiles;
    Goal_costs                   m_costs;         // over the terrain as it is
    Goal_costs                   m_bridged_costs; // where bridges can be built too
    std::vector<Tile_coordinate> m_path;          // scratch
};

} // namespace power_deluxe
