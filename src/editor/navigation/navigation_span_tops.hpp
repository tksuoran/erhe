#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace editor {

// The area of a kept span top: the one the region build sees (doc/editor/navigation.md "Span tops").
enum class Navigation_span_area : uint8_t {
    none     = 0,
    steep    = 1,
    walkable = 2 // forced_walkable included
};

inline constexpr std::size_t c_navigation_span_area_count = 3;

// One span top: its column in the build's cell grid and its top in cell heights above the grid origin.
class Navigation_span_top
{
public:
    int32_t              x   {0};
    int32_t              z   {0};
    uint16_t             top {0};
    Navigation_span_area area{Navigation_span_area::none};
};

// The spans of one tile's heightfield without its border columns.
class Navigation_span_tile
{
public:
    static constexpr uint16_t top_mask   = 0x1fffu; // 13 bits, Recast's RC_SPAN_HEIGHT_BITS
    static constexpr int      area_shift = 13;
    static constexpr uint16_t area_mask  = 0x3u;
    static constexpr uint16_t last_bit   = 0x8000u; // the highest span of its column

    [[nodiscard]] static constexpr auto pack(const uint16_t top, const Navigation_span_area area) -> uint16_t
    {
        return static_cast<uint16_t>((top & top_mask) | (static_cast<uint16_t>(area) << area_shift));
    }

    int32_t               tile_x{0};
    int32_t               tile_y{0};
    std::vector<uint8_t>  column_mask; // one bit per column, x fastest: set where the column has spans
    std::vector<uint16_t> spans;       // per marked column, bottom up: pack(), last_bit on its highest
};

// One rectangle of span tops of one area at one top, inclusive cell column bounds.
class Navigation_span_rectangle
{
public:
    int32_t              x0  {0};
    int32_t              z0  {0};
    int32_t              x1  {0};
    int32_t              z1  {0};
    uint16_t             top {0};
    Navigation_span_area area{Navigation_span_area::none};
};

// The span tops a build kept (Navigation_build_settings::keep_span_tops); immutable once built.
class Navigation_span_tops
{
public:
    glm::vec3                         origin     {0.0f}; // the build bounds' minimum: column (0, 0) and top 0
    float                             cell_size  {0.0f};
    float                             cell_height{0.0f};
    int32_t                           tile_size  {0};    // columns per tile edge
    std::vector<Navigation_span_tile> tiles;             // tile grid order, tiles with spans only
    std::size_t                       span_count {0};
    std::array<std::size_t, c_navigation_span_area_count> area_counts{};

    [[nodiscard]] auto get_byte_count() const -> std::size_t
    {
        std::size_t bytes = sizeof(Navigation_span_tops) + (tiles.capacity() * sizeof(Navigation_span_tile));
        for (const Navigation_span_tile& tile : tiles) {
            bytes += tile.column_mask.capacity() + (tile.spans.capacity() * sizeof(uint16_t));
        }
        return bytes;
    }

    [[nodiscard]] auto get_top_y(const uint16_t top) const -> float
    {
        return origin.y + (static_cast<float>(top) * cell_height);
    }

    // Calls visit(const Navigation_span_top&) per span: tiles in order, columns x fastest, spans bottom up.
    template <typename Visit>
    void for_each_span(Visit&& visit) const
    {
        const int32_t column_count = tile_size * tile_size;
        for (const Navigation_span_tile& tile : tiles) {
            std::size_t span_index = 0;
            for (int32_t column = 0; column < column_count; ++column) {
                if ((tile.column_mask[static_cast<std::size_t>(column >> 3)] & (1u << (column & 7))) == 0) {
                    continue;
                }
                const int32_t x = (tile.tile_x * tile_size) + (column % tile_size);
                const int32_t z = (tile.tile_y * tile_size) + (column / tile_size);
                for (;;) {
                    const uint16_t packed = tile.spans[span_index++];
                    visit(Navigation_span_top{
                        .x    = x,
                        .z    = z,
                        .top  = static_cast<uint16_t>(packed & Navigation_span_tile::top_mask),
                        .area = static_cast<Navigation_span_area>((packed >> Navigation_span_tile::area_shift) & Navigation_span_tile::area_mask)
                    });
                    if ((packed & Navigation_span_tile::last_bit) != 0) {
                        break;
                    }
                }
            }
        }
    }
};

// Clears and fills out_rectangles: per tile, neighbouring span tops of one area at one top merged into rectangles
// (runs along x, then equal runs along z); every span top lies in exactly one rectangle.
void make_navigation_span_rectangles(const Navigation_span_tops& span_tops, std::vector<Navigation_span_rectangle>& out_rectangles);

} // namespace editor
