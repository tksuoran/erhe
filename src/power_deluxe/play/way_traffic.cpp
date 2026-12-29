#include "way_traffic.hpp"

#include "game_state.hpp"
#include "tiles.hpp"

#include <algorithm>

namespace power_deluxe {

namespace {

constexpr uint32_t walking = 1u << Movement_type::bit_light_ground;

}

Way_traffic::Way_traffic(const Tiles& tiles)
    : m_tiles{tiles}
{
}

auto Way_traffic::get_index(const Tile_coordinate position) const -> std::size_t
{
    return static_cast<std::size_t>(position.x) + (static_cast<std::size_t>(position.y) * m_width);
}

void Way_traffic::start(const Game_state& state, const int player, const Travelers& travelers, const std::span<const Tile_coordinate> homes)
{
    const Map&           map   = state.map;
    const Known_terrain& known = state.known_terrain[static_cast<std::size_t>(player)];
    const auto make_entry_cost = [this, &map](const uint32_t move_type_bits) {
        return [this, &map, move_type_bits](const Tile_coordinate position) -> int {
            const Terrain_type& terrain = get_terrain_type_at(m_tiles, map, position);
            return ((terrain.move_type_allow_mask & move_type_bits) != 0u) ? terrain.move_cost : Goal_costs::no_way;
        };
    };
    m_width = static_cast<std::size_t>(map.width());
    m_traffic.assign(m_width * static_cast<std::size_t>(map.height()), 0.0);
    m_costs.clear();
    m_goal_costs.update(map, known, travelers.goals, make_entry_cost(walking));
    m_home_costs.update(map, known, homes,           make_entry_cost(walking));
    for (const Traveler& unit : travelers.units) {
        Goal_costs& costs = m_costs[unit.move_type_bits];
        if (costs.is_empty()) {
            costs.update(map, known, travelers.goals, make_entry_cost(unit.move_type_bits));
        }
        if (costs.get(unit.location) == Goal_costs::no_way) {
            continue;
        }
        costs.get_path(map, unit.location, make_entry_cost(unit.move_type_bits), m_path);
        for (const Tile_coordinate position : m_path) {
            m_traffic[get_index(position)] += unit.worth / static_cast<double>(unit.move_points);
        }
    }
}

auto Way_traffic::get_value(const Tile_coordinate position, const int saved_move_points) const -> double
{
    const double traffic = m_traffic[get_index(position)];
    if ((traffic <= 0.0) || (saved_move_points <= 0)) {
        return 0.0;
    }
    const int goal_cost = m_goal_costs.get(position);
    const int home_cost = m_home_costs.get(position);
    if ((goal_cost == Goal_costs::no_way) || (home_cost == Goal_costs::no_way) || ((goal_cost + home_cost) == 0)) {
        return 0.0;
    }
    // The enemies take the same ways, the more the nearer they have it
    const double own_share = static_cast<double>(goal_cost - home_cost) / static_cast<double>(goal_cost + home_cost);
    return traffic * static_cast<double>(saved_move_points) * std::max(0.0, own_share);
}

auto Way_traffic::is_nearer_to_home(const Tile_coordinate position) const -> bool
{
    const int goal_cost = m_goal_costs.get(position);
    const int home_cost = m_home_costs.get(position);
    return (home_cost != Goal_costs::no_way) && ((goal_cost == Goal_costs::no_way) || (home_cost < goal_cost));
}

} // namespace power_deluxe
