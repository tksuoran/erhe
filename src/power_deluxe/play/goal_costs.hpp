#pragma once

#include "coordinate.hpp"
#include "game_state.hpp"

#include <algorithm>
#include <cstddef>
#include <span>
#include <utility>
#include <vector>

namespace power_deluxe {

// What the way from each known hex to the nearest of some goals costs, whatever stands on it
class Goal_costs
{
public:
    static constexpr int no_way = -1;

    // get_cost(Tile_coordinate) is what entering a hex costs, or no_way
    template <typename F>
    void update(const Map& map, const Known_terrain& known, const std::span<const Tile_coordinate> goals, F&& get_cost)
    {
        m_width = static_cast<std::size_t>(map.width());
        m_costs.assign(m_width * static_cast<std::size_t>(map.height()), no_way);
        m_open.clear();
        for (const Tile_coordinate goal : goals) {
            m_costs[get_index(goal)] = 0;
            m_open.emplace_back(0, goal);
        }
        const auto is_later = [](const std::pair<int, Tile_coordinate>& lhs, const std::pair<int, Tile_coordinate>& rhs) -> bool { return lhs.first > rhs.first; };
        while (!m_open.empty()) {
            std::pop_heap(m_open.begin(), m_open.end(), is_later);
            const std::pair<int, Tile_coordinate> node = m_open.back();
            m_open.pop_back();
            if (node.first > m_costs[get_index(node.second)]) {
                continue;
            }
            // Backwards: going from a neighbor over a hex costs what entering the hex costs
            const int entry_cost = get_cost(node.second);
            if (entry_cost == no_way) {
                continue;
            }
            const int cost = node.first + entry_cost;
            for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
                const Tile_coordinate neighbor      = map.neighbor(node.second, direction);
                int&                  neighbor_cost = m_costs[get_index(neighbor)];
                if (known.is_known(neighbor) && ((neighbor_cost == no_way) || (cost < neighbor_cost))) {
                    neighbor_cost = cost;
                    m_open.emplace_back(cost, neighbor);
                    std::push_heap(m_open.begin(), m_open.end(), is_later);
                }
            }
        }
    }

    [[nodiscard]] auto is_empty() const -> bool
    {
        return m_costs.empty();
    }

    // Also of a hex that can be left and not entered
    [[nodiscard]] auto get(const Tile_coordinate position) const -> int
    {
        return m_costs[get_index(position)];
    }

    // Clears and fills out_path with the hexes after the position, the goal last; only for a hex that has a way
    template <typename F>
    void get_path(const Map& map, const Tile_coordinate position, F&& get_cost, std::vector<Tile_coordinate>& out_path) const
    {
        out_path.clear();
        Tile_coordinate location = position;
        while (get(location) > 0) {
            for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
                const Tile_coordinate neighbor = map.neighbor(location, direction);
                const int             rest     = get(neighbor);
                const int             entry    = (rest != no_way) ? get_cost(neighbor) : no_way;
                if ((entry != no_way) && ((rest + entry) == get(location))) {
                    location = neighbor;
                    break;
                }
            }
            out_path.push_back(location);
        }
    }

private:
    [[nodiscard]] auto get_index(const Tile_coordinate position) const -> std::size_t
    {
        return static_cast<std::size_t>(position.x) + (static_cast<std::size_t>(position.y) * m_width);
    }

    std::size_t                                  m_width{0};
    std::vector<int>                             m_costs;
    std::vector<std::pair<int, Tile_coordinate>> m_open; // scratch
};

} // namespace power_deluxe
