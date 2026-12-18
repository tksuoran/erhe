#include "path_search.hpp"

#include "game_state.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <queue>
#include <utility>

namespace hextiles {

namespace {

constexpr uint64_t unreached = std::numeric_limits<uint64_t>::max();
constexpr uint64_t step_base = 1u << 15; // a cost is move points, and then steps to choose among equal ways

static_assert(Map::max_tile_count < static_cast<int>(step_base));

class Path_search
{
public:
    Path_search(const Tiles& tiles, const Game_state& state, const Unit& unit)
        : m_tiles    {tiles}
        , m_state    {state}
        , m_unit     {unit}
        , m_unit_type{tiles.get_unit_type(unit.type)}
        , m_blocked  (static_cast<std::size_t>(state.map.width()) * static_cast<std::size_t>(state.map.height()), false)
    {
        for (const Unit& other : state.units) {
            if ((other.carrier != no_unit_id) || (other.id == unit.id)) {
                continue;
            }
            const bool is_in_the_way =
                (other.player != unit.player) ||
                (has_own_city(tiles, state, unit.player, other.location)
                    ? (count_hex_units(state, other.location) >= own_city_stack_limit)
                    : (tiles.get_unit_type(other.type).battle_type == m_unit_type.battle_type));
            if (is_in_the_way) {
                m_blocked[get_index(other.location)] = true;
            }
        }
    }

    [[nodiscard]] auto get_index(const Tile_coordinate position) const -> std::size_t
    {
        return static_cast<std::size_t>(position.x) + (static_cast<std::size_t>(position.y) * static_cast<std::size_t>(m_state.map.width()));
    }

    // 0 when the unit can not enter the terrain
    [[nodiscard]] auto get_cost(const Tile_coordinate position) const -> uint64_t
    {
        if (!m_state.known_terrain[m_unit.player].is_known(position)) {
            return 0;
        }
        const Terrain_type& terrain = get_terrain_type_at(m_tiles, m_state.map, position);
        if ((terrain.move_type_allow_mask & m_unit_type.move_type_bits) == 0u) {
            return 0;
        }
        const int move_cost = is_aircraft(m_unit_type) ? 1 : terrain.move_cost;
        return (move_cost <= m_unit_type.move_points[0]) ? ((static_cast<uint64_t>(move_cost) * step_base) + 1) : 0;
    }

    // Another unit of the player can leave the target before the unit arrives, so only its terrain counts
    [[nodiscard]] auto run(const Tile_coordinate target, std::vector<Tile_coordinate>& out_path) -> Path_result
    {
        using Entry = std::pair<uint64_t, std::size_t>; // cost, index

        const std::size_t                                                   width        = static_cast<std::size_t>(m_state.map.width());
        const std::size_t                                                   start_index  = get_index(m_unit.location);
        const std::size_t                                                   target_index = get_index(target);
        std::vector<uint64_t>                                               costs(m_blocked.size(), unreached);
        std::vector<std::size_t>                                            previous(m_blocked.size(), start_index);
        std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
        costs[start_index] = 0;
        queue.push(Entry{0, start_index});
        while (!queue.empty()) {
            const Entry entry = queue.top();
            queue.pop();
            if (entry.second == target_index) {
                break;
            }
            if (entry.first > costs[entry.second]) {
                continue;
            }
            const Tile_coordinate position = get_position(entry.second, width);
            for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
                const Tile_coordinate neighbor = m_state.map.neighbor(position, direction);
                const std::size_t     index    = get_index(neighbor);
                const uint64_t        cost     = get_cost(neighbor);
                if ((cost == 0) || (m_blocked[index] && (index != target_index)) || ((entry.first + cost) >= costs[index])) {
                    continue;
                }
                costs   [index] = entry.first + cost;
                previous[index] = entry.second;
                queue.push(Entry{costs[index], index});
            }
        }
        if (costs[target_index] == unreached) {
            return Path_result::no_way;
        }
        for (std::size_t index = target_index; index != start_index; index = previous[index]) {
            out_path.push_back(get_position(index, width));
        }
        std::reverse(out_path.begin(), out_path.end());
        return Path_result::ok;
    }

private:
    [[nodiscard]] static auto get_position(const std::size_t index, const std::size_t width) -> Tile_coordinate
    {
        return Tile_coordinate{static_cast<coordinate_t>(index % width), static_cast<coordinate_t>(index / width)};
    }

    const Tiles&      m_tiles;
    const Game_state& m_state;
    const Unit&       m_unit;
    const Unit_type&  m_unit_type;
    std::vector<bool> m_blocked; // hexes with a unit that is in the way
};

}

auto c_str(const Path_result result) -> const char*
{
    switch (result) {
        case Path_result::ok:               return "OK";
        case Path_result::already_there:    return "The unit is there already";
        case Path_result::target_not_known: return "The target is not explored";
        case Path_result::enemy_in_target:  return "An enemy is in the target";
        case Path_result::no_way:           return "There is no way to the target";
        default:                            return "?";
    }
}

auto find_path(
    const Tiles&                  tiles,
    const Game_state&             state,
    const Unit&                   unit,
    const Tile_coordinate         target,
    std::vector<Tile_coordinate>& out_path
) -> Path_result
{
    out_path.clear();
    if (unit.location == target) {
        return Path_result::already_there;
    }
    if (!state.known_terrain[unit.player].is_known(target)) {
        return Path_result::target_not_known;
    }
    const bool has_enemy = std::any_of(
        state.units.begin(),
        state.units.end(),
        [&unit, target](const Unit& other) -> bool { return (other.player != unit.player) && (other.location == target); }
    );
    if (has_enemy) {
        return Path_result::enemy_in_target;
    }
    Path_search search{tiles, state, unit};
    return search.run(target, out_path);
}

} // namespace hextiles
