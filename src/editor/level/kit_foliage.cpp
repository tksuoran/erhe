#include "level/kit_foliage.hpp"
#include "level/kit_blocks.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_shape.hpp"
#include "level/kit_shapes.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>
#include <vector>

namespace editor {

namespace {

constexpr int c_clump_sides = 6; // at the default detail

// A closed solid of rings on the loft: fans to the two cap points, smooth shaded, hard edges at hard_rings, mapped
// around at around_length (stated from the dimensions, as the points follow detail); ring_w1, ring_t, end_t as Kit_loft.
auto add_rounded_solid(
    Kit_mesh_builder&                builder,
    const std::span<const glm::vec3> points,
    const int                        sides,
    const glm::vec3&                 bottom_point,
    const glm::vec3&                 top_point,
    const float                      around_length,
    const std::span<const uint32_t>  hard_rings = {},
    const std::span<const float>     ring_w1    = {},
    const std::span<const float>     ring_t     = {},
    const std::span<const float>     end_t      = {}
) -> uint32_t
{
    return add_loft(builder, Kit_loft{
        .points        = points,
        .point_count   = sides,
        .first_end     = Kit_loft_end::fan,
        .last_end      = Kit_loft_end::fan,
        .first_point   = bottom_point,
        .last_point    = top_point,
        .cell          = Kit_loft_cell::diagonal_a,
        .hard_rings    = hard_rings,
        .shading       = Kit_loft_shading::smooth,
        .ring_w1       = ring_w1,
        .around_length = around_length,
        .ring_t        = ring_t,
        .end_t         = end_t,
        .seam_point    = get_kit_loft_texture_seam_point(points, sides)
    });
}

// A value of a ring of own.size() draws at a position in units of the ring's points, interpolated around the ring: a
// ring of more or fewer points at another detail keeps the draws of its own count, and the ring's own points.
[[nodiscard]] auto sample_ring(const std::span<const float> own, const float position) -> float
{
    const int   count = static_cast<int>(own.size());
    const float lower = std::floor(position);
    const float t     = position - lower;
    const int   i     = ((static_cast<int>(lower) % count) + count) % count;
    const int   j     = (i + 1) % count;
    return (t == 0.0f) ? own[static_cast<std::size_t>(i)] : (own[static_cast<std::size_t>(i)] + (t * (own[static_cast<std::size_t>(j)] - own[static_cast<std::size_t>(i)])));
}

} // anonymous namespace

auto c_str(const Kit_clump_base base) -> const char*
{
    switch (base) {
        case Kit_clump_base::round: return "round";
        case Kit_clump_base::flat:  return "flat";
        default:                    return "?";
    }
}

void add_kit_foliage_clump(Kit_mesh_builder& builder, const Kit_frame& frame, Kit_random& random, const Kit_foliage_clump& clump)
{
    const glm::vec3& center = clump.center;
    const glm::vec3& radii  = clump.radii;
    class Station { public: float y; float radius; };
    constexpr std::array<Station, 4> round_stations{{{-0.50f, 0.66f}, {0.02f, 1.00f}, {0.52f, 0.76f}, {0.88f, 0.36f}}};
    constexpr std::array<Station, 4> flat_stations {{{ 0.00f, 0.80f}, {0.32f, 1.00f}, {0.66f, 0.78f}, {0.90f, 0.38f}}};
    const bool                        flat     = (clump.base == Kit_clump_base::flat);
    const std::array<Station, 4>&     stations = flat ? flat_stations : round_stations;
    const float                       phase    = random.next_range(0.0f, kit_two_pi);
    // The draws of the default detail's points, ring by ring, whatever the detail.
    std::array<std::array<float, c_clump_sides>, 4> radial_draws{};
    std::array<std::array<float, c_clump_sides>, 4> height_draws{};
    for (std::size_t r = 0; r < stations.size(); ++r) {
        for (int i = 0; i < c_clump_sides; ++i) {
            radial_draws[r][static_cast<std::size_t>(i)] = draw_kit_signed(random);
            height_draws[r][static_cast<std::size_t>(i)] = draw_kit_signed(random);
        }
    }
    const int sides = kit_detail_count(clump.detail, c_clump_sides, 4, 2 * c_clump_sides);
    std::vector<glm::vec3> points;
    points.reserve(stations.size() * static_cast<std::size_t>(sides));
    for (std::size_t r = 0; r < stations.size(); ++r) {
        for (int i = 0; i < sides; ++i) {
            const float     position    = static_cast<float>(i * c_clump_sides) / static_cast<float>(sides);
            const float     radial_draw = sample_ring(radial_draws[r], position);
            const float     height_draw = sample_ring(height_draws[r], position);
            const bool      on_ground   = flat && (r == 0);
            const glm::vec3 direction   = get_kit_around_y(phase + (kit_two_pi * (position + (0.5f * static_cast<float>(r))) / static_cast<float>(c_clump_sides)));
            const float     reach       = stations[r].radius * (1.0f + (0.13f * radial_draw));
            const float     y           = on_ground ? 0.0f : (radii.y * (stations[r].y + (0.08f * height_draw)));
            points.push_back(frame.at(center + glm::vec3{radii.x * reach * direction.x, y, radii.z * reach * direction.z}));
        }
    }
    const float     top_x  = draw_kit_signed(random);
    const float     top_z  = draw_kit_signed(random);
    const glm::vec3 top    = center + glm::vec3{0.2f * radii.x * top_x, radii.y, 0.2f * radii.z * top_z};
    const glm::vec3 bottom = center + glm::vec3{0.0f, flat ? 0.0f : (-0.8f * radii.y), 0.0f};
    // A lump of leaves: round all over, the flat base on the ground a hard edge. Each ring is turned half a column of the
    // default count on from the one below: the short diagonal joins them, and its map turns with it (s at each point's
    // angle).
    constexpr std::array<uint32_t, 1> base_ring{0u};
    std::vector<float> point_s(static_cast<std::size_t>(sides));
    for (int i = 0; i < sides; ++i) {
        point_s[static_cast<std::size_t>(i)] = static_cast<float>(i) / static_cast<float>(sides);
    }
    std::array<float, 4> ring_s{};
    for (std::size_t r = 0; r < ring_s.size(); ++r) {
        ring_s[r] = 0.5f * static_cast<float>(r) / static_cast<float>(c_clump_sides);
    }
    const float    scale = glm::length(frame.x);
    const uint32_t first = add_loft(builder, Kit_loft{
        .points        = points,
        .point_count   = sides,
        .first_end     = Kit_loft_end::fan,
        .last_end      = Kit_loft_end::fan,
        .first_point   = frame.at(bottom),
        .last_point    = frame.at(top),
        .cell          = Kit_loft_cell::diagonal_b,
        .hard_rings    = flat ? std::span<const uint32_t>{base_ring} : std::span<const uint32_t>{},
        .shading       = Kit_loft_shading::smooth,
        .around_length = scale * (kit_two_pi * std::max(radii.x, radii.z)),
        .point_s       = point_s,
        .ring_s        = ring_s,
        .seam_point    = get_kit_loft_texture_seam_point(points, sides)
    });
    // The leaf coordinate: 0 on the clump's surface toward the carrier, rising across the clump.
    const glm::vec3 toward     = clump.carrier - center;
    const float     distance   = glm::length(toward);
    const glm::vec3 direction  = (distance > 0.0f) ? (toward / distance) : glm::vec3{0.0f, -1.0f, 0.0f};
    const glm::vec3 attachment = center + (radii * direction);
    builder.set_leaf_x_by_distance(first, frame.at(attachment), scale * (0.2f * std::min({radii.x, radii.y, radii.z})), 1.0f);
}

void add_kit_foliage_tier(Kit_mesh_builder& builder, const Kit_frame& frame, Kit_random& random, const Kit_foliage_tier& tier)
{
    const float     radius = tier.radius;
    const float     height = tier.height;
    const float     droop  = tier.droop;
    const float     scale  = glm::length(frame.x);
    const glm::vec3 base   = frame.at(tier.base);
    constexpr int own_sides = 9;
    const float phase = random.next_range(0.0f, kit_two_pi);
    // The draws of the default detail's points, ring by ring, whatever the detail.
    std::array<std::array<float, own_sides>, 3> radial_draws{};
    std::array<std::array<float, own_sides>, 3> droop_draws{};
    for (std::size_t r = 0; r < 3; ++r) {
        for (std::size_t i = 0; i < own_sides; ++i) {
            radial_draws[r][i] = draw_kit_signed(random);
            droop_draws[r][i]  = random.next_unit();
        }
    }
    const int sides = kit_detail_count(tier.detail, own_sides, 5, 2 * own_sides);
    std::vector<glm::vec3> points;
    points.reserve(3 * static_cast<std::size_t>(sides));
    for (int r = 0; r < 3; ++r) {
        for (int i = 0; i < sides; ++i) {
            const float     position    = static_cast<float>(i * own_sides) / static_cast<float>(sides);
            const float     radial_draw = sample_ring(radial_draws[static_cast<std::size_t>(r)], position);
            const float     droop_draw  = sample_ring(droop_draws[static_cast<std::size_t>(r)], position);
            const glm::vec3 direction   = get_kit_around_y(phase + (kit_two_pi * position / static_cast<float>(own_sides)));
            float reach = 0.28f * radius;
            float y     = 0.10f * height;
            if (r == 1) {
                reach = radius * (1.0f + (0.2f * radial_draw));
                y     = -droop * droop_draw;
            } else if (r == 2) {
                reach = 0.5f * radius * (1.0f + (0.12f * radial_draw));
                y     = 0.42f * height;
            }
            points.push_back(frame.at(tier.base + glm::vec3{reach * direction.x, y, reach * direction.z}));
        }
    }
    // Along from the dimensions (the rings' points follow the detail): each band at its longest cell over the
    // columns the draws can make, the cap points at their distance from the inner ring and the widest upper ring.
    std::vector<glm::vec3> profile;
    profile.reserve(3 * 8);
    for (int r = 0; r < 3; ++r) {
        for (const float rim_draw : {1.0f, -1.0f}) {
            for (const float droop_draw : {0.0f, 1.0f}) {
                for (const float upper_draw : {1.0f, -1.0f}) {
                    const glm::vec2 point = (r == 0)
                        ? glm::vec2{0.28f * radius, 0.10f * height}
                        : ((r == 1) ? glm::vec2{radius * (1.0f + (0.2f * rim_draw)), -droop * droop_draw} : glm::vec2{0.5f * radius * (1.0f + (0.12f * upper_draw)), 0.42f * height});
                    profile.push_back(glm::vec3{point.x, point.y, 0.0f});
                }
            }
        }
    }
    std::vector<float> ring_t;
    get_kit_longest_cell_t(profile, 8, ring_t);
    for (float& t : ring_t) {
        t *= scale;
    }
    const float inner_reach = glm::length(glm::vec2{0.28f * radius, 0.06f * height});
    const float upper_reach = glm::length(glm::vec2{0.5f * radius * (1.0f + 0.12f), 0.58f * height});
    const std::array<float, 2> end_t{-(scale * inner_reach), ring_t.back() + (scale * upper_reach)};
    constexpr std::array<uint32_t, 1> rim_ring{1u}; // the drooping rim
    const uint32_t first = add_rounded_solid(
        builder, points, sides, frame.at(tier.base + glm::vec3{0.0f, 0.16f * height, 0.0f}), frame.at(tier.base + glm::vec3{0.0f, height, 0.0f}), scale * (kit_two_pi * radius), rim_ring, {}, ring_t, end_t
    );
    // One turn of phase around the tier: neighbouring branches move nearly together. The caps stay on the trunk.
    // Every column has the tier's longest length, so resonance and amplitude scale are one around the closed skirt.
    float tier_length = 0.0f;
    for (int i = 0; i < sides; ++i) {
        tier_length = std::max(tier_length, glm::length(points[static_cast<std::size_t>(sides + i)] - base));
    }
    for (int i = 0; i < sides; ++i) {
        const glm::vec3       direction = glm::normalize(points[static_cast<std::size_t>(sides + i)] - base);
        const Kit_wind_branch branch{
            .root        = base,
            .tip         = base + (tier_length * direction),
            .phase       = std::fmod(tier.phase + (static_cast<float>(i) / static_cast<float>(sides)), 1.0f),
            .flexibility = 1.0f
        };
        for (int r = 0; r < 3; ++r) {
            const std::size_t point  = static_cast<std::size_t>((r * sides) + i);
            const uint32_t    vertex = first + static_cast<uint32_t>(point);
            const float       w1     = std::clamp(glm::dot(points[point] - base, direction) / tier_length, 0.0f, 1.0f);
            builder.set_vertex_wind_branch(vertex, branch, (r == 1) ? (glm::length(points[point] - base) / tier_length) : w1);
        }
    }
    // The leaf coordinate: 0 at the trunk side (the inner ring and the caps), rising with the distance from the trunk to the rim.
    const glm::vec3 axis       = glm::normalize(frame.y);
    const auto      get_radial = [&base, &axis](const glm::vec3& point) -> float {
        const glm::vec3 from_base = point - base;
        return glm::length(from_base - (glm::dot(from_base, axis) * axis));
    };
    const float inner = scale * (0.28f * radius);
    float       outer = inner;
    for (const glm::vec3& point : points) {
        outer = std::max(outer, get_radial(point));
    }
    const uint32_t end = static_cast<uint32_t>(builder.get_positions().size());
    for (uint32_t v = first; v < end; ++v) {
        const float radial = get_radial(builder.get_positions()[v]);
        builder.set_vertex_leaf_x(v, (outer > inner) ? std::clamp((radial - inner) / (outer - inner), 0.0f, 1.0f) : 0.0f);
    }
}

void add_kit_trunk(Kit_mesh_builder& builder, const Kit_frame& frame, Kit_random& random, const Kit_trunk& trunk)
{
    class Station { public: float t; float radius; float lobes; };
    constexpr std::array<Station, 5> stations{{{0.00f, 1.75f, 0.30f}, {0.07f, 1.22f, 0.12f}, {0.24f, 1.00f, 0.0f}, {0.62f, 0.80f, 0.0f}, {1.00f, 0.50f, 0.0f}}};
    std::array<float, c_kit_trunk_draw_count> roots{};
    for (float& root : roots) {
        root = draw_kit_signed(random);
    }
    const int sides = kit_detail_count(trunk.detail, c_kit_trunk_draw_count, 4, 2 * c_kit_trunk_draw_count);
    std::vector<glm::vec3> points;
    points.reserve(stations.size() * static_cast<std::size_t>(sides));
    for (const Station& station : stations) {
        const glm::vec3 center = trunk.center(station.t);
        for (int i = 0; i < sides; ++i) {
            const glm::vec2 circle = get_kit_circle_point(i, sides);
            const float     root   = sample_ring(roots, static_cast<float>(i * c_kit_trunk_draw_count) / static_cast<float>(sides));
            const float     reach  = trunk.radius * station.radius * (1.0f + (station.lobes * root));
            points.push_back(frame.at(center + glm::vec3{reach * circle.x, 0.0f, reach * circle.y}));
        }
    }
    const glm::vec3 top = trunk.center(1.0f) + glm::vec3{0.0f, trunk.radius, 0.0f};
    constexpr std::array<uint32_t, 1> base_ring{0u}; // the flat base on the ground
    add_rounded_solid(builder, points, sides, frame.at(glm::vec3{0.0f}), frame.at(top), glm::length(frame.x) * (kit_two_pi * trunk.radius * stations.front().radius), base_ring);
}

void add_kit_stem(Kit_mesh_builder& builder, const Kit_frame& frame, Kit_random& random, const Kit_stem& stem)
{
    const std::vector<Kit_stem_station>& stations = stem.stations;
    const float height = stem.height;
    const float radius = stem.radius;
    const float scales = stem.scales;
    std::vector<float> own_roots(static_cast<std::size_t>(stem.sides));
    for (float& root : own_roots) {
        root = draw_kit_signed(random);
    }
    const int sides = kit_detail_count(stem.detail, stem.sides, 4, 2 * stem.sides);
    std::vector<float> roots(static_cast<std::size_t>(sides));
    for (int i = 0; i < sides; ++i) {
        roots[static_cast<std::size_t>(i)] = own_roots[static_cast<std::size_t>((i * stem.sides) / sides)];
    }
    std::vector<glm::vec3> points;
    // Along from the dimensions: each band at its longest cell over the columns the draws can make, toward
    // the lean and away from it, the scale in and out and the root lobe at either end of its range.
    std::vector<glm::vec3> profile;
    profile.reserve(stations.size() * 8);
    const float lean_reach = glm::length(glm::vec2{stem.lean.x, stem.lean.z});
    points.reserve(stations.size() * static_cast<std::size_t>(sides));
    float widest = 0.0f;
    for (std::size_t r = 0; r < stations.size(); ++r) {
        const Kit_stem_station& station = stations[r];
        const glm::vec3         center{stem.lean.x * station.t * station.t, station.t * height, stem.lean.z * station.t * station.t};
        const float             turn = ((r % 2) == 0) ? scales : -scales; // a column's scale alternates ring by ring
        for (const float side : {1.0f, -1.0f}) {
            for (const float scale : {turn, -turn}) {
                for (const float root : {1.0f, -1.0f}) {
                    const float reach = radius * station.radius * (1.0f + scale) * (1.0f + (station.flare * root));
                    profile.push_back(glm::vec3{(lean_reach * station.t * station.t) + (side * reach), station.t * height, 0.0f});
                }
            }
        }
        widest = std::max(widest, station.radius);
        for (int i = 0; i < sides; ++i) {
            const glm::vec2 circle = get_kit_circle_point(i, sides);
            const float     scale  = 1.0f + (((((static_cast<std::size_t>(i) + r) % 2) == 0) ? scales : -scales));
            const float     reach  = radius * station.radius * scale * (1.0f + (station.flare * roots[static_cast<std::size_t>(i)]));
            points.push_back(frame.at(center + glm::vec3{reach * circle.x, 0.0f, reach * circle.y}));
        }
    }
    const float        size = glm::length(frame.x);
    std::vector<float> ring_t;
    get_kit_longest_cell_t(profile, 8, ring_t);
    for (float& t : ring_t) {
        t *= size;
    }
    static_cast<void>(add_loft(builder, Kit_loft{
        .points        = points,
        .point_count   = sides,
        .first_end     = Kit_loft_end::fan,
        .last_end      = Kit_loft_end::fan,
        .first_point   = frame.at(glm::vec3{0.0f}),
        .last_point    = frame.at(stem.get_top() + glm::vec3{0.0f, 0.5f * radius * stations.back().radius, 0.0f}),
        .cell          = Kit_loft_cell::diagonal_a,
        .around_length = size * (kit_two_pi * radius * widest), // from the dimensions: sides follow the detail
        .ring_t        = ring_t,
        .seam_point    = get_kit_loft_texture_seam_point(points, sides)
    }));
}

auto get_kit_limb_side(const glm::vec3& start, const glm::vec3& end) -> glm::vec3
{
    const glm::vec3 side{end.z - start.z, 0.0f, start.x - end.x};
    return (glm::length(side) > 0.0f) ? glm::normalize(side) : kit_z_axis;
}

auto get_kit_arc_shares(const std::array<glm::vec3, 3>& centers) -> std::array<float, 3>
{
    const float first = glm::length(centers[1] - centers[0]);
    const float total = first + glm::length(centers[2] - centers[1]);
    return std::array<float, 3>{0.0f, (total > 0.0f) ? (first / total) : 0.0f, 1.0f};
}

void add_kit_limb(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_limb& limb)
{
    const std::array<glm::vec3, 3>& centers = limb.centers;
    const std::array<float, 3>&     radii   = limb.radii;
    const int                       sides   = limb.sides;
    const std::size_t               last    = centers.size() - 1;
    std::vector<glm::vec3> points;
    points.reserve(centers.size() * static_cast<std::size_t>(sides));
    for (std::size_t k = 0; k <= last; ++k) {
        const glm::vec3 along = glm::normalize(centers[std::min(k + 1, last)] - centers[(k > 0) ? (k - 1) : 0]);
        const glm::vec3 up    = glm::normalize(glm::cross(along, limb.side));
        for (int i = 0; i < sides; ++i) {
            const glm::vec2 circle = get_kit_circle_point(i, sides);
            // (side, along, -up) is right-handed like (x, y, z): the ring runs counter-clockwise seen from the limb's end.
            points.push_back(frame.at(centers[k] + (radii[k] * ((circle.x * limb.side) - (circle.y * up)))));
        }
    }
    const glm::vec3            start_along = glm::normalize(centers[1] - centers[0]);
    const glm::vec3            end_along   = glm::normalize(centers[last] - centers[last - 1]);
    const std::array<float, 3> w1          = get_kit_arc_shares(centers);
    const bool                 is_branch   = (limb.w1 == Kit_branch_w1::by_arc_length) && builder.is_in_wind_branch();
    // Round however few its sides.
    add_rounded_solid(
        builder, points, sides, frame.at(centers[0] - (radii[0] * start_along)), frame.at(centers[last] + ((2.0f * radii[last]) * end_along)),
        glm::length(frame.x) * (kit_two_pi * *std::max_element(radii.begin(), radii.end())), {}, is_branch ? std::span<const float>{w1} : std::span<const float>{}
    );
}

auto check_kit_foliage(const Kit_foliage_clump& clump) -> std::string
{
    if (!(clump.radii.x > 0.0f) || !(clump.radii.y > 0.0f) || !(clump.radii.z > 0.0f)) {
        return "The clump has no size";
    }
    const float reach = get_kit_reach(std::array{clump.center}) + get_kit_reach(std::array{clump.radii});
    if (std::string refusal = check_kit_piece_size("size", std::min({clump.radii.x, clump.radii.y, clump.radii.z}), reach); !refusal.empty()) {
        return refusal;
    }
    return check_kit_detail_factor(clump.detail);
}

auto check_kit_foliage(const Kit_foliage_tier& tier) -> std::string
{
    if (!(tier.radius > 0.0f) || !(tier.height > 0.0f)) {
        return "The tier has no size";
    }
    if (tier.droop < 0.0f) {
        return fmt::format("The droop is {}", tier.droop);
    }
    if (std::string refusal = check_kit_piece_size("size", std::min(tier.radius, tier.height), get_kit_reach(std::array{tier.base}) + tier.radius + tier.height + tier.droop); !refusal.empty()) {
        return refusal;
    }
    return ((tier.phase >= 0.0f) && (tier.phase < 1.0f)) ? check_kit_detail_factor(tier.detail) : fmt::format("The phase is {}; it takes 0 to below 1", tier.phase);
}

auto check_kit_foliage(const Kit_trunk& trunk) -> std::string
{
    if (!(trunk.radius > 0.0f) || !(trunk.height > 0.0f)) {
        return "The trunk has no size";
    }
    if (std::string refusal = check_kit_piece_size("size", std::min(trunk.radius, trunk.height), get_kit_reach(std::array{trunk.center(1.0f)}) + (2.0f * trunk.radius)); !refusal.empty()) {
        return refusal;
    }
    return check_kit_detail_factor(trunk.detail);
}

auto check_kit_foliage(const Kit_stem& stem) -> std::string
{
    if (!(stem.radius > 0.0f) || !(stem.height > 0.0f)) {
        return "The stem has no size";
    }
    if ((stem.sides < c_min_kit_part_segments) || (stem.sides > c_max_kit_part_segments)) {
        return fmt::format("The stem has {} sides; it takes {} to {}", stem.sides, c_min_kit_part_segments, c_max_kit_part_segments);
    }
    if (!(std::abs(stem.scales) < 1.0f)) {
        return fmt::format("The scales are {}; they take below 1", stem.scales);
    }
    if ((stem.stations.size() < 2) || (stem.stations.size() > static_cast<std::size_t>(c_max_kit_part_segments))) {
        return fmt::format("The stem has {} stations; it takes 2 to {}", stem.stations.size(), c_max_kit_part_segments);
    }
    if ((stem.stations.front().t != 0.0f) || (stem.stations.back().t != 1.0f)) {
        return "The stations of the stem go from the height share 0 to 1";
    }
    float widest = 1.0f;
    for (const Kit_stem_station& station : stem.stations) {
        widest = std::max(widest, station.radius);
    }
    const float reach = get_kit_reach(std::array{stem.get_top()}) + (4.0f * widest * stem.radius); // the scales and the roots less than double it each
    if (std::string refusal = check_kit_piece_size("height", stem.height, reach); !refusal.empty()) {
        return refusal;
    }
    for (std::size_t r = 0; r < stem.stations.size(); ++r) {
        const Kit_stem_station& station = stem.stations[r];
        if ((station.radius > 0.0f) && !check_kit_piece_size("radius", station.radius * stem.radius, reach).empty()) {
            return fmt::format("The station {} has the radius {} of {}", r, station.radius, stem.radius);
        }
        if ((r > 0) && !(station.t > stem.stations[r - 1].t)) {
            return fmt::format("The station {} is at {} of the height, not over the one below", r, station.t);
        }
        if (!(station.radius > 0.0f) || !std::isfinite(station.radius) || !(std::abs(station.flare) < 1.0f)) {
            return fmt::format("The station {} has the radius {} and the flare {}; a radius is above 0 and a flare below 1", r, station.radius, station.flare);
        }
    }
    return check_kit_detail_factor(stem.detail);
}

auto check_kit_foliage(const Kit_limb& limb) -> std::string
{
    if ((limb.sides < c_min_kit_part_segments) || (limb.sides > c_max_kit_part_segments)) {
        return fmt::format("The limb has {} sides; it takes {} to {}", limb.sides, c_min_kit_part_segments, c_max_kit_part_segments);
    }
    if (!std::ranges::all_of(limb.radii, [](const float radius) { return radius > 0.0f; })) {
        return "The limb has no radius";
    }
    const float reach = get_kit_reach(limb.centers) + std::ranges::max(limb.radii);
    if (std::string refusal = check_kit_piece_size("radius", std::ranges::min(limb.radii), reach); !refusal.empty()) {
        return refusal;
    }
    for (std::size_t k = 0; k < 2; ++k) {
        if (!(glm::length(limb.centers[k + 1] - limb.centers[k]) > 0.0f)) {
            return "Two points of the limb are one";
        }
    }
    // The rings stand along the plane of the limb's side.
    for (std::size_t k = 0; k < 3; ++k) {
        const glm::vec3 along = limb.centers[std::min<std::size_t>(k + 1, 2)] - limb.centers[(k > 0) ? (k - 1) : 0];
        if (!(glm::length(glm::cross(along, limb.side)) > (0.01f * glm::length(along))) || (glm::length(along) == 0.0f)) {
            return "The limb turns out of its plane or back on itself";
        }
    }
    return {};
}

template <typename Piece>
Kit_foliage_part<Piece>::Kit_foliage_part(const Piece& piece, const Kit_random& random)
    : m_piece {piece}
    , m_random{random}
{
}

template <typename Piece>
void Kit_foliage_part<Piece>::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    Kit_random random = m_random;
    if constexpr (std::is_same_v<Piece, Kit_foliage_clump>) {
        add_kit_foliage_clump(builder, frame, random, m_piece);
    } else if constexpr (std::is_same_v<Piece, Kit_foliage_tier>) {
        add_kit_foliage_tier(builder, frame, random, m_piece);
    } else if constexpr (std::is_same_v<Piece, Kit_trunk>) {
        add_kit_trunk(builder, frame, random, m_piece);
    } else if constexpr (std::is_same_v<Piece, Kit_stem>) {
        add_kit_stem(builder, frame, random, m_piece);
    } else {
        add_kit_limb(builder, frame, m_piece);
    }
}

template <typename Piece>
auto Kit_foliage_part<Piece>::has_wind_branch() const -> bool
{
    return std::is_same_v<Piece, Kit_foliage_tier>;
}

template class Kit_foliage_part<Kit_foliage_clump>;
template class Kit_foliage_part<Kit_foliage_tier>;
template class Kit_foliage_part<Kit_trunk>;
template class Kit_foliage_part<Kit_stem>;
template class Kit_foliage_part<Kit_limb>;

} // namespace editor
