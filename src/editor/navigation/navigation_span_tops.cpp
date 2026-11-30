#include "navigation/navigation_span_tops.hpp"

#include <algorithm>
#include <tuple>

namespace editor {

namespace {

// A span top of a row, or a run of them: ordered by area, top, then x.
class Row_entry
{
public:
    uint8_t  area{0};
    uint16_t top {0};
    int32_t  x0  {0};
    int32_t  x1  {0};
    std::size_t rectangle{0}; // a run's rectangle in the output

    [[nodiscard]] auto key() const -> std::tuple<uint8_t, uint16_t, int32_t>
    {
        return std::tuple<uint8_t, uint16_t, int32_t>{area, top, x0};
    }
};

} // anonymous namespace

void make_navigation_span_rectangles(const Navigation_span_tops& span_tops, std::vector<Navigation_span_rectangle>& out_rectangles)
{
    out_rectangles.clear();
    const int32_t tile_size = span_tops.tile_size;
    std::vector<Row_entry> row;
    std::vector<Row_entry> open_previous; // the runs of the previous row, in key order
    std::vector<Row_entry> open_current;
    for (const Navigation_span_tile& tile : span_tops.tiles) {
        open_previous.clear();
        std::size_t span_index = 0;
        for (int32_t z = 0; z < tile_size; ++z) {
            row.clear();
            for (int32_t x = 0; x < tile_size; ++x) {
                const int32_t column = (z * tile_size) + x;
                if ((tile.column_mask[static_cast<std::size_t>(column >> 3)] & (1u << (column & 7))) == 0) {
                    continue;
                }
                for (;;) {
                    const uint16_t packed = tile.spans[span_index++];
                    row.push_back(Row_entry{
                        .area = static_cast<uint8_t>((packed >> Navigation_span_tile::area_shift) & Navigation_span_tile::area_mask),
                        .top  = static_cast<uint16_t>(packed & Navigation_span_tile::top_mask),
                        .x0   = x,
                        .x1   = x
                    });
                    if ((packed & Navigation_span_tile::last_bit) != 0) {
                        break;
                    }
                }
            }
            std::sort(row.begin(), row.end(), [](const Row_entry& lhs, const Row_entry& rhs) { return lhs.key() < rhs.key(); });

            const int32_t global_z  = (tile.tile_y * tile_size) + z;
            const int32_t x_base    = tile.tile_x * tile_size;
            std::size_t   previous  = 0;
            open_current.clear();
            for (std::size_t i = 0, end = row.size(); i < end; ) {
                Row_entry run = row[i];
                std::size_t j = i + 1;
                while ((j < end) && (row[j].area == run.area) && (row[j].top == run.top) && (row[j].x0 == (run.x1 + 1))) {
                    run.x1 = row[j].x0;
                    ++j;
                }
                i = j;
                while ((previous < open_previous.size()) && (open_previous[previous].key() < run.key())) {
                    ++previous;
                }
                if ((previous < open_previous.size()) && (open_previous[previous].key() == run.key()) && (open_previous[previous].x1 == run.x1)) {
                    run.rectangle = open_previous[previous].rectangle;
                    out_rectangles[run.rectangle].z1 = global_z;
                    ++previous;
                } else {
                    run.rectangle = out_rectangles.size();
                    out_rectangles.push_back(Navigation_span_rectangle{
                        .x0   = x_base + run.x0,
                        .z0   = global_z,
                        .x1   = x_base + run.x1,
                        .z1   = global_z,
                        .top  = run.top,
                        .area = static_cast<Navigation_span_area>(run.area)
                    });
                }
                open_current.push_back(run);
            }
            std::swap(open_previous, open_current);
        }
    }
}

} // namespace editor
