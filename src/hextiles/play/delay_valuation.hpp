#pragma once

#include "coordinate.hpp"
#include "types.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace hextiles {

class Game_state;
class Tiles;

// A land unit on its way to the nearest goal of its side
class Traveler
{
public:
    Tile_coordinate location;
    uint32_t        move_type_bits{0};
    int             move_points   {1}; // in a round
    double          worth         {0.0};
};

// The travelers of one side, and where they go to
class Travelers
{
public:
    std::vector<Traveler>        units;
    std::vector<Tile_coordinate> goals;
};

// What broken terrain costs both sides: the rounds that their ways over known terrain become longer (doc/hextiles.md "Bot")
class Delay_valuation
{
public:
    explicit Delay_valuation(const Tiles& tiles);

    // Again when anything has changed. The state is of a Known_state and has to stay until the next start().
    void start(const Game_state& state, int player, const Travelers& enemies, const Travelers& own);

    // Worth times rounds, of the enemies less that of the own units, when the terrain of the hex becomes its damaged version
    [[nodiscard]] auto get_value(Tile_coordinate position) -> double;

private:
    static constexpr int no_way = -1;

    class Side
    {
    public:
        Travelers                            travelers;
        std::map<uint32_t, std::vector<int>> costs; // by move type: move points from each hex to the nearest goal, or no_way
    };

    [[nodiscard]] auto get_index(Tile_coordinate position) const -> std::size_t;
    [[nodiscard]] auto get_delay(Side& side, Tile_coordinate position) -> double;

    // With the hex as it is, or as if it was damaged
    void find_costs(const std::vector<Tile_coordinate>& goals, uint32_t move_type_bits, std::optional<Tile_coordinate> damaged, std::vector<int>& out_costs);

    const Tiles&      m_tiles;
    const Game_state* m_state {nullptr};
    int               m_player{no_player};
    Side              m_enemies;
    Side              m_own;

    std::vector<int>                             m_damaged_costs; // scratch
    std::vector<std::pair<int, Tile_coordinate>> m_open;          // scratch
};

} // namespace hextiles
