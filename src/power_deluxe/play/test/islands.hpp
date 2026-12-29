#pragma once

#include "game_fixture.hpp"

#include "map.hpp"
#include "rule_helpers.hpp"

#include <map>
#include <vector>

namespace power_deluxe::test {

// Land that a unit on foot can walk over, for the judgement of a game
class Islands
{
public:
    explicit Islands(const Map& map)
        : m_map{map}
    {
        std::vector<Tile_coordinate> open;
        map.for_each_tile(
            [this, &open](const Tile_coordinate start) -> void {
                if (!is_land(start) || m_labels.contains(start)) {
                    return;
                }
                const int label = m_count++;
                open.assign(1, start);
                m_labels[start] = label;
                while (!open.empty()) {
                    const Tile_coordinate position = open.back();
                    open.pop_back();
                    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
                        const Tile_coordinate neighbor = m_map.neighbor(position, direction);
                        if (is_land(neighbor) && m_labels.emplace(neighbor, label).second) {
                            open.push_back(neighbor);
                        }
                    }
                }
            }
        );
    }

    [[nodiscard]] auto find(const Tile_coordinate position) const -> int
    {
        const std::map<Tile_coordinate, int>::const_iterator i = m_labels.find(position);
        return (i != m_labels.end()) ? i->second : -1;
    }

private:
    [[nodiscard]] auto is_land(const Tile_coordinate position) const -> bool
    {
        return (get_terrain_type_at(get_tiles(), m_map, position).move_type_allow_mask & (1u << Movement_type::bit_light_ground)) != 0u;
    }

    const Map&                     m_map;
    std::map<Tile_coordinate, int> m_labels;
    int                            m_count{0};
};

} // namespace power_deluxe::test
