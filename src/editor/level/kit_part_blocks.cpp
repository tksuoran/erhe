#include "level/kit_part_blocks.hpp"
#include "level/kit_region_section.hpp"
#include "level/kit_shape_checks.hpp"

#include "erhe_geometry/region_2d.hpp"

#include <fmt/format.h>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace editor {

namespace {

[[nodiscard]] auto resolve_slot(const int slot, const uint32_t part_slot) -> uint32_t
{
    return (slot == c_kit_part_own_slot) ? part_slot : static_cast<uint32_t>(slot);
}

[[nodiscard]] auto is_finite(const glm::vec2& v) -> bool
{
    return std::isfinite(v.x) && std::isfinite(v.y);
}

[[nodiscard]] auto get_reach(const std::vector<glm::vec2>& points) -> float
{
    float reach = 0.0f;
    for (const glm::vec2& point : points) {
        reach = std::max({reach, std::abs(point.x), std::abs(point.y)});
    }
    return reach;
}

[[nodiscard]] auto is_convex(const std::vector<glm::vec2>& points, const float turn) -> bool
{
    float extent = 0.0f;
    for (const glm::vec2& point : points) {
        extent = std::max({extent, std::abs(point.x - points[0].x), std::abs(point.y - points[0].y)});
    }
    for (std::size_t i = 0, end = points.size(); i < end; ++i) {
        const glm::vec2 a = points[(i + 1) % end] - points[i];
        const glm::vec2 b = points[(i + 2) % end] - points[(i + 1) % end];
        if ((turn * ((a.x * b.y) - (b.x * a.y))) < (-1.0e-6f * extent * extent)) {
            return false;
        }
    }
    return true;
}

// Of an outline that runs with the turn and encloses an area: it is convex, or the pieces cover it once.
[[nodiscard]] auto check_pieces(const std::vector<glm::vec2>& points, const float turn, const std::vector<std::vector<uint32_t>>& pieces, const char* const name) -> std::string
{
    if (pieces.empty()) {
        return is_convex(points, turn) ? std::string{} : fmt::format("The {} is concave: state its convex pieces", name);
    }
    const float            area       = turn * get_doubled_kit_area(points);
    float                  piece_area = 0.0f;
    std::vector<glm::vec2> piece_points;
    for (std::size_t i = 0, end = pieces.size(); i < end; ++i) {
        piece_points.clear();
        for (const uint32_t index : pieces[i]) {
            if (index >= points.size()) {
                return fmt::format("The piece {} has the point {} of {}, counted from 0", i + 1, index, points.size());
            }
            piece_points.push_back(points[index]);
        }
        if ((piece_points.size() < 3) || !(turn * get_doubled_kit_area(piece_points) > 0.0f) || !is_convex(piece_points, turn)) {
            return fmt::format("The piece {} is no convex polygon that runs as the {} does", i + 1, name);
        }
        piece_area += turn * get_doubled_kit_area(piece_points);
    }
    return (std::abs(piece_area - area) > (1.0e-3f * area)) ? fmt::format("The pieces do not cover the {} once", name) : std::string{};
}

[[nodiscard]] auto is_finite_point(const glm::vec3& v) -> bool
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// The points in the plane of their ring, counter-clockwise by its normal.
[[nodiscard]] auto flatten(const std::span<const glm::vec3> ring) -> std::vector<glm::vec2>
{
    glm::vec3 normal{0.0f};
    for (std::size_t i = 1; (i + 1) < ring.size(); ++i) {
        normal += glm::cross(ring[i] - ring[0], ring[i + 1] - ring[0]);
    }
    const float length = glm::length(normal);
    if (!(length > 0.0f)) {
        return {};
    }
    normal /= length;
    const glm::vec3 across = glm::normalize(glm::cross((std::abs(normal.y) < 0.9f) ? kit_y_axis : kit_x_axis, normal));
    const glm::vec3 up     = glm::cross(normal, across);
    std::vector<glm::vec2> points;
    points.reserve(ring.size());
    for (const glm::vec3& point : ring) {
        points.emplace_back(glm::dot(point - ring[0], across), glm::dot(point - ring[0], up));
    }
    return points;
}

enum class Ring_path : unsigned int { open, loop }; // whether the last ring joins the first

// Six times the volume between the origin, moved to the first point, and the triangles of the bands and the ends.
[[nodiscard]] auto get_solid_volume(const std::span<const glm::vec3> points, const std::size_t n, const Ring_path path, const glm::vec3* const first_point, const glm::vec3* const last_point) -> double
{
    const bool        is_loop = path == Ring_path::loop;
    const std::size_t rings   = points.size() / n;
    const glm::dvec3  origin{points[0]};
    double            volume = 0.0;
    const auto        add    = [&volume, &origin](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
        volume += glm::dot(glm::dvec3{a} - origin, glm::cross(glm::dvec3{b} - origin, glm::dvec3{c} - origin));
    };
    for (std::size_t r = 0; r < (is_loop ? rings : (rings - 1)); ++r) {
        const std::span<const glm::vec3> lower = points.subspan(r * n, n);
        const std::span<const glm::vec3> upper = points.subspan(((r + 1) % rings) * n, n);
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t j = (i + 1) % n;
            add(lower[i], lower[j], upper[j]);
            add(lower[i], upper[j], upper[i]);
        }
    }
    if (!is_loop) {
        const std::span<const glm::vec3> first = points.first(n);
        const std::span<const glm::vec3> last  = points.last(n);
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t j = (i + 1) % n;
            add((first_point != nullptr) ? *first_point : first[0], first[j], first[i]);
            add((last_point  != nullptr) ? *last_point  : last[0],  last[i],  last[j]);
        }
    }
    return volume;
}

// The greatest coordinate, at least 1: check_kit_mesh() scales its near miss distance by it.
[[nodiscard]] auto get_extent(const std::span<const glm::vec3> points) -> float
{
    float extent = 1.0f;
    for (const glm::vec3& point : points) {
        extent = std::max({extent, std::abs(point.x), std::abs(point.y), std::abs(point.z)});
    }
    return extent;
}

// Neighbors along a ring and from ring to ring that check_kit_mesh() would take for one point; the points count from 0.
[[nodiscard]] auto check_ring_points(const std::span<const glm::vec3> points, const std::size_t n, const Ring_path path) -> std::string
{
    if (!std::ranges::all_of(points, is_finite_point)) {
        return "The points are not finite";
    }
    if (std::string refusal = check_kit_reach(get_kit_reach(points)); !refusal.empty()) {
        return refusal;
    }
    const float       least = c_kit_near_miss_distance * get_extent(points);
    const std::size_t rings = points.size() / n;
    for (std::size_t r = 0; r < rings; ++r) {
        for (std::size_t i = 0; i < n; ++i) {
            const glm::vec3& point = points[(r * n) + i];
            if (const std::size_t j = (i + 1) % n; glm::distance(point, points[(r * n) + j]) <= least) {
                return fmt::format("The points {} and {} of the ring {} are one, counted from 0", i, j, r);
            }
            if (const std::size_t next = (r + 1) % rings; ((path == Ring_path::loop) || (next > 0)) && (glm::distance(point, points[(next * n) + i]) <= least)) {
                return fmt::format("The point {} of the rings {} and {} is one, counted from 0", i, r, next);
            }
        }
    }
    return {};
}

// Of a profile that has a point for each of the stations, those of a loop and the first again, or every k-th point: k.
[[nodiscard]] auto get_profile_step(const Kit_profile& profile, const std::size_t station_count) -> std::size_t
{
    const std::size_t band_count = station_count - 1;
    const std::size_t steps      = profile.points.empty() ? 0 : (profile.points.size() - 1);
    return ((steps % band_count) == 0) ? (steps / band_count) : 0;
}

[[nodiscard]] auto check_along_profile(const Kit_along along, const Kit_profile* const profile, const std::size_t station_count) -> std::string
{
    if (profile == nullptr) {
        return (along == Kit_along::profile) ? std::string{"The length along is that of a profile, and none is linked"} : std::string{};
    }
    if (!std::ranges::all_of(profile->points, is_finite)) {
        return "The profile is not finite";
    }
    if (std::string refusal = check_kit_reach(get_reach(profile->points)); !refusal.empty()) {
        return refusal;
    }
    if (get_profile_step(*profile, station_count) == 0) {
        return fmt::format("The profile has {} points; it takes {}, or a whole number of points more for each band", profile->points.size(), station_count);
    }
    return {};
}

void get_profile_lengths(const Kit_profile& profile, const std::size_t station_count, std::vector<float>& out_along)
{
    const std::size_t step   = get_profile_step(profile, station_count);
    float             length = 0.0f;
    out_along.assign(station_count, 0.0f);
    for (std::size_t i = 1; i < profile.points.size(); ++i) {
        length += glm::distance(profile.points[i], profile.points[i - 1]);
        if ((i % step) == 0) {
            out_along[i / step] = length;
        }
    }
}

[[nodiscard]] auto get_loft_end(const Kit_loft_part_end end) -> Kit_loft_end
{
    switch (end) {
        case Kit_loft_part_end::point: return Kit_loft_end::fan;
        case Kit_loft_part_end::open:  return Kit_loft_end::open;
        case Kit_loft_part_end::loop:  return Kit_loft_end::loop;
        default:                       return Kit_loft_end::polygon;
    }
}

} // anonymous namespace

auto check_kit_detail_factor(const float factor) -> std::string
{
    constexpr float c_most = 16.0f;
    return ((factor > 0.0f) && (factor <= c_most)) ? std::string{} : fmt::format("The detail is {}; it takes above 0 to {}", factor, c_most);
}

auto get_kit_reach(const std::span<const glm::vec3> points) -> float
{
    float reach = 0.0f;
    for (const glm::vec3& point : points) {
        for (const float coordinate : {point.x, point.y, point.z}) {
            if (std::isnan(coordinate)) {
                return coordinate; // the size check refuses it
            }
            reach = std::max(reach, std::abs(coordinate));
        }
    }
    return reach;
}

auto check_kit_reach(const float reach) -> std::string
{
    return (reach <= c_most_kit_reach) ? std::string{} : fmt::format("The piece reaches {} m; it takes up to {}", reach, c_most_kit_reach);
}

auto check_kit_texture_frame(const glm::mat4& frame) -> std::string
{
    return check_kit_reach(get_kit_reach(std::array{glm::vec3{frame[0]}, glm::vec3{frame[1]}, glm::vec3{frame[2]}, glm::vec3{frame[3]}}));
}

auto check_kit_piece_size(const char* const name, const float size, const float reach) -> std::string
{
    if (std::string refusal = check_kit_reach(reach); !refusal.empty()) {
        return refusal;
    }
    const float least = c_kit_near_miss_distance * std::max(1.0f, reach);
    return ((size > least) && (size <= c_most_kit_reach)) ? std::string{} : fmt::format("The {} is {}; it is above {} for a piece that reaches {} m", name, size, least, reach);
}

auto c_str(const Kit_map_space space) -> const char*
{
    switch (space) {
        case Kit_map_space::part:  return "part";
        case Kit_map_space::piece: return "piece";
        default:                   return "?";
    }
}

Kit_box_part::Kit_box_part(const glm::vec3& lo, const glm::vec3& hi, const Kit_box_map& map, const Kit_map_space map_space)
    : m_lo       {lo}
    , m_hi       {hi}
    , m_map      {map}
    , m_map_space{map_space}
{
    if ((m_map_space == Kit_map_space::piece) && !m_map.texture_frame.has_value()) {
        m_map.texture_frame = Kit_texture_frame{};
    }
}

void Kit_box_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const
{
    Kit_box_map map = m_map;
    if ((m_map_space == Kit_map_space::part) && map.texture_frame.has_value()) {
        map.texture_frame = placement.place(map.texture_frame.value());
    }
    builder.add_box(frame, m_lo, m_hi, map);
}

Kit_prism_part::Kit_prism_part(const int segments, const float radius, const float y0, const float y1, const Kit_lathe_phase phase)
    : m_segments{segments}
    , m_radius  {radius}
    , m_y0      {y0}
    , m_y1      {y1}
    , m_phase   {phase}
{
}

// The seam of the texture follows from the placed frame.
void Kit_prism_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    static_cast<void>(add_prism(builder, frame, m_segments, m_radius, m_y0, m_y1, m_phase));
}

Kit_lathe_part::Kit_lathe_part(
    const std::shared_ptr<const Kit_profile>& profile,
    const std::shared_ptr<const Kit_profile>& plan,
    const std::shared_ptr<const Kit_profile>& scales,
    const Kit_lathe&                          lathe
)
    : m_plan {plan}
    , m_lathe{
        .segments = lathe.segments,
        .phase    = lathe.phase,
        .bottom   = lathe.bottom,
        .top      = lathe.top,
        .bottom_y = lathe.bottom_y,
        .top_y    = lathe.top_y
    }
    , m_slots{profile->slots}
{
    m_rings.reserve(profile->points.size());
    for (const glm::vec2& point : profile->points) {
        m_rings.push_back(Kit_lathe_ring{.radius = point.x, .y = point.y});
    }
    if (scales) {
        m_point_scales.reserve(scales->points.size());
        for (const glm::vec2& point : scales->points) {
            m_point_scales.push_back(point.x);
        }
    }
}

void Kit_lathe_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    Kit_lathe lathe = m_lathe;
    lathe.rings        = m_rings;
    lathe.point_scales = m_point_scales;
    if (m_plan) {
        lathe.plan = m_plan->points;
    }
    std::vector<uint32_t> band_slots;
    if (!m_slots.empty()) {
        // The band after a ring ends at the next one, that of a loop's last ring at the first.
        const bool is_loop = (lathe.bottom == Kit_lathe_cap::loop) || (lathe.top == Kit_lathe_cap::loop);
        for (std::size_t i = 1, end = m_slots.size() + (is_loop ? 1 : 0); i < end; ++i) {
            band_slots.push_back(resolve_slot(m_slots[i % m_slots.size()], builder.get_slot()));
        }
        lathe.band_slots = band_slots;
    }
    static_cast<void>(add_lathe(builder, frame, lathe));
}

auto Kit_lathe_part::get_slot_count() const -> std::size_t
{
    return m_slots.empty() ? 0 : static_cast<std::size_t>(*std::ranges::max_element(m_slots) + 1);
}

auto Kit_lathe_part::get_around_count() const -> uint32_t
{
    return static_cast<uint32_t>(m_plan ? m_plan->points.size() : static_cast<std::size_t>(m_lathe.segments));
}

auto c_str(const Kit_extrusion_end end) -> const char*
{
    switch (end) {
        case Kit_extrusion_end::flat:  return "flat";
        case Kit_extrusion_end::point: return "point";
        default:                       return "?";
    }
}

auto c_str(const Kit_extrusion_map map) -> const char*
{
    switch (map) {
        case Kit_extrusion_map::around: return "around";
        case Kit_extrusion_map::along:  return "along";
        default:                        return "?";
    }
}

auto get_kit_extrusion_point(const Kit_axis axis, const glm::vec2& point, const float along) -> glm::vec3
{
    switch (axis) {
        case Kit_axis::x: return glm::vec3{along, point.y, point.x};
        case Kit_axis::y: return glm::vec3{point.x, along, point.y};
        default:          return glm::vec3{point.x, point.y, along};
    }
}

auto find_doubled_kit_point(const std::vector<glm::vec2>& points, const Kit_loft_wrap wrap) -> std::size_t
{
    float extent = 1.0f;
    for (const glm::vec2& point : points) {
        extent = std::max({extent, std::abs(point.x), std::abs(point.y)});
    }
    const std::size_t count = points.size();
    for (std::size_t i = 0, end = (wrap == Kit_loft_wrap::closed) ? count : (count - 1); i < end; ++i) {
        if (glm::distance(points[i], points[(i + 1) % count]) <= (c_kit_near_miss_distance * extent)) {
            return i;
        }
    }
    return count;
}

auto get_doubled_kit_area(const std::vector<glm::vec2>& points) -> float
{
    float area = 0.0f;
    for (std::size_t i = 0, end = points.size(); i < end; ++i) {
        const glm::vec2& a = points[i];
        const glm::vec2& b = points[(i + 1) % end];
        area += (a.x * b.y) - (b.x * a.y);
    }
    return area;
}

auto check_kit_extrusion(const Kit_profile& outline, const Kit_extrusion_shape& shape) -> std::string
{
    const std::vector<glm::vec2>& points = outline.points;
    if (points.size() < 3) {
        return fmt::format("The outline has {} points; it takes 3 or more", points.size());
    }
    if (!std::ranges::all_of(points, is_finite)) {
        return "The outline is not finite";
    }
    if (const std::size_t i = find_doubled_kit_point(points, Kit_loft_wrap::closed); i < points.size()) {
        return fmt::format("The points {} and {} of the outline are one", i + 1, ((i + 1) % points.size()) + 1);
    }
    if (!std::isfinite(shape.front) || !std::isfinite(shape.back) || (shape.front == shape.back)) {
        return "The extrusion has no depth";
    }
    if ((shape.end == Kit_extrusion_end::point) && !is_finite(shape.point)) {
        return "The point of the end is not finite";
    }
    if (std::string refusal = check_kit_reach(std::max(get_reach(points), get_kit_reach(std::array{glm::vec3{shape.front, shape.back, 0.0f}, glm::vec3{(shape.end == Kit_extrusion_end::point) ? shape.point : glm::vec2{0.0f}, 0.0f}}))); !refusal.empty()) {
        return refusal;
    }
    // (z, y) and (x, z) are left-handed seen from the end of their axis.
    const float side = (shape.front > shape.back) ? 1.0f : -1.0f;
    const float turn = (shape.axis == Kit_axis::z) ? side : -side;
    const float area = turn * get_doubled_kit_area(points);
    if (!(area > 0.0f)) {
        return "The outline runs clockwise seen from its front, or encloses nothing";
    }
    return check_pieces(points, turn, shape.pieces, "outline");
}

Kit_extrusion_part::Kit_extrusion_part(const std::shared_ptr<const Kit_profile>& outline, const Kit_extrusion_shape& shape)
    : m_outline{outline}
    , m_shape  {shape}
{
}

void Kit_extrusion_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const
{
    std::vector<glm::vec3> front;
    std::vector<glm::vec3> back;
    front.reserve(m_outline->points.size());
    for (const glm::vec2& point : m_outline->points) {
        front.push_back(frame.at(get_kit_extrusion_point(m_shape.axis, point, m_shape.front)));
        if (m_shape.end == Kit_extrusion_end::flat) {
            back.push_back(frame.at(get_kit_extrusion_point(m_shape.axis, point, m_shape.back)));
        }
    }
    const std::array<uint32_t, 2> end_slots{resolve_slot(m_shape.back_slot, builder.get_slot()), resolve_slot(m_shape.front_slot, builder.get_slot())};
    Kit_extrusion extrusion{
        .outline    = front,
        .back       = back,
        .cap_pieces = m_shape.pieces,
        .map        = m_shape.map,
        .end_slots  = end_slots,
        .flat_frame = (m_shape.map_space == Kit_map_space::part) ? placement.place(Kit_texture_frame{}) : Kit_texture_frame{}
    };
    if (m_shape.end == Kit_extrusion_end::point) {
        extrusion.apex = frame.at(get_kit_extrusion_point(m_shape.axis, m_shape.point, m_shape.back));
    }
    const uint32_t first_facet = builder.get_facet_count();
    static_cast<void>(add_extrusion(builder, extrusion));
    if (m_shape.region && (m_shape.end == Kit_extrusion_end::point)) {
        const uint32_t edge_count = static_cast<uint32_t>(m_shape.region->edges.size()); // a triangle each, and then the front
        for (uint32_t i = 0; i < edge_count; ++i) {
            tag_kit_region_facets(builder, *m_shape.region, i, first_facet + i, first_facet + i + 1);
        }
        builder.add_facet_tag(first_facet + edge_count, builder.get_facet_count(), erhe::geometry::c_tag_cap);
        builder.add_facet_tag(first_facet + edge_count, builder.get_facet_count(), "front");
    }
}

auto Kit_extrusion_part::get_slot_count() const -> std::size_t
{
    return static_cast<std::size_t>(std::max(m_shape.front_slot, m_shape.back_slot) + 1);
}

auto c_str(const Kit_loft_cell cell) -> const char*
{
    switch (cell) {
        case Kit_loft_cell::quad:        return "quad";
        case Kit_loft_cell::diagonal_a:  return "diagonal_a";
        case Kit_loft_cell::diagonal_b:  return "diagonal_b";
        case Kit_loft_cell::alternating: return "alternating";
        case Kit_loft_cell::mirrored:    return "mirrored";
        default:                         return "?";
    }
}

auto c_str(const Kit_loft_shading shading) -> const char*
{
    switch (shading) {
        case Kit_loft_shading::by_angle: return "by_angle";
        case Kit_loft_shading::smooth:   return "smooth";
        default:                         return "?";
    }
}

auto c_str(const Kit_loft_part_end end) -> const char*
{
    switch (end) {
        case Kit_loft_part_end::polygon: return "polygon";
        case Kit_loft_part_end::point:   return "point";
        case Kit_loft_part_end::open:    return "open";
        case Kit_loft_part_end::loop:    return "loop";
        default:                         return "?";
    }
}

auto c_str(const Kit_loft_part_map map) -> const char*
{
    switch (map) {
        case Kit_loft_part_map::around: return "around";
        case Kit_loft_part_map::along:  return "along";
        default:                        return "?";
    }
}

auto c_str(const Kit_loft_around around) -> const char*
{
    switch (around) {
        case Kit_loft_around::longest_ring: return "longest_ring";
        case Kit_loft_around::widest_cell:  return "widest_cell";
        case Kit_loft_around::all_rings:    return "all_rings";
        default:                            return "?";
    }
}

auto c_str(const Kit_along along) -> const char*
{
    switch (along) {
        case Kit_along::middle:       return "middle";
        case Kit_along::longest_cell: return "longest_cell";
        case Kit_along::profile:      return "profile";
        default:                      return "?";
    }
}

auto Kit_loft_shape::is_loop() const -> bool
{
    return (first_end == Kit_loft_part_end::loop) || (last_end == Kit_loft_part_end::loop);
}

namespace {

// The lists of a loft that are given in place of those the block measures, and the slots of cells.
[[nodiscard]] auto check_loft_lists(const Kit_loft_shape& shape, const std::size_t n, const std::size_t rings) -> std::string
{
    if (!shape.point_s.empty()) {
        if (shape.point_s.size() != n) {
            return fmt::format("There are {} point places; a ring has {} points", shape.point_s.size(), n);
        }
        for (std::size_t i = 0; i < n; ++i) {
            if (!std::isfinite(shape.point_s[i]) || ((i > 0) && !(shape.point_s[i] > shape.point_s[i - 1]))) {
                return fmt::format("The place {} of the point {} is not past that of the point before it", shape.point_s[i], i);
            }
        }
        if (!((shape.point_s.back() - shape.point_s.front()) < 1.0f)) {
            return fmt::format("The point places go from {} to {}; they are shares of one way around", shape.point_s.front(), shape.point_s.back());
        }
    }
    if (!shape.ring_w1.empty()) {
        if (shape.ring_w1.size() != rings) {
            return fmt::format("There are {} ring weights for {} rings", shape.ring_w1.size(), rings);
        }
        if (!std::ranges::all_of(shape.ring_w1, [](const float w1) { return (w1 >= 0.0f) && (w1 <= 1.0f); })) {
            return "A ring weight is not in 0 to 1";
        }
    }
    if (!shape.ring_t.empty()) {
        const std::size_t stations = shape.is_loop() ? (rings + 1) : rings;
        if (shape.ring_t.size() != stations) {
            return fmt::format("There are {} ring places; it takes {}, and 2 more for the points of the ends", shape.ring_t.size(), stations);
        }
        for (std::size_t r = 0; r < stations; ++r) {
            if (!std::isfinite(shape.ring_t[r]) || ((r > 0) && !(shape.ring_t[r] >= shape.ring_t[r - 1]))) {
                return fmt::format("The place {} of the ring {} is before that of the ring before it", shape.ring_t[r], r);
            }
        }
        if (!std::ranges::all_of(shape.end_t, [](const float t) { return std::isfinite(t); })) {
            return "The place of the point of an end is not finite";
        }
    }
    if (!shape.cell_slots.empty()) {
        const std::size_t cells     = (shape.is_loop() ? rings : (rings - 1)) * n;
        const std::size_t end_cells = shape.is_loop() ? 0 : (((shape.first_end == Kit_loft_part_end::point) ? n : 0) + ((shape.last_end == Kit_loft_part_end::point) ? n : 0));
        if ((shape.cell_slots.size() != cells) && (shape.cell_slots.size() != (cells + end_cells))) {
            return fmt::format("There are {} cell slots; the bands have {} cells and the ends in a point {}", shape.cell_slots.size(), cells, end_cells);
        }
        for (const int slot : shape.cell_slots) {
            if ((slot < c_kit_part_own_slot) || (slot > c_last_kit_part_slot)) {
                return fmt::format("The slot of a cell is no whole number from {} to {}", c_kit_part_own_slot, c_last_kit_part_slot);
            }
        }
    }
    return {};
}

} // anonymous namespace

auto check_kit_loft(const std::vector<glm::vec3>& points, const Kit_loft_shape& shape, const Kit_profile* const profile) -> std::string
{
    if ((shape.ring_points < c_min_kit_part_segments) || (shape.ring_points > c_max_kit_part_segments)) {
        return fmt::format("A ring has {} points; it takes {} to {}", shape.ring_points, c_min_kit_part_segments, c_max_kit_part_segments);
    }
    const std::size_t n     = static_cast<std::size_t>(shape.ring_points);
    const std::size_t rings = points.size() / n;
    if ((points.size() % n) != 0) {
        return fmt::format("The {} points are no whole number of rings of {}", points.size(), n);
    }
    if (rings < 2) {
        return fmt::format("The points make {} ring of {}; it takes 2 or more", rings, n);
    }
    const Ring_path path = shape.is_loop() ? Ring_path::loop : Ring_path::open;
    if (std::string refusal = check_ring_points(points, n, path); !refusal.empty()) {
        return refusal;
    }
    if (!std::isfinite(shape.around_length) || (shape.around_length < 0.0f)) {
        return fmt::format("The length around is {}", shape.around_length);
    }
    if (!std::isfinite(shape.along_length) || (shape.along_length < 0.0f)) {
        return fmt::format("The length along is {}", shape.along_length);
    }
    if (std::string refusal = check_kit_reach(std::max(shape.around_length, shape.along_length)); !refusal.empty()) {
        return refusal;
    }
    if ((shape.seam_point < c_kit_loft_seam_by_rule) || (shape.seam_point >= shape.ring_points)) {
        return fmt::format("The seam is at the point {} of {}, counted from 0", shape.seam_point, n);
    }
    if (std::string refusal = check_loft_lists(shape, n, rings); !refusal.empty()) {
        return refusal;
    }
    if (std::string refusal = check_along_profile(shape.along, profile, shape.is_loop() ? (rings + 1) : rings); !refusal.empty()) {
        return refusal;
    }
    const bool is_first_point = !shape.is_loop() && (shape.first_end == Kit_loft_part_end::point);
    const bool is_last_point  = !shape.is_loop() && (shape.last_end  == Kit_loft_part_end::point);
    if ((is_first_point && !is_finite_point(shape.first_point)) || (is_last_point && !is_finite_point(shape.last_point))) {
        return "The point of an end is not finite";
    }
    if (std::string refusal = check_kit_reach(get_kit_reach(std::array{is_first_point ? shape.first_point : glm::vec3{0.0f}, is_last_point ? shape.last_point : glm::vec3{0.0f}})); !refusal.empty()) {
        return refusal;
    }
    const bool is_solid = shape.is_loop() || ((shape.first_end != Kit_loft_part_end::open) && (shape.last_end != Kit_loft_part_end::open));
    if (is_solid && !(get_solid_volume(points, n, path, is_first_point ? &shape.first_point : nullptr, is_last_point ? &shape.last_point : nullptr) > 0.0)) {
        return "The loft encloses nothing or is inside out: its rings run counter-clockwise seen from the last ring's end";
    }
    for (const bool is_first : {true, false}) {
        if (!shape.is_loop() && ((is_first ? shape.first_end : shape.last_end) == Kit_loft_part_end::polygon)) {
            const std::vector<glm::vec2> ring = flatten(std::span<const glm::vec3>{points}.subspan(is_first ? 0 : ((rings - 1) * n), n));
            const char* const            name = is_first ? "first ring" : "last ring";
            if (ring.empty()) {
                return fmt::format("The {} encloses nothing", name);
            }
            if (std::string refusal = check_pieces(ring, 1.0f, shape.pieces, name); !refusal.empty()) {
                return refusal;
            }
        }
    }
    return {};
}

Kit_loft_part::Kit_loft_part(const std::shared_ptr<const std::vector<glm::vec3>>& points, const std::shared_ptr<const Kit_profile>& profile, Kit_loft_shape&& shape)
    : m_points {points}
    , m_profile{profile}
    , m_shape  {std::move(shape)}
{
}

void Kit_loft_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    const bool        is_loop       = m_shape.is_loop();
    const std::size_t n             = static_cast<std::size_t>(m_shape.ring_points);
    const std::size_t rings         = m_points->size() / n;
    const std::size_t station_count = is_loop ? (rings + 1) : rings;
    std::vector<glm::vec3> points;
    points.reserve(station_count * n);
    for (const glm::vec3& point : *m_points) {
        points.push_back(frame.at(point));
    }
    Kit_loft loft{
        .point_count   = m_shape.ring_points,
        .first_end     = is_loop ? Kit_loft_end::loop : get_loft_end(m_shape.first_end),
        .last_end      = is_loop ? Kit_loft_end::loop : get_loft_end(m_shape.last_end),
        .first_point   = frame.at(m_shape.first_point),
        .last_point    = frame.at(m_shape.last_point),
        .cap_pieces    = m_shape.pieces,
        .cells         = m_shape.cells,
        .hard_rings    = m_shape.hard_rings,
        .map           = (m_shape.map == Kit_loft_part_map::along) ? Kit_loft_map::along : Kit_loft_map::around,
        .around_length = m_shape.around_length,
        .flat_frame    = get_kit_flat_frame(frame)
    };
    std::vector<float> ring_t = m_shape.ring_t;
    if (!ring_t.empty()) {
        loft.end_t = m_shape.end_t;
    } else if (m_shape.along == Kit_along::profile) {
        get_profile_lengths(*m_profile, station_count, ring_t);
    } else if (m_shape.along == Kit_along::longest_cell) {
        if (is_loop) {
            points.insert(points.end(), points.begin(), points.begin() + static_cast<std::ptrdiff_t>(n));
        }
        get_kit_longest_cell_t(points, m_shape.ring_points, ring_t);
        if (is_loop) {
            points.resize(rings * n);
        }
        if (is_loop || (m_shape.along_length > 0.0f)) {
            const float length = (m_shape.along_length > 0.0f) ? m_shape.along_length : ring_t.back();
            const float scale  = (is_loop ? get_kit_around_length(length) : length) / ring_t.back();
            for (float& t : ring_t) {
                t *= scale;
            }
        }
    }
    std::vector<float> point_s;
    if (m_shape.around == Kit_loft_around::widest_cell) {
        const float length = get_kit_widest_cell_s(points, m_shape.ring_points, Kit_loft_wrap::closed, point_s);
        loft.around_length = (m_shape.around_length > 0.0f) ? m_shape.around_length : length;
    } else if (m_shape.around == Kit_loft_around::all_rings) {
        get_kit_ring_shares(points, m_shape.ring_points, point_s);
    }
    if (!m_shape.point_s.empty()) {
        point_s = m_shape.point_s;
    }
    std::vector<uint32_t> band_slots;
    if (m_profile && !m_profile->slots.empty()) {
        const std::size_t step = get_profile_step(*m_profile, station_count);
        for (std::size_t r = 1; r < station_count; ++r) {
            band_slots.push_back(resolve_slot(m_profile->slots[r * step], builder.get_slot()));
        }
    }
    const std::array<uint32_t, 2> end_slots{
        resolve_slot(m_shape.first_slot, band_slots.empty() ? builder.get_slot() : band_slots.front()),
        resolve_slot(m_shape.last_slot,  band_slots.empty() ? builder.get_slot() : band_slots.back())
    };
    const std::size_t     cell_count = (station_count - 1) * n;
    std::vector<uint32_t> cell_slots;
    for (std::size_t i = 0; i < m_shape.cell_slots.size(); ++i) {
        const bool     is_last_end = (i >= cell_count) && ((m_shape.first_end != Kit_loft_part_end::point) || (i >= (cell_count + n)));
        const uint32_t whole       = (i >= cell_count) ? end_slots[is_last_end ? 1 : 0] : (band_slots.empty() ? builder.get_slot() : band_slots[i / n]);
        cell_slots.push_back(resolve_slot(m_shape.cell_slots[i], whole));
    }
    const std::span<const uint32_t> all_cell_slots{cell_slots};
    if (!cell_slots.empty()) {
        loft.cell_slots     = all_cell_slots.first(cell_count);
        loft.end_cell_slots = all_cell_slots.subspan(cell_count);
    }
    loft.points     = points;
    loft.ring_t     = ring_t;
    if (builder.is_in_wind_branch()) {
        loft.ring_w1 = m_shape.ring_w1;
    }
    loft.point_s    = point_s;
    loft.band_slots = band_slots;
    loft.end_slots  = end_slots;
    loft.seam_point = (m_shape.seam_point == c_kit_loft_seam_by_rule) ? get_kit_loft_texture_seam_point(points, m_shape.ring_points) : static_cast<uint32_t>(m_shape.seam_point);
    const uint32_t first = add_loft(builder, loft);
    for (const uint32_t line : m_shape.hard_lines) {
        for (std::size_t r = 0; (r + 1) < station_count; ++r) {
            builder.add_hard_edge(first + static_cast<uint32_t>(r * n) + line, first + static_cast<uint32_t>(((r + 1) % rings) * n) + line);
        }
    }
}

auto Kit_loft_part::get_slot_count() const -> std::size_t
{
    int last = std::max(m_shape.first_slot, m_shape.last_slot);
    if (m_profile && !m_profile->slots.empty()) {
        last = std::max(last, *std::ranges::max_element(m_profile->slots));
    }
    if (!m_shape.cell_slots.empty()) {
        last = std::max(last, *std::ranges::max_element(m_shape.cell_slots));
    }
    return static_cast<std::size_t>(last + 1);
}

auto get_kit_wire_section() -> const std::vector<glm::vec2>&
{
    static const std::vector<glm::vec2> s_section{{0.0f, -1.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {-1.0f, 0.0f}};
    return s_section;
}

namespace {

void get_sweep_points(const std::span<const Kit_sweep_station> stations, const std::span<const glm::vec2> section, std::vector<glm::vec3>& out_points)
{
    out_points.clear();
    out_points.reserve(stations.size() * section.size());
    for (const Kit_sweep_station& station : stations) {
        for (const glm::vec2& factor : section) {
            out_points.push_back(station.center + (factor.x * station.side) + (factor.y * station.up));
        }
    }
}

// The rings of one outline after the other.
[[nodiscard]] auto get_sweep_sections(const Kit_sweep_shape& shape) -> std::vector<std::span<const glm::vec2>>
{
    if (!shape.region) {
        return {shape.section};
    }
    std::vector<std::span<const glm::vec2>> sections;
    for (const Kit_region_section::Loop& loop : shape.region->loops) {
        sections.push_back(shape.region->get_loop_points(loop));
    }
    return sections;
}

[[nodiscard]] auto get_sweep_ends(const Kit_sweep_shape& shape) -> std::vector<const Kit_sweep_station*>
{
    return shape.stations.empty() ? std::vector<const Kit_sweep_station*>{} : std::vector<const Kit_sweep_station*>{&shape.stations.front(), &shape.stations.back()};
}

// The greatest coordinate at a station of a section that reaches this far.
[[nodiscard]] auto get_sweep_end_reach(const Kit_sweep_station& station, const float section_reach) -> float
{
    return get_kit_reach(std::array{glm::abs(station.center) + (section_reach * (glm::abs(station.side) + glm::abs(station.up)))});
}

// Six times the volume: holes count below 0.
[[nodiscard]] auto get_sweep_volume(const Kit_sweep_shape& shape) -> double
{
    double                 volume = 0.0;
    std::vector<glm::vec3> points;
    for (const std::span<const glm::vec2> section : get_sweep_sections(shape)) {
        get_sweep_points(shape.stations, section, points);
        volume += get_solid_volume(points, section.size(), Ring_path::open, nullptr, nullptr);
    }
    return volume;
}

} // anonymous namespace

auto make_kit_sweep_region(const std::shared_ptr<const erhe::geometry::Region_2d>& region, Kit_sweep_shape& io_shape) -> std::string
{
    if (region->is_empty()) {
        return "The region is empty";
    }
    if (const std::size_t count = region->get_points().size(); count > c_max_kit_points) {
        return fmt::format("The region has {} points; a sweep takes up to {}", count, c_max_kit_points);
    }
    // Only the ends have pieces. The height is that of the region, which the vectors of a station scale by this at least.
    float least_height = 0.0f;
    for (const Kit_sweep_station* const station : get_sweep_ends(io_shape)) {
        const float a     = glm::dot(station->side, station->side);
        const float b     = glm::dot(station->side, station->up);
        const float c     = glm::dot(station->up,   station->up);
        const float scale = std::sqrt(std::max(0.0f, 0.5f * ((a + c) - std::hypot(a - c, 2.0f * b))));
        if (scale > 0.0f) { // else the check of the sweep refuses it
            least_height = std::max(least_height, get_kit_least_corner_height(get_sweep_end_reach(*station, get_kit_region_reach(*region))) / scale);
        }
    }
    for (const Kit_region_turn turn : {Kit_region_turn::as_region, Kit_region_turn::reversed}) {
        const std::shared_ptr<Kit_region_section> section = std::make_shared<Kit_region_section>();
        if (const erhe::geometry::Region_status status = make_kit_region_section(region, turn, least_height, *section); status != erhe::geometry::Region_status::ok) {
            return erhe::geometry::c_str(status);
        }
        io_shape.region = section;
        if ((io_shape.stations.size() < 2) || (get_sweep_volume(io_shape) > 0.0)) {
            break;
        }
    }
    return {};
}

auto check_kit_sweep(const Kit_sweep_shape& shape, const Kit_profile* const profile) -> std::string
{
    if (shape.stations.size() < 2) {
        return fmt::format("The sweep has {} stations; it takes 2 or more", shape.stations.size());
    }
    if (!shape.region && ((shape.section.size() < 3) || (shape.section.size() > static_cast<std::size_t>(c_max_kit_part_segments)))) {
        return fmt::format("The section has {} points; it takes 3 to {}", shape.section.size(), c_max_kit_part_segments);
    }
    std::vector<glm::vec3> points;
    float                  extent = 1.0f;
    for (const std::span<const glm::vec2> section : get_sweep_sections(shape)) {
        get_sweep_points(shape.stations, section, points);
        if (std::string refusal = check_ring_points(points, section.size(), Ring_path::open); !refusal.empty()) {
            return refusal;
        }
        extent = std::max(extent, get_extent(points));
    }
    if (!(get_sweep_volume(shape) > 0.0)) {
        return "The sweep encloses nothing or is inside out: a section that runs counter-clockwise in (side, up) takes a side to the left of the path, or a negative side scale";
    }
    if (std::string refusal = shape.region ? std::string{} : check_pieces(shape.section, (get_doubled_kit_area(shape.section) < 0.0f) ? -1.0f : 1.0f, {}, "section"); !refusal.empty()) {
        return "The section is concave";
    }
    if (shape.region) {
        const Kit_region_section& region = *shape.region;
        const float               reach  = get_kit_region_reach(*region.region);
        const float               side   = (region.turn == Kit_region_turn::as_region) ? 1.0f : -1.0f;
        for (const Kit_sweep_station* const station : get_sweep_ends(shape)) {
            get_sweep_points({station, 1}, region.points, points);
            if (std::string refusal = check_kit_section_pieces(region.pieces, region.points, points, side * glm::cross(station->side, station->up), get_sweep_end_reach(*station, reach)); !refusal.empty()) {
                return refusal;
            }
        }
    }
    // The middle has no length where the path turns in place, and the texture of that band none either.
    if (shape.along == Kit_along::middle) {
        const float least = c_kit_near_miss_distance * extent;
        for (std::size_t i = 1; i < shape.stations.size(); ++i) {
            if (glm::distance(shape.stations[i].center, shape.stations[i - 1].center) <= least) {
                return fmt::format("The centers {} and {} are one, counted from 0: the length along is that of the longest cell or of a profile", i - 1, i);
            }
        }
    }
    return check_along_profile(shape.along, profile, shape.stations.size());
}

Kit_sweep_part::Kit_sweep_part(const std::shared_ptr<const Kit_profile>& profile, Kit_sweep_shape&& shape)
    : m_profile{profile}
    , m_shape  {std::move(shape)}
{
}

void Kit_sweep_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    const Kit_frame                turn{.origin = glm::vec3{0.0f}, .x = frame.x, .y = frame.y, .z = frame.z};
    std::vector<Kit_sweep_station> stations;
    stations.reserve(m_shape.stations.size());
    for (const Kit_sweep_station& station : m_shape.stations) {
        stations.push_back(Kit_sweep_station{.center = frame.at(station.center), .side = turn.at(station.side), .up = turn.at(station.up)});
    }
    std::vector<float> station_s;
    if (m_shape.along == Kit_along::profile) {
        get_profile_lengths(*m_profile, stations.size(), station_s);
    } else if (m_shape.along == Kit_along::longest_cell) {
        std::vector<glm::vec3> points;
        const std::span<const glm::vec2> section = m_shape.region ? m_shape.region->points : m_shape.section; // one length along for all loops
        get_sweep_points(stations, section, points);
        get_kit_longest_cell_t(points, static_cast<int>(section.size()), station_s);
    }
    if (m_shape.region) {
        const uint32_t        first_facet = builder.get_facet_count();
        std::vector<uint32_t> loop_vertices;
        for (const Kit_region_section::Loop& loop : m_shape.region->loops) {
            const uint32_t loop_first_facet = builder.get_facet_count();
            loop_vertices.push_back(
                add_sweep(
                    builder,
                    Kit_sweep{.stations = stations, .section = m_shape.region->get_loop_points(loop), .cell = m_shape.cell, .shading = m_shape.shading, .station_s = station_s, .end = Kit_loft_end::open}
                )
            );
            tag_kit_region_sides(builder, *m_shape.region, loop, static_cast<uint32_t>(stations.size()) - 1, loop_first_facet);
        }
        const Kit_region_ends::End first_end{.pieces = m_shape.region->pieces, .slot = builder.get_slot(), .tags = {"start", nullptr}};
        const Kit_region_ends::End last_end {.pieces = m_shape.region->pieces, .slot = builder.get_slot(), .tags = {"end",   nullptr}};
        add_kit_region_ends(
            builder,
            *m_shape.region,
            Kit_region_ends{
                .loop_vertices = loop_vertices, .ring_count = static_cast<uint32_t>(stations.size()), .first_facet = first_facet, .first = first_end, .last = last_end, .shading = m_shape.shading
            }
        );
        return;
    }
    static_cast<void>(add_sweep(builder, Kit_sweep{.stations = stations, .section = m_shape.section, .cell = m_shape.cell, .shading = m_shape.shading, .station_s = station_s}));
}

auto check_kit_bored_plate(const Kit_profile& outline, const Kit_bored_plate_shape& shape) -> std::string
{
    const std::vector<glm::vec2>& points = outline.points;
    if (points.size() < 3) {
        return fmt::format("The outline has {} points; it takes 3 or more", points.size());
    }
    if (!std::ranges::all_of(points, is_finite)) {
        return "The outline is not finite";
    }
    if (const std::size_t i = find_doubled_kit_point(points, Kit_loft_wrap::closed); i < points.size()) {
        return fmt::format("The points {} and {} of the outline are one", i + 1, ((i + 1) % points.size()) + 1);
    }
    if (!std::isfinite(shape.low_y) || !std::isfinite(shape.high_y) || !(shape.low_y < shape.high_y)) {
        return "The plate has no thickness: its high y is over its low y";
    }
    if (!std::isfinite(shape.bore) || !(shape.bore > 0.0f)) {
        return "The bore has no radius";
    }
    if (std::string refusal = check_kit_reach(std::max(get_reach(points), get_kit_reach(std::array{glm::vec3{shape.low_y, shape.high_y, 0.0f}}))); !refusal.empty()) {
        return refusal;
    }
    float turned = 0.0f;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const glm::vec2& a = points[i];
        const glm::vec2& b = points[(i + 1) % points.size()];
        if (!(glm::length(a) > (shape.bore * (1.0f + c_kit_near_miss_distance)))) {
            return fmt::format("The bore reaches the point {} of the outline", i + 1);
        }
        const float cross = (b.x * a.y) - (a.x * b.y); // (x, z): x toward -z is counter-clockwise from above
        if (!(cross > 0.0f)) {
            return fmt::format("The outline does not run counter-clockwise around the bore, seen from above, at the point {}", i + 1);
        }
        turned += std::atan2(cross, glm::dot(a, b));
    }
    return (turned > (3.0f * glm::pi<float>())) ? std::string{"The outline runs around the bore more than once"} : std::string{};
}

Kit_bored_plate_part::Kit_bored_plate_part(const std::shared_ptr<const Kit_profile>& outline, const Kit_bored_plate_shape& shape)
    : m_outline{outline}
    , m_shape  {shape}
{
}

void Kit_bored_plate_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    const std::vector<glm::vec2>& outline = m_outline->points;
    const std::size_t             n       = outline.size();
    std::vector<glm::vec3>        points(4 * n);
    for (std::size_t i = 0; i < n; ++i) {
        const glm::vec2& rim  = outline[i];
        const glm::vec2  bore = m_shape.bore * glm::normalize(rim);
        points[i]           = frame.at(glm::vec3{rim.x,  m_shape.low_y,  rim.y});
        points[n + i]       = frame.at(glm::vec3{rim.x,  m_shape.high_y, rim.y});
        points[(2 * n) + i] = frame.at(glm::vec3{bore.x, m_shape.high_y, bore.y});
        points[(3 * n) + i] = frame.at(glm::vec3{bore.x, m_shape.low_y,  bore.y});
    }
    add_kit_bored_plate(builder, points, static_cast<int>(n), get_kit_texture_seam_point(frame, outline), get_kit_flat_frame(frame));
}

auto check_kit_leaf_shell(const std::vector<glm::vec3>& points, const Kit_leaf_shell_shape& shape) -> std::string
{
    const bool        is_open = shape.rim == Kit_shell_rim::open;
    const std::size_t least   = is_open ? 3 : 4;
    if ((points.size() < least) || (points.size() > (c_max_kit_part_segments + 1))) {
        return fmt::format("The leaf has {} points; it takes {} to {}", points.size(), least, c_max_kit_part_segments + 1);
    }
    const float reach = get_kit_reach(points);
    if (std::string refusal = check_kit_piece_size("thickness", shape.thickness, reach); !refusal.empty()) {
        return refusal;
    }
    if ((shape.image_half_width > 0.0f) && !check_kit_piece_size("image", std::min(shape.image_half_width, shape.image_to - shape.image_from), reach + get_kit_reach(std::array{glm::vec3{shape.image_from, shape.image_to, shape.image_half_width}})).empty()) {
        return fmt::format("The image is from {} to {} with the half width {}", shape.image_from, shape.image_to, shape.image_half_width);
    }
    // A length that is no float makes a NaN of its unit vector.
    const glm::vec3 across = glm::cross(glm::normalize(shape.direction), glm::normalize(shape.normal));
    if (!(glm::length(across) > 1.0e-4f)) {
        return "The normal of the leaf is along its direction, or one of them has no length";
    }
    if (!(shape.image_half_width >= 0.0f) || ((shape.image_half_width > 0.0f) && !(shape.image_to > shape.image_from))) {
        return fmt::format("The image is from {} to {} with the half width {}", shape.image_from, shape.image_to, shape.image_half_width);
    }
    if (!(shape.tip_x >= 0.0f) || !(shape.tip_x <= 1.0f)) {
        return fmt::format("The leaf coordinate {} is not in 0 to 1", shape.tip_x);
    }
    const std::size_t rim_count = points.size() - 1;
    for (std::size_t i = 0, end = is_open ? (rim_count - 1) : rim_count; i < end; ++i) {
        const glm::vec3 a = points[1 + i] - points[0];
        const glm::vec3 b = points[1 + ((i + 1) % rim_count)] - points[0];
        if (!(glm::dot(glm::cross(a, b), shape.normal) > (1.0e-4f * glm::length(a) * glm::length(b) * glm::length(shape.normal)))) {
            return fmt::format("The rim does not run counter-clockwise about the normal after its point {}", i + 1);
        }
    }
    return {};
}

Kit_leaf_shell_part::Kit_leaf_shell_part(const std::shared_ptr<const std::vector<glm::vec3>>& points, const Kit_leaf_shell_shape& shape)
    : m_points{points}
    , m_shape {shape}
{
}

void Kit_leaf_shell_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    // Made about the origin of the frame: far from it the two sides would be one.
    const auto get_vector = [&frame](const glm::vec3& v) -> glm::vec3 { return (v.x * frame.x) + (v.y * frame.y) + (v.z * frame.z); };
    std::vector<glm::vec3> points;
    points.reserve(m_points->size());
    for (const glm::vec3& point : *m_points) {
        points.push_back(get_vector(point));
    }
    const glm::vec3 direction = glm::normalize(get_vector(m_shape.direction));
    // A normal that is unit already keeps its bits: a thin wall far from the origin shows them.
    const bool      is_unit   = std::abs(glm::dot(m_shape.normal, m_shape.normal) - 1.0f) <= 1.0e-6f;
    const glm::vec3 up        = get_vector(is_unit ? m_shape.normal : glm::normalize(m_shape.normal));
    const glm::vec3 normal    = glm::normalize(up - (glm::dot(up, direction) * direction));
    std::vector<uint32_t> folds;
    const std::size_t fold_count = (m_shape.folds == Kit_shell_folds::none) ? 0 : ((m_shape.folds == Kit_shell_folds::first) ? 1 : (points.size() - 1));
    for (std::size_t i = 0; i < fold_count; ++i) {
        folds.push_back(static_cast<uint32_t>(i + 1));
    }
    const float          scale     = glm::length(up);
    const Kit_leaf_frame image     = (m_shape.image_half_width > 0.0f)
        ? Kit_leaf_frame{
            .attachment = points.front() + ((scale * m_shape.image_from) * direction),
            .tip        = points.front() + ((scale * m_shape.image_to) * direction),
            .across     = (scale * m_shape.image_half_width) * glm::cross(direction, normal)
        }
        : make_kit_leaf_frame(points, points.front(), direction, normal);
    const uint32_t first = add_leaf_shell(builder, Kit_leaf_shell{
        .top    = points,
        .offset = -m_shape.thickness * up,
        .rim    = m_shape.rim,
        .folds  = folds,
        .frame  = image
    });
    if (m_shape.tip_x > 0.0f) {
        builder.set_leaf_x_by_distance(first, points.front(), scale * m_shape.thickness, m_shape.tip_x);
    }
    builder.place_from(first, Kit_frame{.origin = frame.origin}, Kit_branch_w1::from_scope);
}

Kit_mesh_part::Kit_mesh_part(Kit_mesh_copy&& mesh)
    : m_mesh{std::move(mesh)}
{
}

auto Kit_mesh_part::has_wind_branch() const -> bool
{
    return m_mesh.has_wind_branch();
}

void Kit_mesh_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    builder.add_mesh(m_mesh, frame);
}

auto c_str(const Kit_faces_map map) -> const char*
{
    switch (map) {
        case Kit_faces_map::planar:     return "planar";
        case Kit_faces_map::projected:  return "projected";
        case Kit_faces_map::unrolled:   return "unrolled";
        case Kit_faces_map::first_edge: return "first_edge";
        case Kit_faces_map::given:      return "given";
        default:                        return "?";
    }
}

auto c_str(const Kit_faces_edges edges) -> const char*
{
    switch (edges) {
        case Kit_faces_edges::by_angle:     return "by_angle";
        case Kit_faces_edges::around_faces: return "around_faces";
        case Kit_faces_edges::named:        return "named";
        default:                            return "?";
    }
}

namespace {

// By the limits of check_kit_mesh(), but for two points at one place, which a weld may join.
[[nodiscard]] auto check_facet(const std::vector<glm::vec3>& points, const std::span<const uint32_t> corners, const float extent) -> std::string
{
    const std::size_t n = corners.size();
    if (n < 3) {
        return fmt::format("has {} points; it takes 3 or more", n);
    }
    for (std::size_t c = 0; c < n; ++c) {
        if (corners[c] >= points.size()) {
            return fmt::format("has the point {} of {}, counted from 0", corners[c], points.size());
        }
        if (std::ranges::find(corners.first(c), corners[c]) != corners.first(c).end()) {
            return fmt::format("has the point {} twice", corners[c]);
        }
    }
    const glm::vec3& origin = points[corners[0]];
    glm::vec3        normal{0.0f};
    for (std::size_t c = 1; (c + 1) < n; ++c) {
        normal += glm::cross(points[corners[c]] - origin, points[corners[c + 1]] - origin);
    }
    const float length = glm::length(normal);
    if (!(length > (2.0e-9f * extent * extent))) {
        return "has no area";
    }
    normal /= length;
    const float least = c_kit_near_miss_distance * extent;
    for (std::size_t c = 0; c < n; ++c) {
        const glm::vec3& point = points[corners[c]];
        if (std::abs(glm::dot(point - origin, normal)) > least) {
            return "is not flat: split it into triangles";
        }
        const glm::vec3 before   = point - points[corners[(c + n - 1) % n]];
        const glm::vec3 after    = points[corners[(c + 1) % n]] - point;
        const float     l_before = glm::length(before);
        const float     l_after  = glm::length(after);
        if ((l_before > least) && (l_after > least) && (glm::dot(glm::cross(before, after), normal) <= (1.0e-6f * l_before * l_after))) {
            return fmt::format("has a corner at the point {} that is straight or points inward", corners[c]);
        }
    }
    return {};
}

// Of the texture points of a facet; the builder unwraps s against the first corner.
[[nodiscard]] auto check_texture_points(const std::vector<glm::vec3>& points, const std::span<const uint32_t> corners, const float s_period) -> std::string
{
    const float first = points[corners[0]].x;
    float       low   = first;
    float       high  = first;
    for (const uint32_t corner : corners) {
        const float s = points[corner].x;
        const float t = (s_period > 0.0f) ? (s - (s_period * std::round((s - first) / s_period))) : s;
        low  = std::min(low,  t);
        high = std::max(high, t);
    }
    return ((s_period > 0.0f) && !((high - low) < (0.5f * s_period))) ? fmt::format("spans {} m of the s period {} m; it takes less than half", high - low, s_period) : std::string{};
}

// The first hard edge that no facet has; null: none.
[[nodiscard]] auto find_loose_hard_edge(const Kit_facet_list& facets) -> const Kit_hard_edge*
{
    if (facets.hard_edges.empty()) {
        return nullptr;
    }
    const auto get_key = [](const uint32_t a, const uint32_t b) { return (static_cast<uint64_t>(std::min(a, b)) << 32) | std::max(a, b); };
    static thread_local std::vector<uint64_t> facet_edges;
    facet_edges.clear();
    for (const Kit_facet& facet : facets.facets) {
        for (uint32_t c = 0; c < facet.corner_count; ++c) {
            facet_edges.push_back(get_key(facets.corners[facet.first_corner + c], facets.corners[facet.first_corner + ((c + 1) % facet.corner_count)]));
        }
    }
    std::ranges::sort(facet_edges);
    for (const Kit_hard_edge& edge : facets.hard_edges) {
        if (!std::ranges::binary_search(facet_edges, get_key(edge.a, edge.b))) {
            return &edge;
        }
    }
    return nullptr;
}

[[nodiscard]] auto describe(const Kit_facet_source& source, const std::string_view what, const std::string_view problem) -> std::string
{
    return fmt::format("The {} of the row {} at i = {}, j = {} {}", what, source.row + 1, source.i, source.j, problem);
}

} // anonymous namespace

auto check_kit_faces(const std::vector<glm::vec3>& points, const std::vector<glm::vec3>* const texture_points, const Kit_facet_list& facets, const Kit_faces_shape& shape) -> std::string
{
    if (facets.facets.empty()) {
        return "The rows give no facet";
    }
    if (!std::ranges::all_of(points, is_finite_point)) {
        return "The points are not finite";
    }
    if (std::string refusal = check_kit_reach(get_kit_reach(points)); !refusal.empty()) {
        return refusal;
    }
    if (!std::isfinite(shape.s_period) || !std::isfinite(shape.t_period) || (shape.s_period < 0.0f) || (shape.t_period < 0.0f)) {
        return fmt::format("The periods are {} and {}", shape.s_period, shape.t_period);
    }
    const bool is_given = std::ranges::any_of(facets.facets, [&shape](const Kit_facet& facet) { return facet.map.value_or(shape.map) == Kit_faces_map::given; });
    if (is_given) {
        if (texture_points == nullptr) {
            return "The map is that of the texture points, and none are linked";
        }
        if (texture_points->size() != points.size()) {
            return fmt::format("{} texture points for {} points", texture_points->size(), points.size());
        }
        if (!std::ranges::all_of(*texture_points, is_finite_point)) {
            return "The texture points are not finite";
        }
        if (std::string refusal = check_kit_reach(get_kit_reach(*texture_points)); !refusal.empty()) {
            return refusal;
        }
    }
    float extent = 1.0f;
    for (const glm::vec3& point : points) {
        const glm::vec3 reach = glm::abs(point - points.front());
        extent = std::max({extent, reach.x, reach.y, reach.z});
    }
    for (const Kit_facet& facet : facets.facets) {
        const std::span<const uint32_t> corners = std::span<const uint32_t>{facets.corners}.subspan(facet.first_corner, facet.corner_count);
        std::string                     problem = check_facet(points, corners, extent);
        if (problem.empty() && (facet.map.value_or(shape.map) == Kit_faces_map::given)) {
            problem = check_texture_points(*texture_points, corners, shape.s_period);
        }
        if (!problem.empty()) {
            return describe(facet.source, "facet", problem);
        }
    }
    for (const Kit_hard_edge& edge : facets.hard_edges) {
        if (const uint32_t last = std::max(edge.a, edge.b); last >= points.size()) {
            return describe(edge.source, "hard edge", fmt::format("has the point {} of {}, counted from 0", last, points.size()));
        }
        if (edge.a == edge.b) {
            return describe(edge.source, "hard edge", fmt::format("has the point {} twice", edge.a));
        }
    }
    if (const Kit_hard_edge* const edge = find_loose_hard_edge(facets); edge != nullptr) {
        return describe(edge->source, "hard edge", fmt::format("goes from the point {} to {}, which is no edge of a facet", edge->a, edge->b));
    }
    return {};
}

Kit_faces_part::Kit_faces_part(
    const std::shared_ptr<const std::vector<glm::vec3>>& points,
    const std::shared_ptr<const std::vector<glm::vec3>>& texture_points,
    const std::shared_ptr<const Kit_facet_list>&         facets,
    const Kit_faces_shape&                               shape
)
    : m_points        {points}
    , m_texture_points{texture_points}
    , m_facets        {facets}
    , m_shape         {shape}
{
}

auto Kit_faces_part::get_texture_frame(const Kit_frame& frame, const Kit_part_placement& placement) const -> Kit_texture_frame
{
    if (m_shape.texture_frame.has_value()) {
        return (m_shape.map_space == Kit_map_space::part) ? placement.place(m_shape.texture_frame.value()) : m_shape.texture_frame.value();
    }
    return (m_shape.map_space == Kit_map_space::part) ? Kit_texture_frame{.origin = frame.origin, .x_axis = frame.x, .up_axis = frame.y} : Kit_texture_frame{};
}

void Kit_faces_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const
{
    constexpr uint32_t    c_unused = std::numeric_limits<uint32_t>::max();
    const uint32_t        part_slot = builder.get_slot();
    std::vector<uint32_t> vertices(m_points->size(), c_unused);
    for (const uint32_t corner : m_facets->corners) {
        vertices[corner] = 0;
    }
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        if (vertices[i] != c_unused) {
            const glm::vec3 position = frame.at((*m_points)[i]);
            vertices[i] = m_texture_points ? builder.add_vertex(position, glm::vec2{(*m_texture_points)[i]}) : builder.add_vertex(position);
        }
    }
    const Kit_texture_frame texture_frame = get_texture_frame(frame, placement);
    const uint32_t          first_facet   = builder.get_facet_count();
    std::vector<uint32_t>   corners;
    for (std::size_t f = 0, end = m_facets->facets.size(); f < end; ) {
        // A map is of the facets from one on, so the facets go in by runs of one map.
        const Kit_faces_map     map       = m_facets->facets[f].map.value_or(m_shape.map);
        const bool              is_given  = map == Kit_faces_map::given;
        const uint32_t          run_first = builder.get_facet_count();
        const Kit_texture_scope scope{builder, is_given ? m_shape.s_period : 0.0f, Kit_texture_kind::metric, is_given ? m_shape.t_period : 0.0f};
        for (; (f < end) && (m_facets->facets[f].map.value_or(m_shape.map) == map); ++f) {
            const Kit_facet& facet = m_facets->facets[f];
            corners.clear();
            for (uint32_t c = 0; c < facet.corner_count; ++c) {
                corners.push_back(vertices[m_facets->corners[facet.first_corner + c]]);
            }
            builder.set_slot(resolve_slot(facet.slot, part_slot));
            builder.add_polygon(corners);
        }
        switch (map) {
            case Kit_faces_map::planar:     builder.map_planar         (run_first, texture_frame); break;
            case Kit_faces_map::projected:  builder.map_projected_sides(run_first, texture_frame); break;
            case Kit_faces_map::unrolled:   builder.map_unrolled       (run_first, texture_frame); break;
            case Kit_faces_map::first_edge: builder.map_first_edge     (run_first);                break;
            default:                                                                               break;
        }
    }
    builder.set_slot(part_slot);
    for (const Kit_hard_edge& edge : m_facets->hard_edges) {
        builder.add_hard_edge(vertices[edge.a], vertices[edge.b]);
    }
    if (m_shape.edges == Kit_faces_edges::around_faces) {
        builder.add_hard_creases(first_facet, Kit_crease_rim::hard);
    }
    if (m_shape.edges != Kit_faces_edges::named) {
        builder.add_hard_edges_by_angle(first_facet, builder.get_crease_degrees()); // the sharper edges that reach a hard one
    }
}

auto Kit_faces_part::get_slot_count() const -> std::size_t
{
    int last = c_kit_part_own_slot;
    for (const Kit_facet& facet : m_facets->facets) {
        last = std::max(last, facet.slot);
    }
    return static_cast<std::size_t>(last + 1);
}

} // namespace editor
