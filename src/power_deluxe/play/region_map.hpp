#pragma once

#include "coordinate.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace power_deluxe {

class Game_state;
class Tiles;

// Known hexes that are connected for a way to move, whatever stands on them. Kept until clear().
class Region_map
{
public:
    explicit Region_map(const Tiles& tiles);

    void clear();

    // Empty for a hex that was not known when the regions were made, or that units of the move type can not enter
    [[nodiscard]] auto find_region(const Game_state& state, int player, uint32_t move_type_bits, Tile_coordinate position) -> std::optional<int>;

    // Share of all hexes of the map
    [[nodiscard]] auto get_share  (const Game_state& state, int player, uint32_t move_type_bits, int region) -> double;

    // False only when both are known to be in different regions
    [[nodiscard]] auto can_connect(const Game_state& state, int player, uint32_t move_type_bits, Tile_coordinate from, Tile_coordinate to) -> bool;
    [[nodiscard]] auto can_come_next_to(const Game_state& state, int player, uint32_t move_type_bits, Tile_coordinate from, Tile_coordinate target) -> bool;

private:
    static constexpr int no_region = -1;

    class Regions
    {
    public:
        std::vector<int> labels; // for each hex
        std::vector<int> sizes;  // of each region
    };

    auto get_regions(const Game_state& state, int player, uint32_t move_type_bits) -> const Regions&;

    const Tiles&                 m_tiles;
    std::map<uint32_t, Regions>  m_regions; // by move type
    std::vector<Tile_coordinate> m_open;    // scratch
};

} // namespace power_deluxe
