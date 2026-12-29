#include "view_step.hpp"

#include "full_view.hpp"
#include "game_state.hpp"
#include "map.hpp"
#include "vision.hpp"

#include <algorithm>
#include <optional>

namespace power_deluxe {

namespace {

void add_unit(const Unit& unit, View_step& out_step)
{
    if (unit.carrier == no_unit_id) {
        out_step.units.push_back(Unit_place{.id = unit.id, .player = unit.player, .type = unit.type, .location = unit.location, .mode = unit.mode});
    }
}

}

auto find_place(const std::span<const Unit_place> units, const unit_id_t id) -> const Unit_place*
{
    const std::span<const Unit_place>::iterator i = std::lower_bound(
        units.begin(), units.end(), id, [](const Unit_place& place, const unit_id_t value) -> bool { return place.id < value; }
    );
    return ((i != units.end()) && (i->id == id)) ? &*i : nullptr;
}

auto View_step::is_visible(const Tile_coordinate position) const -> bool
{
    const std::size_t index = static_cast<std::size_t>(position.x) + (static_cast<std::size_t>(position.y) * static_cast<std::size_t>(terrain->width()));
    return is_all_visible || visible[index];
}

auto View_step::find_unit(const unit_id_t id) const -> const Unit_place*
{
    return find_place(units, id);
}

void make_view_step(const Player_view& view, View_step& out_step)
{
    out_step.player         = view.player;
    out_step.terrain        = &view.known_terrain.terrain;
    out_step.is_all_visible = false;
    out_step.visible        = view.visible;
    out_step.events         = view.events;
    out_step.units.clear();
    for (const Unit& unit : view.own_units) {
        add_unit(unit, out_step);
    }
    for (const Enemy_unit& unit : view.enemy_units) {
        out_step.units.push_back(Unit_place{.id = unit.id, .player = unit.player, .type = unit.type, .location = unit.location, .mode = unit.mode});
    }
    std::sort(out_step.units.begin(), out_step.units.end(), [](const Unit_place& lhs, const Unit_place& rhs) -> bool { return lhs.id < rhs.id; });
}

void make_view_step(
    const Tiles&                      tiles,
    const Game_state&                 state,
    const int                         player,
    const std::span<const Game_event> events,
    Player_vision&                    vision,
    View_step&                        out_step
)
{
    out_step.player         = player;
    out_step.terrain        = &state.map;
    out_step.is_all_visible = (player == no_player);
    out_step.visible.clear();
    out_step.units  .clear();
    out_step.events .clear();
    if (player != no_player) {
        compute_vision(tiles, state, player, vision);
        out_step.visible = vision.visible;
    }
    for (const Unit& unit : state.units) {
        if ((player == no_player) || (unit.player == player) || vision.is_enemy_visible(unit.id)) {
            add_unit(unit, out_step);
        }
    }
    for (const Game_event& event : events) {
        const std::optional<Known_event> known_event = (player == no_player)
            ? std::optional<Known_event>{make_full_event(event)}
            : reduce_event(event, player);
        if (known_event.has_value()) {
            out_step.events.push_back(known_event.value());
        }
    }
}

} // namespace power_deluxe
