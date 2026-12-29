#include "fuel_range.hpp"

#include "game_state.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <cstdint>
#include <optional>
#include <utility>

namespace power_deluxe {

void Fuel_range::set_tiles(std::shared_ptr<const Tiles> tiles)
{
    clear();
    m_planner.reset();
    m_tiles = std::move(tiles);
    if (m_tiles) {
        m_planner.emplace(*m_tiles);
    }
}

void Fuel_range::clear()
{
    m_unit         = no_unit_id;
    m_reach_count  = 0;
    m_return_count = 0;
    m_zones       .clear();
    m_reach_edges .clear();
    m_return_edges.clear();
}

void Fuel_range::update(const Game_state& state, const Unit& unit)
{
    clear();
    if (m_tiles->get_unit_type(unit.type).fuel == 0) {
        return;
    }
    m_unit  = unit.id;
    m_width = static_cast<std::size_t>(state.map.width());
    m_zones.resize(m_width * static_cast<std::size_t>(state.map.height()), Fuel_zone::out_of_reach);
    m_planner->start(state, unit, Path_mode::least_fuel, Refuel_place::own_city_or_carrier);
    state.map.for_each_tile(
        [this, &state, &unit](const Tile_coordinate position) -> void {
            const Fuel_zone zone = find_zone(state, unit, position);
            m_zones[get_index(position)] = zone;
            if (position != unit.location) {
                m_reach_count  += (zone != Fuel_zone::out_of_reach) ? 1 : 0;
                m_return_count += (zone == Fuel_zone::way_back)     ? 1 : 0;
            }
        }
    );
    state.map.for_each_tile(
        [this, &state](const Tile_coordinate position) -> void {
            const Fuel_zone zone = get_zone(position);
            if (zone == Fuel_zone::out_of_reach) {
                return;
            }
            for (direction_t side = direction_first; side <= direction_last; ++side) {
                const Fuel_zone neighbor_zone = get_zone(state.map.neighbor(position, side));
                if (neighbor_zone == Fuel_zone::out_of_reach) {
                    m_reach_edges.push_back(Area_edge{.position = position, .side = side});
                }
                if ((zone == Fuel_zone::way_back) && (neighbor_zone != Fuel_zone::way_back)) {
                    m_return_edges.push_back(Area_edge{.position = position, .side = side});
                }
            }
        }
    );
}

// A step needs fuel in the tank, and an aircraft that has used the last of it is lost, unless it has come into an own city
auto Fuel_range::find_zone(const Game_state& state, const Unit& unit, const Tile_coordinate position) -> Fuel_zone
{
    const std::optional<uint64_t> used = m_planner->get_weight(position);
    if (!used.has_value() || (used.value() > static_cast<uint64_t>(unit.fuel))) {
        return Fuel_zone::out_of_reach;
    }
    const int  left       = unit.fuel - static_cast<int>(used.value());
    const bool is_reached =
        (left > 0) || (position == unit.location) ||
        (!is_aircraft(m_tiles->get_unit_type(unit.type)) && !has_own_city(*m_tiles, state, unit.player, position));
    if (!is_reached) {
        return Fuel_zone::out_of_reach;
    }
    const std::optional<int> steps = m_planner->get_steps_back(position);
    return (steps.has_value() && (steps.value() <= left)) ? Fuel_zone::way_back : Fuel_zone::reach;
}

auto Fuel_range::get_index(const Tile_coordinate position) const -> std::size_t
{
    return static_cast<std::size_t>(position.x) + (static_cast<std::size_t>(position.y) * m_width);
}

auto Fuel_range::get_unit() const -> unit_id_t
{
    return m_unit;
}

auto Fuel_range::get_zone(const Tile_coordinate position) const -> Fuel_zone
{
    return (m_unit != no_unit_id) ? m_zones[get_index(position)] : Fuel_zone::out_of_reach;
}

auto Fuel_range::get_reach_count() const -> int
{
    return m_reach_count;
}

auto Fuel_range::get_return_count() const -> int
{
    return m_return_count;
}

auto Fuel_range::get_reach_edges() const -> std::span<const Area_edge>
{
    return m_reach_edges;
}

auto Fuel_range::get_return_edges() const -> std::span<const Area_edge>
{
    return m_return_edges;
}

} // namespace power_deluxe
