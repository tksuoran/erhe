#pragma once

#include "coordinate.hpp"
#include "goal_costs.hpp"
#include "types.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace power_deluxe {

class Game_state;
class Tiles;

// A land unit on its way to the nearest goal of its side
class Traveler
{
public:
    Tile_coordinate location;
    uint32_t        move_type_bits{0};
    int             move_points   {1}; // in a turn
    double          worth         {0.0};
};

// The travelers of one side, and where they go to
class Travelers
{
public:
    std::vector<Traveler>        units;
    std::vector<Tile_coordinate> goals;
};

// What broken terrain costs both sides: the turns that their ways over known terrain become longer (doc/power_deluxe.md "Bot")
class Delay_valuation
{
public:
    explicit Delay_valuation(const Tiles& tiles);

    // Again when anything has changed. The state is of a Known_state and has to stay until the next start().
    void start(const Game_state& state, int player, const Travelers& enemies, const Travelers& own);

    // Worth times turns, of the enemies less that of the own units, when the terrain of the hex becomes its damaged version
    [[nodiscard]] auto get_value(Tile_coordinate position) -> double;

private:
    class Side
    {
    public:
        Travelers                      travelers;
        std::map<uint32_t, Goal_costs> costs; // by move type
    };

    [[nodiscard]] auto get_delay(Side& side, Tile_coordinate position) -> double;

    // With the hex as it is, or as if it was damaged
    void find_costs(const std::vector<Tile_coordinate>& goals, uint32_t move_type_bits, std::optional<Tile_coordinate> damaged, Goal_costs& out_costs);

    const Tiles&      m_tiles;
    const Game_state* m_state {nullptr};
    int               m_player{no_player};
    Side              m_enemies;
    Side              m_own;

    Goal_costs m_damaged_costs; // scratch
};

} // namespace power_deluxe
