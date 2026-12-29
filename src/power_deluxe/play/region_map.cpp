#include "region_map.hpp"

#include "game_state.hpp"
#include "tiles.hpp"

namespace power_deluxe {

namespace {

auto get_index(const Game_state& state, const Tile_coordinate position) -> std::size_t
{
    return static_cast<std::size_t>(position.x) + (static_cast<std::size_t>(position.y) * static_cast<std::size_t>(state.map.width()));
}

}

Region_map::Region_map(const Tiles& tiles)
    : m_tiles{tiles}
{
}

void Region_map::clear()
{
    m_regions.clear();
}

auto Region_map::get_regions(const Game_state& state, const int player, const uint32_t move_type_bits) -> const Regions&
{
    const std::map<uint32_t, Regions>::const_iterator existing = m_regions.find(move_type_bits);
    if (existing != m_regions.end()) {
        return existing->second;
    }
    Regions&   regions   = m_regions[move_type_bits];
    const auto can_enter = [this, &state, player, move_type_bits](const Tile_coordinate position) -> bool {
        return state.known_terrain[static_cast<std::size_t>(player)].is_known(position) &&
            ((get_terrain_type_at(m_tiles, state.map, position).move_type_allow_mask & move_type_bits) != 0u);
    };
    regions.labels.assign(static_cast<std::size_t>(state.map.width()) * static_cast<std::size_t>(state.map.height()), no_region);
    state.map.for_each_tile(
        [this, &state, &regions, &can_enter](const Tile_coordinate start) -> void {
            if ((regions.labels[get_index(state, start)] != no_region) || !can_enter(start)) {
                return;
            }
            const int region = static_cast<int>(regions.sizes.size());
            regions.sizes.push_back(1);
            regions.labels[get_index(state, start)] = region;
            m_open.clear();
            m_open.push_back(start);
            while (!m_open.empty()) {
                const Tile_coordinate position = m_open.back();
                m_open.pop_back();
                for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
                    const Tile_coordinate neighbor = state.map.neighbor(position, direction);
                    int&                  label    = regions.labels[get_index(state, neighbor)];
                    if ((label == no_region) && can_enter(neighbor)) {
                        label = region;
                        ++regions.sizes.back();
                        m_open.push_back(neighbor);
                    }
                }
            }
        }
    );
    return regions;
}

auto Region_map::find_region(const Game_state& state, const int player, const uint32_t move_type_bits, const Tile_coordinate position) -> std::optional<int>
{
    const int label = get_regions(state, player, move_type_bits).labels[get_index(state, position)];
    return (label != no_region) ? std::optional<int>{label} : std::nullopt;
}

auto Region_map::get_share(const Game_state& state, const int player, const uint32_t move_type_bits, const int region) -> double
{
    const Regions& regions = get_regions(state, player, move_type_bits);
    return static_cast<double>(regions.sizes[static_cast<std::size_t>(region)]) / static_cast<double>(regions.labels.size());
}

auto Region_map::can_connect(const Game_state& state, const int player, const uint32_t move_type_bits, const Tile_coordinate from, const Tile_coordinate to) -> bool
{
    const std::optional<int> from_region = find_region(state, player, move_type_bits, from);
    const std::optional<int> to_region   = find_region(state, player, move_type_bits, to);
    return !from_region.has_value() || !to_region.has_value() || (from_region.value() == to_region.value());
}

auto Region_map::can_come_next_to(const Game_state& state, const int player, const uint32_t move_type_bits, const Tile_coordinate from, const Tile_coordinate target) -> bool
{
    const std::optional<int> from_region = find_region(state, player, move_type_bits, from);
    if (!from_region.has_value()) {
        return true;
    }
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        if (find_region(state, player, move_type_bits, state.map.neighbor(target, direction)) == from_region) {
            return true;
        }
    }
    return false;
}

} // namespace power_deluxe
