#include "level/kit_blocks.hpp"
#include "level/kit_shapes.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <numbers>

namespace editor {

namespace {


[[nodiscard]] auto get_ring_normal(const std::span<const glm::vec3> ring) -> glm::vec3
{
    glm::vec3 newell{0.0f};
    for (std::size_t c = 0, count = ring.size(); c < count; ++c) {
        const glm::vec3& p = ring[c];
        const glm::vec3& q = ring[(c + 1) % count];
        newell += glm::vec3{(p.y - q.y) * (p.z + q.z), (p.z - q.z) * (p.x + q.x), (p.x - q.x) * (p.y + q.y)};
    }
    return newell;
}

// Both rings lie in one plane: the face of a washer, a plate with a bore.
[[nodiscard]] auto is_flat_band(const std::span<const glm::vec3> lower, const std::span<const glm::vec3> upper) -> bool
{
    glm::vec3 normal = get_ring_normal(lower);
    if (glm::length(normal) < 1.0e-12f) {
        normal = get_ring_normal(upper);
    }
    const float normal_length = glm::length(normal);
    if (normal_length < 1.0e-12f) {
        return false;
    }
    normal /= normal_length;
    glm::dvec3 sum{0.0};
    for (const glm::vec3& p : lower) {
        sum += p;
    }
    const glm::dvec3 center = sum / static_cast<double>(lower.size());
    double extent = 0.0;
    double reach  = 0.0;
    for (const std::span<const glm::vec3> ring : {lower, upper}) {
        for (const glm::vec3& p : ring) {
            extent = std::max(extent, glm::length(glm::dvec3{p} - center));
            reach  = std::max({reach, std::abs(static_cast<double>(p.x)), std::abs(static_cast<double>(p.y)), std::abs(static_cast<double>(p.z))});
        }
    }
    // The last bits of the coordinates of a thin ring far from the origin decide nothing.
    const double tolerance = (1.0e-4 * std::max(extent, 1.0e-2)) + (4.0 * static_cast<double>(std::numeric_limits<float>::epsilon()) * reach);
    for (const std::span<const glm::vec3> ring : {lower, upper}) {
        for (const glm::vec3& p : ring) {
            if (std::abs(glm::dot(glm::dvec3{p} - center, glm::dvec3{normal})) > tolerance) {
                return false;
            }
        }
    }
    return true;
}

[[nodiscard]] auto get_mean_distance(const std::span<const glm::vec3> a, const std::span<const glm::vec3> b) -> float
{
    float sum = 0.0f;
    for (std::size_t i = 0; i < a.size(); ++i) {
        sum += glm::length(b[i] - a[i]);
    }
    return sum / static_cast<float>(a.size());
}

[[nodiscard]] auto get_mean_distance(const std::span<const glm::vec3> ring, const glm::vec3& point) -> float
{
    float sum = 0.0f;
    for (const glm::vec3& p : ring) {
        sum += glm::length(point - p);
    }
    return sum / static_cast<float>(ring.size());
}

[[nodiscard]] auto get_center(const std::span<const glm::vec3> ring) -> glm::vec3
{
    glm::vec3 sum{0.0f};
    for (const glm::vec3& p : ring) {
        sum += p;
    }
    return sum / static_cast<float>(ring.size());
}

} // anonymous namespace

auto get_kit_around_length(const float length) -> float
{
    const float tiles = length / c_kit_metres_per_tile;
    if (tiles < 2.0f) {
        return length;
    }
    return std::round(tiles) * c_kit_metres_per_tile;
}

auto add_loft(Kit_mesh_builder& builder, const Kit_loft& loft) -> uint32_t
{
    const uint32_t n      = static_cast<uint32_t>(loft.point_count);
    const bool     closed = (loft.wrap == Kit_loft_wrap::closed);
    const bool     loop   = (loft.first_end == Kit_loft_end::loop);
    const bool     fitted = (loft.map == Kit_loft_map::fitted);
    ERHE_VERIFY(loop == (loft.last_end == Kit_loft_end::loop));
    ERHE_VERIFY((n >= (closed ? 3u : 2u)) && ((loft.points.size() % n) == 0) && (loft.points.size() >= n));
    const uint32_t ring_count = static_cast<uint32_t>(loft.points.size()) / n;
    ERHE_VERIFY(!loop || (ring_count >= 2));
    const uint32_t band_count = loop ? ring_count : (ring_count - 1);
    const uint32_t cell_count = closed ? n : (n - 1);
    ERHE_VERIFY(loft.cells.empty()      || (loft.cells.size()      == (band_count * cell_count)));
    ERHE_VERIFY(loft.cell_slots.empty() || (loft.cell_slots.size() == (band_count * cell_count)));
    ERHE_VERIFY(loft.band_slots.empty() || (loft.band_slots.size() == band_count));
    ERHE_VERIFY(loft.end_slots.empty()  || (loft.end_slots.size()  == 2));
    const uint32_t fan_end_count = (loft.first_end == Kit_loft_end::fan ? 1u : 0u) + (loft.last_end == Kit_loft_end::fan ? 1u : 0u);
    ERHE_VERIFY(loft.end_cell_slots.empty() || (loft.end_cell_slots.size() == (fan_end_count * cell_count)));
    ERHE_VERIFY(loft.ring_w1.empty()    || (loft.ring_w1.size()    == ring_count));
    ERHE_VERIFY(loft.point_s.empty()    || (loft.point_s.size()    == n));
    ERHE_VERIFY(loft.ring_t.empty()     || (loft.ring_t.size() == ring_count) || (loop && (loft.ring_t.size() == (ring_count + 1))));
    ERHE_VERIFY(!fitted || (!loft.point_s.empty() && !loft.ring_t.empty()));
    ERHE_VERIFY(loft.end_t.empty() || (!loop && (loft.end_t.size() == 2) && !loft.ring_t.empty()));
    ERHE_VERIFY(!fitted || (fan_end_count == 0) || !loft.end_t.empty()); // a fitted fan's point is where the image ends
    ERHE_VERIFY(loft.ring_s.empty() || ((loft.ring_s.size() == ring_count) && closed && !fitted));
    ERHE_VERIFY((loft.seam_point < n) && (loft.mirror_run >= 1));
    ERHE_VERIFY(((loft.first_end != Kit_loft_end::paired) && (loft.last_end != Kit_loft_end::paired)) || (closed && ((n % 2) == 0) && (n >= 4)));

    const auto get_ring = [&loft, n](const uint32_t r) -> std::span<const glm::vec3> {
        return loft.points.subspan(static_cast<std::size_t>(r) * n, n);
    };

    // Metres along the rings from ring 0 (or ring_t as given); entry ring_count is a loop's closing ring.
    std::vector<float> along(ring_count + 1, 0.0f);
    for (uint32_t r = 0; r < ring_count; ++r) {
        if (!loft.ring_t.empty()) {
            along[r] = loft.ring_t[r];
        } else if (r > 0) {
            along[r] = along[r - 1] + get_mean_distance(get_ring(r - 1), get_ring(r));
        }
    }
    if (loop) {
        along[ring_count] = (loft.ring_t.size() == (ring_count + 1))
            ? loft.ring_t[ring_count]
            : (along[ring_count - 1] + get_mean_distance(get_ring(ring_count - 1), get_ring(0)));
    }

    // Each point's share of the way around: given, or measured along the longest ring.
    std::vector<float> share(n, 0.0f);
    std::vector<float> ring_length(ring_count, 0.0f);
    float              measured = 0.0f;
    {
        uint32_t longest = 0;
        for (uint32_t r = 0; r < ring_count; ++r) {
            const std::span<const glm::vec3> ring = get_ring(r);
            for (uint32_t i = 0; i < cell_count; ++i) {
                ring_length[r] += glm::length(ring[(i + 1) % n] - ring[i]);
            }
            if (ring_length[r] > measured) {
                measured = ring_length[r];
                longest  = r;
            }
        }
        if (!loft.point_s.empty()) {
            std::copy(loft.point_s.begin(), loft.point_s.end(), share.begin());
        } else if (measured > 0.0f) {
            const std::span<const glm::vec3> ring = get_ring(longest);
            float length = 0.0f;
            for (uint32_t i = 1; i < n; ++i) {
                length += glm::length(ring[i] - ring[i - 1]);
                share[i] = length / measured;
            }
        } else {
            for (uint32_t i = 0; i < n; ++i) {
                share[i] = static_cast<float>(i) / static_cast<float>(cell_count);
            }
        }
    }
    // A band whose two rings lie in one plane is a flat face.
    std::vector<bool> flat_bands(band_count, false);
    for (uint32_t band = 0; band < band_count; ++band) {
        flat_bands[band] = closed && !fitted && is_flat_band(get_ring(band), get_ring((band + 1) % ring_count));
    }
    const bool  around_map = closed && (loft.map == Kit_loft_map::around);
    const bool  along_map  = closed && (loft.map == Kit_loft_map::along);
    const float period     = fitted ? 1.0f : ((loft.around_length > 0.0f) ? loft.around_length : measured);
    // The period around of each ring. Mapped around, the rings joined by bands that are no flat face are one surface,
    // which takes its widest ring's share of the length around, a whole number of tiles (a bore apart from its rim).
    // Mapped along, the length around is a whole number of tiles as well.
    std::vector<float> ring_period(ring_count, along_map ? get_kit_around_length(period) : period);
    if (around_map) {
        std::vector<uint32_t> surface(ring_count);
        for (uint32_t r = 0; r < ring_count; ++r) {
            surface[r] = r;
        }
        const auto find_surface = [&surface](uint32_t r) -> uint32_t {
            while (surface[r] != r) {
                r = surface[r];
            }
            return r;
        };
        for (uint32_t band = 0; band < band_count; ++band) {
            if (!flat_bands[band]) {
                surface[find_surface(band)] = find_surface((band + 1) % ring_count);
            }
        }
        std::vector<float> surface_length(ring_count, 0.0f);
        for (uint32_t r = 0; r < ring_count; ++r) {
            float& length = surface_length[find_surface(r)];
            length = std::max(length, ring_length[r]);
        }
        for (uint32_t r = 0; r < ring_count; ++r) {
            const float widest = surface_length[find_surface(r)];
            ring_period[r] = get_kit_around_length((measured > 0.0f) ? (period * (widest / measured)) : period);
        }
    }
    // Each point's share around from the seam point: [0, 1) on a closed loft; fitted: as given.
    std::vector<float> relative(n, 0.0f);
    for (uint32_t i = 0; i < n; ++i) {
        if (fitted) {
            relative[i] = share[i];
            continue;
        }
        relative[i] = share[i] - share[loft.seam_point];
        if (closed) {
            relative[i] -= std::floor(relative[i]);
            if (i == loft.seam_point) {
                relative[i] = 0.0f;
            }
        }
    }
    // A ring's own turn against the first, as s at the period of period_ring.
    const auto get_shift = [&](const uint32_t ring, const uint32_t period_ring) -> float {
        return loft.ring_s.empty() ? 0.0f : (loft.ring_s[ring] * ring_period[period_ring]);
    };
    // At the period of the band's lower ring for both rings of a band, so a point has the same bits in the bands it joins.
    const auto get_around = [&](const uint32_t ring, const uint32_t period_ring, const uint32_t i) -> float {
        return (relative[i] * ring_period[period_ring]) + get_shift(ring, period_ring);
    };
    // The coordinate around of cell i's second point: past the seam, one period on.
    const auto get_next_around = [&](const uint32_t ring, const uint32_t period_ring, const uint32_t i) -> float {
        const uint32_t j = (i + 1) % n;
        return (closed && !fitted && (j == loft.seam_point)) ? (get_around(ring, period_ring, j) + ring_period[period_ring]) : get_around(ring, period_ring, j); // fitted: as given, no period
    };
    // The coordinates around of cell i's two points. A fitted cell whose shares fall is the folded back of a leaf: it
    // reads them as 1 - share, so the back runs the other way and is unmirrored seen from its own side.
    const auto get_cell_around = [&](const uint32_t ring, const uint32_t period_ring, const uint32_t i) -> std::array<float, 2> {
        const float here = get_around(ring, period_ring, i);
        const float next = get_next_around(ring, period_ring, i);
        if (fitted && (next < here)) {
            return std::array<float, 2>{1.0f - here, 1.0f - next};
        }
        return std::array<float, 2>{here, next};
    };
    // Around, t counts from the top end: the last ring, or the last fan point where end_t states it.
    const bool  stated_top = !loft.end_t.empty() && (loft.last_end == Kit_loft_end::fan);
    const float top_along  = stated_top ? loft.end_t[1] : along[ring_count - 1];
    const auto make_param = [&](const float along_value, const float around_value) -> glm::vec2 {
        switch (loft.map) {
            case Kit_loft_map::around: return glm::vec2{around_value, top_along - along_value};
            case Kit_loft_map::along:  return glm::vec2{along_value, around_value};
            case Kit_loft_map::fitted: return glm::vec2{around_value, along_value};
        }
        return glm::vec2{0.0f};
    };

    const uint32_t saved_slot = builder.get_slot();
    const Kit_texture_kind  texture_kind = fitted ? Kit_texture_kind::fitted : Kit_texture_kind::metric;
    const Kit_texture_scope texture_scope{builder, 0.0f, texture_kind};

    const uint32_t first = static_cast<uint32_t>(builder.get_positions().size());
    for (uint32_t r = 0; r < ring_count; ++r) {
        const std::span<const glm::vec3> ring = get_ring(r);
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t vertex = builder.add_vertex(ring[i], make_param(along[r], get_around(r, r, i)));
            if (!loft.ring_w1.empty()) {
                builder.set_vertex_w1(vertex, loft.ring_w1[r]);
            }
        }
    }

    const auto get_band_slot = [&](const uint32_t band) -> uint32_t {
        return loft.band_slots.empty() ? saved_slot : loft.band_slots[band];
    };
    class Corner
    {
    public:
        uint32_t  vertex;
        glm::vec2 param;
    };
    const auto add_triangle = [&builder](const Corner& a, const Corner& b, const Corner& c) {
        builder.add_facet(std::array<uint32_t, 3>{a.vertex, b.vertex, c.vertex}, std::array<glm::vec2, 3>{a.param, b.param, c.param});
    };

    // The bands, cell by cell; every cell states its corners from the (ring, point) grid, so no vertex doubles at a seam.
    const uint32_t loft_first_facet = builder.get_facet_count();
    for (uint32_t band = 0; band < band_count; ++band) {
        const uint32_t upper_ring  = (band + 1) % ring_count;
        const uint32_t lower       = first + (band * n);
        const uint32_t upper       = first + (upper_ring * n);
        const uint32_t first_facet = builder.get_facet_count();
        // A flat band joins the rings of two surfaces, of two periods; map_planar() gives its coordinates.
        const bool              band_period = !flat_bands[band];
        const Kit_texture_scope band_scope{
            builder,
            (around_map && band_period) ? ring_period[band] : 0.0f,
            texture_kind,
            (along_map && band_period) ? ring_period[band] : 0.0f
        };
        for (uint32_t i = 0; i < cell_count; ++i) {
            const uint32_t cell_index = (band * cell_count) + i;
            const uint32_t j          = (i + 1) % n;
            builder.set_slot(loft.cell_slots.empty() ? get_band_slot(band) : loft.cell_slots[cell_index]);
            Kit_loft_cell cell = loft.cells.empty() ? loft.cell : loft.cells[cell_index];
            if (cell == Kit_loft_cell::alternating) {
                cell = (((band + i) % 2) == 0) ? Kit_loft_cell::diagonal_a : Kit_loft_cell::diagonal_b;
            } else if (cell == Kit_loft_cell::mirrored) {
                const uint32_t run = static_cast<uint32_t>(loft.mirror_run);
                cell = ((2u * (i % run)) < run) ? Kit_loft_cell::diagonal_b : Kit_loft_cell::diagonal_a;
            }
            const std::array<float, 2> lower_around = get_cell_around(band,       band, i);
            const std::array<float, 2> upper_around = get_cell_around(upper_ring, band, i);
            const Corner a{lower + i, make_param(along[band],     lower_around[0])};
            const Corner b{lower + j, make_param(along[band],     lower_around[1])};
            const Corner c{upper + j, make_param(along[band + 1], upper_around[1])};
            const Corner d{upper + i, make_param(along[band + 1], upper_around[0])};
            if (cell == Kit_loft_cell::diagonal_a) {
                add_triangle(a, b, c);
                add_triangle(a, c, d);
            } else if (cell == Kit_loft_cell::diagonal_b) {
                add_triangle(a, b, d);
                add_triangle(b, c, d);
            } else {
                builder.add_facet(std::array<uint32_t, 4>{a.vertex, b.vertex, c.vertex, d.vertex}, std::array<glm::vec2, 4>{a.param, b.param, c.param, d.param});
            }
        }
        if (flat_bands[band]) {
            builder.map_planar(first_facet, loft.flat_frame);
        }
    }

    if (!loop) {
        const uint32_t last = first + ((ring_count - 1) * n);
        uint32_t end_cell_base = 0; // into end_cell_slots
        for (const bool is_first : {true, false}) {
            const Kit_loft_end end       = is_first ? loft.first_end : loft.last_end;
            const uint32_t     ring      = is_first ? 0 : (ring_count - 1);
            const uint32_t     base      = is_first ? first : last;
            const uint32_t     end_band  = is_first ? 0 : ((band_count > 0) ? (band_count - 1) : 0);
            const uint32_t     end_slot  = !loft.end_slots.empty()
                ? loft.end_slots[is_first ? 0 : 1]
                : ((band_count > 0) ? get_band_slot(end_band) : saved_slot);
            builder.set_slot(end_slot);
            const uint32_t first_facet = builder.get_facet_count();
            if (end == Kit_loft_end::fan) {
                const glm::vec3& point  = is_first ? loft.first_point : loft.last_point;
                const uint32_t   apex   = builder.add_vertex(point);
                const float      reach  = get_mean_distance(get_ring(ring), point);
                if (!loft.ring_w1.empty()) {
                    builder.set_vertex_w1(apex, loft.ring_w1[ring]);
                }
                // The surface map continues to the point, at its end_t where given, else at the ring's mean reach.
                const float apex_along = !loft.end_t.empty() ? loft.end_t[is_first ? 0 : 1] : (is_first ? (along[0] - reach) : (along[ring_count - 1] + reach));
                for (uint32_t i = 0; i < cell_count; ++i) {
                    if (!loft.end_cell_slots.empty()) {
                        builder.set_slot(loft.end_cell_slots[end_cell_base + i]);
                    }
                    const uint32_t             j           = (i + 1) % n;
                    const std::array<float, 2> cell_around = get_cell_around(ring, ring, i);
                    const Corner p{base + i, make_param(along[ring], cell_around[0])};
                    const Corner q{base + j, make_param(along[ring], cell_around[1])};
                    const Corner tip{apex, make_param(apex_along, 0.5f * (cell_around[0] + cell_around[1]))};
                    if (is_first) {
                        add_triangle(tip, q, p);
                    } else {
                        add_triangle(p, q, tip);
                    }
                }
                end_cell_base += cell_count;
                // A point in its ring's plane makes the fan a flat face.
                if (closed && !fitted && is_flat_band(get_ring(ring), std::span<const glm::vec3>{&point, 1})) {
                    builder.map_planar(first_facet, loft.flat_frame);
                }
                continue;
            }
            // A cap spans the whole ring: no period; map_planar() below gives its coordinates.
            const Kit_texture_scope end_scope{builder, 0.0f, Kit_texture_kind::metric};
            if (end == Kit_loft_end::polygon) {
                std::vector<uint32_t> corners;
                if (loft.cap_pieces.empty()) {
                    for (uint32_t i = 0; i < n; ++i) {
                        corners.push_back(is_first ? (base + (n - 1 - i)) : (base + i));
                    }
                    builder.add_polygon(corners);
                } else {
                    for (const std::vector<uint32_t>& piece : loft.cap_pieces) {
                        corners.clear();
                        for (std::size_t k = 0; k < piece.size(); ++k) {
                            corners.push_back(base + (is_first ? piece[piece.size() - 1 - k] : piece[k]));
                        }
                        builder.add_polygon(corners);
                    }
                }
            } else if (end == Kit_loft_end::paired) {
                for (uint32_t i = 0; (i + 1) < (n / 2); ++i) {
                    if (is_first) {
                        builder.add_quad(base + (n - 1 - i), base + (n - 2 - i), base + i + 1, base + i);
                    } else {
                        builder.add_quad(base + i, base + i + 1, base + (n - 2 - i), base + (n - 1 - i));
                    }
                }
            }
            if (builder.get_facet_count() > first_facet) {
                builder.map_planar(first_facet, loft.flat_frame);
            }
        }
    }

    // A flat face maps apart from the band it meets: where its ring would shade smooth into the band, the ring is
    // hard, as are the given rings.
    std::vector<bool> hard(ring_count, false);
    for (const uint32_t r : loft.hard_rings) {
        ERHE_VERIFY(r < ring_count);
        hard[r] = true;
    }
    std::vector<bool> flat(ring_count, false);
    for (uint32_t band = 0; band < band_count; ++band) {
        if (flat_bands[band]) {
            flat[band]                    = true;
            flat[(band + 1) % ring_count] = true;
        }
    }
    if (!loop) {
        for (const bool is_first : {true, false}) {
            const Kit_loft_end end   = is_first ? loft.first_end : loft.last_end;
            const uint32_t     ring  = is_first ? 0 : (ring_count - 1);
            const glm::vec3&   point = is_first ? loft.first_point : loft.last_point;
            if ((end == Kit_loft_end::polygon) || (end == Kit_loft_end::paired)) {
                flat[ring] = true;
            } else if ((end == Kit_loft_end::fan) && closed && !fitted && is_flat_band(get_ring(ring), std::span<const glm::vec3>{&point, 1})) {
                flat[ring] = true;
            }
        }
    }
    const Kit_strip_path ring_path = closed ? Kit_strip_path::closed : Kit_strip_path::open;
    for (uint32_t r = 0; r < ring_count; ++r) {
        if (flat[r] && !hard[r]) {
            hard[r] = (loft.shading == Kit_loft_shading::smooth) || builder.has_smooth_edge(first + (r * n), n, ring_path, loft_first_facet);
        }
    }
    bool any_hard = false;
    for (uint32_t r = 0; r < ring_count; ++r) {
        if (!hard[r]) {
            continue;
        }
        any_hard = true;
        if (closed) {
            builder.add_hard_loop(first + (r * n), n);
        } else {
            for (uint32_t i = 0; (i + 1) < n; ++i) {
                builder.add_hard_edge(first + (r * n) + i, first + (r * n) + i + 1);
            }
        }
    }
    if ((loft.shading == Kit_loft_shading::by_angle) && any_hard) {
        builder.add_hard_edges_by_angle(loft_first_facet, builder.get_crease_degrees());
    }
    if (loft.shading == Kit_loft_shading::smooth) {
        builder.set_smooth_from(first);
    }
    builder.set_slot(saved_slot);
    return first;
}

auto c_str(const Kit_lathe_phase phase) -> const char*
{
    switch (phase) {
        case Kit_lathe_phase::point: return "point";
        case Kit_lathe_phase::side:  return "side";
        default:                     return "?";
    }
}

auto c_str(const Kit_lathe_cap cap) -> const char*
{
    switch (cap) {
        case Kit_lathe_cap::polygon: return "polygon";
        case Kit_lathe_cap::point:   return "point";
        case Kit_lathe_cap::loop:    return "loop";
        default:                     return "?";
    }
}

auto get_kit_circle_point(const int i, const int n) -> glm::vec2
{
    if ((2 * i) > n) {
        const glm::vec2 mirrored = get_kit_circle_point(n - i, n);
        return glm::vec2{mirrored.x, -mirrored.y};
    }
    if (((n % 2) == 0) && ((4 * i) > n)) {
        const glm::vec2 mirrored = get_kit_circle_point((n / 2) - i, n);
        return glm::vec2{-mirrored.x, mirrored.y};
    }
    if (i == 0) {
        return glm::vec2{1.0f, 0.0f};
    }
    if ((4 * i) == n) {
        return glm::vec2{0.0f, -1.0f};
    }
    const float angle = kit_two_pi * static_cast<float>(i) / static_cast<float>(n);
    return glm::vec2{std::cos(angle), -std::sin(angle)};
}

auto get_kit_lathe_point(const int i, const int n, const Kit_lathe_phase phase) -> glm::vec2
{
    return (phase == Kit_lathe_phase::point) ? get_kit_circle_point(i, n) : get_kit_circle_point((2 * i) + 1, 2 * n);
}

auto get_kit_texture_seam_point(const Kit_frame& frame, const std::span<const glm::vec2> outline) -> uint32_t
{
    const bool      standing = std::abs(glm::dot(glm::normalize(frame.y), kit_y_axis)) >= std::cos(0.25f * std::numbers::pi_v<float>);
    const glm::vec3 target   = standing ? -kit_z_axis : -kit_y_axis;
    uint32_t seam = 0;
    float    best = -2.0f;
    for (uint32_t i = 0, end = static_cast<uint32_t>(outline.size()); i < end; ++i) {
        const glm::vec3 direction = (outline[i].x * frame.x) + (outline[i].y * frame.z);
        const float     length    = glm::length(direction);
        const float     facing    = (length > 0.0f) ? glm::dot(direction / length, target) : -2.0f;
        if (facing > (best + 1.0e-5f)) {
            best = facing;
            seam = i;
        }
    }
    return seam;
}

auto get_kit_flat_frame(const Kit_frame& frame) -> Kit_texture_frame
{
    const bool standing = std::abs(glm::dot(glm::normalize(frame.y), kit_y_axis)) >= std::cos(0.25f * std::numbers::pi_v<float>);
    return standing
        ? Kit_texture_frame{.origin = frame.origin, .x_axis = frame.x, .up_axis = frame.y}
        : Kit_texture_frame{.origin = frame.origin, .x_axis = glm::cross(kit_y_axis, frame.y), .up_axis = kit_y_axis};
}

auto get_kit_loft_texture_seam_point(const std::span<const glm::vec3> points, const int point_count) -> uint32_t
{
    const std::size_t n = static_cast<std::size_t>(point_count);
    ERHE_VERIFY((n >= 3) && (points.size() >= n) && ((points.size() % n) == 0));
    const std::span<const glm::vec3> first_ring = points.first(n);
    const glm::vec3 center = get_center(first_ring);
    glm::vec3 axis = get_center(points.last(n)) - center;
    if (glm::length(axis) < 1.0e-6f) {
        axis = get_ring_normal(first_ring); // one ring, or a loop whose last ring lies about the first
    }
    if (glm::length(axis) < 1.0e-12f) {
        axis = kit_y_axis;
    }
    const Kit_frame frame = make_kit_frame_along(center, glm::normalize(axis));
    std::vector<glm::vec2> outline(n);
    for (std::size_t i = 0; i < n; ++i) {
        const glm::vec3 offset = first_ring[i] - center;
        outline[i] = glm::vec2{glm::dot(offset, frame.x), glm::dot(offset, frame.z)};
    }
    return get_kit_texture_seam_point(frame, outline);
}

auto add_lathe(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_lathe& lathe) -> uint32_t
{
    const bool     has_plan   = !lathe.plan.empty();
    const uint32_t n          = has_plan ? static_cast<uint32_t>(lathe.plan.size()) : static_cast<uint32_t>(lathe.segments);
    const uint32_t ring_count = static_cast<uint32_t>(lathe.rings.size());
    ERHE_VERIFY((n >= 3) && (ring_count >= 1));
    ERHE_VERIFY(lathe.point_scales.empty() || (lathe.point_scales.size() == n));
    const bool loop = (lathe.bottom == Kit_lathe_cap::loop) || (lathe.top == Kit_lathe_cap::loop);

    // The unit outline and each point's share of the way around: i / n on the circle, the arc length on a plan.
    std::vector<glm::vec2> outline(n);
    std::vector<float>     point_s(n, 0.0f);
    for (uint32_t i = 0; i < n; ++i) {
        outline[i] = has_plan ? lathe.plan[i] : get_kit_lathe_point(static_cast<int>(i), static_cast<int>(n), lathe.phase);
    }
    float outline_length = 2.0f * std::numbers::pi_v<float>;
    if (has_plan) {
        outline_length = 0.0f;
        for (uint32_t i = 0; i < n; ++i) {
            point_s[i] = outline_length;
            outline_length += glm::length(outline[(i + 1) % n] - outline[i]);
        }
        for (float& s : point_s) {
            s /= std::max(outline_length, 1.0e-6f);
        }
    } else {
        for (uint32_t i = 0; i < n; ++i) {
            point_s[i] = static_cast<float>(i) / static_cast<float>(n);
        }
    }

    std::vector<glm::vec3> points;
    points.reserve(static_cast<std::size_t>(ring_count) * n);
    float widest = 0.0f;
    for (const Kit_lathe_ring& ring : lathe.rings) {
        widest = std::max(widest, ring.radius);
        for (uint32_t i = 0; i < n; ++i) {
            const float radius = lathe.point_scales.empty() ? ring.radius : (ring.radius * lathe.point_scales[i]);
            points.push_back(frame.at(glm::vec3{radius * outline[i].x, ring.y, radius * outline[i].y}));
        }
    }

    // Lengths from the profile: around the widest ring, along the profile's arc.
    const float radial_scale = 0.5f * (glm::length(frame.x) + glm::length(frame.z));
    const float axial_scale  = glm::length(frame.y);
    const float radius_scale = radial_scale * outline_length / (2.0f * std::numbers::pi_v<float>);
    const auto get_profile_distance = [&](const Kit_lathe_ring& a, const Kit_lathe_ring& b) -> float {
        const float dr = (b.radius - a.radius) * radius_scale;
        const float dy = (b.y - a.y) * axial_scale;
        return std::sqrt((dr * dr) + (dy * dy));
    };
    std::vector<float> ring_t(loop ? (ring_count + 1) : ring_count, 0.0f);
    ERHE_VERIFY(lathe.ring_t.empty() || (lathe.ring_t.size() == ring_t.size()));
    if (!lathe.ring_t.empty()) {
        std::copy(lathe.ring_t.begin(), lathe.ring_t.end(), ring_t.begin());
    } else {
        for (uint32_t r = 1; r < ring_t.size(); ++r) {
            ring_t[r] = ring_t[r - 1] + get_profile_distance(lathe.rings[r - 1], lathe.rings[r % ring_count]);
        }
    }

    const uint32_t seam = get_kit_texture_seam_point(frame, outline);
    const Kit_texture_frame flat_frame = get_kit_flat_frame(frame);

    const auto get_end = [loop](const Kit_lathe_cap cap) -> Kit_loft_end {
        if (loop) {
            return Kit_loft_end::loop;
        }
        return (cap == Kit_lathe_cap::point) ? Kit_loft_end::fan : Kit_loft_end::polygon;
    };
    const Kit_loft loft{
        .points        = points,
        .point_count   = static_cast<int>(n),
        .wrap          = Kit_loft_wrap::closed,
        .first_end     = get_end(lathe.bottom),
        .last_end      = get_end(lathe.top),
        .first_point   = frame.at(glm::vec3{0.0f, lathe.bottom_y, 0.0f}),
        .last_point    = frame.at(glm::vec3{0.0f, lathe.top_y, 0.0f}),
        .band_slots    = lathe.band_slots,
        .end_slots     = lathe.end_slots,
        .hard_rings    = lathe.hard_rings,
        .map           = Kit_loft_map::around,
        .around_length = outline_length * widest * radial_scale,
        .point_s       = point_s,
        .ring_t        = ring_t,
        .seam_point    = seam,
        .flat_frame    = flat_frame
    };
    return add_loft(builder, loft);
}

auto add_prism(
    Kit_mesh_builder&     builder,
    const Kit_frame&      frame,
    const int             segments,
    const float           radius,
    const float           y0,
    const float           y1,
    const Kit_lathe_phase phase
) -> uint32_t
{
    const std::array<Kit_lathe_ring, 2> rings{{{radius, y0}, {radius, y1}}};
    return add_lathe(builder, frame, Kit_lathe{.rings = rings, .segments = segments, .phase = phase});
}

auto make_kit_ring_profile(const float inner_radius, const float outer_radius, const float y0, const float y1) -> std::array<Kit_lathe_ring, 4>
{
    return std::array<Kit_lathe_ring, 4>{{{outer_radius, y0}, {outer_radius, y1}, {inner_radius, y1}, {inner_radius, y0}}};
}

auto add_extrusion(Kit_mesh_builder& builder, const Kit_extrusion& extrusion) -> uint32_t
{
    const std::size_t n        = extrusion.outline.size();
    const bool        is_apex  = extrusion.apex.has_value();
    ERHE_VERIFY(n >= 3);
    ERHE_VERIFY(extrusion.back.empty() || ((extrusion.back.size() == n) && !is_apex));

    // The outline's own length around, and each point's share of it from the first point.
    std::vector<float> point_s(n, 0.0f);
    float              length = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        point_s[i] = length;
        length += glm::length(extrusion.outline[(i + 1) % n] - extrusion.outline[i]);
    }
    for (float& s : point_s) {
        s /= std::max(length, 1.0e-6f);
    }

    std::vector<glm::vec3> points;
    points.reserve(2 * n);
    if (!is_apex) {
        for (std::size_t i = 0; i < n; ++i) {
            points.push_back(extrusion.back.empty() ? (extrusion.outline[i] + extrusion.depth) : extrusion.back[i]);
        }
    }
    points.insert(points.end(), extrusion.outline.begin(), extrusion.outline.end());

    const Kit_loft loft{
        .points        = points,
        .point_count   = static_cast<int>(n),
        .first_end     = is_apex ? Kit_loft_end::fan : Kit_loft_end::polygon,
        .last_end      = Kit_loft_end::polygon,
        .first_point   = extrusion.apex.value_or(glm::vec3{0.0f}),
        .cap_pieces    = extrusion.cap_pieces,
        .end_slots     = extrusion.end_slots,
        .map           = (extrusion.map == Kit_extrusion_map::along) ? Kit_loft_map::along : Kit_loft_map::around,
        .around_length = length,
        .point_s       = point_s,
        .seam_point    = 0,
        .flat_frame    = extrusion.flat_frame
    };
    return add_loft(builder, loft);
}

auto add_sweep(Kit_mesh_builder& builder, const Kit_sweep& sweep) -> uint32_t
{
    const std::size_t station_count = sweep.stations.size();
    const std::size_t n             = sweep.section.size();
    const bool        closed        = (sweep.path == Kit_sweep_path::closed);
    ERHE_VERIFY((station_count >= 2) && (n >= 3));

    std::vector<glm::vec3> points;
    points.reserve(station_count * n);
    for (const Kit_sweep_station& station : sweep.stations) {
        for (const glm::vec2& factor : sweep.section) {
            points.push_back(station.center + (factor.x * station.side) + (factor.y * station.up));
        }
    }

    // s: station_s, or the arc length through the centres (a closed path: one more, back to the first).
    std::vector<float> ring_t(closed ? (station_count + 1) : station_count, 0.0f);
    ERHE_VERIFY(sweep.station_s.empty() || (sweep.station_s.size() == ring_t.size()));
    if (!sweep.station_s.empty()) {
        std::copy(sweep.station_s.begin(), sweep.station_s.end(), ring_t.begin());
    } else {
        for (std::size_t r = 1; r < ring_t.size(); ++r) {
            ring_t[r] = ring_t[r - 1] + glm::length(sweep.stations[r % station_count].center - sweep.stations[r - 1].center);
        }
    }

    // t: around the first station's section, at its true length.
    std::vector<float> point_s(n, 0.0f);
    float              length = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        point_s[i] = length;
        length += glm::length(points[(i + 1) % n] - points[i]);
    }
    for (float& s : point_s) {
        s /= std::max(length, 1.0e-6f);
    }

    // The seam by the one rule of get_kit_texture_seam_point(), from the first station's frame.
    const Kit_sweep_station& first_station = sweep.stations.front();
    glm::vec3 travel = sweep.stations[1].center - first_station.center;
    if (glm::length(travel) < 1.0e-9f) {
        travel = glm::cross(first_station.side, first_station.up);
    }
    const Kit_frame seam_frame{.origin = first_station.center, .x = first_station.side, .y = travel, .z = first_station.up};
    const uint32_t  seam = get_kit_texture_seam_point(seam_frame, sweep.section);

    std::vector<float> ring_w1;
    if (sweep.w1 == Kit_branch_w1::by_arc_length) {
        const float total = std::max(ring_t[station_count - 1], 1.0e-6f);
        for (std::size_t r = 0; r < station_count; ++r) {
            ring_w1.push_back(ring_t[r] / total);
        }
    }
    const Kit_loft loft{
        .points        = points,
        .point_count   = static_cast<int>(n),
        .first_end     = closed ? Kit_loft_end::loop : Kit_loft_end::polygon,
        .last_end      = closed ? Kit_loft_end::loop : Kit_loft_end::polygon,
        .cell          = sweep.cell,
        .shading       = sweep.shading,
        .ring_w1       = ring_w1,
        .map           = Kit_loft_map::along,
        .around_length = length,
        .point_s       = point_s,
        .ring_t        = ring_t,
        .seam_point    = seam
    };
    return add_loft(builder, loft);
}

auto add_leaf_shell(Kit_mesh_builder& builder, const Kit_leaf_shell& shell) -> uint32_t
{
    const uint32_t count = static_cast<uint32_t>(shell.top.size());
    const bool     open  = (shell.rim == Kit_shell_rim::open);
    ERHE_VERIFY(count >= (open ? 3u : 4u));
    const uint32_t hub = static_cast<uint32_t>(builder.get_positions().size());
    for (const glm::vec3& point : shell.top) {
        builder.add_vertex(point);
    }
    for (const glm::vec3& point : shell.top) {
        builder.add_vertex(point + shell.offset);
    }
    const uint32_t under       = hub + count;
    const uint32_t rim_count   = count - 1;
    const uint32_t last        = rim_count;
    const uint32_t spans       = open ? (rim_count - 1) : rim_count;
    const uint32_t first_facet = builder.get_facet_count();
    std::vector<uint32_t> walls; // the rim wall's facets, the third of each span and the end walls
    for (uint32_t i = 0; i < spans; ++i) {
        const uint32_t a = 1 + i;
        const uint32_t b = 1 + ((i + 1) % rim_count);
        builder.add_triangle(hub, hub + a, hub + b);
        builder.add_triangle(under, under + b, under + a);
        walls.push_back(builder.get_facet_count());
        builder.add_quad(hub + b, hub + a, under + a, under + b);
    }
    if (open) {
        walls.push_back(builder.get_facet_count());
        builder.add_quad(hub + 1, hub, under, under + 1);
        walls.push_back(builder.get_facet_count());
        builder.add_quad(hub, hub + last, under + last, under);
    }
    for (uint32_t i = 0; i < spans; ++i) {
        const uint32_t a = 1 + i;
        const uint32_t b = 1 + ((i + 1) % rim_count);
        builder.add_hard_edge(hub + a, hub + b);
        builder.add_hard_edge(under + a, under + b);
    }
    // Each wall maps in its own plane: the edges between walls are hard as well.
    for (uint32_t i = 1; i <= rim_count; ++i) {
        builder.add_hard_edge(hub + i, under + i);
    }
    if (open) {
        builder.add_hard_edge(hub, hub + 1);
        builder.add_hard_edge(hub, hub + last);
        builder.add_hard_edge(under, under + 1);
        builder.add_hard_edge(under, under + last);
        builder.add_hard_edge(hub, under);
    }
    for (const uint32_t fold : shell.folds) {
        ERHE_VERIFY((fold >= 1) && (fold < count));
        builder.add_hard_edge(hub, hub + fold);
        builder.add_hard_edge(under, under + fold);
    }
    builder.map_fitted(first_facet, shell.frame, walls, shell.top.front()); // the end walls of an open rim meet at the hub with one u
    return hub;
}

auto make_kit_leaf_frame(const std::span<const glm::vec3> points, const glm::vec3& origin, const glm::vec3& direction, const glm::vec3& normal) -> Kit_leaf_frame
{
    ERHE_VERIFY(!points.empty());
    const glm::vec3 side     = glm::cross(direction, normal);
    float           nearest  = std::numeric_limits<float>::max();
    float           farthest = std::numeric_limits<float>::lowest();
    float           widest   = 0.0f;
    for (const glm::vec3& point : points) {
        const glm::vec3 d     = point - origin;
        const float     along = glm::dot(d, direction);
        nearest  = std::min(nearest, along);
        farthest = std::max(farthest, along);
        widest   = std::max(widest, std::abs(glm::dot(d, side)));
    }
    return Kit_leaf_frame{.attachment = origin + (nearest * direction), .tip = origin + (farthest * direction), .across = widest * side};
}

auto add_kit_wire(Kit_mesh_builder& builder, const std::span<const Kit_sweep_station> points, const float half_up, const float half_side, const std::span<const float> station_s) -> uint32_t
{
    std::vector<Kit_sweep_station> stations;
    stations.reserve(points.size());
    for (const Kit_sweep_station& point : points) {
        stations.push_back(Kit_sweep_station{.center = point.center, .side = -half_side * point.side, .up = half_up * point.up});
    }
    const std::array<glm::vec2, 4> section{{{0.0f, -1.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {-1.0f, 0.0f}}};
    return add_sweep(builder, Kit_sweep{.stations = stations, .section = section, .cell = Kit_loft_cell::diagonal_a, .station_s = station_s});
}

void add_kit_wire(Kit_mesh_builder& builder, const std::span<const Kit_sweep_station> points, const float half)
{
    add_kit_wire(builder, points, half, half);
}

void get_kit_longest_cell_t(const std::span<const glm::vec3> points, const int point_count, std::vector<float>& out_ring_t)
{
    const std::size_t n          = static_cast<std::size_t>(point_count);
    const std::size_t ring_count = points.size() / n;
    out_ring_t.assign(ring_count, 0.0f);
    for (std::size_t r = 1; r < ring_count; ++r) {
        float step = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            step = std::max(step, glm::length(points[(r * n) + i] - points[((r - 1) * n) + i]));
        }
        out_ring_t[r] = out_ring_t[r - 1] + step;
    }
}

auto get_kit_loft_lengths(const std::span<const glm::vec3> points, const int point_count, const Kit_loft_wrap wrap) -> Kit_loft_lengths
{
    const std::size_t n     = static_cast<std::size_t>(point_count);
    const std::size_t cells = (wrap == Kit_loft_wrap::closed) ? n : (n - 1);
    Kit_loft_lengths  lengths;
    for (std::size_t i = 0; i < n; ++i) {
        float along = 0.0f;
        for (std::size_t k = i + n; k < points.size(); k += n) {
            along += glm::length(points[k] - points[k - n]);
        }
        lengths.along = std::max(lengths.along, along);
    }
    for (std::size_t first = 0; (first + n) <= points.size(); first += n) {
        float around = 0.0f;
        for (std::size_t i = 0; i < cells; ++i) {
            around += glm::length(points[first + ((i + 1) % n)] - points[first + i]);
        }
        lengths.around = std::max(lengths.around, around);
    }
    return lengths;
}

auto get_kit_loft_steepest_degrees(const std::span<const glm::vec3> points, const int point_count, const std::optional<glm::vec3>& last_point) -> float
{
    const std::size_t n         = static_cast<std::size_t>(point_count);
    double            lowest_up = 1.0; // in double: at a gentle slope the cosine hardly changes with the angle
    const auto visit = [&lowest_up](const glm::dvec3& a, const glm::dvec3& b, const glm::dvec3& c) {
        const glm::dvec3 normal = glm::cross(b - a, c - a);
        const double     length = glm::length(normal);
        if (length > 0.0) {
            lowest_up = std::min(lowest_up, normal.y / length);
        }
    };
    for (std::size_t first = 0; (first + n) <= points.size(); first += n) {
        const bool is_last = (first + n) == points.size();
        for (std::size_t i = 0; i < n; ++i) {
            const glm::dvec3 a{points[first + i]};
            const glm::dvec3 b{points[first + ((i + 1) % n)]};
            if (!is_last) {
                const glm::dvec3 c{points[first + n + ((i + 1) % n)]};
                visit(a, b, c);
                visit(a, c, glm::dvec3{points[first + n + i]});
            } else if (last_point.has_value()) {
                visit(a, b, glm::dvec3{last_point.value()});
            }
        }
    }
    return static_cast<float>(glm::degrees(std::acos(std::clamp(lowest_up, -1.0, 1.0))));
}

void get_kit_ring_shares(const std::span<const glm::vec3> points, const int point_count, std::vector<float>& out_point_s)
{
    const std::size_t n = static_cast<std::size_t>(point_count);
    out_point_s.assign(n, 0.0f);
    float total = 0.0f;
    for (std::size_t first = 0; (first + n) <= points.size(); first += n) {
        float run = 0.0f;
        for (std::size_t i = 0; i < n; ++i) {
            out_point_s[i] += run;
            run            += glm::length(points[first + ((i + 1) % n)] - points[first + i]);
        }
        total += run;
    }
    for (float& share : out_point_s) {
        share /= total;
    }
}

auto get_kit_widest_cell_s(const std::span<const glm::vec3> points, const int point_count, const Kit_loft_wrap wrap, std::vector<float>& out_point_s) -> float
{
    const std::size_t n          = static_cast<std::size_t>(point_count);
    const std::size_t ring_count = points.size() / n;
    const std::size_t cells      = (wrap == Kit_loft_wrap::closed) ? n : (n - 1);
    out_point_s.assign(n, 0.0f);
    float total = 0.0f;
    for (std::size_t i = 0; i < cells; ++i) {
        out_point_s[i] = total;
        float widest = 0.0f;
        for (std::size_t r = 0; r < ring_count; ++r) {
            widest = std::max(widest, glm::length(points[(r * n) + ((i + 1) % n)] - points[(r * n) + i]));
        }
        total += widest;
    }
    if (cells < n) {
        out_point_s[n - 1] = total;
    }
    if (total > 0.0f) {
        for (float& share : out_point_s) {
            share /= total;
        }
    }
    return total;
}

void get_kit_wire_station_s(const std::span<const Kit_sweep_station> points, const float half_up, const float half_side, std::vector<float>& out_station_s)
{
    const std::array<glm::vec2, 4> section{{{0.0f, -1.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {-1.0f, 0.0f}}};
    std::vector<glm::vec3> corners;
    corners.reserve(section.size() * points.size());
    for (const Kit_sweep_station& point : points) {
        for (const glm::vec2& factor : section) {
            corners.push_back(point.center + ((-half_side * factor.x) * point.side) + ((half_up * factor.y) * point.up));
        }
    }
    get_kit_longest_cell_t(corners, static_cast<int>(section.size()), out_station_s);
}

void add_kit_bored_plate(
    Kit_mesh_builder&                builder,
    const std::span<const glm::vec3> points,
    const int                        point_count,
    const uint32_t                   seam_point,
    const Kit_texture_frame&         flat_frame
)
{
    const std::size_t n = static_cast<std::size_t>(point_count);
    ERHE_VERIFY(points.size() == (4 * n));
    // The rim wall and the bore wall are each one surface with its own length around; the faces join them.
    const std::span<const glm::vec3> rim_rings  = points.first(2 * n);
    const std::span<const glm::vec3> bore_rings = points.subspan(2 * n, 2 * n);
    const uint32_t rim = add_loft(builder, Kit_loft{
        .points = rim_rings, .point_count = point_count, .first_end = Kit_loft_end::open, .last_end = Kit_loft_end::open, .seam_point = seam_point
    });
    const uint32_t bore = add_loft(builder, Kit_loft{
        .points = bore_rings, .point_count = point_count, .first_end = Kit_loft_end::open, .last_end = Kit_loft_end::open, .seam_point = seam_point
    });
    std::vector<uint32_t> rim_base(n);
    std::vector<uint32_t> rim_top(n);
    std::vector<uint32_t> bore_top(n);
    std::vector<uint32_t> bore_base(n);
    for (std::size_t i = 0; i < n; ++i) {
        rim_base [i] = rim  + static_cast<uint32_t>(i);
        rim_top  [i] = rim  + static_cast<uint32_t>(n + i);
        bore_top [i] = bore + static_cast<uint32_t>(i);
        bore_base[i] = bore + static_cast<uint32_t>(n + i);
    }
    const uint32_t first_face = builder.get_facet_count();
    builder.add_strip(rim_top, bore_top, Kit_strip_path::closed);
    builder.add_strip(bore_base, rim_base, Kit_strip_path::closed);
    builder.map_planar(first_face, flat_frame);
}

void add_kit_flat_prism(Kit_mesh_builder& builder, std::vector<glm::vec3> outline, const glm::vec3& depth)
{
    // Twice the outline's area seen from above: positive when it runs counter-clockwise.
    float area = 0.0f;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const glm::vec3& a = outline[i];
        const glm::vec3& b = outline[(i + 1) % outline.size()];
        area += (a.z * b.x) - (a.x * b.z);
    }
    if (area < 0.0f) {
        std::reverse(outline.begin(), outline.end());
    }
    add_extrusion(builder, Kit_extrusion{.outline = outline, .depth = depth});
}

void add_kit_outline_prism(Kit_mesh_builder& builder, const std::span<const glm::vec2> outline, const float z_front, const float z_back)
{
    std::vector<glm::vec3> front;
    front.reserve(outline.size());
    for (const glm::vec2& point : outline) {
        front.push_back(glm::vec3{point.x, point.y, z_front});
    }
    add_extrusion(builder, Kit_extrusion{.outline = front, .depth = glm::vec3{0.0f, 0.0f, z_back - z_front}});
}

auto get_kit_cam_pear_reach(const float radius, const float lift, const float angle) -> float
{
    // The base circle and a nose circle on +X, joined by the two lines that touch both.
    const float nose  = 0.45f * radius;
    const float off   = radius + lift - nose;
    const float theta = (angle > std::numbers::pi_v<float>) ? (kit_two_pi - angle) : angle;
    const float touch = std::acos((radius - nose) / off); // where the lines leave the base circle
    const float onto  = std::atan2(nose * std::sin(touch), off + (nose * std::cos(touch)));
    if (theta >= touch) {
        return radius;
    }
    if (theta >= onto) {
        return radius / std::cos(touch - theta);
    }
    const float s = off * std::sin(theta);
    return (off * std::cos(theta)) + std::sqrt(std::max((nose * nose) - (s * s), 0.0f));
}

auto draw_kit_signed(Kit_random& random) -> float
{
    return random.next_range(-1.0f, 1.0f);
}

} // namespace editor
