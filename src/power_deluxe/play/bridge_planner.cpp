#include "bridge_planner.hpp"

#include "building.hpp"
#include "game_state.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <cstddef>

namespace power_deluxe {

namespace {

constexpr uint32_t    walking         = 1u << Movement_type::bit_light_ground;
constexpr uint32_t    heavy           = 1u << Movement_type::bit_heavy_ground;
constexpr int         building_cost   = 60;  // move points that a bridge has to save, so that ways do not go along a shore
constexpr std::size_t longest_project = 3;   // bridges
constexpr double      longest_delay   = 4.0; // turns, also for a way that is closed: a unit finds something else to do

}

Bridge_planner::Bridge_planner(const Tiles& tiles)
    : m_tiles{tiles}
{
}

auto Bridge_planner::can_build_on(const Game_state& state, const int player, const Tile_coordinate position) const -> bool
{
    const Terrain_type& terrain = get_terrain_type_at(m_tiles, state.map, position);
    return
        state.known_terrain[static_cast<std::size_t>(player)].is_known(position) &&
        ((terrain.flags & get_building_info(Building::bridge).terrain_flag) != 0u) && ((terrain.move_type_allow_mask & walking) != 0u);
}

auto Bridge_planner::find(const Game_state& state, const int player, const Travelers& travelers) -> std::optional<Bridge_project>
{
    const Map&           map        = state.map;
    const Known_terrain& known      = state.known_terrain[static_cast<std::size_t>(player)];
    const int            cost       = m_tiles.get_terrain_type(get_building_info(Building::bridge).terrain).move_cost;
    const auto           entry_cost = [this, &map](const Tile_coordinate position) -> int {
        const Terrain_type& terrain = get_terrain_type_at(m_tiles, map, position);
        return ((terrain.move_type_allow_mask & heavy) != 0u) ? terrain.move_cost : Goal_costs::no_way;
    };
    const auto bridged_entry_cost = [this, &state, &entry_cost, player, cost](const Tile_coordinate position) -> int {
        const int now = entry_cost(position);
        return ((now == Goal_costs::no_way) && can_build_on(state, player, position)) ? (cost + building_cost) : now;
    };
    m_costs        .update(map, known, travelers.goals, entry_cost);
    m_bridged_costs.update(map, known, travelers.goals, bridged_entry_cost);

    std::vector<Bridge_project> projects; // by the first bridge
    for (const Traveler& unit : travelers.units) {
        const int now     = m_costs        .get(unit.location);
        const int bridged = m_bridged_costs.get(unit.location);
        if ((unit.move_type_bits != heavy) || (bridged == Goal_costs::no_way) || (now == bridged)) {
            continue;
        }
        m_bridged_costs.get_path(map, unit.location, bridged_entry_cost, m_path);
        const auto is_new = [&entry_cost](const Tile_coordinate position) -> bool { return entry_cost(position) == Goal_costs::no_way; };
        const std::ptrdiff_t bridge_count = std::count_if(m_path.begin(), m_path.end(), is_new);
        const std::vector<Tile_coordinate>::const_iterator first = std::find_if(m_path.begin(), m_path.end(), is_new);
        const std::vector<Tile_coordinate>::const_iterator last  = std::find_if_not(first, m_path.cend(), is_new);
        if ((bridge_count > static_cast<std::ptrdiff_t>(longest_project)) || (bridge_count != (last - first))) {
            continue; // water after water
        }
        const double saved  = static_cast<double>(now - bridged + (static_cast<int>(bridge_count) * building_cost)) / static_cast<double>(unit.move_points);
        const double turns = (now == Goal_costs::no_way) ? longest_delay : std::min(longest_delay, saved);
        std::vector<Bridge_project>::iterator project = std::find_if(
            projects.begin(), projects.end(), [first](const Bridge_project& other) -> bool { return other.hexes.front() == *first; }
        );
        if (project == projects.end()) {
            const Tile_coordinate bank = (first == m_path.begin()) ? unit.location : *(first - 1);
            projects.push_back(Bridge_project{.bank = bank, .hexes = std::vector<Tile_coordinate>(first, last)});
            project = projects.end() - 1;
        }
        project->value += unit.worth * turns;
    }
    const std::vector<Bridge_project>::const_iterator best = std::max_element(
        projects.begin(), projects.end(), [](const Bridge_project& lhs, const Bridge_project& rhs) -> bool { return lhs.value < rhs.value; }
    );
    return (best != projects.end()) ? std::optional<Bridge_project>{*best} : std::nullopt;
}

} // namespace power_deluxe
