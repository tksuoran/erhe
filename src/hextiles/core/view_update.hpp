#pragma once

#include "city_names.hpp"
#include "coordinate.hpp"
#include "player_view.hpp"
#include "types.hpp"

#include <vector>

namespace hextiles {

class Tiles;

class Terrain_change
{
public:
    Tile_coordinate position    {0, 0};
    terrain_tile_t  terrain_tile{0};

    auto operator==(const Terrain_change& other) const -> bool = default;
};

// What turns one Player_view into a later one of the same player; from an empty view it is the whole view
class View_update
{
public:
    auto operator==(const View_update& other) const -> bool = default;

    int                          turn          {1};
    int                          round         {1};
    int                          current_player{0};
    int                          winner        {no_player};
    int                          technology    {0};
    std::vector<int>             eliminated_players; // all of them
    std::vector<Player_count>    player_counts;      // of the later view
    std::vector<Terrain_change>  terrain;
    std::vector<Tile_coordinate> shown;              // hexes that became visible
    std::vector<Tile_coordinate> hidden;             // hexes that are no longer visible
    std::vector<Unit>            own_units;          // new or changed
    std::vector<unit_id_t>       removed_own_units;
    std::vector<Enemy_unit>      enemy_units;        // new or changed
    std::vector<unit_id_t>       removed_enemy_units;
    std::vector<City_name>       city_names;         // of places that became known
    std::vector<Known_event>     events;             // all events of the later view
};

enum class View_change : unsigned int {
    none = 0, // the views differ at most in old events
    changed
};

// Both views are of the same player and game. Clears and fills out_update, which keeps its capacity.
[[nodiscard]] auto make_view_update(const Player_view& before, const Player_view& after, View_update& out_update) -> View_change;

enum class View_update_result : unsigned int {
    ok = 0,
    does_not_fit // the update is not for this view or names something that does not exist
};

// Checks the update completely before it changes the view
[[nodiscard]] auto apply_view_update(const Tiles& tiles, const View_update& update, Player_view& view) -> View_update_result;

} // namespace hextiles
