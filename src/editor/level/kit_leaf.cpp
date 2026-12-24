#include "level/kit_leaf.hpp"
#include "level/kit_blocks.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_shapes.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/sweep.hpp"
#include "erhe_math/curve_path.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace editor {

namespace {

constexpr int c_most_leaf_steps  = 64;
constexpr int c_most_leaf_across = 16;
constexpr int c_most_tube_steps  = 256;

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

[[nodiscard]] auto make_spine_arc_length(const erhe::geometry::shapes::Sweep_parameters& parameters, std::vector<glm::vec3>& bezier_scratch) -> Kit_arc_length
{
    bezier_scratch.resize(parameters.spine.size());
    return Kit_arc_length{[&parameters, &bezier_scratch](const float t) -> glm::vec3 {
        return erhe::math::bezier_point(parameters.spine, t, bezier_scratch);
    }};
}

// The first station's frame as make_sweep() makes it: the profile's x along side, its y along up.
void get_first_station(const erhe::geometry::shapes::Sweep_parameters& parameters, glm::vec3& out_tangent, glm::vec3& out_side, glm::vec3& out_up)
{
    std::vector<glm::vec3> bezier_scratch(parameters.spine.size());
    out_tangent = erhe::math::bezier_unit_tangent(parameters.spine, 0.0f, bezier_scratch);
    out_up      = erhe::math::initial_transport_up(out_tangent);
    out_side    = glm::normalize(glm::cross(out_up, out_tangent));
}

// Wood, a surface around its axis, in place of make_sweep()'s coordinates (doc/editor/level_kit_shapes.md "Shared construction"); returns
// the period around in metres.
auto write_sweep_wood_texcoords(const erhe::geometry::shapes::Sweep_parameters& parameters, GEO::Mesh& scratch, const float around_length, const float widest_scale) -> float
{
    const uint32_t profile_count = static_cast<uint32_t>(parameters.profile.size());
    const uint32_t steps         = static_cast<uint32_t>(std::max(1, parameters.spine_steps));
    const uint32_t ring_count    = get_sweep_ring_count(parameters, scratch);
    const bool     tip           = ((scratch.vertices.nb() % profile_count) == 1);
    if (scratch.facets.nb() == 0) {
        return 0.0f;
    }
    std::vector<glm::vec3> bezier_scratch;
    const Kit_arc_length arc    = make_spine_arc_length(parameters, bezier_scratch);
    const float          length = arc.get_length();
    const auto get_v = [&arc, length, steps](const uint32_t ring) -> float {
        return length - (arc.get_share(static_cast<float>(ring) / static_cast<float>(steps)) * length);
    };
    float widest = 0.0f;
    for (const glm::vec2& key : parameters.taper) {
        widest = std::max(widest, key.y);
    }
    if (parameters.taper.empty()) {
        widest = 1.0f;
    }
    if (widest_scale > 0.0f) {
        widest = widest_scale;
    }
    glm::vec3 tangent{0.0f};
    glm::vec3 side   {0.0f};
    glm::vec3 up     {0.0f};
    get_first_station(parameters, tangent, side, up);
    const uint32_t seam = get_kit_texture_seam_point(Kit_frame{.origin = parameters.spine.front(), .x = side, .y = tangent, .z = up}, parameters.profile);
    // The profile's length at scale 1 from point 0 to each point; the last entry closes the loop.
    std::vector<float> around(profile_count + 1, 0.0f);
    for (uint32_t j = 0; j < profile_count; ++j) {
        around[j + 1] = around[j] + glm::length(parameters.profile[(j + 1) % profile_count] - parameters.profile[j]);
    }
    const float total         = around[profile_count];
    const float unit_around   = (around_length > 0.0f) ? around_length : total;
    const float widest_around = widest * unit_around;
    const float stretch       = ((widest_around > 0.0f) && (total > 0.0f)) ? (get_kit_around_length(widest_around) / total) : 0.0f;
    // u at the cell's two points from the seam point; the cell closing at the seam ends one period on.
    const auto get_u = [&](const uint32_t j) -> std::array<float, 2> {
        const uint32_t next     = (j + 1) % profile_count;
        float          relative = around[j] - around[seam];
        if (relative < 0.0f) {
            relative += total;
        }
        float relative_next = around[next] - around[seam];
        if ((relative_next < 0.0f) || (next == seam)) {
            relative_next += total;
        }
        return std::array<float, 2>{stretch * relative, stretch * relative_next};
    };
    erhe::geometry::Attribute_present<GEO::vec2f> texcoord{scratch.facet_corners.attributes(), erhe::geometry::Attribute_descriptors::s_texcoord_0};
    const auto set = [&scratch, &texcoord](const GEO::index_t facet, const GEO::index_t corner, const float u, const float v) {
        texcoord.set(scratch.facets.corner(facet, corner), GEO::vec2f{u, v});
    };
    GEO::index_t facet = 0;
    for (uint32_t ring = 0; (ring + 1) < ring_count; ++ring) {
        for (uint32_t j = 0; j < profile_count; ++j, ++facet) {
            const std::array<float, 2> u = get_u(j);
            set(facet, 0, u[0], get_v(ring));
            set(facet, 1, u[1], get_v(ring));
            set(facet, 2, u[1], get_v(ring + 1));
            set(facet, 3, u[0], get_v(ring + 1));
        }
    }
    if (tip) {
        for (uint32_t j = 0; j < profile_count; ++j, ++facet) {
            const std::array<float, 2> u = get_u(j);
            set(facet, 0, u[0], get_v(ring_count - 1));
            set(facet, 1, u[1], get_v(ring_count - 1));
            set(facet, 2, 0.5f * (u[0] + u[1]), 0.0f); // the point takes the middle of its base edge
        }
    }
    return stretch * total;
}

// With by_arc_length, each of the count vertices from first (the rings, then a collapsed tip) takes its station's arc
// length share along the spine as w1.
void set_sweep_w1(Kit_mesh_builder& builder, const erhe::geometry::shapes::Sweep_parameters& parameters, const uint32_t first, const uint32_t count, const Kit_branch_w1 w1)
{
    if (w1 != Kit_branch_w1::by_arc_length) {
        return;
    }
    const uint32_t profile_count = static_cast<uint32_t>(parameters.profile.size());
    const uint32_t steps         = static_cast<uint32_t>(std::max(1, parameters.spine_steps));
    ERHE_VERIFY((profile_count >= 3) && ((count % profile_count) <= 1));
    std::vector<glm::vec3> bezier_scratch;
    const Kit_arc_length arc = make_spine_arc_length(parameters, bezier_scratch);
    for (uint32_t v = 0; v < count; ++v) {
        const uint32_t ring = v / profile_count;
        const float    t    = (ring < (count / profile_count)) ? (static_cast<float>(ring) / static_cast<float>(steps)) : 1.0f;
        builder.set_vertex_w1(first + v, arc.get_share(t));
    }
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

// A loft of make_sweep()'s rings to the tip, fitted from its grid (doc/editor/level_kit_shapes.md "Shared construction");
// lines are the profile indices of the hard edges, and the base cap's facets go to out_walls.
void add_sweep(
    Kit_mesh_builder&               builder,
    const Kit_leaf&                 leaf,
    std::vector<glm::vec2>&&        profile,
    const Base_cap                  base_cap,
    const std::span<const uint32_t> lines,
    GEO::Mesh&                      scratch,
    std::vector<uint32_t>&          out_walls
)
{
    const uint32_t base_vertex   = static_cast<uint32_t>(builder.get_positions().size());
    const uint32_t profile_count = static_cast<uint32_t>(profile.size());
    float half = 0.0f;
    for (const glm::vec2& p : profile) {
        half = std::max(half, std::abs(p.x));
    }
    ERHE_VERIFY(half > 0.0f);
    // Each profile point's share across the width and of the half width from the midrib (the leaf coordinate), before the roll.
    std::vector<float> point_s(profile.size(), 0.0f);
    std::vector<float> across (profile.size(), 0.0f);
    for (std::size_t j = 0; j < profile.size(); ++j) {
        point_s[j] = 0.5f + (0.5f * profile[j].x / half);
        across[j]  = std::abs(profile[j].x) / half;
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
    parameters.start_cap   = false;
    parameters.end_cap     = false;
    const float widest_at = std::clamp(leaf.widest_at, 0.05f, 0.95f);
    parameters.taper = {glm::vec2{0.0f, leaf.base_width}, glm::vec2{widest_at, 1.0f}};
    if (leaf.widest_end > widest_at) {
        parameters.taper.emplace_back(std::min(leaf.widest_end, 0.95f), 1.0f);
    }
    parameters.taper.emplace_back(1.0f, 0.0f);
    scratch.clear(true, true);
    erhe::geometry::shapes::make_sweep(scratch, parameters);
    const uint32_t ring_count = static_cast<uint32_t>(parameters.spine_steps); // the last station is the tip
    ERHE_VERIFY(scratch.vertices.nb() == ((ring_count * profile_count) + 1));
    std::vector<glm::vec3> points;
    points.reserve(static_cast<std::size_t>(ring_count) * profile_count);
    for (GEO::index_t v = 0, end = ring_count * profile_count; v < end; ++v) {
        const GEO::vec3f p = erhe::geometry::get_pointf(scratch.vertices, v);
        points.emplace_back(p.x, p.y, p.z);
    }
    const GEO::vec3f tip = erhe::geometry::get_pointf(scratch.vertices, ring_count * profile_count);
    std::vector<glm::vec3> bezier_scratch;
    const Kit_arc_length   arc = make_spine_arc_length(parameters, bezier_scratch);
    std::vector<float>     ring_t(ring_count, 0.0f);
    for (uint32_t ring = 0; ring < ring_count; ++ring) {
        ring_t[ring] = 1.0f - arc.get_share(static_cast<float>(ring) / static_cast<float>(parameters.spine_steps));
    }
    const std::array<float, 2> end_t{1.0f, 0.0f}; // the tip at v = 0 (the first end is open)
    add_loft(builder, Kit_loft{
        .points      = points,
        .point_count = static_cast<int>(profile_count),
        .first_end   = Kit_loft_end::open,
        .last_end    = Kit_loft_end::fan,
        .last_point  = glm::vec3{tip.x, tip.y, tip.z},
        .cell        = Kit_loft_cell::diagonal_a,
        .map         = Kit_loft_map::fitted,
        .point_s     = point_s,
        .ring_t      = ring_t,
        .end_t       = end_t
    });
    const uint32_t end = static_cast<uint32_t>(builder.get_positions().size());
    set_sweep_w1(builder, parameters, base_vertex, end - base_vertex, leaf.w1);
    if (base_cap == Base_cap::sweep) {
        // Facing back along the spine: the counter-clockwise profile reversed; four corners in two triangles.
        std::vector<uint32_t> cap;
        for (uint32_t j = 0; j < profile_count; ++j) {
            cap.push_back(base_vertex + (profile_count - 1 - j));
        }
        out_walls.push_back(builder.get_facet_count());
        if (profile_count == 4) {
            builder.add_triangle(cap[0], cap[1], cap[2]);
            out_walls.push_back(builder.get_facet_count());
            builder.add_triangle(cap[0], cap[2], cap[3]);
        } else {
            builder.add_polygon(cap);
        }
    }
    if ((leaf.leaf_x == Kit_leaf_x::along) && (end > base_vertex)) {
        builder.set_leaf_x_by_distance(base_vertex, leaf.spine[0], 0.0f, leaf.tip_x);
    } else if (leaf.leaf_x == Kit_leaf_x::across) {
        // The rings of the stations, then a collapsed tip on the midrib (0); the distance from the midrib over the
        // leaf's widest half, so a narrow base moves little.
        for (uint32_t v = base_vertex; v < end; ++v) {
            const uint32_t offset = v - base_vertex;
            const uint32_t ring   = offset / profile_count;
            const float    width  = (ring < ring_count) ? get_taper(parameters.taper, static_cast<float>(ring) / static_cast<float>(parameters.spine_steps)) : 0.0f;
            builder.set_vertex_leaf_x(v, leaf.tip_x * width * across[offset % profile_count]);
        }
    }
    if (!lines.empty()) {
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
    add_sweep(builder, leaf, std::move(profile), Base_cap::none, lines, scratch, out_walls);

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

void add_kit_sweep(
    Kit_mesh_builder&                               builder,
    const erhe::geometry::shapes::Sweep_parameters& parameters,
    GEO::Mesh&                                      scratch,
    const Kit_branch_w1                             w1,
    const float                                     around_length,
    const float                                     widest_scale
)
{
    scratch.clear(true, true);
    erhe::geometry::shapes::make_sweep(scratch, parameters);
    if (scratch.facets.nb() == 0) {
        return;
    }
    const uint32_t profile_count = static_cast<uint32_t>(parameters.profile.size());
    const uint32_t ring_count    = get_sweep_ring_count(parameters, scratch);
    const bool     tip           = ((scratch.vertices.nb() % profile_count) == 1);
    const uint32_t cap_count     = (parameters.start_cap ? 1u : 0u) + ((parameters.end_cap && !tip) ? 1u : 0u);
    ERHE_VERIFY(scratch.facets.nb() == (((ring_count - 1) * profile_count) + (tip ? profile_count : 0u) + cap_count));
    const float    period      = write_sweep_wood_texcoords(parameters, scratch, around_length, widest_scale);
    const uint32_t first_facet = builder.get_facet_count();
    const uint32_t first       = static_cast<uint32_t>(builder.get_positions().size());
    {
        const Kit_texture_scope period_scope{builder, period, builder.get_texture_kind()};
        builder.add_mesh(scratch);
    }
    set_sweep_w1(builder, parameters, first, scratch.vertices.nb(), w1);
    // The caps map as flat faces, after the sides and the tip (add_mesh() makes two triangles a cell).
    const uint32_t cap_first = first_facet + (2 * (ring_count - 1) * profile_count) + (tip ? profile_count : 0);
    if (cap_first < builder.get_facet_count()) {
        builder.map_planar(cap_first, Kit_texture_frame{});
    }
    // A cap's ring that would shade smooth into the side is hard, as add_loft() names the ring of a flat end.
    bool any_hard = false;
    for (const uint32_t ring : {0u, ring_count - 1}) {
        const bool capped = (ring == 0) ? parameters.start_cap : (parameters.end_cap && !tip);
        const uint32_t ring_first = first + (ring * profile_count);
        if (capped && builder.has_smooth_edge(ring_first, profile_count, Kit_strip_path::closed, first_facet)) {
            builder.add_hard_loop(ring_first, profile_count);
            any_hard = true;
        }
    }
    if (any_hard) {
        builder.add_hard_edges_by_angle(first_facet, builder.get_crease_degrees());
    }
}

void add_kit_tube(Kit_mesh_builder& builder, const Kit_tube& tube, GEO::Mesh& scratch)
{
    erhe::geometry::shapes::Sweep_parameters sweep;
    for (int i = 0; i < tube.sides; ++i) {
        const float angle = kit_two_pi * static_cast<float>(i) / static_cast<float>(tube.sides);
        sweep.profile.emplace_back(tube.radius * std::cos(angle), tube.radius * std::sin(angle));
    }
    sweep.spine       = tube.spine;
    sweep.spine_steps = tube.steps;
    sweep.taper       = tube.taper;
    add_kit_sweep(builder, sweep, scratch, tube.w1, (tube.around > 0.0f) ? tube.around : (kit_two_pi * tube.radius), tube.widest);
}

auto check_kit_tube(const Kit_tube& tube) -> std::string
{
    if ((tube.spine.size() < 2) || (tube.spine[0] == tube.spine[1]) || (tube.spine[tube.spine.size() - 2] == tube.spine.back())) {
        return (tube.spine.size() == 2) ? "The tube has no length" : "The tube has no direction at an end: a handle is at the start or at the end";
    }
    if (!(tube.radius > 0.0f) || !(tube.widest >= 0.0f)) {
        return fmt::format("The radius is {} and the widest {}; a radius is above 0 and the widest 0 or more", tube.radius, tube.widest);
    }
    float widest = std::max(1.0f, tube.widest);
    for (const glm::vec2& key : tube.taper) {
        widest = std::max(widest, key.y);
    }
    const float reach = get_kit_reach(tube.spine) + (widest * tube.radius);
    if (std::string refusal = check_kit_piece_size("radius", tube.radius, reach); !refusal.empty()) {
        return refusal;
    }
    if ((tube.widest > 0.0f) && !check_kit_piece_size("widest", tube.widest * tube.radius, reach).empty()) {
        return fmt::format("The widest is {} of the radius {}", tube.widest, tube.radius);
    }
    if ((tube.sides < c_min_kit_part_segments) || (tube.sides > c_max_kit_part_segments) || (tube.steps < 1) || (tube.steps > c_most_tube_steps)) {
        return fmt::format("The tube has {} sides and {} steps; it takes {} to {} and 1 to {}", tube.sides, tube.steps, c_min_kit_part_segments, c_max_kit_part_segments, c_most_tube_steps);
    }
    for (std::size_t i = 0; i < tube.taper.size(); ++i) {
        const glm::vec2& key     = tube.taper[i];
        const bool       is_last = (i + 1) == tube.taper.size();
        if (!(key.x >= 0.0f) || !(key.x <= 1.0f) || ((i > 0) && !(key.x > tube.taper[i - 1].x))) {
            return fmt::format("The point {} of the taper is at {}; they rise from 0 to 1", i, key.x);
        }
        if ((key.y > 0.0f) && !check_kit_piece_size("taper", key.y * tube.radius, reach).empty()) {
            return fmt::format("The point {} of the taper is {} of the radius {}", i, key.y, tube.radius);
        }
        if (!((key.y > 0.0f) || (is_last && (key.y == 0.0f) && (key.x == 1.0f))) || !std::isfinite(key.y)) {
            return fmt::format("The point {} of the taper is {}; it is above 0, or 0 at the end of the tube", i, key.y);
        }
    }
    return {};
}

Kit_tube_part::Kit_tube_part(Kit_tube&& tube)
    : m_tube{std::move(tube)}
{
}

void Kit_tube_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    // Made in the coordinates of the tube, as a leaf is.
    float           scale = 1.0f;
    const Kit_frame place = take_kit_frame_scale(frame, scale);
    const uint32_t  first = static_cast<uint32_t>(builder.get_positions().size());
    GEO::Mesh       scratch{3, true};
    Kit_tube        tube = m_tube;
    for (glm::vec3& point : tube.spine) {
        point *= scale;
    }
    tube.radius *= scale;
    tube.around *= scale;
    if (!builder.is_in_wind_branch()) {
        tube.w1 = Kit_branch_w1::from_scope; // it is on no branch
    }
    add_kit_tube(builder, tube, scratch);
    builder.place_from(first, place, tube.w1);
}

auto c_str(const Kit_leaf_section section) -> const char*
{
    switch (section) {
        case Kit_leaf_section::flat:   return "flat";
        case Kit_leaf_section::folded: return "folded";
        case Kit_leaf_section::thick:  return "thick";
        default:                       return "?";
    }
}

auto check_kit_leaf(const Kit_leaf& leaf) -> std::string
{
    if ((leaf.spine[0] == leaf.spine[1]) || (leaf.spine[2] == leaf.spine[3])) {
        return "The leaf has no direction at an end: a handle is at the base or at the tip";
    }
    if (!(leaf.width > 0.0f) || !(leaf.thickness > 0.0f)) {
        return "The leaf has no width or no thickness";
    }
    if (!(leaf.base_width > 0.0f) || (leaf.fold < 0.0f)) {
        return "The base width of a leaf is above 0, and its fold 0 or more";
    }
    const float reach = get_kit_reach(leaf.spine) + ((1.0f + leaf.base_width + leaf.fold) * leaf.width) + leaf.thickness;
    for (const auto& [name, size] : {std::pair{"width", leaf.width}, std::pair{"base width", leaf.base_width * leaf.width}, std::pair{"thickness", leaf.thickness}, std::pair{"length", glm::distance(leaf.spine[0], leaf.spine[3])}}) {
        if (std::string refusal = check_kit_piece_size(name, size, reach); !refusal.empty()) {
            return refusal;
        }
    }
    if ((leaf.steps < 1) || (leaf.steps > c_most_leaf_steps) || (leaf.across < 1) || (leaf.across > c_most_leaf_across)) {
        return fmt::format("A leaf takes 1 to {} steps and 1 to {} segments across", c_most_leaf_steps, c_most_leaf_across);
    }
    return ((leaf.tip_x >= 0.0f) && (leaf.tip_x <= 1.0f)) ? std::string{} : fmt::format("The leaf coordinate {} is not in 0 to 1", leaf.tip_x);
}

Kit_leaf_part::Kit_leaf_part(const Kit_leaf& leaf)
    : m_leaf{leaf}
{
}

void Kit_leaf_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    // Made in the coordinates of the leaf: which way its upper face looks follows from the up of these.
    const uint32_t first = static_cast<uint32_t>(builder.get_positions().size());
    GEO::Mesh      scratch{3, true};
    Kit_leaf       leaf = m_leaf;
    if (!builder.is_in_wind_branch()) {
        leaf.w1 = Kit_branch_w1::from_scope; // it is on no branch
    }
    add_leaf(builder, leaf, scratch);
    builder.place_from(first, frame, leaf.w1);
}

void add_leaf(Kit_mesh_builder& builder, const Kit_leaf& leaf, GEO::Mesh& scratch)
{
    const float half = 0.5f * leaf.width;
    std::vector<glm::vec2> profile;
    constexpr std::array<uint32_t, 2> lens_lines{0, 2};      // the lens's two edges
    constexpr std::array<uint32_t, 4> folded_lines{0, 1, 2, 4}; // the outer edges, the keel and its top
    std::vector<uint32_t> walls; // the caps, edge-on to the faces (map_fitted())
    switch (leaf.section) {
        case Kit_leaf_section::flat: {
            make_lens(glm::vec2{-half, 0.0f}, glm::vec2{half, 0.0f}, leaf.thickness, profile);
            add_sweep(builder, leaf, std::move(profile), Base_cap::sweep, lens_lines, scratch, walls);
            break;
        }
        case Kit_leaf_section::thick: {
            make_lens(glm::vec2{-half, 0.0f}, glm::vec2{half, 0.0f}, std::max(leaf.thickness, 0.33f * leaf.width), profile);
            add_sweep(builder, leaf, std::move(profile), Base_cap::sweep, lens_lines, scratch, walls);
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
            add_sweep(builder, leaf, std::move(profile), Base_cap::none, folded_lines, scratch, walls);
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
    // The walls as flat faces about the upper face's normal at the attachment, in the leaf's width and arc length (map_fitted()).
    ERHE_VERIFY(!walls.empty() && ((walls.back() + 1) == builder.get_facet_count()) && ((builder.get_facet_count() - walls.front()) == walls.size()));
    erhe::geometry::shapes::Sweep_parameters spine;
    spine.spine = std::vector<glm::vec3>{leaf.spine.begin(), leaf.spine.end()};
    glm::vec3 tangent{0.0f};
    glm::vec3 side   {0.0f};
    glm::vec3 up     {0.0f};
    get_first_station(spine, tangent, side, up);
    std::vector<glm::vec3> bezier_scratch;
    const float     length = make_spine_arc_length(spine, bezier_scratch).get_length();
    const glm::vec3 across = (std::cos(leaf.roll) * side) + (std::sin(leaf.roll) * up); // the profile's x after the roll
    // Against the profile's x, so cross(attachment - tip, across) is the profile's +y: the upper face.
    builder.map_fitted(walls.front(), Kit_leaf_frame{.attachment = leaf.spine[0], .tip = leaf.spine[0] + (length * tangent), .across = -half * across}, walls);
}

} // namespace editor
