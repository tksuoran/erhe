#include "vision.hpp"

#include "game_state.hpp"
#include "tiles.hpp"

#include <algorithm>

namespace hextiles {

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
            tiles.get_unit_type(unit.type).vision_range[0],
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
        const int visible_from_range = tiles.get_unit_type(enemy.type).visible_from_range[0];
        const bool is_close = std::any_of(
            state.units.begin(),
            state.units.end(),
            [&state, player, &enemy, visible_from_range](const Unit& own) -> bool {
                return
                    (own.player == player) &&
                    (own.carrier == no_unit_id) &&
                    (state.map.distance(own.location, enemy.location) <= visible_from_range);
            }
        );
        if (is_close) {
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
    const int visible_from_range = tiles.get_unit_type(unit.type).visible_from_range[0];
    uint32_t  hex_visible        = 0;
    uint32_t  is_close           = 0;
    for (const Unit& observer : state.units) {
        if (observer.carrier != no_unit_id) {
            continue;
        }
        const int      distance     = state.map.distance(observer.location, unit.location);
        const uint32_t observer_bit = 1u << static_cast<uint32_t>(observer.player);
        if (distance <= tiles.get_unit_type(observer.type).vision_range[0]) {
            hex_visible |= observer_bit;
        }
        if (distance <= visible_from_range) {
            is_close |= observer_bit;
        }
    }
    return owner_bit | (hex_visible & is_close);
}

} // namespace hextiles
