#include "level/kit_leaf.hpp"
#include "level/kit_blocks.hpp"
#include "level/kit_mesh_builder.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/sweep.hpp"
#include "erhe_math/curve_path.hpp"

#include <geogram/mesh/mesh.h>

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>

namespace editor {

namespace {

// A thin lens from a to b in the section plane, counter-clockwise (outward walls).
void make_lens(const glm::vec2 a, const glm::vec2 b, const float thickness, std::vector<glm::vec2>& out_profile)
{
    const glm::vec2 d      = b - a;
    const glm::vec2 normal = glm::normalize(glm::vec2{-d.y, d.x});
    const glm::vec2 middle = 0.5f * (a + b);
    out_profile = {a, middle - (0.5f * thickness * normal), b, middle + (0.5f * thickness * normal)};
}

// The middle of the line from a to b raised (+y) by the thickness: the ridge of a folded leaf's half.
[[nodiscard]] auto get_ridge(const glm::vec2 a, const glm::vec2 b, const float thickness) -> glm::vec2
{
    const glm::vec2 d      = b - a;
    glm::vec2       normal = glm::normalize(glm::vec2{-d.y, d.x});
    if (normal.y < 0.0f) {
        normal = -normal;
    }
    return (0.5f * (a + b)) + (thickness * normal);
}

// The taper keys (t, scale) interpolated linearly at t.
[[nodiscard]] auto get_taper(const std::span<const glm::vec2> keys, const float t) -> float
{
    if (t <= keys.front().x) {
        return keys.front().y;
    }
    for (std::size_t i = 1; i < keys.size(); ++i) {
        if (t <= keys[i].x) {
            const float span = keys[i].x - keys[i - 1].x;
            const float u    = (span > 0.0f) ? ((t - keys[i - 1].x) / span) : 1.0f;
            return keys[i - 1].y + (u * (keys[i].y - keys[i - 1].y));
        }
    }
    return keys.back().y;
}

// make_sweep() adds the rings of its stations in order, then the collapsed tip's vertex when the last scale is zero;
// its facets are a quad per ring cell, a triangle per profile edge at a collapsed tip, then the caps.
[[nodiscard]] auto get_sweep_ring_count(const erhe::geometry::shapes::Sweep_parameters& parameters, const GEO::Mesh& mesh) -> uint32_t
{
    return mesh.vertices.nb() / static_cast<uint32_t>(parameters.profile.size());
}

// Metric texture coordinates in metres (T5, T6, T9): s the arc length of the spine to the station, t around the profile
// at the widest taper key's scale, in whole tiles where it is two tiles or more; replaces the normalized ones of make_sweep().
// around_length: the profile's length at scale 1 from the dimensions, or 0 to measure the profile.
void write_sweep_metric_texcoords(const erhe::geometry::shapes::Sweep_parameters& parameters, GEO::Mesh& scratch, const float around_length)
{
    const uint32_t profile_count = static_cast<uint32_t>(parameters.profile.size());
    const uint32_t steps         = static_cast<uint32_t>(std::max(1, parameters.spine_steps));
    const uint32_t ring_count    = get_sweep_ring_count(parameters, scratch);
    const bool     tip           = ((scratch.vertices.nb() % profile_count) == 1);
    if (scratch.facets.nb() == 0) {
        return;
    }
    std::vector<glm::vec3> bezier_scratch(parameters.spine.size());
    const Kit_arc_length arc{[&parameters, &bezier_scratch](const float t) -> glm::vec3 {
        return erhe::math::bezier_point(parameters.spine, t, bezier_scratch);
    }};
    const float length = arc.get_length();
    const auto  get_s  = [&arc, length, steps](const uint32_t ring) -> float {
        return arc.get_share(static_cast<float>(ring) / static_cast<float>(steps)) * length;
    };
    float widest = 0.0f;
    for (const glm::vec2& key : parameters.taper) {
        widest = std::max(widest, key.y);
    }
    if (parameters.taper.empty()) {
        widest = 1.0f;
    }
    // t at the profile's points, at scale 1: the cumulative length from point 0; the last entry closes the loop.
    std::vector<float> around(profile_count + 1, 0.0f);
    for (uint32_t j = 0; j < profile_count; ++j) {
        around[j + 1] = around[j] + glm::length(parameters.profile[(j + 1) % profile_count] - parameters.profile[j]);
    }
    const float unit_around   = (around_length > 0.0f) ? around_length : around[profile_count];
    const float widest_around = widest * unit_around;
    const float stretch       = ((widest_around > 0.0f) && (around[profile_count] > 0.0f)) ? (get_kit_around_length(widest_around) / around[profile_count]) : 0.0f;
    erhe::geometry::Attribute_present<GEO::vec2f> texcoord{scratch.facet_corners.attributes(), erhe::geometry::Attribute_descriptors::s_texcoord_0};
    const auto set = [&scratch, &texcoord](const GEO::index_t facet, const GEO::index_t corner, const float s, const float t) {
        texcoord.set(scratch.facets.corner(facet, corner), GEO::vec2f{s, t});
    };
    GEO::index_t facet = 0;
    for (uint32_t ring = 0; (ring + 1) < ring_count; ++ring) {
        for (uint32_t j = 0; j < profile_count; ++j, ++facet) {
            const float t0 = stretch * around[j];
            const float t1 = stretch * around[j + 1];
            set(facet, 0, get_s(ring    ), t0);
            set(facet, 1, get_s(ring    ), t1);
            set(facet, 2, get_s(ring + 1), t1);
            set(facet, 3, get_s(ring + 1), t0);
        }
    }
    if (tip) {
        for (uint32_t j = 0; j < profile_count; ++j, ++facet) {
            const float t0 = stretch * around[j];
            const float t1 = stretch * around[j + 1];
            set(facet, 0, get_s(ring_count - 1), t0);
            set(facet, 1, get_s(ring_count - 1), t1);
            set(facet, 2, length, 0.5f * (t0 + t1)); // T7: the point takes the middle of its base edge
        }
    }
}

// The scratch mesh's facets under the current slot, and with by_arc_length each station's arc length share along the
// spine as w1.
void add_mesh_with_w1(Kit_mesh_builder& builder, const erhe::geometry::shapes::Sweep_parameters& parameters, const GEO::Mesh& scratch, const Kit_branch_w1 w1)
{
    const uint32_t first = static_cast<uint32_t>(builder.get_positions().size());
    builder.add_mesh(scratch);
    if (w1 != Kit_branch_w1::by_arc_length) {
        return;
    }
    const uint32_t profile_count = static_cast<uint32_t>(parameters.profile.size());
    const uint32_t steps         = static_cast<uint32_t>(std::max(1, parameters.spine_steps));
    const uint32_t count         = scratch.vertices.nb();
    ERHE_VERIFY((profile_count >= 3) && ((count % profile_count) <= 1));
    std::vector<glm::vec3> bezier_scratch(parameters.spine.size());
    const Kit_arc_length arc{[&parameters, &bezier_scratch](const float t) -> glm::vec3 {
        return erhe::math::bezier_point(parameters.spine, t, bezier_scratch);
    }};
    for (uint32_t v = 0; v < count; ++v) {
        const uint32_t ring = v / profile_count;
        const float    t    = (ring < (count / profile_count)) ? (static_cast<float>(ring) / static_cast<float>(steps)) : 1.0f;
        builder.set_vertex_w1(first + v, arc.get_share(t));
    }
}

// The sweep into the builder as make_sweep() made it, its coordinates replaced by the caller (a leaf maps fitted).
void add_swept_mesh(Kit_mesh_builder& builder, const erhe::geometry::shapes::Sweep_parameters& parameters, GEO::Mesh& scratch, const Kit_branch_w1 w1)
{
    scratch.clear(true, true);
    erhe::geometry::shapes::make_sweep(scratch, parameters);
    add_mesh_with_w1(builder, parameters, scratch, w1);
}

enum class Base_cap : unsigned int {
    sweep = 0, // the sweep's own start cap: a convex profile
    none       // the caller caps the base ring
};

// The hard edges of a leaf swept from base_vertex with its tip collapsed to one vertex: along each line (a profile
// index) from the base to the tip, and around the base ring, where the cap meets the walls.
void add_leaf_hard_edges(Kit_mesh_builder& builder, const uint32_t base_vertex, const uint32_t profile_count, const uint32_t ring_count, const std::span<const uint32_t> lines)
{
    const auto ring_vertex = [base_vertex, profile_count](const uint32_t ring, const uint32_t j) -> uint32_t {
        return base_vertex + (ring * profile_count) + j;
    };
    const uint32_t tip = base_vertex + (ring_count * profile_count);
    for (const uint32_t j : lines) {
        for (uint32_t ring = 0; (ring + 1) < ring_count; ++ring) {
            builder.add_hard_edge(ring_vertex(ring, j), ring_vertex(ring + 1, j));
        }
        builder.add_hard_edge(ring_vertex(ring_count - 1, j), tip);
    }
    for (uint32_t j = 0; j < profile_count; ++j) {
        builder.add_hard_edge(ring_vertex(0, j), ring_vertex(0, (j + 1) % profile_count));
    }
}

// lines: the profile indices of the leaf's hard edges (add_leaf_hard_edges()), for a tip_scale of 0.
void add_sweep(
    Kit_mesh_builder&              builder,
    const Kit_leaf&                leaf,
    std::vector<glm::vec2>&&       profile,
    const float                    tip_scale,
    const Base_cap                 base_cap,
    const std::span<const uint32_t> lines,
    GEO::Mesh&                     scratch,
    std::vector<uint32_t>&         out_walls
)
{
    const uint32_t base_vertex   = static_cast<uint32_t>(builder.get_positions().size());
    const uint32_t profile_count = static_cast<uint32_t>(profile.size());
    // Each profile point's share of the half width, before the roll: the leaf coordinate across.
    std::vector<float> across(profile.size(), 0.0f);
    if (leaf.leaf_x == Kit_leaf_x::across) {
        float half = 0.0f;
        for (const glm::vec2& p : profile) {
            half = std::max(half, std::abs(p.x));
        }
        for (std::size_t j = 0; j < profile.size(); ++j) {
            across[j] = (half > 0.0f) ? (std::abs(profile[j].x) / half) : 0.0f;
        }
    }
    if (leaf.roll != 0.0f) {
        const float c = std::cos(leaf.roll);
        const float s = std::sin(leaf.roll);
        for (glm::vec2& p : profile) {
            p = glm::vec2{(c * p.x) - (s * p.y), (s * p.x) + (c * p.y)};
        }
    }
    erhe::geometry::shapes::Sweep_parameters parameters;
    parameters.profile     = std::move(profile);
    parameters.spine       = std::vector<glm::vec3>{leaf.spine.begin(), leaf.spine.end()};
    parameters.spine_steps = std::max(1, leaf.steps);
    parameters.start_cap   = (base_cap == Base_cap::sweep);
    const float widest_at = std::clamp(leaf.widest_at, 0.05f, 0.95f);
    parameters.taper = {glm::vec2{0.0f, leaf.base_width}, glm::vec2{widest_at, 1.0f}};
    if (leaf.widest_end > widest_at) {
        parameters.taper.emplace_back(std::min(leaf.widest_end, 0.95f), 1.0f);
    }
    parameters.taper.emplace_back(1.0f, tip_scale);
    const uint32_t ring_count = static_cast<uint32_t>(parameters.spine_steps); // the last station is the tip
    const uint32_t first_facet = builder.get_facet_count();
    add_swept_mesh(builder, parameters, scratch, leaf.w1);
    // The sweep's own caps follow its sides and its collapsed tip: edge-on to the leaf's faces.
    const uint32_t side_facets = (2 * (ring_count - 1) * profile_count) + profile_count;
    for (uint32_t f = first_facet + side_facets, facet_end = builder.get_facet_count(); f < facet_end; ++f) {
        out_walls.push_back(f);
    }
    const uint32_t end = static_cast<uint32_t>(builder.get_positions().size());
    if ((leaf.leaf_x == Kit_leaf_x::along) && (end > base_vertex)) {
        builder.set_leaf_x_by_distance(base_vertex, leaf.spine[0], 0.0f, leaf.tip_x);
    } else if (leaf.leaf_x == Kit_leaf_x::across) {
        // The rings of the stations, then a collapsed tip on the midrib (0); the distance from the midrib over the
        // leaf's widest half, so a narrow base moves little.
        const uint32_t rings = (end - base_vertex) / profile_count;
        for (uint32_t v = base_vertex; v < end; ++v) {
            const uint32_t offset = v - base_vertex;
            const uint32_t ring   = offset / profile_count;
            const float    width  = (ring < rings) ? get_taper(parameters.taper, static_cast<float>(ring) / static_cast<float>(parameters.spine_steps)) : 0.0f;
            builder.set_vertex_leaf_x(v, leaf.tip_x * width * across[offset % profile_count]);
        }
    }
    if (!lines.empty()) {
        ERHE_VERIFY(tip_scale == 0.0f);
        add_leaf_hard_edges(builder, base_vertex, profile_count, ring_count, lines);
    }
}

constexpr float folded_arch_power = 1.6f; // a folded half's underside drops by (share across) ^ this: the leaflet rows arch down

// A folded leaf whose halves are leaf.across segments each, along an underside dropping by (share across) ^ power to the
// edge: points of the underside from the left edge over the keel to the right edge, then the upper side back, each upper
// point over the middle of its underside segment, as thick as the leaf but thinning over the outer half to the edge.
void add_arched_folded_leaf(Kit_mesh_builder& builder, const Kit_leaf& leaf, GEO::Mesh& scratch, std::vector<uint32_t>& out_walls)
{
    const int   k    = leaf.across;
    const float half = 0.5f * leaf.width;
    const float drop = leaf.fold * half;
    const auto  under = [half, drop](const float side, const float u) -> glm::vec2 {
        return glm::vec2{side * u * half, -drop * std::pow(u, folded_arch_power)};
    };
    const auto  upper = [&leaf, k, &under](const float side, const int i) -> glm::vec2 {
        const float     u0     = static_cast<float>(i) / static_cast<float>(k);
        const float     u1     = static_cast<float>(i + 1) / static_cast<float>(k);
        const glm::vec2 a      = under(side, u0);
        const glm::vec2 b      = under(side, u1);
        glm::vec2       normal = glm::normalize(glm::vec2{-(b - a).y, (b - a).x});
        if (normal.y < 0.0f) {
            normal = -normal;
        }
        const float middle = 0.5f * (u0 + u1);
        return (0.5f * (a + b)) + ((leaf.thickness * std::min(1.0f, 2.0f * (1.0f - middle))) * normal);
    };
    // The right upper points (the left mirror them); at an inner corner where the underside bends down, the two beside
    // it rise until the leaf is as thick over the corner as a segment's middle there would be.
    std::vector<glm::vec2> right_upper_points;
    for (int i = 0; i < k; ++i) {
        right_upper_points.push_back(upper(1.0f, i));
    }
    for (int j = 1; j < k; ++j) {
        const float     u        = static_cast<float>(j) / static_cast<float>(k);
        const glm::vec2 corner   = under(1.0f, u);
        glm::vec2&      inner    = right_upper_points[static_cast<std::size_t>(j - 1)];
        glm::vec2&      outer    = right_upper_points[static_cast<std::size_t>(j)];
        const float     share    = (corner.x - inner.x) / (outer.x - inner.x);
        const float     over     = (inner.y + (share * (outer.y - inner.y))) - corner.y;
        const float     required = leaf.thickness * std::min(1.0f, 2.0f * (1.0f - u));
        if (over < required) {
            inner.y += required - over;
            outer.y += required - over;
        }
    }
    // Profile indices: the left underside from the edge at 0, the keel at k, the right underside to 2k, the right
    // upper side from its outer point at 2k + 1 to its inner one at 3k, the keel's top at 3k + 1, the left upper side
    // from its inner point at 3k + 2 to its outer one at 4k + 1.
    std::vector<glm::vec2> profile;
    for (int j = k; j > 0; --j) {
        profile.push_back(under(-1.0f, static_cast<float>(j) / static_cast<float>(k)));
    }
    profile.push_back(glm::vec2{0.0f, 0.0f});
    for (int j = 1; j <= k; ++j) {
        profile.push_back(under(1.0f, static_cast<float>(j) / static_cast<float>(k)));
    }
    for (int i = k - 1; i >= 0; --i) {
        profile.push_back(right_upper_points[static_cast<std::size_t>(i)]);
    }
    profile.push_back(glm::vec2{0.0f, leaf.thickness});
    for (int i = 0; i < k; ++i) {
        const glm::vec2 point = right_upper_points[static_cast<std::size_t>(i)];
        profile.push_back(glm::vec2{-point.x, point.y});
    }
    // The hard lines: the outer edges of both sides, the keel and its top.
    const uint32_t ku_lines = static_cast<uint32_t>(k);
    const std::array<uint32_t, 6> lines{0, ku_lines, 2 * ku_lines, (2 * ku_lines) + 1, (3 * ku_lines) + 1, (4 * ku_lines) + 1};
    const uint32_t base = static_cast<uint32_t>(builder.get_positions().size());
    add_sweep(builder, leaf, std::move(profile), 0.0f, Base_cap::none, lines, scratch, out_walls);

    // The base cap in triangles sharing their edges, wound to face back along the spine (the profile's
    // counter-clockwise triangles reversed).
    const uint32_t ku       = static_cast<uint32_t>(k);
    const uint32_t keel     = base + ku;
    const uint32_t keel_top = base + (3 * ku) + 1;
    const auto right_under = [base, ku](const uint32_t j) -> uint32_t { return base + ku + j; };
    const auto left_under  = [base, ku](const uint32_t j) -> uint32_t { return base + ku - j; };
    const auto right_upper = [base, ku](const uint32_t i) -> uint32_t { return base + (2 * ku) + 1 + (ku - 1 - i); };
    const auto left_upper  = [base, ku](const uint32_t i) -> uint32_t { return base + (3 * ku) + 2 + i; };
    const auto add_cap_triangle = [&builder, &out_walls](const uint32_t a, const uint32_t b, const uint32_t c) {
        out_walls.push_back(builder.get_facet_count());
        builder.add_triangle(c, b, a);
    };
    add_cap_triangle(keel, right_upper(0), keel_top);
    add_cap_triangle(keel, keel_top, left_upper(0));
    for (uint32_t i = 0; i < ku; ++i) {
        add_cap_triangle(right_under(i), right_under(i + 1), right_upper(i));
        add_cap_triangle(left_under(i + 1), left_under(i), left_upper(i));
        if ((i + 1) < ku) {
            add_cap_triangle(right_under(i + 1), right_upper(i + 1), right_upper(i));
            add_cap_triangle(left_under(i + 1), left_upper(i), left_upper(i + 1));
        }
    }
}

} // anonymous namespace

void add_kit_sweep(Kit_mesh_builder& builder, const erhe::geometry::shapes::Sweep_parameters& parameters, GEO::Mesh& scratch, const Kit_branch_w1 w1, const float around_length)
{
    scratch.clear(true, true);
    erhe::geometry::shapes::make_sweep(scratch, parameters);
    write_sweep_metric_texcoords(parameters, scratch, around_length);
    const uint32_t first_facet = builder.get_facet_count();
    add_mesh_with_w1(builder, parameters, scratch, w1);
    // The caps map by T4, after the sides and the tip (two triangles a cell).
    const uint32_t profile_count = static_cast<uint32_t>(parameters.profile.size());
    const uint32_t ring_count    = get_sweep_ring_count(parameters, scratch);
    const bool     tip           = ((scratch.vertices.nb() % profile_count) == 1);
    const uint32_t cap_first     = first_facet + (2 * (ring_count - 1) * profile_count) + (tip ? profile_count : 0);
    if (cap_first < builder.get_facet_count()) {
        builder.map_planar(cap_first, Kit_texture_frame{});
    }
}

void add_leaf(Kit_mesh_builder& builder, const Kit_leaf& leaf, GEO::Mesh& scratch)
{
    const float half = 0.5f * leaf.width;
    std::vector<glm::vec2> profile;
    constexpr std::array<uint32_t, 2> lens_lines{0, 2};      // the lens's two edges
    constexpr std::array<uint32_t, 4> folded_lines{0, 1, 2, 4}; // the outer edges, the keel and its top
    const uint32_t        first_vertex = static_cast<uint32_t>(builder.get_positions().size());
    const uint32_t        first_facet  = builder.get_facet_count();
    std::vector<uint32_t> walls; // the caps, edge-on to the faces (map_fitted())
    switch (leaf.section) {
        case Kit_leaf_section::flat: {
            make_lens(glm::vec2{-half, 0.0f}, glm::vec2{half, 0.0f}, leaf.thickness, profile);
            add_sweep(builder, leaf, std::move(profile), 0.0f, Base_cap::sweep, lens_lines, scratch, walls);
            break;
        }
        case Kit_leaf_section::thick: {
            make_lens(glm::vec2{-half, 0.0f}, glm::vec2{half, 0.0f}, std::max(leaf.thickness, 0.33f * leaf.width), profile);
            add_sweep(builder, leaf, std::move(profile), 0.0f, Base_cap::sweep, lens_lines, scratch, walls);
            break;
        }
        case Kit_leaf_section::folded: {
            if (leaf.across > 1) {
                add_arched_folded_leaf(builder, leaf, scratch, walls);
                break;
            }
            // One solid: the halves share the midrib's keel and top, and the tip is one vertex.
            const float     drop       = leaf.fold * half;
            const glm::vec2 left_edge {-half, -drop};
            const glm::vec2 right_edge{half, -drop};
            const glm::vec2 keel      {0.0f, 0.0f};
            const glm::vec2 top       {0.0f, leaf.thickness};
            profile = {left_edge, keel, right_edge, get_ridge(keel, right_edge, leaf.thickness), top, get_ridge(keel, left_edge, leaf.thickness)};
            const uint32_t base = static_cast<uint32_t>(builder.get_positions().size());
            add_sweep(builder, leaf, std::move(profile), 0.0f, Base_cap::none, folded_lines, scratch, walls);
            // The V profile is concave: its base cap is one convex quad per half, the two sharing the midrib.
            walls.push_back(builder.get_facet_count());
            builder.add_quad(base + 5, base + 4, base + 1, base + 0);
            walls.push_back(builder.get_facet_count());
            builder.add_quad(base + 4, base + 3, base + 2, base + 1);
            break;
        }
        default: {
            return;
        }
    }
    // T8: fitted across the leaf's width and from its tip to its attachment, in the frame of its first station.
    const glm::vec3 chord = leaf.spine[3] - leaf.spine[0];
    if (glm::length(chord) <= 0.0f) {
        return;
    }
    const glm::vec3        direction = glm::normalize(chord);
    std::array<glm::vec3, 4> bezier_scratch{};
    const glm::vec3        tangent   = erhe::math::bezier_unit_tangent(leaf.spine, 0.0f, bezier_scratch);
    const glm::vec3        up        = erhe::math::initial_transport_up(tangent);
    const glm::vec3        side      = glm::normalize(glm::cross(up, tangent)); // the profile's x before the roll
    // The upper face is the profile's +y turned by the roll, made square to the chord.
    const glm::vec3        upper0    = (std::cos(leaf.roll) * up) - (std::sin(leaf.roll) * side);
    const glm::vec3        upper     = glm::normalize(upper0 - (direction * glm::dot(upper0, direction)));
    const std::span<const glm::vec3> positions = builder.get_positions();
    const Kit_leaf_frame frame = make_kit_leaf_frame(positions.subspan(first_vertex), leaf.spine[0], direction, upper);
    builder.map_fitted(first_facet, frame, walls);
}

} // namespace editor
