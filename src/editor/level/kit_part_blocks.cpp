#include "level/kit_part_blocks.hpp"
#include "level/kit_shape_checks.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>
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

} // anonymous namespace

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

Kit_lathe_part::Kit_lathe_part(const std::shared_ptr<const Kit_profile>& profile, const std::shared_ptr<const Kit_profile>& plan, const Kit_lathe& lathe)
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
}

void Kit_lathe_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    Kit_lathe lathe = m_lathe;
    lathe.rings = m_rings;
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
    // (z, y) and (x, z) are left-handed seen from the end of their axis.
    const float side = (shape.front > shape.back) ? 1.0f : -1.0f;
    const float turn = (shape.axis == Kit_axis::z) ? side : -side;
    const float area = turn * get_doubled_kit_area(points);
    if (!(area > 0.0f)) {
        return "The outline runs clockwise seen from its front, or encloses nothing";
    }
    if (shape.pieces.empty()) {
        return is_convex(points, turn) ? std::string{} : std::string{"The outline is concave: state its convex pieces"};
    }
    float                  piece_area = 0.0f;
    std::vector<glm::vec2> piece_points;
    for (std::size_t i = 0, end = shape.pieces.size(); i < end; ++i) {
        piece_points.clear();
        for (const uint32_t index : shape.pieces[i]) {
            if (index >= points.size()) {
                return fmt::format("The piece {} has the point {} of {}, counted from 0", i + 1, index, points.size());
            }
            piece_points.push_back(points[index]);
        }
        if ((piece_points.size() < 3) || !(turn * get_doubled_kit_area(piece_points) > 0.0f) || !is_convex(piece_points, turn)) {
            return fmt::format("The piece {} is no convex polygon that runs as the outline does", i + 1);
        }
        piece_area += turn * get_doubled_kit_area(piece_points);
    }
    if (std::abs(piece_area - area) > (1.0e-3f * area)) {
        return "The pieces do not cover the outline once";
    }
    return {};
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
    static_cast<void>(add_extrusion(builder, extrusion));
}

auto Kit_extrusion_part::get_slot_count() const -> std::size_t
{
    return static_cast<std::size_t>(std::max(m_shape.front_slot, m_shape.back_slot) + 1);
}

Kit_mesh_part::Kit_mesh_part(Kit_mesh_copy&& mesh)
    : m_mesh{std::move(mesh)}
{
}

void Kit_mesh_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    builder.add_mesh(m_mesh, frame);
}

} // namespace editor
