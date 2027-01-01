#include "level/kit_mesh_builder.hpp"
#include "level/kit_shape_checks.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_verify/verify.hpp"

#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <optional>
#include <unordered_map>
#include <utility>

namespace editor {

auto Kit_mesh_builder::add_vertex(const glm::vec3& position) -> uint32_t
{
    m_positions.push_back(position);
    if (!m_wind_vertices.empty() || m_wind_branch.has_value()) {
        m_wind_vertices.push_back(make_wind_vertex(position));
    }
    return static_cast<uint32_t>(m_positions.size() - 1);
}

auto Kit_mesh_builder::add_vertex(const glm::vec3& position, const glm::vec2& param) -> uint32_t
{
    const uint32_t vertex = add_vertex(position);
    set_vertex_param(vertex, param);
    return vertex;
}

auto Kit_mesh_builder::make_wind_vertex(const glm::vec3& position) const -> Kit_wind_vertex
{
    if (!m_wind_branch.has_value()) {
        return Kit_wind_vertex{};
    }
    const Kit_wind_branch& branch = m_wind_branch.value();
    const glm::vec3        axis   = branch.tip - branch.root;
    const float            axis2  = glm::dot(axis, axis);
    const float            w1     = m_wind_w1.has_value()
        ? m_wind_w1.value()
        : ((axis2 > 0.0f) ? std::clamp(glm::dot(position - branch.root, axis) / axis2, 0.0f, 1.0f) : 0.0f);
    return Kit_wind_vertex{
        .branch_origin = glm::vec4{branch.root, w1},
        .branch_axis   = glm::vec4{axis, branch.phase},
        .leaf          = glm::vec4{0.0f, 0.0f, branch.flexibility, 0.0f}
    };
}

Kit_wind_branch_scope::Kit_wind_branch_scope(Kit_mesh_builder& builder, const Kit_wind_branch& branch)
    : m_builder{builder}
{
    ERHE_VERIFY(!m_builder.m_wind_branch.has_value());
    m_builder.m_wind_branch = branch;
    if (m_builder.m_wind_vertices.size() < m_builder.m_positions.size()) {
        m_builder.m_wind_vertices.resize(m_builder.m_positions.size()); // the level 0 vertices added before
    }
}

Kit_wind_branch_scope::~Kit_wind_branch_scope() noexcept
{
    m_builder.m_wind_branch.reset();
    m_builder.m_wind_w1.reset();
}

void Kit_wind_branch_scope::set_w1(const float w1)
{
    m_builder.set_wind_w1(w1);
}

void Kit_mesh_builder::set_vertex_wind(const uint32_t vertex, const float w1, const float leaf_x)
{
    ERHE_VERIFY(vertex < m_wind_vertices.size());
    Kit_wind_vertex& wind_vertex = m_wind_vertices[vertex];
    wind_vertex.branch_origin.w = w1;
    wind_vertex.leaf.x          = leaf_x;
}

void Kit_mesh_builder::set_vertex_leaf_x(const uint32_t vertex, const float leaf_x)
{
    ERHE_VERIFY(vertex < m_positions.size());
    if (m_wind_vertices.size() < m_positions.size()) {
        m_wind_vertices.resize(m_positions.size()); // the level 0 vertices added before
    }
    m_wind_vertices[vertex].leaf.x = std::clamp(leaf_x, 0.0f, 1.0f);
}

void Kit_mesh_builder::set_leaf_x_by_distance(const uint32_t first, const glm::vec3& attachment, const float inner, const float tip_x)
{
    const uint32_t end = static_cast<uint32_t>(m_positions.size());
    ERHE_VERIFY(first < end);
    float nearest  = std::numeric_limits<float>::max();
    float farthest = 0.0f;
    for (uint32_t v = first; v < end; ++v) {
        const float distance = glm::length(m_positions[v] - attachment);
        nearest  = std::min(nearest, distance);
        farthest = std::max(farthest, distance);
    }
    const float start = nearest + std::max(inner, 0.0f);
    const float span  = farthest - start;
    for (uint32_t v = first; v < end; ++v) {
        const float share = (span > 0.0f) ? std::clamp((glm::length(m_positions[v] - attachment) - start) / span, 0.0f, 1.0f) : 0.0f;
        set_vertex_leaf_x(v, tip_x * share);
    }
}

void Kit_mesh_builder::set_leaf_x_by_height(const uint32_t first, const glm::vec3& attachment, const glm::vec3& up, const float inner, const float tip_x)
{
    const uint32_t end = static_cast<uint32_t>(m_positions.size());
    ERHE_VERIFY(first < end);
    const float start   = std::max(inner, 0.0f);
    float       highest = start;
    for (uint32_t v = first; v < end; ++v) {
        highest = std::max(highest, glm::dot(m_positions[v] - attachment, up));
    }
    const float span = highest - start;
    for (uint32_t v = first; v < end; ++v) {
        const float share = (span > 0.0f) ? std::clamp((glm::dot(m_positions[v] - attachment, up) - start) / span, 0.0f, 1.0f) : 0.0f;
        set_vertex_leaf_x(v, tip_x * share);
    }
}

void Kit_mesh_builder::set_vertex_wind_branch(const uint32_t vertex, const Kit_wind_branch& branch, const float w1)
{
    ERHE_VERIFY(!m_wind_branch.has_value());
    ERHE_VERIFY(vertex < m_positions.size());
    if (m_wind_vertices.size() < m_positions.size()) {
        m_wind_vertices.resize(m_positions.size()); // the level 0 vertices added before
    }
    const float leaf_x = m_wind_vertices[vertex].leaf.x; // a leaf coordinate stated before stays
    m_wind_vertices[vertex] = Kit_wind_vertex{
        .branch_origin = glm::vec4{branch.root, w1},
        .branch_axis   = glm::vec4{branch.tip - branch.root, branch.phase},
        .leaf          = glm::vec4{leaf_x, 0.0f, branch.flexibility, 0.0f}
    };
}

void Kit_mesh_builder::set_vertex_w1(const uint32_t vertex, const float w1)
{
    ERHE_VERIFY(m_wind_branch.has_value() && (vertex < m_wind_vertices.size()));
    m_wind_vertices[vertex].branch_origin.w = w1;
}

void Kit_mesh_builder::set_w1_by_end(const uint32_t first)
{
    ERHE_VERIFY(m_wind_branch.has_value());
    const glm::vec3 root = m_wind_branch->root;
    const glm::vec3 axis = m_wind_branch->tip - root;
    for (uint32_t v = first, end = static_cast<uint32_t>(m_positions.size()); v < end; ++v) {
        const bool at_tip = glm::dot(m_positions[v] - root, axis) > (0.5f * glm::dot(axis, axis));
        set_vertex_w1(v, at_tip ? 1.0f : 0.0f);
    }
}

auto Kit_mesh_builder::is_in_wind_branch() const -> bool
{
    return m_wind_branch.has_value();
}

void Kit_mesh_builder::set_wind_w1(const float w1)
{
    ERHE_VERIFY(m_wind_branch.has_value());
    m_wind_w1 = w1;
}

auto Kit_arc_length::get_share(const float t) const -> float
{
    const float total = m_cumulative.back();
    const float u     = std::clamp(t, 0.0f, 1.0f);
    if (!(total > 0.0f)) {
        return u;
    }
    const float       x     = u * static_cast<float>(c_samples);
    const std::size_t i     = std::min(static_cast<std::size_t>(x), static_cast<std::size_t>(c_samples - 1));
    const float       f     = x - static_cast<float>(i);
    const float       along = m_cumulative[i] + (f * (m_cumulative[i + 1] - m_cumulative[i]));
    return (u >= 1.0f) ? 1.0f : std::min(along / total, 1.0f);
}

void Kit_mesh_builder::set_slot(const uint32_t slot)
{
    m_slot = slot;
}

auto Kit_mesh_builder::get_slot() const -> uint32_t
{
    return m_slot;
}

auto c_str(const Kit_axis axis) -> const char*
{
    switch (axis) {
        case Kit_axis::x: return "x";
        case Kit_axis::y: return "y";
        case Kit_axis::z: return "z";
        default:          return "?";
    }
}

auto c_str(const Kit_box_map_mode mode) -> const char*
{
    switch (mode) {
        case Kit_box_map_mode::upright: return "upright";
        case Kit_box_map_mode::along:   return "along";
        case Kit_box_map_mode::longest: return "longest";
        case Kit_box_map_mode::fitted:  return "fitted";
        default:                        return "?";
    }
}

Kit_texture_scope::Kit_texture_scope(Kit_mesh_builder& builder)
    : m_builder {builder}
    , m_s_period{builder.m_s_period}
    , m_t_period{builder.m_t_period}
    , m_kind    {builder.m_texture_kind}
{
}

Kit_texture_scope::Kit_texture_scope(Kit_mesh_builder& builder, const float s_period, const Kit_texture_kind kind, const float t_period)
    : Kit_texture_scope{builder}
{
    ERHE_VERIFY((s_period >= 0.0f) && (t_period >= 0.0f));
    builder.m_s_period     = s_period;
    builder.m_t_period     = t_period;
    builder.m_texture_kind = kind;
}

Kit_texture_scope::~Kit_texture_scope() noexcept
{
    m_builder.m_s_period     = m_s_period;
    m_builder.m_t_period     = m_t_period;
    m_builder.m_texture_kind = m_kind;
}

void Kit_mesh_builder::set_vertex_param(const uint32_t vertex, const glm::vec2& param)
{
    ERHE_VERIFY(vertex < m_positions.size());
    if (m_vertex_params.size() < m_positions.size()) {
        m_vertex_params.resize(m_positions.size());
    }
    m_vertex_params[vertex] = param;
}

auto Kit_mesh_builder::get_corner_offset(const uint32_t facet) const -> std::size_t
{
    ERHE_VERIFY(facet <= m_facets.size());
    return (facet < m_facet_corner_offsets.size()) ? m_facet_corner_offsets[facet] : m_corner_params.size();
}

void Kit_mesh_builder::set_facet_params(const std::span<const glm::vec2> params)
{
    ERHE_VERIFY(!m_facets.empty() && (params.size() == m_facets.back().size()));
    const std::size_t first = m_facet_corner_offsets.back();
    for (std::size_t c = 0; c < params.size(); ++c) {
        m_corner_params[first + c] = params[c];
    }
}

namespace {

[[nodiscard]] auto get_facet_normal(const std::vector<glm::vec3>& positions, const std::vector<uint32_t>& corners) -> glm::vec3
{
    // From the first corner: an axis-aligned plane far from the origin gets its exact normal.
    const std::size_t count  = corners.size();
    const glm::vec3   origin = positions[corners.front()];
    glm::vec3 newell{0.0f};
    for (std::size_t c = 0; c < count; ++c) {
        const glm::vec3 p = positions[corners[c]] - origin;
        const glm::vec3 q = positions[corners[(c + 1) % count]] - origin;
        newell += glm::vec3{(p.y - q.y) * (p.z + q.z), (p.z - q.z) * (p.x + q.x), (p.x - q.x) * (p.y + q.y)};
    }
    const float newell_length = glm::length(newell);
    return (newell_length > 0.0f) ? (newell / newell_length) : glm::vec3{0.0f};
}

// The directions of u and v on a plane of normal n as flat faces: u level across up, v down the plane; u_dir x v_dir = -n.
void get_planar_directions(const glm::vec3& n, const Kit_texture_frame& frame, glm::vec3& u_dir, glm::vec3& v_dir)
{
    const glm::vec3 up            = glm::normalize(frame.up_axis);
    const glm::vec3 across        = glm::cross(up, n);
    const float     across_length = glm::length(across);
    if (across_length > 1.0e-4f) {
        u_dir = across / across_length;
    } else {
        // n along up: the frame's x axis, made perpendicular to n.
        const glm::vec3 x        = frame.x_axis - (n * glm::dot(frame.x_axis, n));
        const float     x_length = glm::length(x);
        u_dir = (x_length > 0.0f) ? (x / x_length) : glm::vec3{0.0f};
    }
    v_dir = glm::cross(u_dir, n);
}

// Facets whose unit normals have a dot above this are one plane to float noise (0.08 degrees).
constexpr float c_coplanar = 1.0f - 1.0e-6f;

[[nodiscard]] auto make_edge_key(const uint32_t a, const uint32_t b) -> uint64_t
{
    return (static_cast<uint64_t>(std::min(a, b)) << 32) | static_cast<uint64_t>(std::max(a, b));
}

} // anonymous namespace

void Kit_mesh_builder::map_planar(const uint32_t first_facet, const Kit_texture_frame& frame)
{
    std::size_t corner_offset = get_corner_offset(first_facet);
    glm::vec3   last_normal{0.0f}; // the last facet's: facets coplanar to float noise share its directions
    glm::vec3   u_dir{0.0f};
    glm::vec3   v_dir{0.0f};
    for (std::size_t f = first_facet, end = m_facets.size(); f < end; ++f) {
        const std::vector<uint32_t>& corners = m_facets[f];
        const std::size_t            count   = corners.size();
        const glm::vec3              normal  = get_facet_normal(m_positions, corners);
        if (glm::dot(normal, last_normal) < c_coplanar) {
            last_normal = normal;
            get_planar_directions(normal, frame, u_dir, v_dir);
        }
        for (std::size_t c = 0; c < count; ++c) {
            const glm::vec3 d = m_positions[corners[c]] - frame.origin;
            m_corner_params[corner_offset + c] = glm::vec2{glm::dot(d, u_dir), glm::dot(d, v_dir)};
        }
        m_facet_texture_kinds[f] = Kit_texture_kind::planar;
        m_facet_periods[f]       = glm::vec2{0.0f};
        corner_offset += count;
    }
}

void Kit_mesh_builder::map_facet(const uint32_t facet, const glm::vec3& normal, const Kit_texture_frame& frame, const Kit_texture_kind kind)
{
    glm::vec3 u_dir{0.0f};
    glm::vec3 v_dir{0.0f};
    get_planar_directions(normal, frame, u_dir, v_dir);
    const std::vector<uint32_t>& corners = m_facets[facet];
    const std::size_t            first   = m_facet_corner_offsets[facet];
    for (std::size_t c = 0, count = corners.size(); c < count; ++c) {
        const glm::vec3 d = m_positions[corners[c]] - frame.origin;
        m_corner_params[first + c] = glm::vec2{glm::dot(d, u_dir), glm::dot(d, v_dir)};
    }
    m_facet_texture_kinds[facet] = kind;
    m_facet_periods[facet]       = glm::vec2{0.0f};
}

void Kit_mesh_builder::map_faces(const uint32_t first_facet, const Kit_texture_frame& frame)
{
    const uint32_t end = static_cast<uint32_t>(m_facets.size());
    std::unordered_map<uint64_t, std::vector<uint32_t>> edge_facets;
    std::vector<glm::vec3>                              normals;
    for (uint32_t f = first_facet; f < end; ++f) {
        const std::vector<uint32_t>& corners = m_facets[f];
        for (std::size_t c = 0, count = corners.size(); c < count; ++c) {
            edge_facets[make_edge_key(corners[c], corners[(c + 1) % count])].push_back(f);
        }
        normals.push_back(get_facet_normal(m_positions, corners));
    }
    std::vector<bool>     is_mapped(normals.size(), false);
    std::vector<uint32_t> face;
    for (uint32_t first = first_facet; first < end; ++first) {
        if (is_mapped[first - first_facet]) {
            continue;
        }
        const glm::vec3 normal = normals[first - first_facet];
        is_mapped[first - first_facet] = true;
        face.assign(1, first);
        while (!face.empty()) {
            const uint32_t f = face.back();
            face.pop_back();
            map_facet(f, normal, frame, Kit_texture_kind::planar);
            const std::vector<uint32_t>& corners = m_facets[f];
            for (std::size_t c = 0, count = corners.size(); c < count; ++c) {
                for (const uint32_t neighbor : edge_facets[make_edge_key(corners[c], corners[(c + 1) % count])]) {
                    if (!is_mapped[neighbor - first_facet] && (glm::dot(normals[neighbor - first_facet], normal) >= c_coplanar)) {
                        is_mapped[neighbor - first_facet] = true;
                        face.push_back(neighbor);
                    }
                }
            }
        }
    }
}

void Kit_mesh_builder::map_projected_sides(const uint32_t first_facet, const Kit_texture_frame& frame)
{
    const glm::vec3 up = glm::normalize(frame.up_axis);
    const glm::vec3 x  = glm::normalize(frame.x_axis - (up * glm::dot(frame.x_axis, up)));
    const std::array<glm::vec3, 3> axes{x, up, glm::cross(x, up)};
    for (uint32_t f = first_facet, end = static_cast<uint32_t>(m_facets.size()); f < end; ++f) {
        const glm::vec3 normal = get_facet_normal(m_positions, m_facets[f]);
        glm::vec3 side     = axes[0];
        float     furthest = 0.0f;
        for (const glm::vec3& axis : axes) {
            const float along = glm::dot(normal, axis);
            if (std::abs(along) > (furthest + 1.0e-4f)) { // a facet between two sides goes to the first whatever its last bits
                furthest = std::abs(along);
                side     = (along > 0.0f) ? axis : -axis;
            }
        }
        map_facet(f, side, frame, Kit_texture_kind::metric);
    }
}

void Kit_mesh_builder::map_unrolled(const uint32_t first_facet, const Kit_texture_frame& frame)
{
    map_planar(first_facet, frame);
    glm::vec3 previous_u{0.0f};
    for (std::size_t f = first_facet, end = m_facets.size(); f < end; ++f) {
        const std::vector<uint32_t>& corners = m_facets[f];
        glm::vec3 u_dir{0.0f};
        glm::vec3 v_dir{0.0f};
        get_planar_directions(get_facet_normal(m_positions, corners), frame, u_dir, v_dir);
        const bool same_u = (glm::dot(u_dir, previous_u) > c_coplanar);
        previous_u = u_dir;
        if ((f == first_facet) || !same_u) {
            continue;
        }
        // The shared edge: two corners of this facet that are corners of the previous one.
        const std::vector<uint32_t>& previous      = m_facets[f - 1];
        const std::size_t            offset        = m_facet_corner_offsets[f];
        const std::size_t            prior_offset  = m_facet_corner_offsets[f - 1];
        std::array<std::size_t, 2>   here {};
        std::array<std::size_t, 2>   there{};
        std::size_t                  shared = 0;
        for (std::size_t c = 0; (c < corners.size()) && (shared < 2); ++c) {
            const std::vector<uint32_t>::const_iterator found = std::find(previous.begin(), previous.end(), corners[c]);
            if (found != previous.end()) {
                here [shared] = c;
                there[shared] = static_cast<std::size_t>(found - previous.begin());
                ++shared;
            }
        }
        if (shared < 2) {
            continue;
        }
        const glm::vec3 edge        = m_positions[corners[here[1]]] - m_positions[corners[here[0]]];
        const float     edge_length = glm::length(edge);
        if ((edge_length <= 0.0f) || (std::abs(glm::dot(edge / edge_length, u_dir)) < c_coplanar)) {
            continue;
        }
        const float shift = m_corner_params[prior_offset + there[0]]->y - m_corner_params[offset + here[0]]->y;
        for (std::size_t c = 0; c < corners.size(); ++c) {
            m_corner_params[offset + c]->y += shift;
        }
    }
}

void Kit_mesh_builder::map_first_edge(const uint32_t first_facet)
{
    for (std::size_t f = first_facet, end = m_facets.size(); f < end; ++f) {
        const std::vector<uint32_t>& corners = m_facets[f];
        const std::size_t            first   = m_facet_corner_offsets[f];
        const glm::vec3              start   = m_positions[corners[0]];
        const glm::vec3              u_dir   = glm::normalize(m_positions[corners[1]] - start);
        const glm::vec3              v_dir   = glm::cross(u_dir, get_facet_normal(m_positions, corners));
        const float                  v_last  = glm::dot(m_positions[corners.back()] - start, v_dir);
        for (std::size_t c = 0; c < corners.size(); ++c) {
            const glm::vec3 d = m_positions[corners[c]] - start;
            m_corner_params[first + c] = glm::vec2{glm::dot(d, u_dir), glm::dot(d, v_dir) - v_last};
        }
        m_facet_texture_kinds[f] = Kit_texture_kind::metric;
        m_facet_periods[f]       = glm::vec2{0.0f};
    }
}

void Kit_mesh_builder::map_projected(const uint32_t first_facet, const Kit_texture_frame& frame)
{
    const glm::vec3 u_dir     = glm::normalize(frame.x_axis);
    const glm::vec3 up        = frame.up_axis - (u_dir * glm::dot(frame.up_axis, u_dir));
    const float     up_length = glm::length(up);
    ERHE_VERIFY(up_length > 0.0f);
    const glm::vec3 v_dir  = -up / up_length;
    const glm::vec3 facing = glm::cross(u_dir, up / up_length); // cross(u_dir, v_dir) is -facing
    std::size_t corner_offset = get_corner_offset(first_facet);
    for (std::size_t f = first_facet, end = m_facets.size(); f < end; ++f) {
        const std::vector<uint32_t>& corners = m_facets[f];
        // A facet facing away from the projection would read mirrored.
        ERHE_VERIFY(glm::dot(get_facet_normal(m_positions, corners), facing) > 0.0f);
        for (std::size_t c = 0; c < corners.size(); ++c) {
            const glm::vec3 d = m_positions[corners[c]] - frame.origin;
            m_corner_params[corner_offset + c] = glm::vec2{glm::dot(d, u_dir), glm::dot(d, v_dir)};
        }
        m_facet_texture_kinds[f] = Kit_texture_kind::metric;
        m_facet_periods[f]       = glm::vec2{0.0f};
        corner_offset += corners.size();
    }
}

void Kit_mesh_builder::map_fitted(const uint32_t first_facet, const Kit_leaf_frame& frame, const std::span<const uint32_t> wall_facets, const std::optional<glm::vec3>& wall_origin)
{
    const glm::vec3 axis    = frame.attachment - frame.tip;
    const float     axis2   = glm::dot(axis, axis);
    const float     across2 = glm::dot(frame.across, frame.across);
    ERHE_VERIFY((axis2 > 0.0f) && (across2 > 0.0f));
    ERHE_VERIFY(std::is_sorted(wall_facets.begin(), wall_facets.end()) && (wall_facets.empty() || ((wall_facets.front() >= first_facet) && (wall_facets.back() < m_facets.size()))));
    const glm::vec3 upper = glm::normalize(glm::cross(axis, frame.across));
    // A wall facet maps as flat faces about the upper normal from the wall origin: u along the rim over the width, about the middle
    // (a rim about the axis stays inside the faces' u from 0 to 1 however many its sides), v across it over the length.
    const Kit_texture_frame wall_frame{.origin = wall_origin.value_or(frame.attachment), .x_axis = frame.across, .up_axis = upper};
    const float             width  = 2.0f * std::sqrt(across2);
    const float             length = std::sqrt(axis2);
    std::size_t             wall   = 0;
    glm::vec3               wall_normal{0.0f}; // the last wall's: facets coplanar to float noise share its directions
    glm::vec3               wall_u{0.0f};
    glm::vec3               wall_v{0.0f};
    std::size_t corner_offset = get_corner_offset(first_facet);
    for (std::size_t f = first_facet, end = m_facets.size(); f < end; ++f) {
        const std::vector<uint32_t>& corners = m_facets[f];
        const glm::vec3              normal  = get_facet_normal(m_positions, corners);
        if ((wall < wall_facets.size()) && (wall_facets[wall] == f)) {
            ++wall;
            if (glm::dot(normal, wall_normal) < c_coplanar) {
                wall_normal = normal;
                get_planar_directions(normal, wall_frame, wall_u, wall_v);
            }
            for (std::size_t c = 0; c < corners.size(); ++c) {
                const glm::vec3 d = m_positions[corners[c]] - wall_frame.origin;
                m_corner_params[corner_offset + c] = glm::vec2{0.5f + (glm::dot(d, wall_u) / width), glm::dot(d, wall_v) / length};
            }
        } else {
            // The underside reads u the other way, so both faces are unmirrored.
            const float side = (glm::dot(normal, upper) > 0.0f) ? 0.5f : -0.5f;
            for (std::size_t c = 0; c < corners.size(); ++c) {
                const glm::vec3 d = m_positions[corners[c]] - frame.tip;
                m_corner_params[corner_offset + c] = glm::vec2{0.5f + (side * glm::dot(d, frame.across) / across2), glm::dot(d, axis) / axis2};
            }
        }
        m_facet_texture_kinds[f] = Kit_texture_kind::fitted;
        m_facet_periods[f]       = glm::vec2{0.0f};
        corner_offset += corners.size();
    }
}

void Kit_mesh_builder::set_texture_kind(const Kit_texture_kind kind)
{
    m_texture_kind = kind;
}

auto Kit_mesh_builder::get_texture_kind() const -> Kit_texture_kind
{
    return m_texture_kind;
}

auto Kit_mesh_builder::get_facet_count() const -> uint32_t
{
    return static_cast<uint32_t>(m_facets.size());
}

void Kit_mesh_builder::add_facet_tag(const uint32_t first_facet, const uint32_t end_facet, const std::string_view name)
{
    ERHE_VERIFY((first_facet <= end_facet) && (end_facet <= m_facets.size()));
    const uint64_t mask = m_facet_tag_names.add(name);
    if ((mask == 0) || (first_facet == end_facet)) {
        return;
    }
    m_facet_tags.resize(std::max<std::size_t>(m_facet_tags.size(), end_facet), 0);
    for (uint32_t facet = first_facet; facet < end_facet; ++facet) {
        m_facet_tags[facet] |= mask;
    }
}

void Kit_mesh_builder::write_facet_tags(erhe::geometry::Geometry& geometry, const uint32_t first_facet) const
{
    const erhe::geometry::Facet_tag_remap remap = geometry.get_facet_tag_names().merge(m_facet_tag_names, erhe::geometry::get_used_facet_tags(m_facet_tags));
    if (m_facet_tags.empty()) {
        return;
    }
    const std::span<uint64_t> tags = erhe::geometry::edit_facet_tags(geometry.get_mesh()).subspan(first_facet);
    ERHE_VERIFY(tags.size() == m_facets.size());
    for (std::size_t facet = 0; facet < m_facet_tags.size(); ++facet) {
        tags[facet] = remap.apply(m_facet_tags[facet]);
    }
}

auto Kit_mesh_builder::begin_corner_params() -> std::size_t
{
    m_facet_slots.push_back(m_slot);
    m_facet_texture_kinds.push_back(m_texture_kind);
    m_facet_periods.push_back(glm::vec2{m_s_period, m_t_period});
    const std::size_t first = m_corner_params.size();
    m_facet_corner_offsets.push_back(first);
    m_corner_params.resize(first + m_facets.back().size());
    return first;
}

void Kit_mesh_builder::add_facet(const std::span<const uint32_t> corners, const std::span<const glm::vec2> params)
{
    ERHE_VERIFY(params.size() == corners.size());
    m_facets.emplace_back(corners.begin(), corners.end());
    const std::size_t first = begin_corner_params();
    std::ranges::copy(params, m_corner_params.begin() + static_cast<std::ptrdiff_t>(first));
}

void Kit_mesh_builder::finish_facet()
{
    const std::vector<uint32_t>& corners = m_facets.back();
    const std::size_t            first   = begin_corner_params();
    if (!m_vertex_params_read) {
        return;
    }
    for (const uint32_t vertex : corners) {
        if ((vertex >= m_vertex_params.size()) || !m_vertex_params[vertex].has_value()) {
            return; // a facet without coordinates keeps none
        }
    }
    const float s0     = m_vertex_params[corners.front()]->x;
    float       s_low  = s0;
    float       s_high = s0;
    for (std::size_t c = 0; c < corners.size(); ++c) {
        glm::vec2 param = m_vertex_params[corners[c]].value();
        if (m_s_period > 0.0f) {
            param.x -= m_s_period * std::round((param.x - s0) / m_s_period);
        }
        s_low  = std::min(s_low,  param.x);
        s_high = std::max(s_high, param.x);
        m_corner_params[first + c] = param;
    }
    // A facet spanning half the period or more cannot be unwrapped against one corner unambiguously.
    ERHE_VERIFY((m_s_period == 0.0f) || ((s_high - s_low) < (0.5f * m_s_period)));
}

void Kit_mesh_builder::add_triangle(const uint32_t a, const uint32_t b, const uint32_t c)
{
    m_facets.push_back({a, b, c});
    finish_facet();
}

void Kit_mesh_builder::add_quad(const uint32_t a, const uint32_t b, const uint32_t c, const uint32_t d)
{
    m_facets.push_back({a, b, c, d});
    finish_facet();
}

void Kit_mesh_builder::add_polygon(const std::span<const uint32_t> corners)
{
    m_facets.emplace_back(corners.begin(), corners.end());
    finish_facet();
}

void Kit_mesh_builder::add_box(const glm::vec3& lo, const glm::vec3& hi)
{
    const std::array<glm::vec3, 8> corners{{
        {lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {lo.x, hi.y, lo.z}, {lo.x, lo.y, hi.z},
        {hi.x, hi.y, lo.z}, {hi.x, lo.y, hi.z}, {lo.x, hi.y, hi.z}, {hi.x, hi.y, hi.z}
    }};
    add_box_corners(corners, Kit_frame{}, hi - lo, Kit_box_map{});
}

void Kit_mesh_builder::add_box(const Kit_frame& frame, const glm::vec3& lo, const glm::vec3& hi, const Kit_box_map& map)
{
    const std::array<glm::vec3, 8> corners{{
        frame.at(glm::vec3{lo.x, lo.y, lo.z}), frame.at(glm::vec3{hi.x, lo.y, lo.z}),
        frame.at(glm::vec3{lo.x, hi.y, lo.z}), frame.at(glm::vec3{lo.x, lo.y, hi.z}),
        frame.at(glm::vec3{hi.x, hi.y, lo.z}), frame.at(glm::vec3{hi.x, lo.y, hi.z}),
        frame.at(glm::vec3{lo.x, hi.y, hi.z}), frame.at(glm::vec3{hi.x, hi.y, hi.z})
    }};
    const glm::vec3 extent{
        glm::length(frame.x) * (hi.x - lo.x),
        glm::length(frame.y) * (hi.y - lo.y),
        glm::length(frame.z) * (hi.z - lo.z)
    };
    add_box_corners(corners, frame, extent, map);
}

void Kit_mesh_builder::add_box_corners(const std::array<glm::vec3, 8>& corners, const Kit_frame& frame, const glm::vec3& signed_extent, const Kit_box_map& map)
{
    const glm::vec3 extent = glm::abs(signed_extent);
    const uint32_t first_facet = get_facet_count();
    std::array<uint32_t, 8> v{};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        v[i] = add_vertex(corners[i]);
    }
    // Face k lies across axis k % 3.
    add_quad(v[1], v[4], v[7], v[5]); // +x
    add_quad(v[2], v[6], v[7], v[4]); // +y
    add_quad(v[3], v[5], v[7], v[6]); // +z
    add_quad(v[0], v[3], v[6], v[2]); // -x
    add_quad(v[0], v[1], v[5], v[3]); // -y
    add_quad(v[0], v[2], v[4], v[1]); // -z

    Kit_box_map_mode mode = map.mode;
    std::size_t      axis = static_cast<std::size_t>(map.axis);
    if (mode == Kit_box_map_mode::longest) {
        std::size_t longest = 0;
        for (std::size_t k = 1; k < 3; ++k) {
            if (extent[static_cast<glm::length_t>(k)] > extent[static_cast<glm::length_t>(longest)]) {
                longest = k;
            }
        }
        float next = 0.0f;
        for (std::size_t k = 0; k < 3; ++k) {
            if (k != longest) {
                next = std::max(next, extent[static_cast<glm::length_t>(k)]);
            }
        }
        const bool is_long = extent[static_cast<glm::length_t>(longest)] >= (map.longest_ratio * next);
        mode = is_long ? Kit_box_map_mode::along : Kit_box_map_mode::upright;
        axis = longest;
    }
    const Kit_texture_frame texture_frame = map.texture_frame.has_value()
        ? map.texture_frame.value()
        : Kit_texture_frame{.origin = frame.origin, .x_axis = frame.x, .up_axis = frame.y};
    const std::array<glm::vec3, 3> axes{frame.x, frame.y, frame.z};
    // From the frame: the corners of a thin face, rounded far from the origin, turn its normal and so its texture.
    std::array<glm::vec3, 3> normals{glm::cross(frame.y, frame.z), glm::cross(frame.z, frame.x), glm::cross(frame.x, frame.y)};
    for (std::size_t k = 0; k < 3; ++k) {
        const bool is_turned = (signed_extent[static_cast<glm::length_t>((k + 1) % 3)] < 0.0f) != (signed_extent[static_cast<glm::length_t>((k + 2) % 3)] < 0.0f);
        normals[k] = glm::normalize(is_turned ? -normals[k] : normals[k]);
    }
    const glm::vec3 along_dir   = glm::normalize(axes[axis]);
    const int       turns       = ((map.quarter_turns % 4) + 4) % 4;
    const bool      fitted      = (mode == Kit_box_map_mode::fitted);
    std::size_t     corner_base = get_corner_offset(first_facet);
    for (uint32_t f = first_facet; f < first_facet + 6; ++f) {
        const std::vector<uint32_t>& face = m_facets[f];
        const std::size_t            k    = f - first_facet;
        const glm::vec3              n    = (k < 3) ? normals[k] : -normals[k - 3];
        glm::vec3 u_dir{0.0f};
        glm::vec3 v_dir{0.0f};
        if ((mode == Kit_box_map_mode::along) && ((k % 3) != axis)) {
            u_dir = along_dir;
            v_dir = glm::normalize(glm::cross(along_dir, n));
            m_facet_texture_kinds[f] = Kit_texture_kind::metric;
            m_facet_periods[f]       = glm::vec2{0.0f};
        } else {
            get_planar_directions(n, texture_frame, u_dir, v_dir);
            m_facet_texture_kinds[f] = Kit_texture_kind::planar; // a fitted face is marked fitted below
            m_facet_periods[f]       = glm::vec2{0.0f};
        }
        std::array<glm::vec2, 4> params{};
        for (std::size_t c = 0; c < 4; ++c) {
            const glm::vec3 d = m_positions[face[c]] - texture_frame.origin;
            params[c] = glm::vec2{glm::dot(d, u_dir), glm::dot(d, v_dir)};
        }
        glm::vec2 center{0.0f};
        if (fitted) {
            glm::vec2 lo = params[0];
            glm::vec2 hi = params[0];
            for (const glm::vec2& p : params) {
                lo = glm::min(lo, p);
                hi = glm::max(hi, p);
            }
            const glm::vec2 size = glm::max(hi - lo, glm::vec2{1.0e-6f});
            for (glm::vec2& p : params) {
                p = (p - lo) / size;
            }
            center = glm::vec2{0.5f};
            m_facet_texture_kinds[f] = Kit_texture_kind::fitted;
            m_facet_periods[f]       = glm::vec2{0.0f};
        }
        for (glm::vec2& p : params) {
            for (int t = 0; t < turns; ++t) {
                const glm::vec2 d = p - center;
                p = center + glm::vec2{-d.y, d.x};
            }
            p += map.offset;
        }
        for (std::size_t c = 0; c < 4; ++c) {
            m_corner_params[corner_base + c] = params[c];
        }
        corner_base += 4;
    }
    // No map continues across a box's edge, so a sheared box stays crisp where its faces meet within the crease angle.
    add_hard_creases(first_facet);
}

void Kit_mesh_builder::add_strip(
    const std::span<const uint32_t> first,
    const std::span<const uint32_t> second,
    const Kit_strip_path            path,
    const Kit_strip_map             map
)
{
    const std::size_t count  = first.size();
    const bool        closed = (path == Kit_strip_path::closed);
    ERHE_VERIFY((count >= 2) && (second.size() == count));
    const std::size_t cell_count = closed ? count : (count - 1);
    const bool        ruled      = (map == Kit_strip_map::ruled);

    // Ruled: s along the first row (entry count: a closed row back at index 0), t of each ruling.
    std::vector<float> along;
    std::vector<float> ruling;
    if (ruled) {
        along.resize(count + 1, 0.0f);
        ruling.resize(count, 0.0f);
        for (std::size_t i = 0; i < count; ++i) {
            along[i + 1] = along[i] + glm::length(m_positions[first[(i + 1) % count]] - m_positions[first[i]]);
            ruling[i]    = glm::length(m_positions[second[i]] - m_positions[first[i]]);
        }
    }
    Kit_texture_scope texture_scope{*this};
    if (ruled) {
        set_texture_kind(Kit_texture_kind::metric);
    }
    m_vertex_params_read = (map != Kit_strip_map::none);
    for (std::size_t i = 0; i < cell_count; ++i) {
        const std::size_t j = (i + 1) % count;
        const uint32_t    a = first[i];
        const uint32_t    b = first[j];
        const uint32_t    c = second[j];
        const uint32_t    d = second[i];
        ERHE_VERIFY((a != b) || (c != d));
        const float     middle = ruled ? (0.5f * (along[i] + along[i + 1])) : 0.0f;
        const glm::vec2 pa{ruled ? along[i]     : 0.0f, ruled ? ruling[i] : 0.0f};
        const glm::vec2 pb{ruled ? along[i + 1] : 0.0f, ruled ? ruling[j] : 0.0f};
        const glm::vec2 pc{ruled ? along[i + 1] : 0.0f, 0.0f};
        const glm::vec2 pd{ruled ? along[i]     : 0.0f, 0.0f};
        if (a == b) {
            add_triangle(a, c, d);
            if (ruled) {
                const std::array<glm::vec2, 3> params{glm::vec2{middle, pa.y}, pc, pd};
                set_facet_params(params);
            }
        } else if (c == d) {
            add_triangle(a, b, c);
            if (ruled) {
                const std::array<glm::vec2, 3> params{pa, pb, glm::vec2{middle, 0.0f}};
                set_facet_params(params);
            }
        } else {
            add_quad(a, b, c, d);
            if (ruled) {
                const std::array<glm::vec2, 4> params{pa, pb, pc, pd};
                set_facet_params(params);
            }
        }
    }
    m_vertex_params_read = true;
}

void Kit_mesh_builder::add_mesh(const GEO::Mesh& mesh)
{
    const uint32_t base = static_cast<uint32_t>(m_positions.size());
    for (GEO::index_t v = 0, end = mesh.vertices.nb(); v < end; ++v) {
        const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, v);
        add_vertex(glm::vec3{p.x, p.y, p.z});
    }
    // Binding reads only, as the attribute is defined.
    GEO::AttributesManager& corner_attributes = const_cast<GEO::Mesh&>(mesh).facet_corners.attributes();
    std::optional<erhe::geometry::Attribute_present<GEO::vec2f>> source_texcoord;
    if (corner_attributes.is_defined(erhe::geometry::Attribute_descriptors::s_texcoord_0.present_name)) {
        source_texcoord.emplace(corner_attributes, erhe::geometry::Attribute_descriptors::s_texcoord_0);
    }
    const auto texcoord_of = [&mesh, &source_texcoord](const GEO::index_t f, const GEO::index_t c) -> glm::vec2 {
        const GEO::vec2f t = source_texcoord->get(mesh.facets.corner(f, c));
        return glm::vec2{t.x, t.y};
    };
    std::vector<uint32_t> facet;
    for (GEO::index_t f = 0, end = mesh.facets.nb(); f < end; ++f) {
        const GEO::index_t corner_count  = mesh.facets.nb_vertices(f);
        bool               has_texcoords = source_texcoord.has_value();
        for (GEO::index_t c = 0; has_texcoords && (c < corner_count); ++c) {
            has_texcoords = source_texcoord->has(mesh.facets.corner(f, c));
        }
        if (corner_count == 4) {
            const uint32_t a = base + mesh.facets.vertex(f, 0);
            const uint32_t b = base + mesh.facets.vertex(f, 1);
            const uint32_t c = base + mesh.facets.vertex(f, 2);
            const uint32_t d = base + mesh.facets.vertex(f, 3);
            add_triangle(a, b, c);
            if (has_texcoords) {
                const std::array<glm::vec2, 3> abc{texcoord_of(f, 0), texcoord_of(f, 1), texcoord_of(f, 2)};
                set_facet_params(abc);
            }
            add_triangle(a, c, d);
            if (has_texcoords) {
                const std::array<glm::vec2, 3> acd{texcoord_of(f, 0), texcoord_of(f, 2), texcoord_of(f, 3)};
                set_facet_params(acd);
            }
            continue;
        }
        facet.clear();
        for (GEO::index_t c = 0; c < corner_count; ++c) {
            facet.push_back(base + mesh.facets.vertex(f, c));
        }
        add_polygon(facet);
        if (has_texcoords) {
            const std::size_t first = m_facet_corner_offsets.back();
            for (GEO::index_t c = 0; c < corner_count; ++c) {
                m_corner_params[first + c] = texcoord_of(f, c);
            }
        }
    }
}

void Kit_mesh_builder::add_mesh(const Kit_mesh_copy& mesh, const Kit_frame& frame)
{
    const uint32_t base        = static_cast<uint32_t>(m_positions.size());
    const uint32_t first_facet = get_facet_count();
    const uint32_t saved_slot  = m_slot;
    for (const glm::vec3& position : mesh.positions) {
        add_vertex(frame.at(position));
    }
    if (!mesh.wind_vertices.empty()) {
        ERHE_VERIFY(!is_in_wind_branch() || !mesh.has_wind_branch());
        m_wind_vertices.resize(m_positions.size()); // the level 0 vertices added before
        for (std::size_t v = 0; v < mesh.wind_vertices.size(); ++v) {
            Kit_wind_vertex vertex = mesh.wind_vertices[v];
            if (is_in_wind_branch()) {
                m_wind_vertices[base + v].leaf.x = vertex.leaf.x;
                continue;
            }
            const glm::vec3 root{vertex.branch_origin};
            const glm::vec3 axis{vertex.branch_axis};
            if (axis != glm::vec3{0.0f}) { // level 0 has no place
                vertex.branch_origin = glm::vec4{frame.at(root), vertex.branch_origin.w};
                vertex.branch_axis   = glm::vec4{(axis.x * frame.x) + (axis.y * frame.y) + (axis.z * frame.z), vertex.branch_axis.w};
            }
            m_wind_vertices[base + v] = vertex;
        }
    }
    // A normal goes by the cofactors of the frame, which may stretch.
    const glm::mat3 normal_matrix{glm::cross(frame.y, frame.z), glm::cross(frame.z, frame.x), glm::cross(frame.x, frame.y)};
    std::vector<uint32_t> facet;
    for (std::size_t f = 0, end = mesh.get_facet_count(); f < end; ++f) {
        facet.clear();
        for (uint32_t c = mesh.first_corners[f]; c < mesh.first_corners[f + 1]; ++c) {
            facet.push_back(base + mesh.corner_vertices[c]);
        }
        if (!mesh.facet_slots.empty()) {
            m_slot = mesh.facet_slots[f];
        }
        add_polygon(facet);
        const bool        is_fitted = (mesh.facet_texture_kinds[f] == Kit_texture_kind::fitted);
        const float       metres    = is_fitted ? 1.0f : c_kit_metres_per_tile;
        const std::size_t first     = m_facet_corner_offsets.back();
        m_facet_texture_kinds.back() = mesh.facet_texture_kinds[f];
        m_facet_periods      .back() = metres * mesh.facet_periods[f];
        for (std::size_t c = 0; c < facet.size(); ++c) {
            const std::size_t               corner   = mesh.first_corners[f] + c;
            const std::optional<glm::vec2>& texcoord = mesh.corner_texcoords[corner];
            m_corner_params[first + c] = texcoord.has_value() ? std::optional<glm::vec2>{metres * texcoord.value()} : std::nullopt;
            if (!mesh.corner_normals.empty() && mesh.corner_normals[corner].has_value()) {
                m_corner_normals.resize(m_corner_params.size());
                m_corner_normals[first + c] = glm::normalize(normal_matrix * mesh.corner_normals[corner].value());
            }
        }
    }
    m_slot = saved_slot;
    const erhe::geometry::Facet_tag_remap tag_remap = m_facet_tag_names.merge(mesh.facet_tag_names, erhe::geometry::get_used_facet_tags(mesh.facet_tags));
    if (!mesh.facet_tags.empty()) {
        m_facet_tags.resize(first_facet, 0);
        for (const uint64_t tags : mesh.facet_tags) {
            m_facet_tags.push_back(tag_remap.apply(tags));
        }
    }
    if (mesh.edges == Kit_mesh_edges::hard) {
        add_hard_creases(first_facet);
    }
}

void Kit_mesh_builder::add_beam(const glm::vec3& a, const glm::vec3& b, const float width, const float height)
{
    ERHE_VERIFY(glm::length(b - a) > 0.0f); // a beam has a length
    const glm::vec3 direction = glm::normalize(b - a);
    const glm::vec3 reference = (std::abs(direction.y) > 0.99f) ? glm::vec3{0.0f, 0.0f, -1.0f} : glm::vec3{0.0f, 1.0f, 0.0f};
    const glm::vec3 side      = (0.5f * width)  * glm::normalize(glm::cross(direction, reference));
    const glm::vec3 up        = (0.5f * height) * glm::normalize(glm::cross(side, direction));
    // (axis, up, side) is right-handed like (x, y, z), so the corners and quads follow add_box().
    const std::array<glm::vec3, 8> corners{
        a - up - side, b - up - side, a + up - side, a - up + side,
        b + up - side, b - up + side, a + up + side, b + up + side
    };
    const Kit_frame frame{.origin = a, .x = b - a, .y = glm::normalize(up), .z = glm::normalize(side)};
    add_box_corners(corners, frame, glm::vec3{glm::length(b - a), height, width}, Kit_box_map{.mode = Kit_box_map_mode::along, .axis = Kit_axis::x});
}

void Kit_mesh_builder::add_band(
    const std::span<const uint32_t> first,
    const std::span<const float>    first_keys,
    const std::span<const uint32_t> second,
    const std::span<const float>    second_keys,
    const Kit_strip_map             map
)
{
    ERHE_VERIFY(map != Kit_strip_map::ruled);
    m_vertex_params_read = (map != Kit_strip_map::none);
    visit_kit_band(
        first_keys, second_keys,
        [this, first, second](const std::size_t i, const std::size_t j) { add_triangle(first[i], first[i + 1], second[j]); },
        [this, first, second](const std::size_t i, const std::size_t j) { add_triangle(first[i], second[j + 1], second[j]); }
    );
    m_vertex_params_read = true;
}

auto get_kit_corner_angle(const glm::vec3& previous, const glm::vec3& corner, const glm::vec3& next) -> float
{
    const glm::vec3 a       = previous - corner;
    const glm::vec3 b       = next - corner;
    const float     lengths = glm::length(a) * glm::length(b);
    return (lengths > 0.0f) ? std::acos(std::clamp(glm::dot(a, b) / lengths, -1.0f, 1.0f)) : 0.0f;
}

namespace {

[[nodiscard]] auto make_directed_key(const uint32_t from, const uint32_t to) -> uint64_t
{
    return (static_cast<uint64_t>(from) << 32) | static_cast<uint64_t>(to);
}

} // anonymous namespace

Kit_mesh_builder::Kit_mesh_builder(const float crease_degrees)
    : m_crease_degrees{crease_degrees}
{
}

auto Kit_mesh_builder::get_crease_degrees() const -> float
{
    return m_crease_degrees;
}

void Kit_mesh_builder::add_hard_edge(const uint32_t a, const uint32_t b)
{
    ERHE_VERIFY(a != b);
    m_hard_edges.push_back(make_edge_key(a, b));
}

void Kit_mesh_builder::place_from(const uint32_t first, const Kit_frame& frame, const Kit_branch_w1 w1)
{
    for (std::size_t v = first; v < m_positions.size(); ++v) {
        m_positions[v] = frame.at(m_positions[v]);
        if (is_in_wind_branch() && (w1 == Kit_branch_w1::from_scope)) {
            m_wind_vertices[v].branch_origin.w = make_wind_vertex(m_positions[v]).branch_origin.w;
        }
    }
}

void Kit_mesh_builder::set_smooth_from(const uint32_t first)
{
    ERHE_VERIFY(first <= m_positions.size());
    m_smooth_ranges.push_back(std::array<uint32_t, 2>{first, static_cast<uint32_t>(m_positions.size())});
}

void Kit_mesh_builder::add_hard_loop(const uint32_t first, const uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i) {
        add_hard_edge(first + i, first + ((i + 1) % count));
    }
}

auto Kit_mesh_builder::has_smooth_edge(const uint32_t first, const uint32_t count, const Kit_strip_path path, const uint32_t first_facet) const -> bool
{
    const uint32_t edge_count = (path == Kit_strip_path::closed) ? count : (count - 1);
    std::vector<uint64_t> keys;
    keys.reserve(edge_count);
    for (uint32_t i = 0; i < edge_count; ++i) {
        keys.push_back(make_edge_key(first + i, first + ((i + 1) % count)));
    }
    std::sort(keys.begin(), keys.end());
    std::vector<std::array<uint32_t, 2>> facets(keys.size(), std::array<uint32_t, 2>{UINT32_MAX, UINT32_MAX});
    for (std::size_t f = first_facet, end = m_facets.size(); f < end; ++f) {
        const std::vector<uint32_t>& corners = m_facets[f];
        for (std::size_t c = 0, corner_count = corners.size(); c < corner_count; ++c) {
            const uint64_t key = make_edge_key(corners[c], corners[(c + 1) % corner_count]);
            const std::vector<uint64_t>::const_iterator found = std::lower_bound(keys.begin(), keys.end(), key);
            if ((found == keys.end()) || (*found != key)) {
                continue;
            }
            std::array<uint32_t, 2>& pair = facets[static_cast<std::size_t>(found - keys.begin())];
            pair[(pair[0] == UINT32_MAX) ? 0 : 1] = static_cast<uint32_t>(f);
        }
    }
    const float cos_limit = std::cos(glm::radians(m_crease_degrees));
    for (const std::array<uint32_t, 2>& pair : facets) {
        if ((pair[1] != UINT32_MAX) && (glm::dot(get_facet_normal(m_positions, m_facets[pair[0]]), get_facet_normal(m_positions, m_facets[pair[1]])) >= cos_limit)) {
            return true;
        }
    }
    return false;
}

void Kit_mesh_builder::add_hard_edges_by_angle(const uint32_t first_facet, const float crease_degrees)
{
    if (m_hard_edges.empty()) {
        return; // none to reach
    }
    // The sharp edges used by two facets of the range.
    std::unordered_map<uint64_t, std::vector<uint32_t>> edge_facets;
    for (std::size_t f = first_facet, end = m_facets.size(); f < end; ++f) {
        const std::vector<uint32_t>& corners = m_facets[f];
        for (std::size_t c = 0, count = corners.size(); c < count; ++c) {
            edge_facets[make_edge_key(corners[c], corners[(c + 1) % count])].push_back(static_cast<uint32_t>(f));
        }
    }
    const float           cos_limit = std::cos(glm::radians(crease_degrees));
    std::vector<uint64_t> sharp;
    for (const auto& [key, facets] : edge_facets) {
        if ((facets.size() == 2) && (glm::dot(get_facet_normal(m_positions, m_facets[facets[0]]), get_facet_normal(m_positions, m_facets[facets[1]])) < cos_limit)) {
            sharp.push_back(key);
        }
    }
    std::sort(sharp.begin(), sharp.end());
    std::vector<bool> reached(m_positions.size(), false);
    for (const uint64_t key : m_hard_edges) {
        reached[static_cast<std::size_t>(key >> 32)]         = true;
        reached[static_cast<std::size_t>(key & 0xffffffffu)] = true;
    }
    std::vector<bool> named(sharp.size(), false);
    for (bool grew = true; grew; ) {
        grew = false;
        for (std::size_t e = 0; e < sharp.size(); ++e) {
            const uint32_t a = static_cast<uint32_t>(sharp[e] >> 32);
            const uint32_t b = static_cast<uint32_t>(sharp[e] & 0xffffffffu);
            if (named[e] || (!reached[a] && !reached[b])) {
                continue;
            }
            named[e]   = true;
            reached[a] = true;
            reached[b] = true;
            grew       = true;
            add_hard_edge(a, b);
        }
    }
}

void Kit_mesh_builder::add_hard_creases(const uint32_t first_facet, const Kit_crease_rim rim)
{
    std::unordered_map<uint64_t, std::vector<uint32_t>> edge_facets;
    for (std::size_t f = first_facet, end = m_facets.size(); f < end; ++f) {
        const std::vector<uint32_t>& corners = m_facets[f];
        for (std::size_t c = 0, count = corners.size(); c < count; ++c) {
            edge_facets[make_edge_key(corners[c], corners[(c + 1) % count])].push_back(static_cast<uint32_t>(f));
        }
    }
    std::vector<uint64_t> creases;
    for (const auto& [key, facets] : edge_facets) {
        if ((facets.size() == 1) && (rim == Kit_crease_rim::hard)) {
            creases.push_back(key);
        } else if ((facets.size() == 2) && (glm::dot(get_facet_normal(m_positions, m_facets[facets[0]]), get_facet_normal(m_positions, m_facets[facets[1]])) < c_coplanar)) {
            creases.push_back(key);
        }
    }
    std::sort(creases.begin(), creases.end()); // one order whatever the hash map's
    for (const uint64_t key : creases) {
        add_hard_edge(static_cast<uint32_t>(key >> 32), static_cast<uint32_t>(key & 0xffffffffu));
    }
}

void Kit_mesh_builder::split_at_doubled_corner(const std::size_t facet)
{
    std::vector<uint32_t>& corners = m_facets[facet];
    const std::size_t      count   = corners.size();
    for (std::size_t length = 2; (length + 2) <= count; ++length) { // the shortest loop first: it has no doubled corner
        for (std::size_t i = 0; (i + length) < count; ++i) {
            const auto is_other = [doubled = corners[i]](const uint32_t corner) { return corner != doubled; };
            const auto begin    = corners.begin() + static_cast<std::ptrdiff_t>(i);
            const auto end      = begin + static_cast<std::ptrdiff_t>(length);
            if (is_other(*end) || std::none_of(begin, end, is_other) || (std::none_of(corners.begin(), begin, is_other) && std::none_of(end, corners.end(), is_other))) {
                continue; // corners that are one with the one beside them are none of a loop
            }
            // The loop from i on is a facet of its own; here its corners become the one it hangs on, which then goes.
            const std::size_t     first = m_facet_corner_offsets[facet];
            std::vector<uint32_t> loop{begin, end};
            m_facet_corner_offsets.push_back(m_corner_params.size());
            for (std::size_t c = i; c < (i + length); ++c) {
                const std::optional<glm::vec2> param = m_corner_params[first + c];
                m_corner_params.push_back(param);
                if (((first + c) < m_corner_normals.size()) && m_corner_normals[first + c].has_value()) {
                    const glm::vec3 normal = m_corner_normals[first + c].value();
                    m_corner_normals.resize(m_corner_params.size());
                    m_corner_normals.back() = normal;
                }
                corners[c] = corners[i + length];
            }
            m_facet_slots        .push_back(m_facet_slots[facet]);
            m_facet_texture_kinds.push_back(m_facet_texture_kinds[facet]);
            m_facet_periods      .push_back(m_facet_periods[facet]);
            if ((facet < m_facet_tags.size()) && (m_facet_tags[facet] != 0)) {
                const uint64_t tags = m_facet_tags[facet];
                m_facet_tags.resize(m_facet_slots.size(), 0);
                m_facet_tags.back() = tags;
            }
            m_facets             .push_back(std::move(loop)); // corners is no longer valid
            split_at_doubled_corner(facet);
            return;
        }
    }
}

void Kit_mesh_builder::weld_from(const uint32_t first_vertex, const uint32_t first_facet)
{
    ERHE_VERIFY((first_vertex <= m_positions.size()) && (first_facet <= m_facets.size()));
    const uint32_t vertex_end = static_cast<uint32_t>(m_positions.size());
    if (first_vertex == vertex_end) {
        return;
    }
    glm::vec3 lo = m_positions[first_vertex];
    glm::vec3 hi = lo;
    for (uint32_t v = first_vertex; v < vertex_end; ++v) {
        lo = glm::min(lo, m_positions[v]);
        hi = glm::max(hi, m_positions[v]);
    }
    const float extent   = std::max({1.0f, hi.x - lo.x, hi.y - lo.y, hi.z - lo.z}); // as check_kit_mesh() has it
    const float distance = c_kit_near_miss_distance * extent;

    // The first vertex of each place, found in a grid of cells of twice the distance: near vertices are in one cell or in
    // two neighbors. A cell's number has 21 bits for each of x, y and z from 1 on, so that the neighbors along z are the next numbers.
    class Placed_vertex
    {
    public:
        uint64_t cell  {0};
        uint32_t vertex{0};
    };
    static constexpr double c_last_cell = static_cast<double>((1u << 21) - 2);
    const double            cell_size   = 2.0 * static_cast<double>(distance);
    const auto              get_cell    = [cell_size](const float value, const float low) -> uint64_t {
        const double cell = 1.0 + std::floor((static_cast<double>(value) - static_cast<double>(low)) / cell_size);
        return (cell >= 1.0) ? static_cast<uint64_t>(std::min(cell, c_last_cell)) : uint64_t{1};
    };
    std::vector<Placed_vertex> placed;
    placed.reserve(vertex_end - first_vertex);
    for (uint32_t v = first_vertex; v < vertex_end; ++v) {
        const glm::vec3& p = m_positions[v];
        placed.push_back(Placed_vertex{.cell = (get_cell(p.x, lo.x) << 42) | (get_cell(p.y, lo.y) << 21) | get_cell(p.z, lo.z), .vertex = v});
    }
    std::sort(placed.begin(), placed.end(), [](const Placed_vertex& a, const Placed_vertex& b) {
        return (a.cell != b.cell) ? (a.cell < b.cell) : (a.vertex < b.vertex);
    });
    std::vector<uint32_t> first_of(placed.size());
    std::iota(first_of.begin(), first_of.end(), first_vertex);
    const auto find_first = [&first_of, first_vertex](uint32_t vertex) {
        while (first_of[vertex - first_vertex] != vertex) {
            vertex = first_of[vertex - first_vertex];
        }
        return vertex;
    };
    const auto join_if_near = [this, distance, first_vertex, &first_of, &find_first](const uint32_t u, const uint32_t v) {
        if (glm::distance(m_positions[u], m_positions[v]) <= distance) {
            const uint32_t a = find_first(u);
            const uint32_t b = find_first(v);
            first_of[std::max(a, b) - first_vertex] = std::min(a, b);
        }
    };
    // Each pair once: the rest of the own cell and the next one along z, then the later rows of three cells along z.
    constexpr uint64_t                     c_y = uint64_t{1} << 21;
    constexpr uint64_t                     c_x = uint64_t{1} << 42;
    constexpr std::array<uint64_t, 4>      c_rows{c_y - 1, c_x - c_y - 1, c_x - 1, c_x + c_y - 1};
    std::array<std::size_t, c_rows.size()> row_begin{}; // rises with the cells, so all searches together are one pass
    for (std::size_t i = 0; i < placed.size(); ++i) {
        const Placed_vertex& own = placed[i];
        for (std::size_t j = i + 1; (j < placed.size()) && (placed[j].cell <= (own.cell + 1)); ++j) {
            join_if_near(own.vertex, placed[j].vertex);
        }
        for (std::size_t r = 0; r < c_rows.size(); ++r) {
            const uint64_t row = own.cell + c_rows[r];
            while ((row_begin[r] < placed.size()) && (placed[row_begin[r]].cell < row)) {
                ++row_begin[r];
            }
            for (std::size_t j = row_begin[r]; (j < placed.size()) && (placed[j].cell <= (row + 2)); ++j) {
                join_if_near(own.vertex, placed[j].vertex);
            }
        }
    }

    // The vertices that stay move down, in their order.
    std::vector<uint32_t> new_vertex(placed.size());
    const std::size_t     param_count = m_vertex_params.size();
    const std::size_t     wind_count  = m_wind_vertices.size();
    uint32_t              kept        = first_vertex;
    for (uint32_t v = first_vertex; v < vertex_end; ++v) {
        const uint32_t first = find_first(v);
        if (first != v) {
            new_vertex[v - first_vertex] = new_vertex[first - first_vertex];
            continue;
        }
        m_positions[kept] = m_positions[v];
        if (v < param_count) {
            m_vertex_params[kept] = m_vertex_params[v];
        }
        if (v < wind_count) {
            m_wind_vertices[kept] = m_wind_vertices[v];
        }
        new_vertex[v - first_vertex] = kept++;
    }
    if (kept == vertex_end) {
        return;
    }
    const auto get_new = [&new_vertex, first_vertex](const uint32_t vertex) {
        return (vertex < first_vertex) ? vertex : new_vertex[vertex - first_vertex];
    };
    m_positions.resize(kept);
    m_vertex_params.resize(std::min<std::size_t>(param_count, kept));
    m_wind_vertices.resize(std::min<std::size_t>(wind_count, kept));
    for (std::array<uint32_t, 2>& range : m_smooth_ranges) {
        for (uint32_t& vertex : range) { // the first that stays of those from it on
            while ((vertex > first_vertex) && (vertex < vertex_end) && (find_first(vertex) != vertex)) {
                ++vertex;
            }
            vertex = (vertex < vertex_end) ? get_new(vertex) : kept;
        }
    }
    std::vector<uint64_t> hard_edges;
    hard_edges.reserve(m_hard_edges.size());
    for (const uint64_t key : m_hard_edges) {
        const uint32_t a = get_new(static_cast<uint32_t>(key >> 32));
        const uint32_t b = get_new(static_cast<uint32_t>(key & 0xffffffffu));
        if (a != b) {
            hard_edges.push_back(make_edge_key(a, b));
        }
    }
    m_hard_edges = std::move(hard_edges);

    for (std::size_t f = first_facet, end = m_facets.size(); f < end; ++f) {
        for (uint32_t& corner : m_facets[f]) {
            corner = get_new(corner);
        }
        split_at_doubled_corner(f);
    }

    // A corner that joins the one before it goes, and a facet left with fewer than three.
    const std::size_t normal_count = m_corner_normals.size();
    std::size_t       new_facet    = first_facet;
    std::size_t       new_corner   = get_corner_offset(first_facet);
    for (std::size_t f = first_facet, end = m_facets.size(); f < end; ++f) {
        std::vector<uint32_t>& corners      = m_facets[f];
        const std::size_t      first_corner = m_facet_corner_offsets[f];
        const std::size_t      corner_begin = new_corner;
        std::size_t            count        = 0;
        for (std::size_t c = 0, corner_count = corners.size(); c < corner_count; ++c) {
            if ((count > 0) && (corners[c] == corners[count - 1])) {
                continue;
            }
            corners[count] = corners[c];
            m_corner_params[corner_begin + count] = m_corner_params[first_corner + c];
            if ((corner_begin + count) < normal_count) {
                m_corner_normals[corner_begin + count] = ((first_corner + c) < normal_count) ? m_corner_normals[first_corner + c] : std::nullopt;
            }
            ++count;
        }
        while ((count > 1) && (corners[count - 1] == corners[0])) {
            --count;
        }
        if (count < 3) {
            continue;
        }
        corners.resize(count);
        if (new_facet != f) {
            m_facets[new_facet] = std::move(corners);
        }
        m_facet_slots         [new_facet] = m_facet_slots[f];
        m_facet_texture_kinds [new_facet] = m_facet_texture_kinds[f];
        m_facet_periods       [new_facet] = m_facet_periods[f];
        if (new_facet < m_facet_tags.size()) {
            m_facet_tags[new_facet] = (f < m_facet_tags.size()) ? m_facet_tags[f] : uint64_t{0};
        }
        m_facet_corner_offsets[new_facet] = corner_begin;
        new_corner = corner_begin + count;
        ++new_facet;
    }
    m_facets              .resize(new_facet);
    m_facet_slots         .resize(new_facet);
    m_facet_texture_kinds .resize(new_facet);
    m_facet_periods       .resize(new_facet);
    m_facet_tags          .resize(std::min(m_facet_tags.size(), new_facet));
    m_facet_corner_offsets.resize(new_facet);
    m_corner_params       .resize(new_corner);
    m_corner_normals      .resize(std::min(normal_count, new_corner));
}

void Kit_mesh_builder::write(GEO::Mesh& mesh) const
{
    const GEO::index_t first_facet  = mesh.facets.nb();
    const GEO::index_t first_vertex = mesh.vertices.create_vertices(static_cast<GEO::index_t>(m_positions.size()));
    for (std::size_t i = 0, end = m_positions.size(); i < end; ++i) {
        const glm::vec3& p = m_positions[i];
        erhe::geometry::set_pointf(mesh.vertices, first_vertex + static_cast<GEO::index_t>(i), GEO::vec3f{p.x, p.y, p.z});
    }
    if (!m_wind_vertices.empty()) {
        GEO::AttributesManager& vertex_attributes = mesh.vertices.attributes();
        erhe::geometry::Attribute_present<GEO::vec4f> branch_origin{vertex_attributes, erhe::geometry::Attribute_descriptors::s_wind_branch_origin};
        erhe::geometry::Attribute_present<GEO::vec4f> branch_axis  {vertex_attributes, erhe::geometry::Attribute_descriptors::s_wind_branch_axis};
        erhe::geometry::Attribute_present<GEO::vec4f> leaf         {vertex_attributes, erhe::geometry::Attribute_descriptors::s_wind_leaf};
        for (std::size_t i = 0, end = m_positions.size(); i < end; ++i) {
            const Kit_wind_vertex   wind_vertex = (i < m_wind_vertices.size()) ? m_wind_vertices[i] : Kit_wind_vertex{};
            const GEO::index_t      vertex      = first_vertex + static_cast<GEO::index_t>(i);
            const glm::vec4&        o           = wind_vertex.branch_origin;
            const glm::vec4&        a           = wind_vertex.branch_axis;
            const glm::vec4&        l           = wind_vertex.leaf;
            branch_origin.set(vertex, GEO::vec4f{o.x, o.y, o.z, o.w});
            branch_axis  .set(vertex, GEO::vec4f{a.x, a.y, a.z, a.w});
            leaf         .set(vertex, GEO::vec4f{l.x, l.y, l.z, l.w});
        }
    }
    GEO::Attribute<GEO::index_t> slots        {mesh.facets.attributes(), c_kit_slot_attribute};
    GEO::Attribute<GEO::index_t> texture_kinds{mesh.facets.attributes(), c_kit_texture_kind_attribute};
    GEO::Attribute<GEO::vec2f>   periods      {mesh.facets.attributes(), c_kit_texture_period_attribute};
    // The attribute exists only when some corner has coordinates.
    std::optional<erhe::geometry::Attribute_present<GEO::vec2f>> corner_texcoord;
    if (std::any_of(m_corner_params.begin(), m_corner_params.end(), [](const std::optional<glm::vec2>& param) { return param.has_value(); })) {
        corner_texcoord.emplace(mesh.facet_corners.attributes(), erhe::geometry::Attribute_descriptors::s_texcoord_0);
    }
    // Facets are made in runs of equal corner count: one resize of the mesh's attribute stores per run, not per facet.
    std::size_t i             = 0;
    std::size_t corner_offset = 0;
    while (i < m_facets.size()) {
        const std::size_t corner_count = m_facets[i].size();
        std::size_t       run_end      = i + 1;
        while ((run_end < m_facets.size()) && (m_facets[run_end].size() == corner_count)) {
            ++run_end;
        }
        const GEO::index_t first = mesh.facets.create_facets(static_cast<GEO::index_t>(run_end - i), static_cast<GEO::index_t>(corner_count));
        for (std::size_t j = i; j < run_end; ++j) {
            const GEO::index_t f = first + static_cast<GEO::index_t>(j - i);
            for (std::size_t c = 0; c < corner_count; ++c) {
                mesh.facets.set_vertex(f, static_cast<GEO::index_t>(c), first_vertex + static_cast<GEO::index_t>(m_facets[j][c]));
                const std::optional<glm::vec2>& param = m_corner_params[corner_offset + c];
                if (param.has_value()) {
                    const glm::vec2 t = (m_facet_texture_kinds[j] != Kit_texture_kind::fitted) ? (param.value() / c_kit_metres_per_tile) : param.value();
                    corner_texcoord->set(mesh.facets.corner(f, static_cast<GEO::index_t>(c)), GEO::vec2f{t.x, t.y});
                }
            }
            corner_offset += corner_count;
            slots[f]         = static_cast<GEO::index_t>(m_facet_slots[j]);
            texture_kinds[f] = static_cast<GEO::index_t>(m_facet_texture_kinds[j]);
            const glm::vec2 period = (m_facet_texture_kinds[j] != Kit_texture_kind::fitted) ? (m_facet_periods[j] / c_kit_metres_per_tile) : m_facet_periods[j];
            periods[f]       = GEO::vec2f{period.x, period.y};
        }
        i = run_end;
    }
    if (m_hard_edges.empty() && m_smooth_ranges.empty() && m_corner_normals.empty()) {
        return;
    }

    // Corner normals around the vertices of the hard edges and the smooth vertices: each corner averages, weighted by
    // their angles at the vertex, the facets reached by walking around the vertex both ways from its own facet up to a
    // hard edge. They are summed in facet order, so all corners of the group get the same bits.
    std::vector<uint64_t> hard_edges = m_hard_edges;
    std::sort(hard_edges.begin(), hard_edges.end());
    const auto is_hard = [&hard_edges](const uint32_t a, const uint32_t b) -> bool {
        return std::binary_search(hard_edges.begin(), hard_edges.end(), make_edge_key(a, b));
    };
    std::vector<bool> builder_shaded(m_positions.size(), false);
    for (const uint64_t key : hard_edges) {
        builder_shaded[static_cast<std::size_t>(key >> 32)]         = true;
        builder_shaded[static_cast<std::size_t>(key & 0xffffffffu)] = true;
    }
    for (const std::array<uint32_t, 2>& range : m_smooth_ranges) {
        for (uint32_t v = range[0]; v < range[1]; ++v) {
            builder_shaded[v] = true;
        }
    }
    const auto local_corner_of = [this](const uint32_t facet, const uint32_t vertex) -> std::size_t {
        const std::vector<uint32_t>& corners = m_facets[facet];
        return static_cast<std::size_t>(std::find(corners.begin(), corners.end(), vertex) - corners.begin());
    };
    std::unordered_map<uint64_t, uint32_t> facet_of_directed_edge;
    std::vector<glm::vec3>                 facet_normals(m_facets.size());
    bool                                   is_walk_reversible = true; // each directed edge is of one facet, so a walk from any facet of a group finds the group
    for (std::size_t f = 0, end = m_facets.size(); f < end; ++f) {
        const std::vector<uint32_t>& corners = m_facets[f];
        glm::vec3 newell{0.0f};
        for (std::size_t c = 0, count = corners.size(); c < count; ++c) {
            const glm::vec3& p = m_positions[corners[c]];
            const glm::vec3& q = m_positions[corners[(c + 1) % count]];
            newell += glm::vec3{(p.y - q.y) * (p.z + q.z), (p.z - q.z) * (p.x + q.x), (p.x - q.x) * (p.y + q.y)};
            const bool is_new = facet_of_directed_edge.insert_or_assign(make_directed_key(corners[c], corners[(c + 1) % count]), static_cast<uint32_t>(f)).second;
            is_walk_reversible = is_walk_reversible && is_new && (local_corner_of(static_cast<uint32_t>(f), corners[c]) == c);
        }
        const float length = glm::length(newell);
        facet_normals[f] = (length > 0.0f) ? (newell / length) : glm::vec3{0.0f};
    }
    const auto weighted_normal = [this, &facet_normals](const uint32_t facet, const std::size_t c) -> glm::vec3 {
        const std::vector<uint32_t>& corners = m_facets[facet];
        const std::size_t            count   = corners.size();
        const float angle = get_kit_corner_angle(
            m_positions[corners[(c + count - 1) % count]], m_positions[corners[c]], m_positions[corners[(c + 1) % count]]
        );
        return angle * facet_normals[facet];
    };

    erhe::geometry::Attribute_present<GEO::vec3f> corner_normal{
        mesh.facet_corners.attributes(), erhe::geometry::Attribute_descriptors::s_normal
    };
    enum class Walk : unsigned int { forward = 0, backward };
    std::vector<std::pair<uint32_t, std::size_t>> group; // facet and its corner at the vertex
    std::vector<bool>                             has_group_normal(m_corner_params.size(), false); // from the walk of another corner
    for (std::size_t f = 0, end = m_facets.size(); f < end; ++f) {
        const std::vector<uint32_t>& corners = m_facets[f];
        for (std::size_t c = 0, count = corners.size(); c < count; ++c) {
            const uint32_t    vertex = corners[c];
            const std::size_t given  = m_facet_corner_offsets[f] + c;
            if ((given < m_corner_normals.size()) && m_corner_normals[given].has_value()) {
                const glm::vec3& n = m_corner_normals[given].value();
                corner_normal.set(mesh.facets.corner(first_facet + static_cast<GEO::index_t>(f), static_cast<GEO::index_t>(c)), GEO::vec3f{n.x, n.y, n.z});
                continue;
            }
            if (!builder_shaded[vertex] || has_group_normal[given]) {
                continue;
            }
            group.clear();
            group.emplace_back(static_cast<uint32_t>(f), c);
            bool closed = false;
            for (const Walk walk : {Walk::forward, Walk::backward}) {
                if (closed) {
                    break;
                }
                uint32_t    facet = static_cast<uint32_t>(f);
                std::size_t local = c;
                for (std::size_t step = 0; step < m_facets.size(); ++step) {
                    // Forward crosses the facet's edge leaving the vertex, backward the edge arriving at it.
                    const std::vector<uint32_t>& ring  = m_facets[facet];
                    const std::size_t            n     = ring.size();
                    const uint32_t               other = (walk == Walk::forward) ? ring[(local + 1) % n] : ring[(local + n - 1) % n];
                    if (is_hard(vertex, other)) {
                        break;
                    }
                    const uint64_t across = (walk == Walk::forward) ? make_directed_key(other, vertex) : make_directed_key(vertex, other);
                    const std::unordered_map<uint64_t, uint32_t>::const_iterator neighbor = facet_of_directed_edge.find(across);
                    if (neighbor == facet_of_directed_edge.end()) {
                        break;
                    }
                    if (neighbor->second == static_cast<uint32_t>(f)) {
                        closed = true;
                        break;
                    }
                    facet = neighbor->second;
                    local = local_corner_of(facet, vertex);
                    group.emplace_back(facet, local);
                }
            }
            std::sort(group.begin(), group.end());
            glm::vec3 sum{0.0f};
            for (const auto& [facet, local] : group) {
                sum += weighted_normal(facet, local);
            }
            const float     length = glm::length(sum);
            const glm::vec3 normal = (length > 0.0f) ? (sum / length) : facet_normals[f];
            if (!is_walk_reversible || (length <= 0.0f)) {
                group.assign(1, {static_cast<uint32_t>(f), c}); // the normal is of this corner alone
            }
            for (const auto& [facet, local] : group) {
                const std::size_t member = m_facet_corner_offsets[facet] + local;
                if ((member >= m_corner_normals.size()) || !m_corner_normals[member].has_value()) {
                    corner_normal.set(mesh.facets.corner(first_facet + static_cast<GEO::index_t>(facet), static_cast<GEO::index_t>(local)), GEO::vec3f{normal.x, normal.y, normal.z});
                    has_group_normal[member] = true;
                }
            }
        }
    }
}

auto Kit_mesh_builder::get_positions() const -> const std::vector<glm::vec3>&
{
    return m_positions;
}

auto c_str(const Kit_mesh_slots slots) -> const char*
{
    switch (slots) {
        case Kit_mesh_slots::of_part:   return "of_part";
        case Kit_mesh_slots::of_facets: return "of_facets";
        default:                        return "?";
    }
}

auto c_str(const Kit_mesh_edges edges) -> const char*
{
    switch (edges) {
        case Kit_mesh_edges::by_angle: return "by_angle";
        case Kit_mesh_edges::hard:     return "hard";
        case Kit_mesh_edges::as_given: return "as_given";
        default:                       return "?";
    }
}

Kit_mesh_copy::Kit_mesh_copy(const GEO::Mesh& mesh, const Kit_mesh_slots slots, const Kit_mesh_edges in_edges)
    : edges{in_edges}
{
    using erhe::geometry::Attribute_descriptors;
    using erhe::geometry::Attribute_present;
    // Binding reads only, as the attributes are defined.
    GEO::Mesh&              source            = const_cast<GEO::Mesh&>(mesh);
    GEO::AttributesManager& corner_attributes = source.facet_corners.attributes();
    GEO::AttributesManager& vertex_attributes = source.vertices.attributes();
    std::optional<Attribute_present<GEO::vec2f>> texcoord;
    if (corner_attributes.is_defined(Attribute_descriptors::s_texcoord_0.present_name)) {
        texcoord.emplace(corner_attributes, Attribute_descriptors::s_texcoord_0);
    }
    std::optional<Attribute_present<GEO::vec3f>> corner_normal;
    std::optional<Attribute_present<GEO::vec3f>> vertex_normal;
    std::optional<Attribute_present<GEO::vec3f>> smooth_normal;
    if (edges == Kit_mesh_edges::as_given) {
        if (corner_attributes.is_defined(Attribute_descriptors::s_normal.present_name)) {
            corner_normal.emplace(corner_attributes, Attribute_descriptors::s_normal);
        }
        if (vertex_attributes.is_defined(Attribute_descriptors::s_normal.present_name)) {
            vertex_normal.emplace(vertex_attributes, Attribute_descriptors::s_normal);
        }
        if (vertex_attributes.is_defined(Attribute_descriptors::s_normal_smooth.present_name)) {
            smooth_normal.emplace(vertex_attributes, Attribute_descriptors::s_normal_smooth);
        }
    }
    const std::array<const erhe::geometry::Attribute_descriptor*, 3> wind_descriptors{
        &Attribute_descriptors::s_wind_branch_origin, &Attribute_descriptors::s_wind_branch_axis, &Attribute_descriptors::s_wind_leaf
    };
    std::array<std::optional<Attribute_present<GEO::vec4f>>, 3> wind;
    bool has_wind = std::ranges::all_of(wind_descriptors, [&](const erhe::geometry::Attribute_descriptor* const d) { return vertex_attributes.is_defined(d->present_name); });
    for (std::size_t i = 0; has_wind && (i < wind.size()); ++i) {
        wind[i].emplace(vertex_attributes, *wind_descriptors[i]);
    }
    // A geometry defines the attributes of every mesh; those of one without wind data have no value.
    GEO::index_t first_with_wind = 0;
    while (has_wind && (first_with_wind < mesh.vertices.nb()) && !wind[0]->has(first_with_wind)) {
        ++first_with_wind;
    }
    has_wind = has_wind && (first_with_wind < mesh.vertices.nb());
    const auto get_wind = [&wind](const std::size_t i, const GEO::index_t vertex) -> glm::vec4 {
        const GEO::vec4f v = wind[i]->try_get(vertex).value_or(GEO::vec4f{0.0f, 0.0f, 0.0f, 0.0f});
        return glm::vec4{v.x, v.y, v.z, v.w};
    };
    const auto find_normal = [&](const GEO::index_t corner, const GEO::index_t vertex) -> std::optional<glm::vec3> {
        const std::array<std::pair<const std::optional<Attribute_present<GEO::vec3f>>*, GEO::index_t>, 3> sources{{{&corner_normal, corner}, {&vertex_normal, vertex}, {&smooth_normal, vertex}}};
        for (const auto& [attribute, element] : sources) {
            if (attribute->has_value() && attribute->value().has(element)) {
                const GEO::vec3f n = attribute->value().get(element);
                if (GEO::length(n) > 0.0f) {
                    return glm::normalize(glm::vec3{n.x, n.y, n.z});
                }
            }
        }
        return std::nullopt;
    };

    constexpr uint32_t    c_unused = std::numeric_limits<uint32_t>::max();
    std::vector<uint32_t> new_vertices(mesh.vertices.nb(), c_unused);
    first_corners.reserve(mesh.facets.nb() + 1);
    first_corners.push_back(0);
    for (const GEO::index_t facet : mesh.facets) {
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::index_t vertex = mesh.facet_corners.vertex(corner);
            if (new_vertices[vertex] == c_unused) {
                const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, vertex);
                new_vertices[vertex] = static_cast<uint32_t>(positions.size());
                positions.push_back(glm::vec3{p.x, p.y, p.z});
                if (has_wind) {
                    wind_vertices.push_back(Kit_wind_vertex{.branch_origin = get_wind(0, vertex), .branch_axis = get_wind(1, vertex), .leaf = get_wind(2, vertex)});
                }
            }
            corner_vertices.push_back(new_vertices[vertex]);
            std::optional<glm::vec2>& coordinates = corner_texcoords.emplace_back();
            if (texcoord.has_value() && texcoord->has(corner)) {
                const GEO::vec2f t = texcoord->get(corner);
                coordinates = glm::vec2{t.x, t.y};
            }
            if (edges == Kit_mesh_edges::as_given) {
                corner_normals.push_back(find_normal(corner, vertex));
            }
        }
        first_corners.push_back(static_cast<uint32_t>(corner_vertices.size()));
    }
    if ((slots == Kit_mesh_slots::of_facets) && mesh.facets.attributes().is_defined(c_kit_slot_attribute)) {
        read_kit_facet_slots(mesh, facet_slots);
    }
    read_kit_facet_texture_kinds  (mesh, facet_texture_kinds);
    read_kit_facet_texture_periods(mesh, facet_periods);
}

void Kit_mesh_copy::take_facet_tags(const erhe::geometry::Geometry& geometry)
{
    const std::span<const uint64_t> tags = geometry.get_facet_tags();
    facet_tags.assign(tags.begin(), tags.end());
    facet_tag_names = geometry.get_facet_tag_names();
}

auto Kit_mesh_copy::has_wind_branch() const -> bool
{
    return std::ranges::any_of(wind_vertices, [](const Kit_wind_vertex& vertex) { return glm::vec3{vertex.branch_axis} != glm::vec3{0.0f}; });
}

auto Kit_mesh_copy::get_highest_slot() const -> uint32_t
{
    return facet_slots.empty() ? 0u : *std::ranges::max_element(facet_slots);
}

void set_kit_facet_slots(GEO::Mesh& mesh, const std::span<const GEO::index_t> facets, const uint32_t slot)
{
    const bool                   is_new = !mesh.facets.attributes().is_defined(c_kit_slot_attribute);
    GEO::Attribute<GEO::index_t> slots{mesh.facets.attributes(), c_kit_slot_attribute};
    if (is_new) {
        slots.fill(0);
    }
    for (const GEO::index_t facet : facets) {
        slots[facet] = static_cast<GEO::index_t>(slot);
    }
}

void read_kit_facet_slots(const GEO::Mesh& mesh, std::vector<uint32_t>& out_slots)
{
    out_slots.assign(mesh.facets.nb(), 0u);
    GEO::Attribute<GEO::index_t> slots;
    if (!slots.bind_if_is_defined(mesh.facets.attributes(), c_kit_slot_attribute)) {
        return;
    }
    for (GEO::index_t f = 0, end = mesh.facets.nb(); f < end; ++f) {
        out_slots[f] = static_cast<uint32_t>(slots[f]);
    }
}

void read_kit_facet_texture_kinds(const GEO::Mesh& mesh, std::vector<Kit_texture_kind>& out_kinds)
{
    out_kinds.assign(mesh.facets.nb(), Kit_texture_kind::metric);
    GEO::Attribute<GEO::index_t> kinds;
    if (!kinds.bind_if_is_defined(mesh.facets.attributes(), c_kit_texture_kind_attribute)) {
        return;
    }
    for (GEO::index_t f = 0, end = mesh.facets.nb(); f < end; ++f) {
        out_kinds[f] = static_cast<Kit_texture_kind>(kinds[f]);
    }
}

void read_kit_facet_texture_periods(const GEO::Mesh& mesh, std::vector<glm::vec2>& out_periods)
{
    out_periods.assign(mesh.facets.nb(), glm::vec2{0.0f});
    GEO::Attribute<GEO::vec2f> periods;
    if (!periods.bind_if_is_defined(mesh.facets.attributes(), c_kit_texture_period_attribute)) {
        return;
    }
    for (GEO::index_t f = 0, end = mesh.facets.nb(); f < end; ++f) {
        out_periods[f] = glm::vec2{periods[f].x, periods[f].y};
    }
}

void copy_kit_facet_slots(const GEO::Mesh& source, GEO::Mesh& mesh)
{
    ERHE_VERIFY(source.facets.nb() == mesh.facets.nb());
    if (!source.facets.attributes().is_defined(c_kit_slot_attribute)) {
        return;
    }
    std::vector<uint32_t> source_slots;
    read_kit_facet_slots(source, source_slots);
    GEO::Attribute<GEO::index_t> slots{mesh.facets.attributes(), c_kit_slot_attribute};
    for (const GEO::index_t facet : mesh.facets) {
        slots[facet] = static_cast<GEO::index_t>(source_slots[facet]);
    }
}

void copy_kit_facet_texture_kinds(const GEO::Mesh& source, GEO::Mesh& mesh)
{
    ERHE_VERIFY(source.facets.nb() == mesh.facets.nb());
    std::vector<Kit_texture_kind> source_kinds;
    std::vector<glm::vec2>        source_periods;
    read_kit_facet_texture_kinds  (source, source_kinds);
    read_kit_facet_texture_periods(source, source_periods);
    GEO::Attribute<GEO::index_t> texture_kinds{mesh.facets.attributes(), c_kit_texture_kind_attribute};
    GEO::Attribute<GEO::vec2f>   periods      {mesh.facets.attributes(), c_kit_texture_period_attribute};
    for (const GEO::index_t facet : mesh.facets) {
        texture_kinds[facet] = static_cast<GEO::index_t>(source_kinds[facet]);
        periods      [facet] = GEO::vec2f{source_periods[facet].x, source_periods[facet].y};
    }
}

namespace {

template <typename T>
void copy_kit_facet_attribute(const GEO::Mesh& source, GEO::Mesh& mesh, const char* const name, const std::span<const GEO::index_t> source_facets)
{
    if (!source.facets.attributes().is_defined(name)) {
        return;
    }
    const GEO::Attribute<T> from{source.facets.attributes(), name};
    GEO::Attribute<T>       to  {mesh.facets.attributes(), name};
    for (const GEO::index_t facet : mesh.facets) {
        to[facet] = from[source_facets[facet]];
    }
}

} // anonymous namespace

void copy_kit_facet_attributes(const GEO::Mesh& source, GEO::Mesh& mesh, const std::span<const GEO::index_t> source_facets)
{
    ERHE_VERIFY(source_facets.size() == mesh.facets.nb());
    copy_kit_facet_attribute<GEO::index_t>(source, mesh, c_kit_slot_attribute,           source_facets);
    copy_kit_facet_attribute<GEO::index_t>(source, mesh, c_kit_texture_kind_attribute,   source_facets);
    copy_kit_facet_attribute<GEO::vec2f  >(source, mesh, c_kit_texture_period_attribute, source_facets);
}

void extract_kit_slot_mesh(const GEO::Mesh& source, const std::span<const uint32_t> facet_slots, const uint32_t slot, GEO::Mesh& out_mesh)
{
    std::vector<GEO::index_t> vertex_map(source.vertices.nb(), GEO::NO_INDEX);
    // The corner normals write() set at the hard edges and texture coordinate 0 go along; binding reads only, as the attributes are defined.
    GEO::AttributesManager& source_corner_attributes = const_cast<GEO::Mesh&>(source).facet_corners.attributes();
    const bool has_corner_normals = source_corner_attributes.is_defined(erhe::geometry::Attribute_descriptors::s_normal.present_name);
    std::optional<erhe::geometry::Attribute_present<GEO::vec3f>> source_normal;
    std::optional<erhe::geometry::Attribute_present<GEO::vec3f>> out_normal;
    if (has_corner_normals) {
        source_normal.emplace(source_corner_attributes, erhe::geometry::Attribute_descriptors::s_normal);
        out_normal.emplace(out_mesh.facet_corners.attributes(), erhe::geometry::Attribute_descriptors::s_normal);
    }
    const bool has_texcoords = source_corner_attributes.is_defined(erhe::geometry::Attribute_descriptors::s_texcoord_0.present_name);
    std::optional<erhe::geometry::Attribute_present<GEO::vec2f>> source_texcoord;
    std::optional<erhe::geometry::Attribute_present<GEO::vec2f>> out_texcoord;
    if (has_texcoords) {
        source_texcoord.emplace(source_corner_attributes, erhe::geometry::Attribute_descriptors::s_texcoord_0);
        out_texcoord.emplace(out_mesh.facet_corners.attributes(), erhe::geometry::Attribute_descriptors::s_texcoord_0);
    }
    // The wind attributes write() set go along per vertex.
    GEO::AttributesManager& source_vertex_attributes = const_cast<GEO::Mesh&>(source).vertices.attributes();
    const bool has_wind = source_vertex_attributes.is_defined(erhe::geometry::Attribute_descriptors::s_wind_branch_origin.present_name);
    class Wind_attributes
    {
    public:
        explicit Wind_attributes(GEO::AttributesManager& attributes)
            : branch_origin{attributes, erhe::geometry::Attribute_descriptors::s_wind_branch_origin}
            , branch_axis  {attributes, erhe::geometry::Attribute_descriptors::s_wind_branch_axis}
            , leaf         {attributes, erhe::geometry::Attribute_descriptors::s_wind_leaf}
        {
        }
        erhe::geometry::Attribute_present<GEO::vec4f> branch_origin;
        erhe::geometry::Attribute_present<GEO::vec4f> branch_axis;
        erhe::geometry::Attribute_present<GEO::vec4f> leaf;
    };
    std::optional<Wind_attributes> source_wind;
    std::optional<Wind_attributes> out_wind;
    if (has_wind) {
        source_wind.emplace(source_vertex_attributes);
        out_wind.emplace(out_mesh.vertices.attributes());
    }
    for (GEO::index_t f = 0, end = source.facets.nb(); f < end; ++f) {
        if (facet_slots[f] != slot) {
            continue;
        }
        const GEO::index_t corner_count = source.facets.nb_vertices(f);
        const GEO::index_t new_facet    = out_mesh.facets.create_polygon(corner_count);
        for (GEO::index_t c = 0; c < corner_count; ++c) {
            const GEO::index_t v = source.facets.vertex(f, c);
            if (vertex_map[v] == GEO::NO_INDEX) {
                vertex_map[v] = out_mesh.vertices.create_vertex();
                erhe::geometry::set_pointf(out_mesh.vertices, vertex_map[v], erhe::geometry::get_pointf(source.vertices, v));
                if (has_wind && source_wind->branch_origin.has(v)) {
                    out_wind->branch_origin.set(vertex_map[v], source_wind->branch_origin.get(v));
                    out_wind->branch_axis  .set(vertex_map[v], source_wind->branch_axis  .get(v));
                    out_wind->leaf         .set(vertex_map[v], source_wind->leaf         .get(v));
                }
            }
            out_mesh.facets.set_vertex(new_facet, c, vertex_map[v]);
            if (has_corner_normals && source_normal->has(source.facets.corner(f, c))) {
                out_normal->set(out_mesh.facets.corner(new_facet, c), source_normal->get(source.facets.corner(f, c)));
            }
            if (has_texcoords && source_texcoord->has(source.facets.corner(f, c))) {
                out_texcoord->set(out_mesh.facets.corner(new_facet, c), source_texcoord->get(source.facets.corner(f, c)));
            }
        }
    }
}

} // namespace editor
