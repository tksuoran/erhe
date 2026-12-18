#include "view_update.hpp"

#include "tile_shape.hpp"
#include "tiles.hpp"

#include <algorithm>

namespace hextiles {

namespace {

// Both lists are in the order of the ids
template <typename T>
void compare_units(const std::vector<T>& before, const std::vector<T>& after, std::vector<T>& out_changed, std::vector<unit_id_t>& out_removed)
{
    typename std::vector<T>::const_iterator old_unit = before.begin();
    for (const T& unit : after) {
        while ((old_unit != before.end()) && (old_unit->id < unit.id)) {
            out_removed.push_back(old_unit->id);
            ++old_unit;
        }
        const bool is_old = (old_unit != before.end()) && (old_unit->id == unit.id);
        if (!is_old || !(*old_unit == unit)) {
            out_changed.push_back(unit);
        }
        if (is_old) {
            ++old_unit;
        }
    }
    for (; old_unit != before.end(); ++old_unit) {
        out_removed.push_back(old_unit->id);
    }
}

template <typename T>
[[nodiscard]] auto find_position(std::vector<T>& units, const unit_id_t id) -> typename std::vector<T>::iterator
{
    return std::lower_bound(
        units.begin(),
        units.end(),
        id,
        [](const T& unit, const unit_id_t value) -> bool { return unit.id < value; }
    );
}

template <typename T>
void change_units(std::vector<T>& units, const std::vector<T>& changed, const std::vector<unit_id_t>& removed)
{
    for (const unit_id_t id : removed) {
        const typename std::vector<T>::iterator i = find_position(units, id);
        if ((i != units.end()) && (i->id == id)) {
            units.erase(i);
        }
    }
    for (const T& unit : changed) {
        const typename std::vector<T>::iterator i = find_position(units, unit.id);
        if ((i != units.end()) && (i->id == unit.id)) {
            *i = unit;
        } else {
            units.insert(i, unit);
        }
    }
}

class Update_check
{
public:
    [[nodiscard]] auto is_player(const int player) const -> bool
    {
        return (player >= 0) && (player < static_cast<int>(view.players.size()));
    }

    [[nodiscard]] auto is_player_or_none(const int player) const -> bool
    {
        return (player == no_player) || is_player(player);
    }

    [[nodiscard]] auto is_on_map(const Tile_coordinate position) const -> bool
    {
        return view.known_terrain.terrain.contains(position);
    }

    [[nodiscard]] auto is_unit_type(const unit_t type) const -> bool
    {
        return (type >= 0) && (type < static_cast<unit_t>(tiles.get_unit_type_count()));
    }

    [[nodiscard]] auto is_terrain_tile(const terrain_tile_t terrain_tile) const -> bool
    {
        if (terrain_tile < Base_tiles::count) {
            return static_cast<std::size_t>(terrain_tile) < tiles.get_terrain_type_count();
        }
        const std::size_t group_id = static_cast<std::size_t>((terrain_tile - Base_tiles::count) / (Tile_group::width * Tile_group::height));
        return (group_id < static_cast<std::size_t>(Tile_group::count)) && (group_id < tiles.get_terrain_group_count());
    }

    [[nodiscard]] auto is_valid(const Unit& unit) const -> bool
    {
        return
            (unit.id != no_unit_id) &&
            (unit.player == view.player) &&
            is_unit_type(unit.type) &&
            is_unit_type(unit.production) &&
            is_on_map(unit.location);
    }

    [[nodiscard]] auto is_valid(const Enemy_unit& unit) const -> bool
    {
        return
            (unit.id != no_unit_id) &&
            is_player(unit.player) &&
            (unit.player != view.player) &&
            is_unit_type(unit.type) &&
            is_on_map(unit.location);
    }

    [[nodiscard]] auto is_valid(const Known_event& event) const -> bool
    {
        return
            is_player(event.player) &&
            is_player_or_none(event.other_player) &&
            is_unit_type(event.unit_type) &&
            (!event.location.has_value() || is_on_map(event.location.value())) &&
            (!event.other_location.has_value() || is_on_map(event.other_location.value()));
    }

    [[nodiscard]] auto is_valid(const Terrain_change& change) const -> bool
    {
        return is_on_map(change.position) && is_terrain_tile(change.terrain_tile);
    }

    [[nodiscard]] auto is_valid(const Tile_coordinate position) const -> bool
    {
        return is_on_map(position);
    }

    template <typename T>
    [[nodiscard]] auto are_valid(const std::vector<T>& items) const -> bool
    {
        return std::all_of(items.begin(), items.end(), [this](const T& item) -> bool { return is_valid(item); });
    }

    const Tiles&       tiles;
    const Player_view& view;
};

}

auto make_view_update(const Player_view& before, const Player_view& after, View_update& out_update) -> View_change
{
    out_update.turn           = after.turn;
    out_update.round          = after.round;
    out_update.current_player = after.current_player;
    out_update.winner         = after.winner;
    out_update.technology     = after.technology;
    out_update.eliminated_players .clear();
    out_update.terrain            .clear();
    out_update.shown              .clear();
    out_update.hidden             .clear();
    out_update.own_units          .clear();
    out_update.removed_own_units  .clear();
    out_update.enemy_units        .clear();
    out_update.removed_enemy_units.clear();
    out_update.events = after.events;

    for (std::size_t player = 0; player < after.players.size(); ++player) {
        if (after.players[player].eliminated) {
            out_update.eliminated_players.push_back(static_cast<int>(player));
        }
    }
    const Map& terrain = after.known_terrain.terrain;
    for (coordinate_t y = 0; y < terrain.height(); ++y) {
        for (coordinate_t x = 0; x < terrain.width(); ++x) {
            const Tile_coordinate position{x, y};
            const std::size_t     index = after.get_tile_index(position);
            if (
                after.known_terrain.known[index] &&
                (!before.known_terrain.known[index] || (before.known_terrain.terrain.get_terrain_tile(position) != terrain.get_terrain_tile(position)))
            ) {
                out_update.terrain.push_back(Terrain_change{.position = position, .terrain_tile = terrain.get_terrain_tile(position)});
            }
            if (after.visible[index] != before.visible[index]) {
                (after.visible[index] ? out_update.shown : out_update.hidden).push_back(position);
            }
        }
    }
    compare_units(before.own_units,   after.own_units,   out_update.own_units,   out_update.removed_own_units);
    compare_units(before.enemy_units, after.enemy_units, out_update.enemy_units, out_update.removed_enemy_units);

    const bool is_same =
        (before.turn           == after.turn) &&
        (before.round          == after.round) &&
        (before.current_player == after.current_player) &&
        (before.winner         == after.winner) &&
        (before.technology     == after.technology) &&
        (before.players        == after.players) &&
        out_update.terrain            .empty() &&
        out_update.shown              .empty() &&
        out_update.hidden             .empty() &&
        out_update.own_units          .empty() &&
        out_update.removed_own_units  .empty() &&
        out_update.enemy_units        .empty() &&
        out_update.removed_enemy_units.empty() &&
        out_update.events             .empty();
    return is_same ? View_change::none : View_change::changed;
}

auto apply_view_update(const Tiles& tiles, const View_update& update, Player_view& view) -> View_update_result
{
    const Update_check check{.tiles = tiles, .view = view};
    const bool is_valid =
        check.is_player(update.current_player) &&
        check.is_player_or_none(update.winner) &&
        std::all_of(
            update.eliminated_players.begin(),
            update.eliminated_players.end(),
            [&check](const int player) -> bool { return check.is_player(player); }
        ) &&
        check.are_valid(update.terrain) &&
        check.are_valid(update.shown) &&
        check.are_valid(update.hidden) &&
        check.are_valid(update.own_units) &&
        check.are_valid(update.enemy_units) &&
        check.are_valid(update.events) &&
        std::all_of(
            update.removed_own_units.begin(),
            update.removed_own_units.end(),
            [&view](const unit_id_t id) -> bool { return view.find_own_unit(id) != nullptr; }
        ) &&
        std::all_of(
            update.removed_enemy_units.begin(),
            update.removed_enemy_units.end(),
            [&view](const unit_id_t id) -> bool { return view.find_enemy_unit(id) != nullptr; }
        );
    if (!is_valid) {
        return View_update_result::does_not_fit;
    }

    view.turn           = update.turn;
    view.round          = update.round;
    view.current_player = update.current_player;
    view.winner         = update.winner;
    view.technology     = update.technology;
    for (Public_player& player : view.players) {
        player.eliminated = false;
    }
    for (const int player : update.eliminated_players) {
        view.players[player].eliminated = true;
    }
    for (const Terrain_change& change : update.terrain) {
        view.known_terrain.learn(change.position, change.terrain_tile);
    }
    for (const Tile_coordinate position : update.shown) {
        view.visible[view.get_tile_index(position)] = true;
    }
    for (const Tile_coordinate position : update.hidden) {
        view.visible[view.get_tile_index(position)] = false;
    }
    change_units(view.own_units,   update.own_units,   update.removed_own_units);
    change_units(view.enemy_units, update.enemy_units, update.removed_enemy_units);
    view.events = update.events;
    return View_update_result::ok;
}

} // namespace hextiles
