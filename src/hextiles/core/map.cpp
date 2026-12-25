#include "map.hpp"

#include "definition_hash.hpp"
#include "tiles.hpp"

#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <vector>

namespace hextiles {

auto Map::width() const -> int
{
    return m_width;
}

auto Map::height() const -> int
{
    return m_height;
}

void Map::reset(const int width, const int height)
{
    ERHE_VERIFY(width > 0);
    ERHE_VERIFY(height > 0);
    m_width  = std::min(std::numeric_limits<uint16_t>::max(), static_cast<uint16_t>(width));
    m_height = std::min(std::numeric_limits<uint16_t>::max(), static_cast<uint16_t>(height));
    m_map.resize(static_cast<size_t>(m_width) * static_cast<size_t>(m_height));
    //m_map.shrink_to_fit();
    std::fill(
        std::begin(m_map),
        std::end(m_map),
        terrain_tile_t{0u}
    );
}

auto Map::read(const Tiles& tiles, File_read_stream& stream, std::string& out_error) -> bool
{
    out_error.clear();
    uint16_t width {0u};
    uint16_t height{0u};
    stream.op(width);
    stream.op(height);
    const std::size_t tile_count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (stream.get_error().empty() && ((tile_count == 0) || (tile_count > static_cast<std::size_t>(max_tile_count)))) {
        out_error = fmt::format("A map of {} x {} tiles is not possible: it has 1 to {} tiles", width, height, max_tile_count);
        return false;
    }
    std::vector<terrain_tile_t> terrain_tiles(stream.get_error().empty() ? tile_count : 0);
    for (terrain_tile_t& terrain_tile : terrain_tiles) {
        unit_tile_t unused_unit_tile{0u}; // the file format has a unit tile in each cell
        stream.op(terrain_tile);
        stream.op(unused_unit_tile);
        if (stream.get_error().empty() && !tiles.is_terrain_tile(terrain_tile)) {
            out_error = fmt::format("The map has the terrain tile {}, which does not exist", terrain_tile);
            return false;
        }
    }
    if (!stream.get_error().empty()) {
        out_error = stream.get_error();
        return false;
    }
    if (!stream.is_at_end()) {
        out_error = fmt::format("The file is longer than a map of {} x {} tiles", width, height);
        return false;
    }
    m_width  = width;
    m_height = height;
    m_map.assign(terrain_tiles.begin(), terrain_tiles.end());
    return true;
}

void Map::write(Write_stream& stream) const
{
    const unit_tile_t unused_unit_tile{0u};
    stream.op(m_width);
    stream.op(m_height);
    for (const terrain_tile_t& terrain_tile : m_map) {
        stream.op(terrain_tile);
        stream.op(unused_unit_tile);
    }
}

auto Map::contains(const Tile_coordinate tile_coordinate) const -> bool
{
    return
        (tile_coordinate.x >= coordinate_t{0}) &&
        (tile_coordinate.y >= coordinate_t{0}) &&
        (tile_coordinate.x < m_width) &&
        (tile_coordinate.y < m_height);
}

auto Map::get_terrain_tile(Tile_coordinate tile_coordinate) const -> terrain_tile_t
{
    ERHE_VERIFY(tile_coordinate.x >= coordinate_t{0});
    ERHE_VERIFY(tile_coordinate.y >= coordinate_t{0});
    ERHE_VERIFY(tile_coordinate.x < m_width);
    ERHE_VERIFY(tile_coordinate.y < m_height);
    const size_t index =
        static_cast<size_t>(tile_coordinate.x) +
        static_cast<size_t>(tile_coordinate.y) * static_cast<size_t>(m_width);
    return m_map[index];
}

void Map::set_terrain_tile(Tile_coordinate tile_coordinate, terrain_tile_t terrain_tile)
{
    ERHE_VERIFY(tile_coordinate.x >= coordinate_t{0});
    ERHE_VERIFY(tile_coordinate.y >= coordinate_t{0});
    ERHE_VERIFY(tile_coordinate.x < m_width);
    ERHE_VERIFY(tile_coordinate.y < m_height);
    const size_t index =
        static_cast<size_t>(tile_coordinate.x) +
        static_cast<size_t>(tile_coordinate.y) * static_cast<size_t>(m_width);
    m_map[index] = terrain_tile;
}

auto Map::wrap(Tile_coordinate in) const -> Tile_coordinate
{
    Tile_coordinate ret = in;
    while (ret.x >= m_width) {
        ret.x -= static_cast<coordinate_t>(m_width);
    }
    while (ret.x < coordinate_t{0}) {
        ret.x += static_cast<coordinate_t>(m_width);
    }
    while (ret.y >= m_height) {
        ret.y -= static_cast<coordinate_t>(m_height);
    }
    while (ret.y < coordinate_t{0}) {
        ret.y += static_cast<coordinate_t>(m_height);
    }
    ERHE_VERIFY(ret.x >= coordinate_t{0});
    ERHE_VERIFY(ret.y >= coordinate_t{0});
    ERHE_VERIFY(ret.x < m_width);
    ERHE_VERIFY(ret.y < m_height);

    return ret;
}

auto Map::wrap_center(Tile_coordinate in) const -> Tile_coordinate
{
    Tile_coordinate ret = in;
    while (ret.x >= m_width / 2) {
        ret.x -= static_cast<coordinate_t>(m_width);
    }
    while (ret.x < -m_width / 2) {
        ret.x += static_cast<coordinate_t>(m_width);
    }
    while (ret.y >= m_height / 2) {
        ret.y -= static_cast<coordinate_t>(m_height);
    }
    while (ret.y < -m_height / 2) {
        ret.y += static_cast<coordinate_t>(m_height);
    }
    return ret;
}

auto Map::neighbor(
    Tile_coordinate position,
    direction_t     direction
) const -> Tile_coordinate
{
    return wrap(position.neighbor(direction));
}

void Map::for_each_tile(const std::function<void(Tile_coordinate position)>& op) const
{
    for (coordinate_t ty = 0; ty < m_height; ++ty) {
        for (coordinate_t tx = 0; tx < m_width; ++tx) {
            const Tile_coordinate tile_position{tx, ty};
            op(tile_position);
        }
    }
}

void Map::hex_circle(
    const Tile_coordinate                                      center_position,
    int                                                        r0,
    const int                                                  r1,
    const std::function<void(const Tile_coordinate position)>& op
) const
{
    ERHE_VERIFY(r0 >= 0);
    ERHE_VERIFY(r1 >= r0);

    if (r0 == 0) {
        op(center_position);
        r0 = 1;
    }

    constexpr direction_t offset{2};

    for (int radius = r0; radius <= r1; ++radius) {
        auto position = center_position;
        for (int i = 0; i < radius; ++i) {
            position = wrap(position.neighbor(direction_north));
        }
        for (auto direction = direction_first; direction < direction_count; ++direction) {
            for (int i = 0; i < radius; ++i) {
                position = wrap(position.neighbor((direction + offset) % direction_count));
                op(position);
            }
        }
    }
}

auto Map::distance(
    const Tile_coordinate& lhs,
    const Tile_coordinate& rhs
) const -> int
{
    const Tile_coordinate d = wrap_center(rhs - lhs);

    // Odd columns are half a hex lower than even columns, so y is counted in half hexes
    int offset = 0;
    if (d.is_odd()) {
        offset = lhs.is_odd() ? 1 : -1;
    }
    const int dx        = std::abs(d.x);
    const int direct_dy = std::abs((2 * d.y) + offset);
    const int dy        = std::min(direct_dy, (2 * m_height) - direct_dy);

    return (dx > dy) ? dx : ((dx + dy) / 2);
}

void Map::add_to_hash(Content_hash& hash) const
{
    const auto& [width, height, terrain_tiles] = *this; // a new member does not compile until it is added here
    hash.add(width);
    hash.add(height);
    for (const terrain_tile_t terrain_tile : terrain_tiles) {
        hash.add(terrain_tile);
    }
}

} // namespace hextiles
