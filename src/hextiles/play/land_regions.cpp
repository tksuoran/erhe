#include "land_regions.hpp"

#include "enemy_memory.hpp"
#include "game_state.hpp"
#include "region_map.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <utility>

namespace hextiles {

namespace {

constexpr int      remembered_turns = 10; // an enemy that was seen earlier is no reason any more
constexpr int      closed           = 1 << 20;
constexpr double   shortest_gap     = 2.0; // unknown hexes
constexpr double   gap_per_water    = 2.5; // more of them where most of the known hexes are land
constexpr uint32_t light_ground     = 1u << Movement_type::bit_light_ground;

}

Land_regions::Land_regions(const Tiles& tiles)
    : m_tiles{tiles}
{
}

auto Land_regions::get_index(const Tile_coordinate position) const -> std::size_t
{
    return static_cast<std::size_t>(position.x) + (static_cast<std::size_t>(position.y) * static_cast<std::size_t>(m_state->map.width()));
}

auto Land_regions::get_regions() const -> const std::vector<Land_region>&
{
    return m_regions;
}

auto Land_regions::find(const Tile_coordinate position) const -> std::optional<std::size_t>
{
    const int label = m_labels[get_index(position)];
    return (label >= 0) ? std::optional<std::size_t>{static_cast<std::size_t>(label)} : std::nullopt;
}

auto Land_regions::find_nearby(const Tile_coordinate position) const -> std::optional<std::size_t>
{
    std::optional<std::size_t> region = find(position);
    for (direction_t direction = direction_first; !region.has_value() && (direction <= direction_last); ++direction) {
        region = find(m_state->map.neighbor(position, direction));
    }
    return region;
}

auto Land_regions::is_overseas(const std::size_t source, const std::size_t region) const -> bool
{
    if ((source == region) || m_gaps[source].empty()) {
        return false;
    }
    return static_cast<double>(m_gaps[source][region]) >= (shortest_gap + (gap_per_water / std::max(0.1, 1.0 - m_land_share)));
}

// By the number of unknown hexes on the way
void Land_regions::find_gaps(const Game_state& state, const int player, const std::size_t source, std::vector<int>& out_gaps)
{
    const Known_terrain& known     = state.known_terrain[static_cast<std::size_t>(player)];
    const std::size_t    hex_count = m_labels.size();
    const std::size_t    width     = static_cast<std::size_t>(state.map.width());
    out_gaps  .assign(m_regions.size(), closed);
    m_hex_gaps.assign(hex_count, closed);
    m_open.clear();
    for (std::size_t index = 0; index < hex_count; ++index) {
        if (m_labels[index] == static_cast<int>(source)) {
            m_hex_gaps[index] = 0;
            m_open.push_back(index);
        }
    }
    for (int gap = 0; !m_open.empty(); ++gap) {
        m_next.clear();
        while (!m_open.empty()) {
            const std::size_t index = m_open.back();
            m_open.pop_back();
            for (const std::size_t neighbor : m_neighbors.get(index)) {
                const bool is_land    = m_labels[neighbor] >= 0;
                const bool is_unknown = !is_land && !known.is_known(Tile_coordinate{static_cast<coordinate_t>(neighbor % width), static_cast<coordinate_t>(neighbor / width)});
                if ((!is_land && !is_unknown) || (m_hex_gaps[neighbor] <= (gap + (is_unknown ? 1 : 0)))) {
                    continue;
                }
                m_hex_gaps[neighbor] = gap + (is_unknown ? 1 : 0);
                if (is_land) {
                    int& region_gap = out_gaps[static_cast<std::size_t>(m_labels[neighbor])];
                    region_gap = std::min(region_gap, gap);
                }
                (is_unknown ? m_next : m_open).push_back(neighbor);
            }
        }
        std::swap(m_open, m_next);
    }
}

void Land_regions::update(const Game_state& state, const int player, const Enemy_memory& enemies, Region_map& regions)
{
    m_state = &state;
    m_regions.clear();
    m_labels.assign(static_cast<std::size_t>(state.map.width()) * static_cast<std::size_t>(state.map.height()), -1);
    m_neighbors.update(state.map);
    const Known_terrain& known       = state.known_terrain[static_cast<std::size_t>(player)];
    int                  known_count = 0;
    int                  land_count  = 0;
    state.map.for_each_tile(
        [&](const Tile_coordinate position) -> void {
            known_count += known.is_known(position) ? 1 : 0;
            const std::optional<int> label = regions.find_region(state, player, light_ground, position);
            if (!label.has_value()) {
                return;
            }
            const std::size_t index = static_cast<std::size_t>(label.value());
            m_labels[get_index(position)] = label.value();
            if (index >= m_regions.size()) {
                m_regions.resize(index + 1);
            }
            ++land_count;
            ++m_regions[index].size;
            for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
                if (!known.is_known(state.map.neighbor(position, direction))) {
                    m_regions[index].unexplored.push_back(position);
                    break;
                }
            }
            if (is_city_terrain(m_tiles, state.map, position)) {
                m_regions[index].free_cities.push_back(position); // until somebody is found there
            }
        }
    );
    const auto take = [this](const Tile_coordinate position, std::vector<Tile_coordinate> Land_region::* const list) -> void {
        const std::optional<std::size_t> region = find(position);
        if (region.has_value() && (std::erase(m_regions[region.value()].free_cities, position) > 0)) {
            (m_regions[region.value()].*list).push_back(position);
        }
    };
    for (const Unit& unit : state.units) {
        const Unit_type&                 type   = m_tiles.get_unit_type(unit.type);
        const std::optional<std::size_t> region = find(unit.location);
        if ((unit.player != player) || (unit.carrier != no_unit_id) || !region.has_value()) {
            continue;
        }
        if (type.city_size > 0) {
            take(unit.location, &Land_region::own_cities);
        } else if (type.battle_type == Battle_type::bit_ground) {
            ++m_regions[region.value()].unit_count;
            m_regions[region.value()].own_worth += static_cast<double>(type.production_time);
        }
    }
    for (const std::pair<const unit_id_t, Enemy_note>& entry : enemies.get_notes()) {
        const Enemy_note&                note   = entry.second;
        const Unit_type&                 type   = m_tiles.get_unit_type(note.type);
        const std::optional<std::size_t> region = find(note.location);
        if (!region.has_value()) {
            continue;
        }
        if ((type.city_size > 0) || (type.battle_type == Battle_type::bit_ground)) {
            m_regions[region.value()].has_enemies = true;
        }
        if (type.city_size > 0) {
            take(note.location, &Land_region::enemy_cities);
            m_regions[region.value()].enemy_places.push_back(note.location);
        } else if ((type.battle_type == Battle_type::bit_ground) && ((state.turn - note.turn) <= remembered_turns)) {
            m_regions[region.value()].enemy_worth += static_cast<double>(type.production_time);
            m_regions[region.value()].enemy_places.push_back(note.location);
        }
    }
    m_land_share = static_cast<double>(land_count) / static_cast<double>(std::max(1, known_count));
    m_gaps.resize(m_regions.size());
    for (std::size_t source = 0; source < m_regions.size(); ++source) {
        m_gaps[source].clear();
        if (!m_regions[source].own_cities.empty() && (m_regions.size() > 1)) {
            find_gaps(state, player, source, m_gaps[source]);
        }
    }
}

} // namespace hextiles
