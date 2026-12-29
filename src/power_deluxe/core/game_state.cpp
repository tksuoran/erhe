#include "game_state.hpp"

#include "tiles.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>

namespace power_deluxe {

void Known_terrain::reset(const int width, const int height)
{
    terrain.reset(width, height);
    known.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), false);
    city_names.clear();
}

void Known_terrain::learn(const Tile_coordinate position, const terrain_tile_t terrain_tile)
{
    terrain.set_terrain_tile(position, terrain_tile);
    known[static_cast<std::size_t>(position.x) + static_cast<std::size_t>(position.y) * static_cast<std::size_t>(terrain.width())] = true;
}

auto Known_terrain::is_known(const Tile_coordinate position) const -> bool
{
    return terrain.contains(position) &&
        known[static_cast<std::size_t>(position.x) + static_cast<std::size_t>(position.y) * static_cast<std::size_t>(terrain.width())];
}

auto Game_state::find_unit(const unit_id_t id) const -> const Unit*
{
    const std::vector<Unit>::const_iterator i = std::find_if(
        units.begin(),
        units.end(),
        [id](const Unit& unit) -> bool { return unit.id == id; }
    );
    return (i != units.end()) ? &*i : nullptr;
}

auto Game_state::find_unit(const unit_id_t id) -> Unit*
{
    return const_cast<Unit*>(static_cast<const Game_state&>(*this).find_unit(id));
}

auto Game_state::get_unit_count(const int player) const -> int
{
    return static_cast<int>(
        std::count_if(
            units.begin(),
            units.end(),
            [player](const Unit& unit) -> bool { return unit.player == player; }
        )
    );
}

auto Game_state::get_player_count() const -> int
{
    return static_cast<int>(players.size());
}

auto Game_state::add_unit(
    const Tiles&          tiles,
    const int             player,
    const unit_t          type,
    const Tile_coordinate location
) -> unit_id_t
{
    ERHE_VERIFY((player >= 0) && (player < get_player_count()));
    ERHE_VERIFY(get_unit_count(player) < max_unit_count);
    ERHE_VERIFY(map.contains(location));

    const Unit_type& unit_type = tiles.get_unit_type(type);
    const unit_id_t  id        = next_unit_id++;
    units.push_back(
        Unit{
            .id              = id,
            .player          = player,
            .type            = type,
            .location        = location,
            .experience      = initial_experience,
            .hit_points      = unit_type.hit_points,
            .terrain_defense = unit_type.terrain_defense,
            .fuel            = unit_type.fuel,
            .move_points     = get_mode_values(unit_type, Unit_mode::normal).move_points,
            .ammunition      = unit_type.ranged_attack_ammo
        }
    );
    reveal_terrain(tiles, *this, units.back());
    return id;
}

void Game_state::remove_unit(const unit_id_t id)
{
    for (;;) {
        const std::vector<Unit>::const_iterator cargo = std::find_if(
            units.begin(),
            units.end(),
            [id](const Unit& unit) -> bool { return unit.carrier == id; }
        );
        if (cargo == units.end()) {
            break;
        }
        remove_unit(cargo->id);
    }
    std::erase_if(units, [id](const Unit& unit) -> bool { return unit.id == id; });
}

auto is_city(const Tiles& tiles, const Unit& unit) -> bool
{
    return tiles.get_unit_type(unit.type).city_size > 0;
}

auto is_idle_city(const Tiles& tiles, const Unit& unit) -> bool
{
    return is_city(tiles, unit) && (unit.production == Unit_none) && (unit.pause_turns_left == 0);
}

auto get_mode_values(const Tiles& tiles, const Unit& unit) -> Mode_values
{
    return get_mode_values(tiles.get_unit_type(unit.type), unit.mode);
}

void count_players(const Tiles& tiles, const Game_state& state, std::vector<Player_count>& out_counts)
{
    out_counts.assign(state.players.size(), Player_count{});
    for (const Unit& unit : state.units) {
        Player_count& count = out_counts[static_cast<std::size_t>(unit.player)];
        ++(is_city(tiles, unit) ? count.cities : count.units);
    }
}

auto get_win_reason(const Game_state& state) -> Win_reason
{
    const auto is_living = [](const Player& player) -> bool { return !player.eliminated; };
    return get_win_reason(state.winner, static_cast<int>(std::count_if(state.players.begin(), state.players.end(), is_living)));
}

auto get_win_reason(const int winner, const int living_player_count) -> Win_reason
{
    return (winner == no_player) ? Win_reason::none : (living_player_count > 1) ? Win_reason::turn_limit : Win_reason::last_player;
}

auto get_turns_left(const int max_turn_count, const int turn) -> int
{
    return std::max(0, max_turn_count - turn + 1);
}

void reveal_terrain(const Tiles& tiles, Game_state& state, const Unit& unit)
{
    if (unit.carrier != no_unit_id) {
        return;
    }
    // Sized here since a state is built by adding players and units
    while (state.known_terrain.size() < state.players.size()) {
        state.known_terrain.emplace_back();
        state.known_terrain.back().reset(state.map.width(), state.map.height());
    }
    Known_terrain& known_terrain = state.known_terrain[unit.player];
    const Map&     map           = state.map;
    map.hex_circle(
        unit.location,
        0,
        get_mode_values(tiles, unit).vision_range,
        [&known_terrain, &map, &state](const Tile_coordinate position) -> void {
            known_terrain.learn(position, map.get_terrain_tile(position));
            const std::string* const city_name = find_city_name(state.city_names, position);
            if (city_name != nullptr) {
                set_city_name(known_terrain.city_names, City_name{.location = position, .name = *city_name});
            }
        }
    );
}

} // namespace power_deluxe
