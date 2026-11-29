#include "erhe_terrain/terrain_chunk.hpp"
#include "erhe_terrain/terrain_data.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <utility>

namespace erhe::terrain {

auto get_chunk_of_quad(const glm::ivec2 quad) -> glm::ivec2
{
    return glm::ivec2{floor_div(quad.x, chunk_quad_count), floor_div(quad.y, chunk_quad_count)};
}

auto get_chunk_quad_rectangle(const glm::ivec2 chunk) -> Sample_rectangle
{
    const glm::ivec2 first = chunk * chunk_quad_count;
    return Sample_rectangle{.min = first, .max = first + glm::ivec2{chunk_quad_count, chunk_quad_count}};
}

auto get_chunk_sample_rectangle(const glm::ivec2 chunk) -> Sample_rectangle
{
    const glm::ivec2 first = chunk * chunk_quad_count;
    return Sample_rectangle{.min = first, .max = first + glm::ivec2{chunk_vertex_side, chunk_vertex_side}};
}

auto get_region_chunk_rectangle(const Terrain_data& terrain, const glm::ivec2 region) -> Sample_rectangle
{
    const int        chunks_per_region = terrain.get_region_size() / chunk_quad_count;
    const glm::ivec2 first             = region * chunks_per_region;
    return Sample_rectangle{.min = first, .max = first + glm::ivec2{chunks_per_region, chunks_per_region}};
}

auto chunk_has_quads(const Terrain_data& terrain, const glm::ivec2 chunk) -> bool
{
    // A chunk's first 63 x 63 quads lie in the region of its first sample (region sizes are multiples of 64),
    // and every quad of the chunk needs that region.
    ERHE_VERIFY((terrain.get_region_size() % chunk_quad_count) == 0);
    return terrain.is_allocated(chunk * chunk_quad_count);
}

auto is_valid_chunk_shape(const Chunk_shape& shape) -> bool
{
    const bool x_full = (shape.x_end == chunk_quad_count);
    const bool z_full = (shape.z_end == chunk_quad_count);
    return
        (x_full || (shape.x_end == (chunk_quad_count - 1))) &&
        (z_full || (shape.z_end == (chunk_quad_count - 1))) &&
        (!shape.corner_missing || (x_full && z_full)) &&
        (!shape.split_low_z || x_full) &&
        (!shape.split_low_x || z_full);
}

auto get_dirty_chunk_rectangle(const Sample_rectangle& changed_samples) -> Sample_rectangle
{
    if (changed_samples.is_empty()) {
        return {};
    }
    // Chunk c holds samples 64c .. 64c + 64; the neighbours widen the changed samples by one.
    const glm::ivec2 first{floor_div(changed_samples.min.x - 2, chunk_quad_count), floor_div(changed_samples.min.y - 2, chunk_quad_count)};
    const glm::ivec2 last {floor_div(changed_samples.max.x,     chunk_quad_count), floor_div(changed_samples.max.y,     chunk_quad_count)};
    return Sample_rectangle::from_inclusive(first, last);
}

auto get_terrain_color(const glm::vec3 normal, const float height, const float snow_height) -> glm::vec4
{
    const glm::vec3 grass{0.20f, 0.40f, 0.10f};
    const glm::vec3 rock {0.40f, 0.38f, 0.35f};
    const glm::vec3 snow {0.90f, 0.90f, 0.92f};
    const Ramp_factors ramp   = get_ramp_factors(normal, height, snow_height);
    const glm::vec3    ground = glm::mix(grass, rock, ramp.slope);
    return glm::vec4{glm::mix(ground, snow, ramp.snow), 1.0f};
}

namespace {

constexpr int gather_side = chunk_vertex_side + 2;

auto gather_index(const int a, const int b) -> std::size_t
{
    return (static_cast<std::size_t>(b + 1) * static_cast<std::size_t>(gather_side)) + static_cast<std::size_t>(a + 1);
}

auto grid_vertex(const glm::ivec2 p) -> std::uint32_t
{
    return static_cast<std::uint32_t>((p.y * chunk_vertex_side) + p.x);
}

auto cross_2d(const glm::ivec2 lhs, const glm::ivec2 rhs) -> int
{
    return (lhs.x * rhs.y) - (lhs.y * rhs.x);
}

constexpr std::uint32_t notch_skirt_vertex = static_cast<std::uint32_t>(chunk_grid_vertex_count + (4 * static_cast<std::size_t>(chunk_vertex_side)));

class Level_builder
{
public:
    // `samples` holds the gathered heights the level errors are measured against; nullptr measures nothing.
    Level_builder(
        const Chunk_shape&          shape,
        const int                   stride,
        std::vector<std::uint32_t>& surface,
        std::vector<std::uint32_t>& skirt,
        const Chunk_mesh_buffers*   samples
    )
        : m_shape  {shape}
        , m_stride {stride}
        , m_surface{surface}
        , m_skirt  {skirt}
        , m_samples{samples}
    {
    }

    void build()
    {
        const int x_end = m_shape.x_end;
        const int z_end = m_shape.z_end;
        // Cells end at multiples of the stride, clamped to the drawn extent, so neighbour cells share whole edges.
        for (int b0 = 0; b0 < z_end; b0 += m_stride) {
            const int b1 = std::min(b0 + m_stride, z_end);
            for (int a0 = 0; a0 < x_end; a0 += m_stride) {
                const int  a1     = std::min(a0 + m_stride, x_end);
                const bool corner = m_shape.corner_missing && (a1 == chunk_quad_count) && (b1 == chunk_quad_count);
                if (corner) {
                    emit_corner_cell(a0, b0);
                    continue;
                }
                if ((m_stride > 1) && m_shape.split_low_z && (b0 == 0) && (a1 == chunk_quad_count)) {
                    emit_split_low_z_cell(a0, b1);
                    continue;
                }
                if ((m_stride > 1) && m_shape.split_low_x && (a0 == 0) && (b1 == chunk_quad_count)) {
                    emit_split_low_x_cell(a1, b0);
                    continue;
                }
                const glm::ivec2 p00{a0, b0};
                const glm::ivec2 p10{a1, b0};
                const glm::ivec2 p01{a0, b1};
                const glm::ivec2 p11{a1, b1};
                emit_triangle(p00, p01, p11);
                emit_triangle(p00, p11, p10);
                if (b0 == 0) {
                    emit_skirt(p00, p10, edge_vertex(0, a0), edge_vertex(0, a1), glm::ivec2{0, -1});
                }
                if (a1 == x_end) {
                    emit_skirt(p10, p11, edge_vertex(1, b0), edge_vertex(1, b1), glm::ivec2{1, 0});
                }
                if (b1 == z_end) {
                    emit_skirt(p01, p11, edge_vertex(2, a0), edge_vertex(2, a1), glm::ivec2{0, 1});
                }
                if (a0 == 0) {
                    emit_skirt(p00, p01, edge_vertex(3, b0), edge_vertex(3, b1), glm::ivec2{-1, 0});
                }
            }
        }
        if (m_shape.corner_missing) {
            // The notch around the missing corner quad.
            const glm::ivec2 p63{63, 63};
            emit_skirt(glm::ivec2{64, 63}, p63, edge_vertex(1, 63), notch_skirt_vertex, glm::ivec2{0, 1});
            emit_skirt(p63, glm::ivec2{63, 64}, notch_skirt_vertex, edge_vertex(2, 63), glm::ivec2{1, 0});
        }
    }

    [[nodiscard]] auto get_error() const -> float
    {
        return m_error;
    }

private:
    [[nodiscard]] auto height(const glm::ivec2 p) const -> float
    {
        return m_samples->heights[gather_index(p.x, p.y)];
    }

    [[nodiscard]] auto quad_present(const int i, const int j) const -> bool
    {
        if ((i < 0) || (j < 0) || (i >= chunk_quad_count) || (j >= chunk_quad_count)) {
            return false;
        }
        const std::vector<std::uint8_t>& valid = m_samples->valid;
        return
            (valid[gather_index(i,     j    )] != 0) &&
            (valid[gather_index(i + 1, j    )] != 0) &&
            (valid[gather_index(i,     j + 1)] != 0) &&
            (valid[gather_index(i + 1, j + 1)] != 0);
    }

    // Skirt edges: 0 along b = 0, 1 along a = x_end, 2 along b = z_end, 3 along a = 0; `t` runs along the edge.
    [[nodiscard]] static auto edge_vertex(const int edge, const int t) -> std::uint32_t
    {
        return static_cast<std::uint32_t>(chunk_grid_vertex_count) + static_cast<std::uint32_t>((edge * chunk_vertex_side) + t);
    }

    // The corner cell of a chunk whose corner quad is missing: the cell less the notch, as a fan from its first corner.
    void emit_corner_cell(const int a0, const int b0)
    {
        if (m_stride == 1) {
            return;
        }
        const std::array<glm::ivec2, 6> ring{
            glm::ivec2{a0, b0}, glm::ivec2{64, b0}, glm::ivec2{64, 63}, glm::ivec2{63, 63}, glm::ivec2{63, 64}, glm::ivec2{a0, 64}
        };
        for (std::size_t i = 1; (i + 1) < ring.size(); ++i) {
            emit_triangle(ring[0], ring[i], ring[i + 1]);
        }
        emit_skirt(ring[1], ring[2], edge_vertex(1, b0), edge_vertex(1, 63), glm::ivec2{1, 0});
        emit_skirt(ring[5], ring[4], edge_vertex(2, a0), edge_vertex(2, 63), glm::ivec2{0, 1});
    }

    // The last cell of the b = 0 border with a vertex at (63, 0), as a fan from its corner (a0, b1).
    void emit_split_low_z_cell(const int a0, const int b1)
    {
        const std::array<glm::ivec2, 5> ring{
            glm::ivec2{a0, b1}, glm::ivec2{a0, 0}, glm::ivec2{63, 0}, glm::ivec2{64, 0}, glm::ivec2{64, b1}
        };
        for (std::size_t i = 1; (i + 1) < ring.size(); ++i) {
            emit_triangle(ring[0], ring[i], ring[i + 1]);
        }
        emit_skirt(ring[1], ring[2], edge_vertex(0, a0), edge_vertex(0, 63), glm::ivec2{0, -1});
        emit_skirt(ring[2], ring[3], edge_vertex(0, 63), edge_vertex(0, 64), glm::ivec2{0, -1});
        emit_skirt(ring[3], ring[4], edge_vertex(1, 0),  edge_vertex(1, b1), glm::ivec2{1, 0});
    }

    // The last cell of the a = 0 border with a vertex at (0, 63), as a fan from its corner (a1, b0).
    void emit_split_low_x_cell(const int a1, const int b0)
    {
        const std::array<glm::ivec2, 5> ring{
            glm::ivec2{a1, b0}, glm::ivec2{0, b0}, glm::ivec2{0, 63}, glm::ivec2{0, 64}, glm::ivec2{a1, 64}
        };
        for (std::size_t i = 1; (i + 1) < ring.size(); ++i) {
            emit_triangle(ring[0], ring[i], ring[i + 1]);
        }
        emit_skirt(ring[1], ring[2], edge_vertex(3, b0), edge_vertex(3, 63), glm::ivec2{-1, 0});
        emit_skirt(ring[2], ring[3], edge_vertex(3, 63), edge_vertex(3, 64), glm::ivec2{-1, 0});
        emit_skirt(ring[3], ring[4], edge_vertex(2, 0),  edge_vertex(2, a1), glm::ivec2{0, 1});
    }

    // Appends the triangle wound counter-clockwise seen from above (+Y up) and measures its error.
    void emit_triangle(const glm::ivec2 p0, glm::ivec2 p1, glm::ivec2 p2)
    {
        // In (a, b) = (x, z) coordinates an up facing triangle has a negative 2D cross product.
        if (cross_2d(p1 - p0, p2 - p0) > 0) {
            std::swap(p1, p2);
        }
        m_surface.insert(m_surface.end(), {grid_vertex(p0), grid_vertex(p1), grid_vertex(p2)});
        if ((m_stride > 1) && (m_samples != nullptr)) {
            measure_triangle(p0, p1, p2);
        }
    }

    // Two triangles from the border segment A B down to its skirt vertices, facing `outward`.
    void emit_skirt(glm::ivec2 a, glm::ivec2 b, std::uint32_t a_skirt, std::uint32_t b_skirt, const glm::ivec2 outward)
    {
        // Triangle (A, B, A below) has the horizontal normal (d.y, -d.x) for d = B - A.
        const glm::ivec2 d = b - a;
        if (((d.y * outward.x) - (d.x * outward.y)) < 0) {
            std::swap(a, b);
            std::swap(a_skirt, b_skirt);
        }
        const std::uint32_t a_top = grid_vertex(a);
        const std::uint32_t b_top = grid_vertex(b);
        m_skirt.insert(m_skirt.end(), {a_top, b_top, a_skirt, b_top, b_skirt, a_skirt});
    }

    // Level 0 height at a chunk grid position inside the drawn quads.
    [[nodiscard]] auto fine_height(const glm::vec2 p) const -> float
    {
        const float fi = std::floor(p.x);
        const float fj = std::floor(p.y);
        const float u0 = p.x - fi;
        const float v0 = p.y - fj;
        const int   i0 = static_cast<int>(fi);
        const int   j0 = static_cast<int>(fj);
        const std::array<glm::ivec2, 4> offsets{glm::ivec2{0, 0}, glm::ivec2{-1, 0}, glm::ivec2{0, -1}, glm::ivec2{-1, -1}};
        for (const glm::ivec2 offset : offsets) {
            if (((offset.x != 0) && (u0 != 0.0f)) || ((offset.y != 0) && (v0 != 0.0f))) {
                continue;
            }
            const int i = i0 + offset.x;
            const int j = j0 + offset.y;
            if (!quad_present(i, j)) {
                continue;
            }
            const float u   = (offset.x != 0) ? 1.0f : u0;
            const float v   = (offset.y != 0) ? 1.0f : v0;
            const float h00 = height(glm::ivec2{i,     j    });
            const float h10 = height(glm::ivec2{i + 1, j    });
            const float h01 = height(glm::ivec2{i,     j + 1});
            const float h11 = height(glm::ivec2{i + 1, j + 1});
            if (v >= u) {
                const float t00 = (1.0f - v) * h00;
                const float t01 = (v - u) * h01;
                const float t11 = u * h11;
                return (t00 + t01) + t11;
            }
            const float t00 = (1.0f - u) * h00;
            const float t10 = (u - v) * h10;
            const float t11 = v * h11;
            return (t00 + t10) + t11;
        }
        ERHE_FATAL("terrain chunk error measure outside the drawn quads");
    }

    // The deviation from level 0 is linear between the vertices of the two meshes' overlay: the samples inside the
    // triangle and the points where its edges cross the level 0 edges (grid lines and quad diagonals).
    void measure_triangle(const glm::ivec2 p0, const glm::ivec2 p1, const glm::ivec2 p2)
    {
        const float h0   = height(p0);
        const float h1   = height(p1);
        const float h2   = height(p2);
        const int   area = cross_2d(p1 - p0, p2 - p0);
        if (area == 0) {
            return;
        }
        const glm::ivec2 lo = glm::min(p0, glm::min(p1, p2));
        const glm::ivec2 hi = glm::max(p0, glm::max(p1, p2));
        for (int b = lo.y; b <= hi.y; ++b) {
            for (int a = lo.x; a <= hi.x; ++a) {
                const glm::ivec2 p{a, b};
                const int w1 = cross_2d(p - p0, p2 - p0);
                const int w2 = cross_2d(p1 - p0, p - p0);
                const int w0 = area - w1 - w2;
                const bool inside = (area < 0)
                    ? ((w0 <= 0) && (w1 <= 0) && (w2 <= 0))
                    : ((w0 >= 0) && (w1 >= 0) && (w2 >= 0));
                if (!inside) {
                    continue;
                }
                const float l1      = static_cast<float>(w1) / static_cast<float>(area);
                const float l2      = static_cast<float>(w2) / static_cast<float>(area);
                const float l0      = (1.0f - l1) - l2;
                const float t0      = l0 * h0;
                const float t1      = l1 * h1;
                const float t2      = l2 * h2;
                const float surface = (t0 + t1) + t2;
                m_error = std::max(m_error, std::fabs(surface - height(p)));
            }
        }
        measure_edge(p0, p1, h0, h1);
        measure_edge(p1, p2, h1, h2);
        measure_edge(p2, p0, h2, h0);
    }

    void measure_edge(const glm::ivec2 p, const glm::ivec2 q, const float hp, const float hq)
    {
        const glm::ivec2 d = q - p;
        const auto measure_at = [&](const float t, const glm::ivec2 n, const int c) {
            glm::vec2 point = glm::vec2{p} + (t * glm::vec2{d});
            // On a grid line the crossing coordinate is exact, so the point stays inside the drawn quads.
            if (n.y == 0) {
                point.x = static_cast<float>(c);
            } else if (n.x == 0) {
                point.y = static_cast<float>(c);
            }
            const float     delta   = t * (hq - hp);
            const float     surface = hp + delta;
            m_error = std::max(m_error, std::fabs(surface - fine_height(point)));
        };
        // Grid lines a = const, b = const, and quad diagonals a - b = const.
        const std::array<glm::ivec2, 3> line_normals{glm::ivec2{1, 0}, glm::ivec2{0, 1}, glm::ivec2{1, -1}};
        for (const glm::ivec2 n : line_normals) {
            const int cp = (n.x * p.x) + (n.y * p.y);
            const int cq = (n.x * q.x) + (n.y * q.y);
            if (cp == cq) {
                continue;
            }
            const int c_lo = std::min(cp, cq);
            const int c_hi = std::max(cp, cq);
            for (int c = c_lo + 1; c < c_hi; ++c) {
                measure_at(static_cast<float>(c - cp) / static_cast<float>(cq - cp), n, c);
            }
        }
    }

    const Chunk_shape&          m_shape;
    int                         m_stride {1};
    std::vector<std::uint32_t>& m_surface;
    std::vector<std::uint32_t>& m_skirt;
    const Chunk_mesh_buffers*   m_samples{nullptr};
    float                       m_error  {0.0f};
};

void clear_buffers(Chunk_mesh_buffers& out)
{
    out.positions.clear();
    out.normals.clear();
    out.colors.clear();
    out.texcoords.clear();
    out.surface_weights_low.clear();
    out.surface_weights_high.clear();
    out.walkability.clear();
    for (Chunk_level& level : out.levels) {
        level.indices.clear();
        level.surface_index_count = 0;
        level.skirt_index_count   = 0;
        level.error               = 0.0f;
    }
    out.shape              = Chunk_shape{};
    out.skirt_depth        = 0.0f;
    out.surface_min_height = 0.0f;
    out.surface_max_height = 0.0f;
}

}

auto build_chunk_mesh(
    const Terrain_data&         terrain,
    const glm::ivec2            chunk,
    const Chunk_build_settings& settings,
    Chunk_mesh_buffers&         out
) -> bool
{
    clear_buffers(out);
    out.chunk = chunk;
    if (!chunk_has_quads(terrain, chunk)) {
        return false;
    }

    const float            spacing = terrain.get_sample_spacing();
    const Sample_rectangle samples = get_chunk_sample_rectangle(chunk);
    out.origin = glm::vec3{static_cast<float>(samples.min.x) * spacing, 0.0f, static_cast<float>(samples.min.y) * spacing};
    terrain.gather_heights(samples.expand(1), out.heights, out.valid);

    // By chunk_has_quads() the first 64 x 64 samples are allocated; column and row 64 depend on the neighbours.
    const bool         column_63 = (out.valid[gather_index(chunk_quad_count, 0)] != 0);
    const bool         row_63    = (out.valid[gather_index(0, chunk_quad_count)] != 0);
    const Chunk_shape shape{
        .x_end          = column_63 ? chunk_quad_count : (chunk_quad_count - 1),
        .z_end          = row_63    ? chunk_quad_count : (chunk_quad_count - 1),
        .corner_missing = column_63 && row_63 && (out.valid[gather_index(chunk_quad_count, chunk_quad_count)] == 0),
        .split_low_z    = column_63 && (out.valid[gather_index(0, -1)] != 0) && (out.valid[gather_index(chunk_quad_count, -1)] == 0),
        .split_low_x    = row_63    && (out.valid[gather_index(-1, 0)] != 0) && (out.valid[gather_index(-1, chunk_quad_count)] == 0)
    };
    out.shape = shape;

    // Samples outside the allocated area get the chunk's lowest height, so they widen no bounds vertically.
    float lowest = std::numeric_limits<float>::max();
    for (int b = 0; b < chunk_vertex_side; ++b) {
        for (int a = 0; a < chunk_vertex_side; ++a) {
            const std::size_t g = gather_index(a, b);
            if (out.valid[g] != 0) {
                lowest = std::min(lowest, out.heights[g]);
            }
        }
    }
    for (int b = 0; b < chunk_vertex_side; ++b) {
        for (int a = 0; a < chunk_vertex_side; ++a) {
            const std::size_t g = gather_index(a, b);
            if (out.valid[g] == 0) {
                out.heights[g] = lowest;
            }
        }
    }

    out.positions.resize(chunk_vertex_count);
    out.normals  .resize(chunk_vertex_count);
    out.colors   .resize(chunk_vertex_count);
    out.texcoords.resize(chunk_vertex_count);
    const bool emit_weights = (settings.surface_weights == Chunk_surface_weights::emit);
    if (emit_weights) {
        ERHE_VERIFY(is_valid_surface_rule(settings.surface_rule));
        terrain.gather_surface(samples.expand(1), out.surface_samples);
        out.surface_weights_low .resize(chunk_vertex_count);
        out.surface_weights_high.resize(chunk_vertex_count);
    }
    const bool emit_walkability = (settings.walkability == Chunk_walkability::emit);
    if (emit_walkability) {
        compute_walkability_field(terrain, settings.walkability_parameters, samples, out.walkability_scratch, out.walkability_scratch.field);
        terrain.gather_walkability(samples, out.walkability_scratch.walkability);
        out.walkability.resize(chunk_vertex_count);
    }
    // The terrain UV: the local (x, z) in region sizes, continuous over region borders.
    const float      region_extent = static_cast<float>(terrain.get_region_size());
    const bool       displaced     = terrain.has_texture_displacements();
    if (displaced) {
        terrain.gather_texture_displacements(samples.expand(1), out.texture_displacements);
    }
    // A white sample multiplies the vertex color by exactly 1.
    terrain.gather_color(samples.expand(1), out.color_samples);
    for (int b = 0; b < chunk_vertex_side; ++b) {
        for (int a = 0; a < chunk_vertex_side; ++a) {
            const std::size_t g      = gather_index(a, b);
            const float       height = out.heights[g];
            glm::vec3         normal{0.0f, 1.0f, 0.0f};
            if (out.valid[g] != 0) {
                const std::size_t x_minus = gather_index(a - 1, b);
                const std::size_t x_plus  = gather_index(a + 1, b);
                const std::size_t z_minus = gather_index(a, b - 1);
                const std::size_t z_plus  = gather_index(a, b + 1);
                normal = make_sample_normal(
                    height,
                    (out.valid[x_minus] != 0) ? &out.heights[x_minus] : nullptr,
                    (out.valid[x_plus ] != 0) ? &out.heights[x_plus ] : nullptr,
                    (out.valid[z_minus] != 0) ? &out.heights[z_minus] : nullptr,
                    (out.valid[z_plus ] != 0) ? &out.heights[z_plus ] : nullptr,
                    spacing
                );
            }
            const std::size_t v = grid_vertex(glm::ivec2{a, b});
            out.positions[v] = glm::vec3{static_cast<float>(a) * spacing, height, static_cast<float>(b) * spacing};
            out.normals  [v] = normal;
            if (emit_weights) {
                const Surface_weight_bytes bytes = quantize_surface_weights(
                    get_surface_weights(out.surface_samples[g], settings.surface_rule, normal, height, settings.snow_height, settings.set_entries)
                );
                out.colors              [v] = glm::vec4{1.0f};
                out.surface_weights_low [v] = glm::u8vec4{bytes[0], bytes[1], bytes[2], bytes[3]};
                out.surface_weights_high[v] = glm::u8vec4{bytes[4], bytes[5], bytes[6], bytes[7]};
            } else {
                out.colors[v] = get_terrain_color(normal, height, settings.snow_height);
            }
            // The tint multiplies the vertex color; under a palette the alpha is the wetness, else 1.
            const Color_sample& color_sample = out.color_samples[g];
            const float         alpha        = emit_weights ? (static_cast<float>(color_sample.wetness) / 255.0f) : 1.0f;
            out.colors[v] *= glm::vec4{glm::vec3{color_sample.tint} / 255.0f, 1.0f};
            out.colors[v].a = alpha;
            out.texcoords[v] = glm::vec2{
                static_cast<float>(samples.min.x + a) / region_extent,
                static_cast<float>(samples.min.y + b) / region_extent
            };
            if (displaced) {
                // The sample's own displacement, wherever it is stored.
                out.texcoords[v] += out.texture_displacements[g];
            }
            if (emit_walkability) {
                const glm::ivec2   sample{samples.min.x + a, samples.min.y + b};
                const float* const score = out.walkability_scratch.field.find_score(sample);
                const std::size_t  w     = (static_cast<std::size_t>(b) * static_cast<std::size_t>(chunk_vertex_side)) + static_cast<std::size_t>(a);
                out.walkability[v] = (score != nullptr)
                    ? get_walkability_overlay(out.walkability_scratch.walkability[w], *score)
                    : glm::u8vec4{0, 0, 0, 0};
            }
        }
    }

    const float error_step     = 1.0e-3f * spacing;
    float       previous_error = 0.0f;
    for (std::size_t level_index = 0; level_index < chunk_level_count; ++level_index) {
        Chunk_level& level = out.levels[level_index];
        out.skirt_indices.clear();
        Level_builder builder{shape, 1 << static_cast<int>(level_index), level.indices, out.skirt_indices, &out};
        builder.build();
        level.surface_index_count = level.indices.size();
        level.skirt_index_count   = out.skirt_indices.size();
        level.indices.insert(level.indices.end(), out.skirt_indices.begin(), out.skirt_indices.end());
        if (level_index == 0) {
            level.error = 0.0f;
        } else {
            const float stepped = previous_error + error_step;
            const float floor_error = std::max(stepped, std::nextafter(previous_error, std::numeric_limits<float>::infinity()));
            level.error = std::max(builder.get_error(), floor_error);
        }
        previous_error = level.error;
    }

    // Level 0 uses every vertex any level's surface uses.
    float surface_min = std::numeric_limits<float>::max();
    float surface_max = std::numeric_limits<float>::lowest();
    const Chunk_level& level_0 = out.levels[0];
    for (std::size_t i = 0; i < level_0.surface_index_count; ++i) {
        const float height = out.positions[level_0.indices[i]].y;
        surface_min = std::min(surface_min, height);
        surface_max = std::max(surface_max, height);
    }
    out.surface_min_height = surface_min;
    out.surface_max_height = surface_max;

    // Two levels of one border differ by at most twice the largest level error (doc/erhe/terrain.md "Skirts").
    out.skirt_depth = (2.0f * out.levels[chunk_level_count - 1].error) + spacing;
    const glm::vec3 drop{0.0f, out.skirt_depth, 0.0f};
    for (int t = 0; t < chunk_vertex_side; ++t) {
        const std::array<glm::ivec2, 4> border{
            glm::ivec2{t, 0},
            glm::ivec2{shape.x_end, t},
            glm::ivec2{t, shape.z_end},
            glm::ivec2{0, t}
        };
        for (std::size_t edge = 0; edge < 4; ++edge) {
            const std::uint32_t source = grid_vertex(border[edge]);
            const std::size_t   skirt  = chunk_grid_vertex_count + (edge * static_cast<std::size_t>(chunk_vertex_side)) + static_cast<std::size_t>(t);
            out.positions[skirt] = out.positions[source] - drop;
            out.normals  [skirt] = out.normals[source];
            out.colors   [skirt] = out.colors[source];
            out.texcoords[skirt] = out.texcoords[source];
            if (emit_weights) {
                out.surface_weights_low [skirt] = out.surface_weights_low [source];
                out.surface_weights_high[skirt] = out.surface_weights_high[source];
            }
            if (emit_walkability) {
                out.walkability[skirt] = out.walkability[source];
            }
        }
    }
    const std::uint32_t notch_source = grid_vertex(glm::ivec2{63, 63});
    out.positions[notch_skirt_vertex] = out.positions[notch_source] - drop;
    out.normals  [notch_skirt_vertex] = out.normals[notch_source];
    out.colors   [notch_skirt_vertex] = out.colors[notch_source];
    out.texcoords[notch_skirt_vertex] = out.texcoords[notch_source];
    if (emit_weights) {
        out.surface_weights_low [notch_skirt_vertex] = out.surface_weights_low [notch_source];
        out.surface_weights_high[notch_skirt_vertex] = out.surface_weights_high[notch_source];
    }
    if (emit_walkability) {
        out.walkability[notch_skirt_vertex] = out.walkability[notch_source];
    }
    return true;
}

void make_chunk_edge_list(const Chunk_shape& shape, Chunk_edge_list& out)
{
    ERHE_VERIFY(is_valid_chunk_shape(shape));
    out.shape = shape;
    out.edges.clear();
    std::vector<std::uint32_t> surface;
    std::vector<std::uint32_t> skirt;
    std::unordered_map<std::uint64_t, std::size_t> edge_of_pair;
    for (std::size_t level_index = 0; level_index < chunk_level_count; ++level_index) {
        surface.clear();
        skirt.clear();
        edge_of_pair.clear();
        Level_builder builder{shape, 1 << static_cast<int>(level_index), surface, skirt, nullptr};
        builder.build();
        const std::size_t first = out.edges.size();
        for (std::size_t t = 0; t < surface.size(); t += 3) {
            for (std::size_t corner = 0; corner < 3; ++corner) {
                const std::uint32_t a     = surface[t + corner];
                const std::uint32_t b     = surface[t + ((corner + 1) % 3)];
                const std::uint32_t third = surface[t + ((corner + 2) % 3)];
                const std::uint64_t key   = (static_cast<std::uint64_t>(std::min(a, b)) << 32) | static_cast<std::uint64_t>(std::max(a, b));
                const std::unordered_map<std::uint64_t, std::size_t>::iterator found = edge_of_pair.find(key);
                if (found == edge_of_pair.end()) {
                    edge_of_pair.emplace(key, out.edges.size());
                    out.edges.push_back(Chunk_edge{.a = a, .b = b, .third_a = third, .third_b = chunk_edge_no_vertex});
                    continue;
                }
                // The surface is consistently wound, so an edge has at most two triangles, walking it in opposite directions.
                Chunk_edge& edge = out.edges[found->second];
                ERHE_VERIFY((edge.third_b == chunk_edge_no_vertex) && (edge.a == b) && (edge.b == a));
                edge.third_b = third;
            }
        }
        out.levels[level_index] = Chunk_edge_range{.first = first, .count = out.edges.size() - first};
    }
}

}
