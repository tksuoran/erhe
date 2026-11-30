#include "erhe_terrain/terrain_walkability.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>

namespace erhe::terrain {

namespace {

auto layout_index(const int i, const int j, const Sample_rectangle& layout) -> std::size_t
{
    return
        (static_cast<std::size_t>(j - layout.min.y) * static_cast<std::size_t>(layout.width())) +
        static_cast<std::size_t>(i - layout.min.x);
}

constexpr std::uint32_t c_no_vertex = std::numeric_limits<std::uint32_t>::max();

}

auto is_valid_walkability_dab(const Terrain_data& terrain, const Walkability_dab& dab) -> bool
{
    return
        std::isfinite(dab.center.x) && std::isfinite(dab.center.y) &&
        std::isfinite(dab.radius) && (dab.radius >= 0.0f) && (dab.radius <= get_max_dab_radius(terrain.get_sample_spacing())) &&
        is_valid_brush_shape(dab.shape) && std::isfinite(dab.center_height) &&
        is_valid_walkability(dab.value);
}

auto apply_walkability_dab(
    Terrain_data&                    terrain,
    const Walkability_dab&           dab,
    Walkability_dab_scratch&         scratch,
    Walkability_stroke_record* const record
) -> Sample_rectangle
{
    ERHE_VERIFY(is_valid_walkability_dab(terrain, dab));
    const Sample_rectangle candidates = get_dab_sample_rectangle(terrain, dab.center, dab.radius);
    if (candidates.is_empty()) {
        return {};
    }
    terrain.gather_heights(candidates, scratch.heights, scratch.valid);
    terrain.gather_walkability(candidates, scratch.samples);
    const float      spacing = terrain.get_sample_spacing();
    Sample_rectangle changed{};
    for (int j = candidates.min.y; j < candidates.max.y; ++j) {
        for (int i = candidates.min.x; i < candidates.max.x; ++i) {
            const std::size_t index = layout_index(i, j, candidates);
            if ((scratch.valid[index] == 0) || (scratch.samples[index] == dab.value)) {
                continue;
            }
            // Falloff 0: weight 1 up to and including the radius, 0 beyond.
            const glm::vec2 position{static_cast<float>(i) * spacing, static_cast<float>(j) * spacing};
            const float     weight = get_shape_weight(dab.shape, dab.center, dab.center_height, position, scratch.heights[index], dab.radius, 0.0f);
            if (!(weight > 0.0f)) {
                continue;
            }
            scratch.samples[index] = dab.value;
            changed.include(glm::ivec2{i, j});
        }
    }
    if (changed.is_empty()) {
        return {};
    }
    if (record != nullptr) {
        record->capture_before(terrain, changed);
    }
    terrain.write_walkability(changed, candidates, std::span<const Walkability>{scratch.samples});
    return changed;
}

auto is_valid_walkability_parameters(const Terrain_data& terrain, const Walkability_parameters& parameters) -> bool
{
    const float max_radius = static_cast<float>(max_walkability_smoothing_samples) * terrain.get_sample_spacing();
    return
        std::isfinite(parameters.slope_limit) && (parameters.slope_limit > 0.0f) &&
        (static_cast<double>(parameters.slope_limit) < (0.5 * std::numbers::pi)) &&
        std::isfinite(parameters.smoothing_radius) && (parameters.smoothing_radius >= 0.0f) &&
        (parameters.smoothing_radius <= max_radius);
}

auto get_walkability_score(const Walkability value, const float slope, const float slope_limit) -> float
{
    switch (value) {
        case Walkability::walkable: return  1.0f;
        case Walkability::blocked:  return -1.0f;
        default:                    break;
    }
    const double limit = std::tan(static_cast<double>(slope_limit));
    const double score = (limit - static_cast<double>(slope)) / limit;
    return static_cast<float>(std::clamp(score, -1.0, 1.0));
}

auto Walkability_field::find_score(const glm::ivec2 sample) const -> const float*
{
    if (!samples.contains(sample)) {
        return nullptr;
    }
    const std::size_t index = layout_index(sample.x, sample.y, samples);
    return (valid[index] != 0) ? &scores[index] : nullptr;
}

auto Walkability_field::find_slope(const glm::ivec2 sample) const -> const float*
{
    if (!samples.contains(sample)) {
        return nullptr;
    }
    const std::size_t index = layout_index(sample.x, sample.y, samples);
    return (valid[index] != 0) ? &slopes[index] : nullptr;
}

auto get_walkability_reach(const Terrain_data& terrain, const Walkability_parameters& parameters) -> int
{
    const double spacing = static_cast<double>(terrain.get_sample_spacing());
    const double radius  = static_cast<double>(parameters.smoothing_radius);
    return (radius < spacing) ? 0 : static_cast<int>(std::ceil((3.0 * radius) / spacing));
}

void compute_walkability_field(
    const Terrain_data&           terrain,
    const Walkability_parameters& parameters,
    Walkability_scratch&          scratch,
    Walkability_field&            out
)
{
    compute_walkability_field(terrain, parameters, terrain.get_allocated_bounds(), scratch, out);
}

void compute_walkability_field(
    const Terrain_data&           terrain,
    const Walkability_parameters& parameters,
    const Sample_rectangle&       samples,
    Walkability_scratch&          scratch,
    Walkability_field&            out
)
{
    ERHE_VERIFY(is_valid_walkability_parameters(terrain, parameters));
    // The smoothed heights at a sample's neighbours read up to the reach beyond them.
    out.samples = samples.expand(get_walkability_reach(terrain, parameters) + 1).intersect(terrain.get_allocated_bounds());
    out.slopes.clear();
    out.scores.clear();
    out.valid.clear();
    if (out.samples.is_empty()) {
        return;
    }
    terrain.gather_heights(out.samples, scratch.heights, out.valid);
    terrain.gather_walkability(out.samples, scratch.walkability);
    const int         width   = out.samples.width();
    const int         height  = out.samples.height();
    const std::size_t count   = scratch.heights.size();
    const double      spacing = static_cast<double>(terrain.get_sample_spacing());

    // A Gaussian of standard deviation `radius` in the plan, normalized over the allocated samples.
    scratch.smoothed.resize(count);
    const double radius = static_cast<double>(parameters.smoothing_radius);
    if (radius < spacing) {
        for (std::size_t n = 0; n < count; ++n) {
            scratch.smoothed[n] = static_cast<double>(scratch.heights[n]);
        }
    } else {
        const int reach = get_walkability_reach(terrain, parameters);
        scratch.kernel.resize(static_cast<std::size_t>((2 * reach) + 1));
        for (int k = -reach; k <= reach; ++k) {
            const double d = (static_cast<double>(k) * spacing) / radius;
            scratch.kernel[static_cast<std::size_t>(k + reach)] = std::exp(-0.5 * d * d);
        }
        // Separable: the x pass sums weight * height and weight per sample, the z pass sums both and divides.
        scratch.row_sums.assign(count, 0.0);
        scratch.row_weights.assign(count, 0.0);
        for (int b = 0; b < height; ++b) {
            for (int a = 0; a < width; ++a) {
                double sum    = 0.0;
                double weight = 0.0;
                for (int k = std::max(-reach, -a); k <= std::min(reach, width - 1 - a); ++k) {
                    const std::size_t n = (static_cast<std::size_t>(b) * static_cast<std::size_t>(width)) + static_cast<std::size_t>(a + k);
                    if (out.valid[n] != 0) {
                        const double w = scratch.kernel[static_cast<std::size_t>(k + reach)];
                        sum    += w * static_cast<double>(scratch.heights[n]);
                        weight += w;
                    }
                }
                const std::size_t n = (static_cast<std::size_t>(b) * static_cast<std::size_t>(width)) + static_cast<std::size_t>(a);
                scratch.row_sums[n]    = sum;
                scratch.row_weights[n] = weight;
            }
        }
        for (int b = 0; b < height; ++b) {
            for (int a = 0; a < width; ++a) {
                double sum    = 0.0;
                double weight = 0.0;
                for (int k = std::max(-reach, -b); k <= std::min(reach, height - 1 - b); ++k) {
                    const std::size_t n = (static_cast<std::size_t>(b + k) * static_cast<std::size_t>(width)) + static_cast<std::size_t>(a);
                    const double      w = scratch.kernel[static_cast<std::size_t>(k + reach)];
                    sum    += w * scratch.row_sums[n];
                    weight += w * scratch.row_weights[n];
                }
                const std::size_t n = (static_cast<std::size_t>(b) * static_cast<std::size_t>(width)) + static_cast<std::size_t>(a);
                // An allocated sample has weight at least its own kernel centre.
                scratch.smoothed[n] = (out.valid[n] != 0) ? (sum / weight) : 0.0;
            }
        }
    }

    // Central differences, one sided where a neighbour is not allocated (as make_sample_normal()).
    out.slopes.assign(count, 0.0f);
    out.scores.assign(count, 0.0f);
    const auto difference = [&](const std::size_t n, const bool has_minus, const std::size_t minus, const bool has_plus, const std::size_t plus) -> double {
        if (has_minus && has_plus) {
            return (scratch.smoothed[plus] - scratch.smoothed[minus]) / (2.0 * spacing);
        }
        if (has_plus) {
            return (scratch.smoothed[plus] - scratch.smoothed[n]) / spacing;
        }
        if (has_minus) {
            return (scratch.smoothed[n] - scratch.smoothed[minus]) / spacing;
        }
        return 0.0;
    };
    const std::size_t row = static_cast<std::size_t>(width);
    for (int b = 0; b < height; ++b) {
        for (int a = 0; a < width; ++a) {
            const std::size_t n = (static_cast<std::size_t>(b) * row) + static_cast<std::size_t>(a);
            if (out.valid[n] == 0) {
                continue;
            }
            const bool   x_minus = (a > 0)              && (out.valid[n - 1]   != 0);
            const bool   x_plus  = (a < (width - 1))    && (out.valid[n + 1]   != 0);
            const bool   z_minus = (b > 0)              && (out.valid[n - row] != 0);
            const bool   z_plus  = (b < (height - 1))   && (out.valid[n + row] != 0);
            const double dx      = difference(n, x_minus, n - 1,   x_plus, n + 1);
            const double dz      = difference(n, z_minus, n - row, z_plus, n + row);
            const float  slope   = static_cast<float>(std::sqrt((dx * dx) + (dz * dz)));
            out.slopes[n] = slope;
            out.scores[n] = get_walkability_score(scratch.walkability[n], slope, parameters.slope_limit);
        }
    }
}

auto get_walkability_overlay(const Walkability value, const float score) -> glm::u8vec4
{
    switch (value) {
        case Walkability::walkable: return glm::u8vec4{255, 0, 0, 255};
        case Walkability::blocked:  return glm::u8vec4{0, 0, 255, 255};
        default:                    break;
    }
    return (score > 0.0f) ? glm::u8vec4{255, 0, 0, 0} : glm::u8vec4{0, 255, 0, 0};
}

auto c_str(const Walkability_area area) -> const char*
{
    switch (area) {
        case Walkability_area::blocked:         return "blocked";
        case Walkability_area::steep:           return "steep";
        case Walkability_area::forced_walkable: return "forced_walkable";
        case Walkability_area::walkable:        return "walkable";
        default:                                return "?";
    }
}

namespace {

// Where a vertex of a triangle being split comes from: a grid point, or the crossing of g = 0 on a grid edge.
enum class Edge_kind : unsigned int
{
    x_low = 0, // (i, j) - (i + 1, j)
    x_high,    // (i, j + 1) - (i + 1, j + 1)
    z_low,     // (i, j) - (i, j + 1)
    z_high,    // (i + 1, j) - (i + 1, j + 1)
    diagonal   // (i, j) - (i + 1, j + 1)
};

class Split_corner
{
public:
    glm::ivec2  offset;   // in the quad
    float       score;
    Walkability walkability;
};

}

void make_navigation_triangles(
    const Terrain_data&           terrain,
    const Walkability_parameters& parameters,
    Walkability_scratch&          scratch,
    Navigation_triangles&         out
)
{
    out.positions.clear();
    out.indices.clear();
    out.areas.clear();
    compute_walkability_field(terrain, parameters, scratch, scratch.field);
    const Walkability_field& field = scratch.field;
    if (field.samples.is_empty()) {
        return;
    }
    const Sample_rectangle& bounds  = field.samples;
    const int               width   = bounds.width();
    const std::size_t       row     = static_cast<std::size_t>(width);
    const float             spacing = terrain.get_sample_spacing();

    // Rolling rows: node vertices of sample rows j and j + 1; x edges of rows j and j + 1, z edges and diagonals of
    // quad row j.
    scratch.node_vertices.assign(2 * row, c_no_vertex);
    scratch.edge_vertices.assign(4 * row, c_no_vertex);
    std::size_t node_low  = 0;
    std::size_t node_high = row;
    std::size_t x_low     = 0;
    std::size_t x_high    = row;
    const std::size_t z_row        = 2 * row;
    const std::size_t diagonal_row = 3 * row;

    const auto node_index = [&](const int i, const int j) -> std::size_t {
        return layout_index(i, j, bounds);
    };
    const auto node_position = [&](const int i, const int j) -> glm::vec3 {
        return glm::vec3{static_cast<float>(i) * spacing, scratch.heights[node_index(i, j)], static_cast<float>(j) * spacing};
    };
    const auto emit = [&](const glm::vec3 position) -> std::uint32_t {
        const std::uint32_t vertex = static_cast<std::uint32_t>(out.positions.size());
        out.positions.push_back(position);
        return vertex;
    };

    for (int j = bounds.min.y; j < (bounds.max.y - 1); ++j) {
        const auto grid_vertex = [&](const int i, const int dj) -> std::uint32_t {
            std::uint32_t& slot = scratch.node_vertices[((dj == 0) ? node_low : node_high) + static_cast<std::size_t>(i - bounds.min.x)];
            if (slot == c_no_vertex) {
                slot = emit(node_position(i, j + dj));
            }
            return slot;
        };
        // The crossing of g = 0 on an edge, from its first endpoint (lower j, then lower i).
        const auto edge_vertex = [&](const int i, const Edge_kind kind) -> std::uint32_t {
            glm::ivec2  first{i, j};
            glm::ivec2  second{i + 1, j};
            std::size_t slot_index = x_low;
            switch (kind) {
                case Edge_kind::x_low:    first = {i, j};     second = {i + 1, j};     slot_index = x_low;        break;
                case Edge_kind::x_high:   first = {i, j + 1}; second = {i + 1, j + 1}; slot_index = x_high;       break;
                case Edge_kind::z_low:    first = {i, j};     second = {i, j + 1};     slot_index = z_row;        break;
                case Edge_kind::z_high:   first = {i + 1, j}; second = {i + 1, j + 1}; slot_index = z_row;        break;
                case Edge_kind::diagonal: first = {i, j};     second = {i + 1, j + 1}; slot_index = diagonal_row; break;
            }
            std::uint32_t& slot = scratch.edge_vertices[slot_index + static_cast<std::size_t>(first.x - bounds.min.x)];
            if (slot == c_no_vertex) {
                const double    g0 = static_cast<double>(field.scores[node_index(first.x, first.y)]);
                const double    g1 = static_cast<double>(field.scores[node_index(second.x, second.y)]);
                const float     t  = static_cast<float>(g0 / (g0 - g1));
                const glm::vec3 p0 = node_position(first.x, first.y);
                const glm::vec3 p1 = node_position(second.x, second.y);
                slot = emit(p0 + (t * (p1 - p0)));
            }
            return slot;
        };

        for (int i = bounds.min.x; i < (bounds.max.x - 1); ++i) {
            const std::size_t n00 = node_index(i, j);
            if ((field.valid[n00] == 0) || (field.valid[n00 + 1] == 0) || (field.valid[n00 + row] == 0) || (field.valid[n00 + row + 1] == 0)) {
                continue;
            }
            const auto corner = [&](const glm::ivec2 offset) -> Split_corner {
                const std::size_t n = node_index(i + offset.x, j + offset.y);
                return Split_corner{.offset = offset, .score = field.scores[n], .walkability = scratch.walkability[n]};
            };
            const Split_corner c00 = corner(glm::ivec2{0, 0});
            const Split_corner c10 = corner(glm::ivec2{1, 0});
            const Split_corner c01 = corner(glm::ivec2{0, 1});
            const Split_corner c11 = corner(glm::ivec2{1, 1});
            // The triangles (00, 01, 11) and (00, 11, 10) of "Coordinates", with the edge after each corner.
            const std::array<std::array<Split_corner, 3>, 2> triangles{{{c00, c01, c11}, {c00, c11, c10}}};
            const std::array<std::array<Edge_kind, 3>, 2>    edges{{
                {Edge_kind::z_low, Edge_kind::x_high, Edge_kind::diagonal},
                {Edge_kind::diagonal, Edge_kind::z_high, Edge_kind::x_low}
            }};
            for (std::size_t t = 0; t < 2; ++t) {
                const std::array<Split_corner, 3>& triangle = triangles[t];
                bool any_positive = false;
                bool any_negative = false;
                bool any_walkable = false;
                bool any_blocked  = false;
                for (const Split_corner& c : triangle) {
                    any_positive = any_positive || (c.score > 0.0f);
                    any_negative = any_negative || (c.score < 0.0f);
                    any_walkable = any_walkable || (c.walkability == Walkability::walkable);
                    any_blocked  = any_blocked  || (c.walkability == Walkability::blocked);
                }
                // A painted corner's score is +1 or -1, so it lies on its own side.
                for (const float side : {1.0f, -1.0f}) {
                    const bool positive = (side > 0.0f);
                    // A triangle with every score 0 lies on the line and is steep.
                    const bool present = positive ? any_positive : (any_negative || !any_positive);
                    if (!present) {
                        continue;
                    }
                    std::array<std::uint32_t, 4> polygon{};
                    std::size_t                  polygon_size = 0;
                    for (std::size_t k = 0; k < 3; ++k) {
                        const Split_corner& current = triangle[k];
                        const Split_corner& next    = triangle[(k + 1) % 3];
                        if ((side * current.score) >= 0.0f) {
                            polygon[polygon_size++] = grid_vertex(i + current.offset.x, current.offset.y);
                        }
                        const bool crosses = ((current.score > 0.0f) && (next.score < 0.0f)) || ((current.score < 0.0f) && (next.score > 0.0f));
                        if (crosses) {
                            polygon[polygon_size++] = edge_vertex(i, edges[t][k]);
                        }
                    }
                    const Walkability_area area = positive
                        ? (any_walkable ? Walkability_area::forced_walkable : Walkability_area::walkable)
                        : (any_blocked  ? Walkability_area::blocked         : Walkability_area::steep);
                    for (std::size_t k = 1; (k + 1) < polygon_size; ++k) {
                        out.indices.push_back(polygon[0]);
                        out.indices.push_back(polygon[k]);
                        out.indices.push_back(polygon[k + 1]);
                        out.areas.push_back(area);
                    }
                }
            }
        }
        std::swap(node_low, node_high);
        std::swap(x_low, x_high);
        std::fill_n(scratch.node_vertices.begin() + static_cast<std::ptrdiff_t>(node_high), row, c_no_vertex);
        std::fill_n(scratch.edge_vertices.begin() + static_cast<std::ptrdiff_t>(x_high), row, c_no_vertex);
        std::fill_n(scratch.edge_vertices.begin() + static_cast<std::ptrdiff_t>(z_row), 2 * row, c_no_vertex);
    }
}

}
