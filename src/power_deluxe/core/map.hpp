#pragma once

#include "coordinate.hpp"
#include "stream.hpp"
#include "types.hpp"

#include "etl/vector.h"

#include <functional>
#include <string>

namespace power_deluxe {

class Content_hash;
class Tiles;

// Terrain only; units are in Game_state
class Map
{
public:
    static constexpr int max_tile_count = 160 * 160;

    void reset           (int width, int height);
    // Of a whole file. false with the reason in out_error when it is no map with the terrain of tiles; the map then stays as it was.
    [[nodiscard]] auto read(const Tiles& tiles, File_read_stream& stream, std::string& out_error) -> bool;
    void write           (Write_stream& stream) const;
    auto get_terrain_tile(Tile_coordinate tile_coordinate) const -> terrain_tile_t;
    void set_terrain_tile(Tile_coordinate tile_coordinate, terrain_tile_t terrain_tile);
    auto contains        (Tile_coordinate tile_coordinate) const -> bool;
    auto wrap            (Tile_coordinate in) const -> Tile_coordinate;
    auto wrap_center     (Tile_coordinate in) const -> Tile_coordinate;
    auto neighbor        (Tile_coordinate position, direction_t direction) const -> Tile_coordinate;
    void for_each_tile   (const std::function<void(Tile_coordinate position)>& op) const;
    void hex_circle(
        Tile_coordinate                                      center_position,
        int                                                  r0,
        int                                                  r1,
        const std::function<void(Tile_coordinate position)>& op
    ) const;
    auto width               () const -> int;
    auto height              () const -> int;
    auto distance            (const Tile_coordinate& lhs, const Tile_coordinate& rhs) const -> int;
    void add_to_hash         (Content_hash& hash) const;

    auto operator==(const Map& other) const -> bool = default;

private:
    uint16_t                                    m_width {0u};
    uint16_t                                    m_height{0u};
    etl::vector<terrain_tile_t, max_tile_count> m_map; // ~50 kB
};

} // namespace power_deluxe
