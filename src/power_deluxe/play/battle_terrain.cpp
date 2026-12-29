#include "battle_terrain.hpp"

#include "game_rules.hpp"
#include "tiles.hpp"

#include <functional>

namespace power_deluxe {

namespace {

constexpr uint32_t ground_bits = (1u << Movement_type::bit_light_ground) | (1u << Movement_type::bit_heavy_ground);
constexpr uint32_t ship_bits   =
    (1u << Movement_type::bit_light_sea) | (1u << Movement_type::bit_heavy_sea) | (1u << Movement_type::bit_underwater);

// Whether maps have it without a map editor; cities are placed by the game
auto is_generated(const Terrain_type& terrain_type) -> bool
{
    return (terrain_type.generate_elevation != 0) || (terrain_type.generate_base != 0);
}

auto is_land(const Terrain_type& terrain_type) -> bool
{
    return
        is_generated(terrain_type) &&
        (terrain_type.city_size == 0) &&
        ((terrain_type.move_type_allow_mask & ground_bits) == ground_bits) &&
        ((terrain_type.move_type_allow_mask & ship_bits) == 0u);
}

auto is_water(const Terrain_type& terrain_type) -> bool
{
    return
        is_generated(terrain_type) &&
        (terrain_type.city_size == 0) &&
        ((terrain_type.move_type_allow_mask & ship_bits) == ship_bits) &&
        ((terrain_type.move_type_allow_mask & ground_bits) == 0u);
}

auto is_city_site(const Terrain_type& terrain_type) -> bool
{
    return terrain_type.city_size > 0;
}

// The lowest defense bonus, and of these the most common in generated maps
auto is_more_open(const Terrain_type& lhs, const Terrain_type& rhs) -> bool
{
    if (lhs.defence_bonus != rhs.defence_bonus) {
        return lhs.defence_bonus < rhs.defence_bonus;
    }
    return lhs.generate_ratio > rhs.generate_ratio;
}

auto is_more_defensive(const Terrain_type& lhs, const Terrain_type& rhs) -> bool
{
    return lhs.defence_bonus > rhs.defence_bonus;
}

using Terrain_filter = std::function<bool(const Terrain_type&)>;
using Terrain_order  = std::function<bool(const Terrain_type&, const Terrain_type&)>;

// The first by the order, with the lowest index among equal ones
auto find_terrain(const Tiles& tiles, const Terrain_filter& filter, const Terrain_order& is_better) -> std::optional<terrain_t>
{
    std::optional<terrain_t> best;
    for (terrain_t terrain = 0; terrain < static_cast<terrain_t>(tiles.get_terrain_type_count()); ++terrain) {
        const Terrain_type& terrain_type = tiles.get_terrain_type(terrain);
        if (filter(terrain_type) && (!best.has_value() || is_better(terrain_type, tiles.get_terrain_type(best.value())))) {
            best = terrain;
        }
    }
    return best;
}

}

auto c_str(const Terrain_class terrain_class) -> const char*
{
    switch (terrain_class) {
        case Terrain_class::open:      return "open";
        case Terrain_class::defensive: return "defensive";
        case Terrain_class::city:      return "city";
        case Terrain_class::water:     return "water";
        default:                       return "?";
    }
}

auto find_battle_terrains(const Tiles& tiles) -> std::optional<Battle_terrains>
{
    const std::array<std::optional<terrain_t>, terrain_class_count> found{
        find_terrain(tiles, is_land,      is_more_open),
        find_terrain(tiles, is_land,      is_more_defensive),
        find_terrain(tiles, is_city_site, is_more_defensive),
        find_terrain(tiles, is_water,     is_more_open)
    };
    Battle_terrains terrains{};
    for (std::size_t i = 0; i < terrain_class_count; ++i) {
        if (!found[i].has_value()) {
            return std::nullopt;
        }
        terrains[i] = found[i].value();
    }
    return terrains;
}

auto find_city_terrain(const Tiles& tiles, const int city_size) -> std::optional<terrain_t>
{
    return find_terrain(
        tiles,
        [city_size](const Terrain_type& terrain_type) -> bool { return terrain_type.city_size == city_size; },
        is_more_defensive
    );
}

auto can_stand(const Unit_type& unit_type, const Terrain_type& terrain_type) -> bool
{
    return (unit_type.city_size > 0) ? (terrain_type.city_size > 0) : ((terrain_type.move_type_allow_mask & unit_type.move_type_bits) != 0u);
}

auto get_open_terrain_class(const Tiles& tiles, const Battle_terrains& terrains, const unit_t type) -> Terrain_class
{
    const Terrain_type& open = tiles.get_terrain_type(terrains[static_cast<std::size_t>(Terrain_class::open)]);
    return can_stand(tiles.get_unit_type(type), open) ? Terrain_class::open : Terrain_class::water;
}

auto collect_battle_types(const Tiles& tiles) -> Battle_types
{
    Battle_types result;
    for (unit_t type = 0; type < static_cast<unit_t>(tiles.get_unit_type_count()); ++type) {
        const Unit_type& unit_type = tiles.get_unit_type(type);
        if (unit_type.hit_points <= 0) {
            continue; // a placeholder
        }
        if (unit_type.city_size > 0) {
            result.cities.push_back(type);
        } else if (can_be_produced(unit_type)) {
            result.units.push_back(type);
        }
    }
    return result;
}

} // namespace power_deluxe
