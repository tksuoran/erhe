#include "erhe_terrain/terrain_brush.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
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

auto get_shape_weight(
    const Brush_shape shape,
    const glm::vec2   center,
    const float       center_height,
    const glm::vec2   position,
    const float       height,
    const float       radius,
    const float       falloff
) -> float
{
    if (shape == Brush_shape::circle) {
        return get_brush_weight(glm::distance(position, center), radius, falloff);
    }
    const glm::vec3 offset{position.x - center.x, height - center_height, position.y - center.y};
    return get_brush_weight(glm::length(offset), radius, falloff);
}

auto is_valid_brush_shape(const Brush_shape shape) -> bool
{
    return (shape == Brush_shape::sphere) || (shape == Brush_shape::circle);
}

auto get_smudge_pickup_share(const float rate, const float time_step) -> float
{
    // expm1 keeps the small shares of short time steps exact.
    return static_cast<float>(-std::expm1(-static_cast<double>(rate) * static_cast<double>(time_step)));
}

auto is_valid_smudge_patch_anchor(const Smudge_patch_anchor anchor) -> bool
{
    return (anchor == Smudge_patch_anchor::sample_grid) || (anchor == Smudge_patch_anchor::brush_center);
}

auto get_smudge_patch_frame(const Terrain_data& terrain, const glm::vec2 center, const float radius, const Smudge_patch_anchor anchor) -> Smudge_patch_frame
{
    const float spacing = terrain.get_sample_spacing();
    Smudge_patch_frame frame{};
    frame.reach = std::max(1, static_cast<int>(std::ceil(radius / spacing)));
    const Sample_rectangle allocated = terrain.get_allocated_bounds();
    const glm::vec2        scaled    = center / spacing;
    const glm::vec2        snapped   = (anchor == Smudge_patch_anchor::sample_grid) ? glm::round(scaled) : glm::floor(scaled);
    if (anchor == Smudge_patch_anchor::brush_center) {
        frame.fraction = scaled - snapped;
    }
    // Clamped in float before the conversion to int; a clamped frame reads no allocated sample.
    const float reach  = static_cast<float>(frame.reach);
    const glm::vec2 lowest {static_cast<float>(allocated.min.x) - reach - 2.0f, static_cast<float>(allocated.min.y) - reach - 2.0f};
    const glm::vec2 highest{static_cast<float>(allocated.max.x) + reach + 1.0f, static_cast<float>(allocated.max.y) + reach + 1.0f};
    const glm::vec2 clamped = glm::clamp(snapped, lowest, highest);
    if (clamped != snapped) {
        frame.fraction = glm::vec2{0.0f, 0.0f};
    }
    // A fraction that rounds up to 1 is the next sample.
    frame.fraction = glm::min(frame.fraction, glm::vec2{std::nextafter(1.0f, 0.0f)});
    frame.base    = glm::ivec2{static_cast<int>(clamped.x), static_cast<int>(clamped.y)};
    frame.samples = Sample_rectangle{.min = frame.base - glm::ivec2{frame.reach}, .max = frame.base + glm::ivec2{frame.reach + 2}};
    return frame;
}

auto get_pickup_taps(const int base, const float fraction, const int cell) -> Smudge_taps
{
    if (fraction == 0.0f) {
        return Smudge_taps{.index = {base + cell, 0}, .weight = {1.0f, 0.0f}, .count = 1};
    }
    return Smudge_taps{.index = {base + cell, base + cell + 1}, .weight = {1.0f - fraction, fraction}, .count = 2};
}

auto get_push_taps(const int base, const float fraction, const int sample) -> Smudge_taps
{
    if (fraction == 0.0f) {
        return Smudge_taps{.index = {sample - base, 0}, .weight = {1.0f, 0.0f}, .count = 1};
    }
    return Smudge_taps{.index = {sample - base - 1, sample - base}, .weight = {fraction, 1.0f - fraction}, .count = 2};
}

auto get_max_dab_radius(const float sample_spacing) -> float
{
    return static_cast<float>(max_dab_radius_samples) * sample_spacing;
}

auto is_valid_dab_shape(
    const Terrain_data& terrain,
    const glm::vec2     center,
    const float         radius,
    const float         strength,
    const float         falloff,
    const float         time_step
) -> bool
{
    return
        std::isfinite(center.x) && std::isfinite(center.y) &&
        std::isfinite(radius) && (radius >= 0.0f) && (radius <= get_max_dab_radius(terrain.get_sample_spacing())) &&
        std::isfinite(strength) && std::isfinite(falloff) && std::isfinite(time_step);
}

auto is_valid_brush_dab(const Terrain_data& terrain, const Brush_dab& dab) -> bool
{
    return
        is_valid_dab_shape(terrain, dab.center, dab.radius, dab.strength, dab.falloff, dab.time_step) &&
        std::isfinite(dab.reference_height) &&
        is_valid_brush_shape(dab.shape) && std::isfinite(dab.center_height) &&
        is_valid_smudge_patch_anchor(dab.patch_anchor);
}

auto get_dab_sample_rectangle(const Terrain_data& terrain, const glm::vec2 center, const float radius) -> Sample_rectangle
{
    const Sample_rectangle allocated = terrain.get_allocated_bounds();
    if (allocated.is_empty()) {
        return {};
    }
    const float spacing = terrain.get_sample_spacing();
    const float x_first = std::max(std::ceil ((center.x - radius) / spacing), static_cast<float>(allocated.min.x));
    const float z_first = std::max(std::ceil ((center.y - radius) / spacing), static_cast<float>(allocated.min.y));
    const float x_last  = std::min(std::floor((center.x + radius) / spacing), static_cast<float>(allocated.max.x - 1));
    const float z_last  = std::min(std::floor((center.y + radius) / spacing), static_cast<float>(allocated.max.y - 1));
    if ((x_first > x_last) || (z_first > z_last)) {
        return {};
    }
    return Sample_rectangle::from_inclusive(
        glm::ivec2{static_cast<int>(x_first), static_cast<int>(z_first)},
        glm::ivec2{static_cast<int>(x_last),  static_cast<int>(z_last)}
    );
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
    ERHE_VERIFY(dab.operation != Brush_operation::smudge);
    const float spacing = terrain.get_sample_spacing();

    const float rate_step = dab.strength * dab.time_step;
    if (!(rate_step > 0.0f)) {
        return {};
    }
    const float rate = std::min(1.0f, rate_step);

    const Sample_rectangle candidates = get_dab_sample_rectangle(terrain, dab.center, dab.radius);
    if (candidates.is_empty()) {
        return {};
    }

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
            const float     height = scratch.heights[index];
            const float     weight = get_shape_weight(dab.shape, dab.center, dab.center_height, position, height, dab.radius, dab.falloff);
            if (!(weight > 0.0f)) {
                continue;
            }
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
                case Brush_operation::smudge: {
                    break; // apply_smudge_dab()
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

auto apply_smudge_dab(
    Terrain_data&        terrain,
    const Brush_dab&     dab,
    Height_smudge_patch& patch,
    Dab_scratch&         scratch,
    Stroke_record* const record
) -> Sample_rectangle
{
    ERHE_VERIFY(is_valid_brush_dab(terrain, dab));
    ERHE_VERIFY(dab.operation == Brush_operation::smudge);
    const float push_step = smudge_push_rate * dab.time_step;
    if (!(push_step > 0.0f) || terrain.get_allocated_bounds().is_empty()) {
        return {};
    }
    const float push_rate = std::min(1.0f, push_step);
    const float pickup    = std::max(0.0f, get_smudge_pickup_share(dab.strength, dab.time_step));

    const Smudge_patch_frame frame   = get_smudge_patch_frame(terrain, dab.center, dab.radius, dab.patch_anchor);
    const Sample_rectangle&  layout  = frame.samples;
    const int                side    = (2 * frame.reach) + 1;
    const std::size_t        cells   = static_cast<std::size_t>(side) * static_cast<std::size_t>(side);
    terrain.gather_heights(layout, scratch.heights, scratch.valid);

    // The terrain under cell (di, dj), read before the push; false where a sample it reads is not allocated.
    const auto read_terrain = [&](const int di, const int dj, float& out_value) -> bool {
        const Smudge_taps x_taps = get_pickup_taps(frame.base.x, frame.fraction.x, di);
        const Smudge_taps z_taps = get_pickup_taps(frame.base.y, frame.fraction.y, dj);
        bool first = true;
        for (int tz = 0; tz < z_taps.count; ++tz) {
            for (int tx = 0; tx < x_taps.count; ++tx) {
                const std::size_t index = layout_index(x_taps.index[tx], z_taps.index[tz], layout);
                if (scratch.valid[index] == 0) {
                    return false;
                }
                const float term = (x_taps.weight[tx] * z_taps.weight[tz]) * scratch.heights[index];
                out_value = first ? term : (out_value + term);
                first = false;
            }
        }
        return true;
    };
    const auto cell_index = [&](const int di, const int dj) -> std::size_t {
        return (static_cast<std::size_t>(dj + frame.reach) * static_cast<std::size_t>(side)) + static_cast<std::size_t>(di + frame.reach);
    };

    const bool capture = (patch.reach != frame.reach);
    if (capture) {
        patch.reach = frame.reach;
        patch.values.resize(cells);
        patch.valid.resize(cells);
    }
    for (int dj = -frame.reach; dj <= frame.reach; ++dj) {
        for (int di = -frame.reach; di <= frame.reach; ++di) {
            const std::size_t cell  = cell_index(di, dj);
            float             value = 0.0f;
            if (!read_terrain(di, dj, value)) {
                if (capture) {
                    patch.valid[cell] = 0;
                }
                continue;
            }
            if (capture || (patch.valid[cell] == 0)) {
                patch.values[cell] = value;
                patch.valid[cell]  = 1;
            } else {
                patch.values[cell] = patch.values[cell] + ((value - patch.values[cell]) * pickup);
            }
        }
    }
    if (capture) {
        return {};
    }

    const Sample_rectangle candidates = get_dab_sample_rectangle(terrain, dab.center, dab.radius);
    if (candidates.is_empty()) {
        return {};
    }
    ERHE_VERIFY(layout.intersect(candidates) == candidates);
    scratch.results.assign(scratch.heights.begin(), scratch.heights.end());
    const float spacing = terrain.get_sample_spacing();
    Sample_rectangle changed{};
    for (int j = candidates.min.y; j < candidates.max.y; ++j) {
        for (int i = candidates.min.x; i < candidates.max.x; ++i) {
            const std::size_t index = layout_index(i, j, layout);
            if (scratch.valid[index] == 0) {
                continue;
            }
            const glm::vec2 position{static_cast<float>(i) * spacing, static_cast<float>(j) * spacing};
            const float     height = scratch.heights[index];
            const float     weight = get_shape_weight(dab.shape, dab.center, dab.center_height, position, height, dab.radius, dab.falloff);
            if (!(weight > 0.0f)) {
                continue;
            }
            // The patch at the sample: all cells it reads valid, else no push.
            const Smudge_taps x_taps = get_push_taps(frame.base.x, frame.fraction.x, i);
            const Smudge_taps z_taps = get_push_taps(frame.base.y, frame.fraction.y, j);
            float target = 0.0f;
            bool  first  = true;
            bool  valid  = true;
            for (int tz = 0; valid && (tz < z_taps.count); ++tz) {
                for (int tx = 0; tx < x_taps.count; ++tx) {
                    // A cell beyond the patch carries nothing: the dab rectangle and the frame round separately.
                    const bool        inside = (std::abs(x_taps.index[tx]) <= frame.reach) && (std::abs(z_taps.index[tz]) <= frame.reach);
                    const std::size_t cell   = inside ? cell_index(x_taps.index[tx], z_taps.index[tz]) : 0;
                    if (!inside || (patch.valid[cell] == 0)) {
                        valid = false;
                        break;
                    }
                    const float term = (x_taps.weight[tx] * z_taps.weight[tz]) * patch.values[cell];
                    target = first ? term : (target + term);
                    first  = false;
                }
            }
            if (!valid) {
                continue;
            }
            const float new_height = height + ((target - height) * (weight * push_rate));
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

void Height_layer::read(const Terrain_data& terrain, const Sample_rectangle& rectangle, const std::span<Sample> out)
{
    terrain.read_heights(rectangle, out);
}

void Height_layer::write(Terrain_data& terrain, const Sample_rectangle& rectangle, const std::span<const Sample> source)
{
    terrain.write_heights(rectangle, rectangle, source);
}

void Surface_layer::read(const Terrain_data& terrain, const Sample_rectangle& rectangle, const std::span<Sample> out)
{
    terrain.read_surface(rectangle, out);
}

void Surface_layer::write(Terrain_data& terrain, const Sample_rectangle& rectangle, const std::span<const Sample> source)
{
    terrain.write_surface(rectangle, rectangle, source);
}

void Walkability_layer::read(const Terrain_data& terrain, const Sample_rectangle& rectangle, const std::span<Sample> out)
{
    terrain.read_walkability(rectangle, out);
}

void Walkability_layer::write(Terrain_data& terrain, const Sample_rectangle& rectangle, const std::span<const Sample> source)
{
    terrain.write_walkability(rectangle, rectangle, source);
}

void Color_layer::read(const Terrain_data& terrain, const Sample_rectangle& rectangle, const std::span<Sample> out)
{
    terrain.read_color(rectangle, out);
}

void Color_layer::write(Terrain_data& terrain, const Sample_rectangle& rectangle, const std::span<const Sample> source)
{
    terrain.write_color(rectangle, rectangle, source);
}

template <typename Layer>
auto Tile_record<Layer>::get_tile_rectangle(const glm::ivec2 tile) -> Sample_rectangle
{
    const glm::ivec2 first = tile * stroke_tile_size;
    return Sample_rectangle{.min = first, .max = first + glm::ivec2{stroke_tile_size, stroke_tile_size}};
}

template <typename Layer>
void Tile_record<Layer>::capture_before(const Terrain_data& terrain, const Sample_rectangle& rectangle)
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
            Layer::read(terrain, tile_rectangle, std::span<Sample>{tile->before});
            m_tile_index.emplace(tile_coordinate, m_tiles.size());
            m_tiles.push_back(std::move(tile));
        }
    }
}

template <typename Layer>
void Tile_record<Layer>::finish(const Terrain_data& terrain)
{
    ERHE_VERIFY(!m_finished);
    std::size_t kept = 0;
    for (std::size_t i = 0, end = m_tiles.size(); i < end; ++i) {
        Tile& tile = *m_tiles[i];
        Layer::read(terrain, get_tile_rectangle(tile.coordinate), std::span<Sample>{tile.after});
        if (std::memcmp(tile.before.data(), tile.after.data(), sizeof(Sample) * tile_sample_count) == 0) {
            continue;
        }
        if (kept != i) {
            m_tiles[kept] = std::move(m_tiles[i]);
        }
        ++kept;
    }
    m_tiles.resize(kept);
    // The kept tiles only, for find_before().
    m_tile_index.clear();
    for (std::size_t i = 0; i < kept; ++i) {
        m_tile_index.emplace(m_tiles[i]->coordinate, i);
    }
    m_finished = true;
}

template <typename Layer>
void Tile_record<Layer>::apply(Terrain_data& terrain, const Side side, std::vector<Sample_rectangle>& out_rectangles) const
{
    ERHE_VERIFY(m_finished);
    out_rectangles.clear();
    for (const std::unique_ptr<Tile>& tile : m_tiles) {
        const Sample_rectangle tile_rectangle = get_tile_rectangle(tile->coordinate);
        ERHE_VERIFY(terrain.is_allocated(tile_rectangle.min));
        const std::array<Sample, tile_sample_count>& samples = (side == Side::before) ? tile->before : tile->after;
        Layer::write(terrain, tile_rectangle, std::span<const Sample>{samples});
        out_rectangles.push_back(tile_rectangle);
    }
}

template <typename Layer>
void Tile_record<Layer>::apply_before(Terrain_data& terrain, std::vector<Sample_rectangle>& out_rectangles) const
{
    apply(terrain, Side::before, out_rectangles);
}

template <typename Layer>
void Tile_record<Layer>::apply_after(Terrain_data& terrain, std::vector<Sample_rectangle>& out_rectangles) const
{
    apply(terrain, Side::after, out_rectangles);
}

template <typename Layer>
void Tile_record<Layer>::clear()
{
    m_tiles.clear();
    m_tile_index.clear();
    m_finished = false;
}

template <typename Layer>
auto Tile_record<Layer>::is_finished() const -> bool
{
    return m_finished;
}

template <typename Layer>
auto Tile_record<Layer>::is_empty() const -> bool
{
    return m_tiles.empty();
}

template <typename Layer>
auto Tile_record<Layer>::get_tile_count() const -> std::size_t
{
    return m_tiles.size();
}

template <typename Layer>
auto Tile_record<Layer>::get_byte_size() const -> std::size_t
{
    return m_tiles.size() * sizeof(Tile);
}

template <typename Layer>
auto Tile_record<Layer>::get_bounds() const -> Sample_rectangle
{
    Sample_rectangle bounds{};
    for (const std::unique_ptr<Tile>& tile : m_tiles) {
        bounds.include(get_tile_rectangle(tile->coordinate));
    }
    return bounds;
}

template <typename Layer>
auto Tile_record<Layer>::find_before(const glm::ivec2 sample) const -> const Sample*
{
    ERHE_VERIFY(m_finished);
    const glm::ivec2 tile_coordinate{floor_div(sample.x, stroke_tile_size), floor_div(sample.y, stroke_tile_size)};
    const std::map<glm::ivec2, std::size_t, Region_coordinate_less>::const_iterator found = m_tile_index.find(tile_coordinate);
    if (found == m_tile_index.end()) {
        return nullptr;
    }
    const glm::ivec2  local = sample - (tile_coordinate * stroke_tile_size);
    const std::size_t index = (static_cast<std::size_t>(local.y) * static_cast<std::size_t>(stroke_tile_size)) + static_cast<std::size_t>(local.x);
    return &m_tiles[found->second]->before[index];
}

template class Tile_record<Height_layer>;
template class Tile_record<Surface_layer>;
template class Tile_record<Walkability_layer>;
template class Tile_record<Color_layer>;

auto get_before_height(const Stroke_record& record, const Terrain_data& terrain, const glm::vec2 position) -> std::optional<float>
{
    // A height stroke changes no allocation, so the quads before the stroke are the present ones.
    const std::optional<Quad_location> located = terrain.locate_quad(position);
    if (!located.has_value()) {
        return {};
    }
    const Quad_location&             location = located.value();
    const std::array<glm::ivec2, 4>  corners{glm::ivec2{0, 0}, glm::ivec2{1, 0}, glm::ivec2{0, 1}, glm::ivec2{1, 1}};
    float height = 0.0f;
    for (std::size_t corner = 0; corner < 4; ++corner) {
        const float weight = location.weights[static_cast<glm::length_t>(corner)];
        if (weight == 0.0f) {
            continue;
        }
        const glm::ivec2   sample = location.quad + corners[corner];
        const float* const before = record.find_before(sample);
        const float        value  = (before != nullptr) ? *before : *terrain.find_sample(sample);
        height = height + (weight * value);
    }
    return height;
}

}
