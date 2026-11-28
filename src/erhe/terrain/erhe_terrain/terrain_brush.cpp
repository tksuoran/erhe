#include "erhe_terrain/terrain_brush.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace erhe::terrain {

auto get_brush_weight(const float distance, const float radius, const float falloff) -> float
{
    const float inner = radius * (1.0f - std::clamp(falloff, 0.0f, 1.0f));
    if (distance <= inner) {
        return 1.0f;
    }
    if (distance >= radius) {
        return 0.0f;
    }
    const float t = (distance - inner) / (radius - inner);
    const float s = t * t * (3.0f - (2.0f * t));
    return 1.0f - s;
}

auto get_max_dab_radius(const float sample_spacing) -> float
{
    return static_cast<float>(max_dab_radius_samples) * sample_spacing;
}

auto is_valid_brush_dab(const Terrain_data& terrain, const Brush_dab& dab) -> bool
{
    return
        std::isfinite(dab.center.x) && std::isfinite(dab.center.y) &&
        std::isfinite(dab.radius) && (dab.radius > 0.0f) && (dab.radius <= get_max_dab_radius(terrain.get_sample_spacing())) &&
        std::isfinite(dab.strength) && std::isfinite(dab.falloff) && std::isfinite(dab.time_step) &&
        std::isfinite(dab.reference_height);
}

namespace {

auto layout_index(const int i, const int j, const Sample_rectangle& layout) -> std::size_t
{
    return
        (static_cast<std::size_t>(j - layout.min.y) * static_cast<std::size_t>(layout.width())) +
        static_cast<std::size_t>(i - layout.min.x);
}

}

auto apply_dab(Terrain_data& terrain, const Brush_dab& dab, Dab_scratch& scratch, Stroke_record* const record) -> Sample_rectangle
{
    ERHE_VERIFY(is_valid_brush_dab(terrain, dab));
    const float spacing = terrain.get_sample_spacing();

    const float rate_step = dab.strength * dab.time_step;
    if (!(rate_step > 0.0f)) {
        return {};
    }
    const float rate = std::min(1.0f, rate_step);

    // Clamped to the allocated samples in float, before the conversion to int.
    const Sample_rectangle allocated = terrain.get_allocated_bounds();
    if (allocated.is_empty()) {
        return {};
    }
    const float x_first = std::max(std::ceil ((dab.center.x - dab.radius) / spacing), static_cast<float>(allocated.min.x));
    const float z_first = std::max(std::ceil ((dab.center.y - dab.radius) / spacing), static_cast<float>(allocated.min.y));
    const float x_last  = std::min(std::floor((dab.center.x + dab.radius) / spacing), static_cast<float>(allocated.max.x - 1));
    const float z_last  = std::min(std::floor((dab.center.y + dab.radius) / spacing), static_cast<float>(allocated.max.y - 1));
    if ((x_first > x_last) || (z_first > z_last)) {
        return {};
    }
    const Sample_rectangle candidates = Sample_rectangle::from_inclusive(
        glm::ivec2{static_cast<int>(x_first), static_cast<int>(z_first)},
        glm::ivec2{static_cast<int>(x_last),  static_cast<int>(z_last)}
    );

    // One sample of border for the 3 x 3 neighbourhood of smooth.
    const Sample_rectangle layout = candidates.expand(1);
    terrain.gather_heights(layout, scratch.heights, scratch.valid);
    scratch.results.assign(scratch.heights.begin(), scratch.heights.end());

    Sample_rectangle changed{};
    for (int j = candidates.min.y; j < candidates.max.y; ++j) {
        for (int i = candidates.min.x; i < candidates.max.x; ++i) {
            const std::size_t index = layout_index(i, j, layout);
            if (scratch.valid[index] == 0) {
                continue;
            }
            const glm::vec2 position{static_cast<float>(i) * spacing, static_cast<float>(j) * spacing};
            const float     weight = get_brush_weight(glm::distance(position, dab.center), dab.radius, dab.falloff);
            if (!(weight > 0.0f)) {
                continue;
            }
            const float height     = scratch.heights[index];
            float       new_height = height;
            switch (dab.operation) {
                case Brush_operation::raise:
                case Brush_operation::lower: {
                    const float scaled = dab.strength * weight;
                    const float amount = scaled * dab.time_step;
                    new_height = (dab.operation == Brush_operation::raise) ? (height + amount) : (height - amount);
                    break;
                }
                case Brush_operation::smooth: {
                    float sum   = 0.0f;
                    int   count = 0;
                    for (int dj = -1; dj <= 1; ++dj) {
                        for (int di = -1; di <= 1; ++di) {
                            const std::size_t neighbour = layout_index(i + di, j + dj, layout);
                            if (scratch.valid[neighbour] != 0) {
                                sum = sum + scratch.heights[neighbour];
                                ++count;
                            }
                        }
                    }
                    const float mean  = sum / static_cast<float>(count);
                    const float share = weight * rate; // in (0, 1]: weight and rate both are
                    const float delta = (mean - height) * share;
                    new_height = height + delta;
                    break;
                }
                case Brush_operation::flatten: {
                    const float share = weight * rate;
                    const float delta = (dab.reference_height - height) * share;
                    new_height = height + delta;
                    break;
                }
            }
            if (new_height != height) {
                scratch.results[index] = new_height;
                changed.include(glm::ivec2{i, j});
            }
        }
    }

    if (changed.is_empty()) {
        return {};
    }
    if (record != nullptr) {
        record->capture_before(terrain, changed);
    }
    terrain.write_heights(changed, layout, std::span<const float>{scratch.results});
    return changed;
}

auto Stroke_record::get_tile_rectangle(const glm::ivec2 tile) -> Sample_rectangle
{
    const glm::ivec2 first = tile * stroke_tile_size;
    return Sample_rectangle{.min = first, .max = first + glm::ivec2{stroke_tile_size, stroke_tile_size}};
}

void Stroke_record::capture_before(const Terrain_data& terrain, const Sample_rectangle& rectangle)
{
    ERHE_VERIFY(!m_finished);
    ERHE_VERIFY((terrain.get_region_size() % stroke_tile_size) == 0);
    if (rectangle.is_empty()) {
        return;
    }
    const glm::ivec2 first_tile{floor_div(rectangle.min.x, stroke_tile_size), floor_div(rectangle.min.y, stroke_tile_size)};
    const glm::ivec2 last_tile {floor_div(rectangle.max.x - 1, stroke_tile_size), floor_div(rectangle.max.y - 1, stroke_tile_size)};
    for (int ty = first_tile.y; ty <= last_tile.y; ++ty) {
        for (int tx = first_tile.x; tx <= last_tile.x; ++tx) {
            const glm::ivec2 tile_coordinate{tx, ty};
            if (m_tile_index.contains(tile_coordinate)) {
                continue;
            }
            const Sample_rectangle tile_rectangle = get_tile_rectangle(tile_coordinate);
            if (!terrain.is_allocated(tile_rectangle.min)) {
                continue;
            }
            std::unique_ptr<Tile> tile = std::make_unique<Tile>();
            tile->coordinate = tile_coordinate;
            terrain.read_heights(tile_rectangle, std::span<float>{tile->before});
            m_tile_index.emplace(tile_coordinate, m_tiles.size());
            m_tiles.push_back(std::move(tile));
        }
    }
}

void Stroke_record::finish(const Terrain_data& terrain)
{
    ERHE_VERIFY(!m_finished);
    std::size_t kept = 0;
    for (std::size_t i = 0, end = m_tiles.size(); i < end; ++i) {
        Tile& tile = *m_tiles[i];
        terrain.read_heights(get_tile_rectangle(tile.coordinate), std::span<float>{tile.after});
        if (std::memcmp(tile.before.data(), tile.after.data(), sizeof(float) * tile_sample_count) == 0) {
            continue;
        }
        if (kept != i) {
            m_tiles[kept] = std::move(m_tiles[i]);
        }
        ++kept;
    }
    m_tiles.resize(kept);
    // Only capture_before() reads the index.
    m_tile_index.clear();
    m_finished = true;
}

void Stroke_record::apply(Terrain_data& terrain, const Side side, std::vector<Sample_rectangle>& out_rectangles) const
{
    ERHE_VERIFY(m_finished);
    out_rectangles.clear();
    for (const std::unique_ptr<Tile>& tile : m_tiles) {
        const Sample_rectangle tile_rectangle = get_tile_rectangle(tile->coordinate);
        ERHE_VERIFY(terrain.is_allocated(tile_rectangle.min));
        const std::array<float, tile_sample_count>& heights = (side == Side::before) ? tile->before : tile->after;
        terrain.write_heights(tile_rectangle, tile_rectangle, std::span<const float>{heights});
        out_rectangles.push_back(tile_rectangle);
    }
}

void Stroke_record::apply_before(Terrain_data& terrain, std::vector<Sample_rectangle>& out_rectangles) const
{
    apply(terrain, Side::before, out_rectangles);
}

void Stroke_record::apply_after(Terrain_data& terrain, std::vector<Sample_rectangle>& out_rectangles) const
{
    apply(terrain, Side::after, out_rectangles);
}

void Stroke_record::clear()
{
    m_tiles.clear();
    m_tile_index.clear();
    m_finished = false;
}

auto Stroke_record::is_finished() const -> bool
{
    return m_finished;
}

auto Stroke_record::is_empty() const -> bool
{
    return m_tiles.empty();
}

auto Stroke_record::get_tile_count() const -> std::size_t
{
    return m_tiles.size();
}

auto Stroke_record::get_byte_size() const -> std::size_t
{
    return m_tiles.size() * sizeof(Tile);
}

auto Stroke_record::get_bounds() const -> Sample_rectangle
{
    Sample_rectangle bounds{};
    for (const std::unique_ptr<Tile>& tile : m_tiles) {
        bounds.include(get_tile_rectangle(tile->coordinate));
    }
    return bounds;
}

}
