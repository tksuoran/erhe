#pragma once

#include "coordinate.hpp"
#include "delay_valuation.hpp"
#include "goal_costs.hpp"
#include "types.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <vector>

namespace power_deluxe {

class Game_state;
class Tiles;

// How much the land units of a player use each hex on their ways to the goals, for what a road is worth (doc/power_deluxe.md "Bot")
class Way_traffic
{
public:
    explicit Way_traffic(const Tiles& tiles);

    // The state is of a Known_state. Homes are the own cities.
    void start(const Game_state& state, int player, const Travelers& travelers, std::span<const Tile_coordinate> homes);

    // Worth times the turns saved when entering the hex costs less move points; most at home, and nothing where the goals are nearer
    [[nodiscard]] auto get_value(Tile_coordinate position, int saved_move_points) const -> double;

    [[nodiscard]] auto is_nearer_to_home(Tile_coordinate position) const -> bool;

private:
    [[nodiscard]] auto get_index(Tile_coordinate position) const -> std::size_t;

    const Tiles&                   m_tiles;
    std::size_t                    m_width{0};
    std::vector<double>            m_traffic; // worth for each move point
    std::map<uint32_t, Goal_costs> m_costs;   // by move type
    Goal_costs                     m_goal_costs;
    Goal_costs                     m_home_costs;
    std::vector<Tile_coordinate>   m_path;    // scratch
};

} // namespace power_deluxe
