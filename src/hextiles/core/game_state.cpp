#include "game_state.hpp"

#include "tiles.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>

namespace hextiles {

namespace {

constexpr int initial_experience = 10;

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
            .move_points     = unit_type.move_points[0]
        }
    );
    return id;
}

auto is_city(const Tiles& tiles, const Unit& unit) -> bool
{
    return tiles.get_unit_type(unit.type).city_size > 0;
}

} // namespace hextiles
