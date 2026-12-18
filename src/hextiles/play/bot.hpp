#pragma once

#include "coordinate.hpp"
#include "game_rules.hpp"
#include "known_state.hpp"
#include "random.hpp"
#include "types.hpp"
#include "unit_type.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace hextiles {

class Player_view;
class Tiles;

// Plays one seat from its Player_view only (doc/hextiles.md "Bot"). Decides one command at a time.
class Bot
{
public:
    Bot(const Tiles& tiles, uint64_t seed, int player);

    // The next command of the own round; End_round_command when nothing useful is left
    [[nodiscard]] auto next_command(const Player_view& view) -> Game_command;

    // The answer to the command that next_command() gave; a refused command makes its unit done for the round
    void on_result(Command_result result);

private:
    enum class Goal_kind : unsigned int {
        capture = 0,
        enemy,
        explore,
        patrol
    };

    class Goal
    {
    public:
        Goal_kind       kind  {Goal_kind::patrol};
        Tile_coordinate target;
        int             serial{0};
    };

    class Enemy_note
    {
    public:
        Tile_coordinate location;
        unit_t          type{0};
    };

    enum class Production_goal : unsigned int {
        capture = 0, // types that can take a city
        any
    };

    enum class Fuel_check : unsigned int {
        apply = 0,
        skip
    };

    void start_round        (const Player_view& view);
    void remember_enemies   (const Player_view& view);
    void scan_map           ();
    auto end_round          () -> Game_command;
    auto next_production    () -> std::optional<Game_command>;
    auto decide             (const Unit& unit) -> std::optional<Game_command>;
    auto plan_attack        (const Unit& unit, const Unit_type& type) -> std::optional<Move_command>;
    auto plan_goal_step     (const Unit& unit, Goal_kind first, Goal_kind last) -> std::optional<Move_command>;
    auto step_along         (const Unit& unit, Tile_coordinate target, Fuel_check fuel_check) -> std::optional<Move_command>;
    auto step_home          (const Unit& unit) -> std::optional<Move_command>;
    auto get_goal           (const Unit& unit, Goal_kind first, Goal_kind last) -> std::optional<Goal>;
    void forget_goal        (const Unit& unit, Tile_coordinate target);
    void gather             (const Unit& unit, Goal_kind kind, std::vector<Tile_coordinate>& out_hexes);
    auto pick               (const Unit& unit, Goal_kind kind) -> Tile_coordinate; // from m_candidates
    auto choose_production  (const Unit& city, Production_goal goal) -> unit_t;
    auto find_home          (const Unit& unit) const -> std::optional<Tile_coordinate>;
    auto is_goal_valid      (const Unit& unit, const Goal& goal) const -> bool;
    auto is_blacklisted     (unit_id_t unit, Tile_coordinate target) -> bool;
    auto is_claimed         (unit_id_t unit, Goal_kind kind, Tile_coordinate target) const -> bool;
    auto is_frontier        (Tile_coordinate position) const -> bool;
    auto can_enter_terrain  (const Unit_type& type, Tile_coordinate position) const -> bool;
    auto has_enemy_at       (Tile_coordinate position) const -> bool;
    auto is_capture_target  (Tile_coordinate position) const -> bool;
    auto count_capture_targets() -> int;

    const Tiles& m_tiles;
    int          m_player;
    Random       m_random;
    Known_state  m_known;

    // Of the round
    int                          m_turn         {0};
    int                          m_round        {0};
    int                          m_serial       {0}; // of the round, for the goals
    bool                         m_round_over   {true};
    int                          m_command_count{0};
    int                          m_command_limit{0};
    bool                         m_scan_valid   {false};
    std::set<unit_id_t>          m_done_units;
    std::set<unit_id_t>          m_produced_cities;
    std::vector<Tile_coordinate> m_frontier;
    std::vector<Tile_coordinate> m_city_hexes;

    // Of the game
    std::map<unit_id_t, Enemy_note>                     m_enemy_memory; // where each enemy was seen last
    std::map<unit_id_t, Goal>                           m_goals;
    std::map<std::pair<unit_id_t, Tile_coordinate>, int> m_blacklist;   // goals with no way, and the turn

    // Of the command that is on its way
    unit_id_t m_pending_unit{no_unit_id};
    bool      m_pending_end {false};

    std::vector<Tile_coordinate> m_path;       // scratch
    std::vector<Tile_coordinate> m_candidates; // scratch
};

} // namespace hextiles
