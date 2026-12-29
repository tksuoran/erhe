#include "vision.hpp"

#include "game_state.hpp"
#include "tiles.hpp"

#include <algorithm>

namespace power_deluxe {

namespace {

// One observer must be near enough by its own vision and by the range the unit is visible from
auto can_see(const Tiles& tiles, const Map& map, const Unit& observer, const Unit& unit) -> bool
{
    const int range = std::min(
        get_mode_values(tiles, observer).vision_range,
        get_mode_values(tiles, unit).visible_from_range
    );
    return (observer.carrier == no_unit_id) && (map.distance(observer.location, unit.location) <= range);
}

}

auto Player_vision::is_visible(const Tile_coordinate position) const -> bool
{
    if ((position.x < 0) || (position.y < 0) || (position.x >= width) || (position.y >= height)) {
        return false;
    }
    return visible[static_cast<std::size_t>(position.x) + static_cast<std::size_t>(position.y) * static_cast<std::size_t>(width)];
}

auto Player_vision::is_enemy_visible(const unit_id_t id) const -> bool
{
    return std::find(enemy_units.begin(), enemy_units.end(), id) != enemy_units.end();
}

void compute_vision(const Tiles& tiles, const Game_state& state, const int player, Player_vision& out_vision)
{
    out_vision.width  = state.map.width();
    out_vision.height = state.map.height();
    out_vision.visible.assign(static_cast<std::size_t>(out_vision.width) * static_cast<std::size_t>(out_vision.height), false);
    out_vision.enemy_units.clear();

    for (const Unit& unit : state.units) {
        if ((unit.player != player) || (unit.carrier != no_unit_id)) {
            continue;
        }
        state.map.hex_circle(
            unit.location,
            0,
            get_mode_values(tiles, unit).vision_range,
            [&out_vision](const Tile_coordinate position) -> void {
                out_vision.visible[
                    static_cast<std::size_t>(position.x) + static_cast<std::size_t>(position.y) * static_cast<std::size_t>(out_vision.width)
                ] = true;
            }
        );
    }

    for (const Unit& enemy : state.units) {
        if ((enemy.player == player) || (enemy.carrier != no_unit_id) || !out_vision.is_visible(enemy.location)) {
            continue;
        }
        const bool is_seen = std::any_of(
            state.units.begin(),
            state.units.end(),
            [&tiles, &state, player, &enemy](const Unit& own) -> bool {
                return (own.player == player) && can_see(tiles, state.map, own, enemy);
            }
        );
        if (is_seen) {
            out_vision.enemy_units.push_back(enemy.id);
        }
    }
}

auto get_witness_mask(const Tiles& tiles, const Game_state& state, const Unit& unit) -> uint32_t
{
    const uint32_t owner_bit = 1u << static_cast<uint32_t>(unit.player);
    if (unit.carrier != no_unit_id) {
        return owner_bit;
    }
    uint32_t mask = owner_bit;
    for (const Unit& observer : state.units) {
        if (can_see(tiles, state.map, observer, unit)) {
            mask |= 1u << static_cast<uint32_t>(observer.player);
        }
    }
    return mask;
}

auto get_hex_witness_mask(const Tiles& tiles, const Game_state& state, const Tile_coordinate position) -> uint32_t
{
    uint32_t mask = 0u;
    for (const Unit& unit : state.units) {
        if ((unit.carrier == no_unit_id) && (state.map.distance(unit.location, position) <= get_mode_values(tiles, unit).vision_range)) {
            mask |= 1u << static_cast<uint32_t>(unit.player);
        }
    }
    return mask;
}

} // namespace power_deluxe
