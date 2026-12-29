#pragma once

#include "battle_oracle.hpp"
#include "coordinate.hpp"
#include "region_map.hpp"
#include "types.hpp"

#include <cstddef>
#include <deque>
#include <map>
#include <tuple>
#include <vector>

namespace power_deluxe {

class Enemy_memory;
class Enemy_note;
class Game_state;
class Tiles;
struct Unit_type;

// How far a unit comes in a turn over typical terrain
[[nodiscard]] auto get_steps_in_turn(const Unit_type& type, Unit_mode mode) -> int;

// The chance that a new unit of a type is destroyed in a hex before its next turn, when each enemy that the player knows and that can
// come next to it, or fire at it, attacks it once (doc/power_deluxe.md "Transport")
class Danger_map
{
public:
    explicit Danger_map(const Tiles& tiles);

    // Again when the enemies or the terrain have changed. The state is of a Known_state; both have to stay until the next start().
    void start(const Game_state& state, int player, const Enemy_memory& enemies);

    [[nodiscard]] auto get_dangers(unit_t type) -> const std::vector<double>&; // of each hex
    [[nodiscard]] auto get_danger (unit_t type, Tile_coordinate position) -> double;
    [[nodiscard]] auto has_danger (unit_t type) -> bool; // in any hex

private:
    class Dangers
    {
    public:
        unit_t              type{0};
        bool                has_any{false};
        std::vector<double> values;
    };

    [[nodiscard]] auto get_index (Tile_coordinate position) const -> std::size_t;
    [[nodiscard]] auto get_chance(const Enemy_note& enemy, unit_t victim, Attack_kind kind) -> double; // that it destroys the victim
    [[nodiscard]] auto find_dangers(unit_t type) -> const Dangers&;
    void               add_enemy (const Enemy_note& enemy, Dangers& dangers);

    const Tiles&        m_tiles;
    const Game_state*   m_state  {nullptr};
    const Enemy_memory* m_enemies{nullptr};
    int                 m_player {no_player};
    Region_map          m_regions;
    Battle_oracle       m_oracle;
    Duel_prediction     m_prediction;
    std::deque<Dangers> m_dangers;        // those that are in use come first
    std::size_t         m_danger_count{0};

    // Of new units, so they stay
    std::map<std::tuple<unit_t, Unit_mode, unit_t, Attack_kind>, double> m_chances;
};

} // namespace power_deluxe
