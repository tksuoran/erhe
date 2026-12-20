#pragma once

#include "city_names.hpp"
#include "coordinate.hpp"
#include "game_event.hpp"
#include "game_rules.hpp"
#include "game_state.hpp"
#include "types.hpp"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace hextiles {

class Tiles;

// Game_parameters without the seed, which would tell every roll of the game
class Public_parameters
{
public:
    int coastal_city_count   {0};
    int land_city_count      {0};
    int minimum_city_distance{0};
    int starting_city_count  {0};
    int protection_turn_count{0};
    int starting_technology  {0};
    int technology_factor    {0};
    int production_factor    {0};
    int max_turn_count       {0};

    Enemy_health    enemy_health   {Enemy_health::hidden};
    Production_rule production_rule{Production_rule::can_leave};
    Progress_rule   progress_rule  {Progress_rule::by_move_type};

    auto operator==(const Public_parameters& other) const -> bool = default;
};

[[nodiscard]] auto get_public_parameters(const Game_parameters& parameters) -> Public_parameters;

class Public_player
{
public:
    std::string name;
    bool        eliminated{false};

    auto operator==(const Public_player& other) const -> bool = default;
};

// A visible unit of another player
class Enemy_unit
{
public:
    unit_id_t       id      {no_unit_id};
    int             player  {0};
    unit_t          type    {0};
    Tile_coordinate location{0, 0};
    Unit_mode       mode    {Unit_mode::normal}; // who sees the unit sees this too

    std::optional<int> hit_points; // as in Unit; with Enemy_health::shown only

    auto operator==(const Enemy_unit& other) const -> bool = default;
};

// A Game_event without what the player can not know: such a unit is no_unit_id and such a location is empty
class Known_event
{
public:
    Event_type                     type        {Event_type::attack};
    Event_cause                    cause       {Event_cause::none};
    int                            player      {no_player};
    int                            other_player{no_player};
    unit_id_t                      unit        {no_unit_id};
    unit_t                         unit_type   {0};
    std::optional<Tile_coordinate> location;
    std::optional<Tile_coordinate> other_location;
    int                            amount      {0};

    // As in Game_event, without the participants the player does not see; unknown_damage to a stranger
    std::vector<Battle_participant> participants;
    std::vector<Strike>             strikes;

    auto operator==(const Known_event& other) const -> bool = default;
};

// Everything one player may know of the game (D4 of doc/plans/hextiles_mvp.md)
class Player_view
{
public:
    [[nodiscard]] auto get_tile_index (Tile_coordinate position) const -> std::size_t;
    [[nodiscard]] auto is_visible     (Tile_coordinate position) const -> bool;
    [[nodiscard]] auto find_own_unit  (unit_id_t id) const -> const Unit*;
    [[nodiscard]] auto find_enemy_unit(unit_id_t id) const -> const Enemy_unit*;

    // That of the own city there, else the one of the place; empty when the player knows none. A name that an enemy chose is not told.
    [[nodiscard]] auto get_city_name(Tile_coordinate position) const -> const std::string&;

    auto operator==(const Player_view& other) const -> bool = default;

    int                        player        {no_player};
    Public_parameters          parameters;
    std::vector<Public_player> players;
    int                        turn          {1};
    int                        round         {1};
    int                        current_player{0};
    int                        winner        {no_player};
    int                        technology    {0}; // of the player itself
    Known_terrain              known_terrain;
    std::vector<bool>          visible;           // for each hex
    std::vector<Unit>          own_units;         // in the order of their ids, cargo included
    std::vector<Enemy_unit>    enemy_units;       // in the order of their ids
    std::vector<City_name>     city_names;        // of the known places, in the order of is_location_before()
    std::vector<Known_event>   events;            // news of the last update, oldest first
    std::vector<Player_count>  player_counts;     // when the game is over, for each player; empty while it runs, but for make_full_view()
};

[[nodiscard]] auto get_win_reason(const Player_view& view) -> Win_reason;

// What a view is before its first update: an unknown map
[[nodiscard]] auto make_empty_view(
    int                          player,
    int                          width,
    int                          height,
    const Public_parameters&     parameters,
    std::span<const std::string> player_names
) -> Player_view;

// Empty when the player may not know of the event
[[nodiscard]] auto reduce_event(const Game_event& event, int player) -> std::optional<Known_event>;

// The only way from the state to what a player gets. Clears and fills out_view, which keeps its capacity.
void make_player_view(
    const Tiles&                tiles,
    const Game_state&           state,
    int                         player,
    std::span<const Game_event> events,
    Player_view&                out_view
);

// For the result of execute(): that a unit belongs to another player would tell that a unit with this id exists
[[nodiscard]] auto hide_foreign_unit(Command_result result) -> Command_result;

} // namespace hextiles
