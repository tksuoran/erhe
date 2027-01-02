#include "erhe_geometry/corner_frame.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace erhe::geometry {

namespace {

constexpr float       c_min_direction_length = 1.0e-5f; // a shorter sum of unit normals has no direction
constexpr float       c_same_normal_error    = 3.0e-6f; // squared distance of unit vectors 0.1 degrees apart
constexpr double      c_min_twist            = 1.0e-5;  // radians; a smaller fit is the rounding of the positions
constexpr double      c_min_twist_fit        = 1.0e-2;  // a smaller part of the edges that agrees names no twist
constexpr std::size_t c_no_index             = std::numeric_limits<std::size_t>::max();
constexpr std::size_t c_no_fan               = c_no_index;     // Fan::partner: the fan's own facets alone
constexpr std::size_t c_all_tilted           = c_no_index - 1; // Fan::partner: and the facets of every tilted fan

[[nodiscard]] auto xyz(const GEO::vec4f& v) -> GEO::vec3f
{
    return GEO::vec3f{v.x, v.y, v.z};
}

[[nodiscard]] auto rotate(const glm::dquat& rotation, const GEO::vec3f& v) -> GEO::vec3f
{
    const glm::dvec3 result = rotation * glm::dvec3{v.x, v.y, v.z};
    return GEO::vec3f{static_cast<float>(result.x), static_cast<float>(result.y), static_cast<float>(result.z)};
}

[[nodiscard]] auto has_direction(const GEO::vec3f& v) -> bool
{
    return GEO::length(v) > c_min_direction_length;
}

[[nodiscard]] auto is_equal(const GEO::vec3f& lhs, const GEO::vec3f& rhs) -> bool
{
    return (lhs.x == rhs.x) && (lhs.y == rhs.y) && (lhs.z == rhs.z);
}

// Squared distance between the directions of a sum and a normal; 4 is opposite, or no direction.
[[nodiscard]] auto get_direction_error(const GEO::vec3f& sum, const GEO::vec3f& normal) -> float
{
    if (!has_direction(sum) || !has_direction(normal)) {
        return 4.0f;
    }
    return GEO::length2(GEO::normalize(sum) - GEO::normalize(normal));
}

[[nodiscard]] auto sign(const float x) -> float
{
    return x < 0.0f ? -1.0f : 1.0f;
}

void ortho_basis_pixar_r1(const GEO::vec3f N, GEO::vec4f& T, GEO::vec3f& B)
{
    const float      sz    = sign(N.z);
    const float      a     = 1.0f / (sz + N.z);
    const float      sx    = sz * N.x;
    const float      b     = N.x * N.y * a;
    const GEO::vec3f t_    = GEO::vec3f{sx * N.x * a - 1.f, sz * b, sx};
    const GEO::vec3f b_    = GEO::vec3f{b, N.y * N.y * a - sz, N.y};
    const GEO::vec3f t_xyz = GEO::normalize(t_ - N * GEO::dot(N, t_));
    const float      t_w   = (GEO::dot(GEO::cross(N, t_), b_) < 0.0f) ? -1.0f : 1.0f;
    const GEO::vec3f b_xyz = GEO::normalize(b_ - N * GEO::dot(N, b_));
    T = GEO::vec4f{t_xyz, t_w};
    B = b_xyz;
}

[[nodiscard]] auto make_any_tangent(const GEO::vec3f& unit_normal) -> GEO::vec3f
{
    GEO::vec4f tangent;
    GEO::vec3f bitangent;
    ortho_basis_pixar_r1(unit_normal, tangent, bitangent);
    return xyz(tangent);
}

// Empty when the tangent is near parallel to the normal, or zero.
[[nodiscard]] auto make_square(const GEO::vec3f& tangent, const GEO::vec3f& unit_normal) -> std::optional<GEO::vec3f>
{
    const float length = GEO::length(tangent);
    if (!(length > 0.0f) || !std::isfinite(length)) {
        return {};
    }
    const GEO::vec3f unit   = (1.0f / length) * tangent;
    const GEO::vec3f square = unit - GEO::dot(unit, unit_normal) * unit_normal;
    if (GEO::length(square) < c_min_tangent_sine) {
        return {};
    }
    // The second pass removes the rounding the first one leaves at small angles.
    const GEO::vec3f first = GEO::normalize(square);
    return GEO::normalize(first - GEO::dot(first, unit_normal) * unit_normal);
}

[[nodiscard]] auto get_edge_vector(const GEO::Mesh& mesh, const GEO::index_t from, const GEO::index_t to) -> glm::dvec3
{
    const GEO::vec3f a = get_pointf(mesh.vertices, from);
    const GEO::vec3f b = get_pointf(mesh.vertices, to);
    return glm::dvec3{b.x, b.y, b.z} - glm::dvec3{a.x, a.y, a.z};
}

void sort_unique(std::vector<GEO::index_t>& values)
{
    std::sort(values.begin(), values.end());
    values.erase(std::unique(values.begin(), values.end()), values.end());
}

} // anonymous namespace

auto Corner_frame::get_bitangent() const -> GEO::vec3f
{
    return handedness * GEO::cross(normal, tangent);
}

void get_corners_of_vertex(const Geometry& geometry, const GEO::index_t vertex, std::vector<GEO::index_t>& out_corners)
{
    const std::span<const GEO::index_t> corners = geometry.get_vertex_corners(vertex);
    out_corners.assign(corners.begin(), corners.end());
}

void get_corners_of_facet(const Geometry& geometry, const GEO::index_t facet, std::vector<GEO::index_t>& out_corners)
{
    out_corners.clear();
    for (const GEO::index_t corner : geometry.get_mesh().facets.corners(facet)) {
        out_corners.push_back(corner);
    }
}

void get_corners_of_edge(const Geometry& geometry, const GEO::index_t edge, std::vector<GEO::index_t>& out_corners)
{
    const GEO::Mesh&   mesh = geometry.get_mesh();
    const GEO::index_t v0   = mesh.edges.vertex(edge, 0);
    const GEO::index_t v1   = mesh.edges.vertex(edge, 1);
    out_corners.clear();
    for (const GEO::index_t facet : geometry.get_edge_facets(edge)) {
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::index_t vertex = mesh.facet_corners.vertex(corner);
            if ((vertex != v0) && (vertex != v1)) {
                continue;
            }
            // A facet that runs the edge twice is listed twice.
            if (std::find(out_corners.begin(), out_corners.end(), corner) == out_corners.end()) {
                out_corners.push_back(corner);
            }
        }
    }
}

auto resolve_raw_corner_frame(
    const GEO::Mesh&       mesh,
    const Mesh_attributes& attributes,
    const GEO::index_t     facet,
    const GEO::index_t     corner,
    const Normal_style     normal_style
) -> Raw_corner_frame
{
    const GEO::index_t vertex = mesh.facet_corners.vertex(corner);

    const std::optional<GEO::vec3f> corner_normal = attributes.corner_normal.try_get(corner);
    const std::optional<GEO::vec3f> facet_normal  = attributes.facet_normal .try_get(facet);
    const std::optional<GEO::vec3f> vertex_normal = attributes.vertex_normal.try_get(vertex);
    const auto get_computed_normal = [&mesh, facet]() -> GEO::vec3f {
        return GEO::normalize(mesh_facet_normalf(mesh, facet));
    };

    Raw_corner_frame frame{};
    switch (normal_style) {
        case Normal_style::none: {
            break;
        }

        case Normal_style::corner_normals: {
            frame.normal =
                corner_normal.has_value() ? corner_normal.value() :
                facet_normal .has_value() ? facet_normal .value() :
                vertex_normal.has_value() ? vertex_normal.value() : get_computed_normal();
            break;
        }

        case Normal_style::point_normals: {
            frame.normal =
                vertex_normal.has_value() ? vertex_normal.value() :
                facet_normal .has_value() ? facet_normal .value() : get_computed_normal();
            break;
        }

        case Normal_style::polygon_normals: {
            frame.normal = facet_normal.has_value() ? facet_normal.value() : get_computed_normal();
            break;
        }

        default: {
            ERHE_FATAL("bad normal style");
        }
    }

    const std::optional<GEO::vec4f> corner_tangent = attributes.corner_tangent.try_get(corner);
    const std::optional<GEO::vec4f> facet_tangent  = attributes.facet_tangent .try_get(facet);
    const std::optional<GEO::vec4f> vertex_tangent = attributes.vertex_tangent.try_get(vertex);

    GEO::vec4f fallback_tangent;
    GEO::vec3f fallback_bitangent;
    if (!corner_tangent.has_value() && !facet_tangent.has_value() && !vertex_tangent.has_value()) {
        ortho_basis_pixar_r1(frame.normal, fallback_tangent, fallback_bitangent);
    }

    frame.tangent =
        corner_tangent.has_value() ? corner_tangent.value() :
        facet_tangent .has_value() ? facet_tangent .value() :
        vertex_tangent.has_value() ? vertex_tangent.value() : fallback_tangent;

    const std::optional<GEO::vec3f> corner_bitangent = attributes.corner_bitangent.try_get(corner);
    const std::optional<GEO::vec3f> facet_bitangent  = attributes.facet_bitangent .try_get(facet);
    const std::optional<GEO::vec3f> vertex_bitangent = attributes.vertex_bitangent.try_get(vertex);

    frame.bitangent =
        corner_bitangent.has_value() ? corner_bitangent.value() :
        facet_bitangent .has_value() ? facet_bitangent .value() :
        vertex_bitangent.has_value() ? vertex_bitangent.value() : fallback_bitangent;

    return frame;
}

auto orthonormalize(const Raw_corner_frame& raw) -> Corner_frame
{
    Corner_frame frame{};
    if (has_direction(raw.normal)) {
        frame.normal = GEO::normalize(raw.normal);
    }
    const std::optional<GEO::vec3f> tangent = make_square(xyz(raw.tangent), frame.normal);
    frame.tangent    = tangent.has_value() ? tangent.value() : make_any_tangent(frame.normal);
    frame.handedness = sign(raw.tangent.w);
    return frame;
}

auto resolve_corner_frame(const Geometry& geometry, const GEO::index_t corner, const Normal_style normal_style) -> Corner_frame
{
    return orthonormalize(
        resolve_raw_corner_frame(geometry.get_mesh(), geometry.get_attributes(), geometry.get_corner_facet(corner), corner, normal_style)
    );
}

auto materialize_corner_frame(Geometry& geometry, const GEO::index_t corner, const Normal_style normal_style) -> Corner_frame
{
    const Corner_frame frame = resolve_corner_frame(geometry, corner, normal_style);
    write_corner_frame(geometry.get_attributes(), corner, frame);
    return frame;
}

void write_corner_frame(Mesh_attributes& attributes, const GEO::index_t corner, const Corner_frame& frame)
{
    attributes.corner_normal   .set(corner, frame.normal);
    attributes.corner_tangent  .set(corner, GEO::vec4f{frame.tangent, frame.handedness});
    attributes.corner_bitangent.set(corner, frame.get_bitangent());
}

void replace_corner_normal(const GEO::Mesh& mesh, Mesh_attributes& attributes, const GEO::index_t facet, const GEO::index_t corner, const GEO::vec3f& normal)
{
    if (attributes.corner_tangent.has(corner)) {
        const Corner_frame frame = set_normal(orthonormalize(resolve_raw_corner_frame(mesh, attributes, facet, corner, Normal_style::corner_normals)), normal);
        attributes.corner_tangent.set(corner, GEO::vec4f{frame.tangent, frame.handedness});
        if (attributes.corner_bitangent.has(corner)) {
            attributes.corner_bitangent.set(corner, frame.get_bitangent());
        }
    }
    attributes.corner_normal.set(corner, normal);
}

void store_shown_frames(Geometry& geometry, const Normal_style normal_style)
{
    const GEO::Mesh& mesh       = geometry.get_mesh();
    Mesh_attributes& attributes = geometry.get_attributes();
    for (const GEO::index_t facet : mesh.facets) {
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const Raw_corner_frame raw    = resolve_raw_corner_frame(mesh, attributes, facet, corner, normal_style);
            const GEO::index_t     vertex = mesh.facet_corners.vertex(corner);
            if (attributes.corner_tangent.has(corner) || attributes.facet_tangent.has(facet) || attributes.vertex_tangent.has(vertex)) {
                attributes.corner_tangent.set(corner, raw.tangent);
            }
            if (attributes.corner_bitangent.has(corner) || attributes.facet_bitangent.has(facet) || attributes.vertex_bitangent.has(vertex)) {
                attributes.corner_bitangent.set(corner, raw.bitangent);
            }
            attributes.corner_normal.set(corner, raw.normal);
        }
    }
}

auto get_shortest_arc(const GEO::vec3f& from, const GEO::vec3f& to) -> glm::dquat
{
    const glm::dvec3 a              = glm::normalize(glm::dvec3{from.x, from.y, from.z});
    const glm::dvec3 b              = glm::normalize(glm::dvec3{to.x, to.y, to.z});
    const glm::dvec3 sum            = a + b;
    const double     length_squared = glm::dot(sum, sum); // 2 + 2 dot(a, b), without its cancellation
    if (length_squared < 1.0e-12) {
        // Opposite: a half turn about the direction square to a and to the axis a is farthest from.
        const GEO::vec3f axis = min_axis(from);
        return glm::dquat{0.0, glm::normalize(glm::cross(a, glm::dvec3{axis.x, axis.y, axis.z}))};
    }
    return glm::normalize(glm::dquat{0.5 * length_squared, glm::cross(a, b)});
}

auto set_normal(const Corner_frame& frame, const GEO::vec3f& normal) -> Corner_frame
{
    const float length = GEO::length(normal);
    if (!(length > 0.0f) || !std::isfinite(length)) {
        return frame;
    }
    Corner_frame result = frame;
    result.normal = (1.0f / length) * normal;
    std::optional<GEO::vec3f> tangent = make_square(frame.tangent, result.normal);
    if (!tangent.has_value()) {
        tangent = make_square(rotate(get_shortest_arc(frame.normal, result.normal), frame.tangent), result.normal);
    }
    result.tangent = tangent.has_value() ? tangent.value() : make_any_tangent(result.normal);
    return result;
}

auto rotate_frame(const Corner_frame& frame, const glm::dquat& rotation) -> Corner_frame
{
    const glm::dquat unit    = glm::normalize(rotation);
    const GEO::vec3f tangent = rotate(unit, frame.tangent);
    return orthonormalize(
        Raw_corner_frame{
            .normal  = rotate(unit, frame.normal),
            .tangent = GEO::vec4f{tangent, frame.handedness}
        }
    );
}

auto flip_handedness(const Corner_frame& frame) -> Corner_frame
{
    Corner_frame result = frame;
    result.handedness = -frame.handedness;
    return result;
}

auto are_normals_welded(const GEO::vec3f& lhs, const GEO::vec3f& rhs) -> bool
{
    return is_equal(lhs, rhs) || (get_direction_error(lhs, rhs) < c_same_normal_error);
}

void get_shown_normals(const Geometry& geometry, const Normal_style normal_style, std::vector<GEO::vec3f>& out_normals)
{
    const GEO::Mesh&       mesh       = geometry.get_mesh();
    const Mesh_attributes& attributes = geometry.get_attributes();
    out_normals.resize(mesh.facet_corners.nb());
    for (const GEO::index_t facet : mesh.facets) {
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            out_normals[corner] = resolve_raw_corner_frame(mesh, attributes, facet, corner, normal_style).normal;
        }
    }
}

namespace {

// A corner of a point with the corners beside it in its facet; each names the edge from the point to its vertex.
class Point_corner
{
public:
    GEO::index_t                corner;
    GEO::index_t                facet;
    std::array<GEO::index_t, 2> beside;   // corners
    std::array<GEO::index_t, 2> vertices; // of beside
    std::size_t                 group_before{0};
    std::size_t                 group_after {0};
};

void get_point_corners(const Geometry& geometry, const GEO::index_t vertex, std::vector<Point_corner>& out_corners)
{
    const GEO::Mesh& mesh = geometry.get_mesh();
    out_corners.clear();
    for (const GEO::index_t corner : geometry.get_vertex_corners(vertex)) {
        const GEO::index_t                facet  = geometry.get_corner_facet(corner);
        const std::array<GEO::index_t, 2> beside = {mesh.facets.next_corner_around_facet(facet, corner), mesh.facets.prev_corner_around_facet(facet, corner)};
        out_corners.push_back(
            Point_corner{
                .corner   = corner,
                .facet    = facet,
                .beside   = beside,
                .vertices = {mesh.facet_corners.vertex(beside[0]), mesh.facet_corners.vertex(beside[1])}
            }
        );
    }
    // Ascending corners sum the normals in the order of compute_mesh_vertex_normal_smooth().
    std::sort(out_corners.begin(), out_corners.end(), [](const Point_corner& lhs, const Point_corner& rhs) { return lhs.corner < rhs.corner; });
}

void join_groups(std::vector<Point_corner>& corners, std::size_t Point_corner::* const group, const std::size_t lhs, const std::size_t rhs)
{
    const std::size_t from = corners[rhs].*group;
    const std::size_t to   = corners[lhs].*group;
    if (from == to) {
        return;
    }
    for (Point_corner& corner : corners) {
        if (corner.*group == from) {
            corner.*group = to;
        }
    }
}

// Calls f(i, j, side of i, side of j) for every two corners on an edge from their point.
template <typename F>
void for_each_side_pair(const std::vector<Point_corner>& corners, F&& f)
{
    for (std::size_t i = 0, end = corners.size(); i < end; ++i) {
        for (std::size_t j = i + 1; j < end; ++j) {
            for (std::size_t a = 0; a < 2; ++a) {
                for (std::size_t b = 0; b < 2; ++b) {
                    if (corners[i].vertices[a] == corners[j].vertices[b]) {
                        f(i, j, a, b);
                    }
                }
            }
        }
    }
}

class Weld_builder
{
public:
    Weld_builder(const Geometry& geometry, const Normal_style normal_style, std::vector<Corner_normal>& out_normals)
        : m_geometry   {geometry}
        , m_out_normals{out_normals}
    {
        get_shown_normals(geometry, normal_style, m_shown_normals);
        m_out_normals.clear();
    }

    // Every member gets the smooth normal of the members' facets.
    void weld(const std::span<const GEO::index_t> corners)
    {
        GEO::vec3f sum{0.0f, 0.0f, 0.0f};
        for (const GEO::index_t corner : corners) {
            sum += get_facet_normal(corner);
        }
        for (const GEO::index_t corner : corners) {
            set(corner, sum);
        }
    }

    void unweld(const GEO::index_t corner)
    {
        set(corner, get_facet_normal(corner));
    }

    void set_normal(const GEO::index_t corner, const GEO::vec3f& direction)
    {
        set(corner, direction);
    }

    // The selected corners (ascending, all of `vertex`) get the normal of their group of the point's facets.
    void reset_point(const GEO::index_t vertex, const std::span<const GEO::index_t> selected, const Normal_reset reset, const float min_cosine)
    {
        get_point_corners(m_geometry, vertex, m_corners);
        for (std::size_t i = 0, end = m_corners.size(); i < end; ++i) {
            m_corners[i].group_after = (reset == Normal_reset::smooth) ? 0 : i;
        }
        if (reset == Normal_reset::by_angle) {
            for_each_side_pair(m_corners, [this, min_cosine](const std::size_t i, const std::size_t j, const std::size_t, const std::size_t) {
                if (GEO::dot(get_facet_normal(m_corners[i].corner), get_facet_normal(m_corners[j].corner)) > min_cosine) {
                    join_groups(m_corners, &Point_corner::group_after, i, j);
                }
            });
        }
        for (const Point_corner& corner : m_corners) {
            if (!std::binary_search(selected.begin(), selected.end(), corner.corner)) {
                continue;
            }
            GEO::vec3f sum{0.0f, 0.0f, 0.0f};
            for (const Point_corner& other : m_corners) {
                if (other.group_after == corner.group_after) {
                    sum += get_facet_normal(other.corner);
                }
            }
            set(corner.corner, sum);
        }
    }

    enum class Edge_edit : unsigned int { keep, join, split };

    // The far end of the one unselected edge whose hard line an unweld takes on through the point; none when several
    // lines or selected edges meet there (doc/erhe/geometry.md "Welded corners and hard edges").
    template <typename F>
    [[nodiscard]] auto find_continued_line(const GEO::index_t vertex, F&& is_selected) -> std::optional<GEO::index_t>
    {
        get_point_corners(m_geometry, vertex, m_corners);
        std::optional<GEO::index_t> selected_end;
        std::optional<GEO::index_t> line_end;
        bool                        is_junction = false;
        for_each_side_pair(m_corners, [&](const std::size_t i, const std::size_t j, const std::size_t a, const std::size_t b) {
            const GEO::index_t end         = m_corners[i].vertices[a];
            const bool         is_line     = !is_selected(end) && is_welded(m_corners[i].corner, m_corners[j].corner) && !is_welded(m_corners[i].beside[a], m_corners[j].beside[b]);
            const bool         is_line_end = is_line && !is_split_point(end);
            if (!is_selected(end) && !is_line_end) {
                return;
            }
            std::optional<GEO::index_t>& found = is_line_end ? line_end : selected_end;
            is_junction = is_junction || (found.value_or(end) != end);
            found       = end;
        });
        return (selected_end.has_value() && !is_junction) ? line_end : std::nullopt;
    }

    // Joins and splits the corners of a point across its edges; get_edit(corner, corner, end vertex of their edge).
    // The groups whose members change get the smooth normal of their own facets.
    template <typename F>
    void edit_edges(const GEO::index_t vertex, F&& get_edit)
    {
        get_point_corners(m_geometry, vertex, m_corners);
        for (std::size_t i = 0, end = m_corners.size(); i < end; ++i) {
            m_corners[i].group_before = i;
            m_corners[i].group_after  = i;
        }
        for_each_side_pair(m_corners, [this, &get_edit](const std::size_t i, const std::size_t j, const std::size_t a, const std::size_t) {
            const bool is_joined = is_welded(m_corners[i].corner, m_corners[j].corner);
            if (is_joined) {
                join_groups(m_corners, &Point_corner::group_before, i, j);
            }
            const Edge_edit edit = get_edit(m_corners[i], m_corners[j], m_corners[i].vertices[a]);
            if ((edit == Edge_edit::join) || ((edit == Edge_edit::keep) && is_joined)) {
                join_groups(m_corners, &Point_corner::group_after, i, j);
            }
        });
        for (std::size_t group = 0, end = m_corners.size(); group < end; ++group) {
            m_members.clear();
            std::optional<std::size_t> group_before;
            bool                       is_changed = false;
            for (const Point_corner& corner : m_corners) {
                if (corner.group_after == group) {
                    m_members.push_back(corner.corner);
                    is_changed   = is_changed || (group_before.value_or(corner.group_before) != corner.group_before);
                    group_before = corner.group_before;
                }
            }
            if (m_members.empty()) {
                continue;
            }
            const std::size_t count_before = static_cast<std::size_t>(
                std::count_if(m_corners.begin(), m_corners.end(), [&group_before](const Point_corner& corner) { return corner.group_before == group_before.value(); })
            );
            if (is_changed || (count_before != m_members.size())) {
                weld(m_members);
            }
        }
    }

    void finish()
    {
        std::sort(m_out_normals.begin(), m_out_normals.end(), [](const Corner_normal& lhs, const Corner_normal& rhs) { return lhs.corner < rhs.corner; });
    }

private:
    [[nodiscard]] auto is_welded(const GEO::index_t lhs, const GEO::index_t rhs) const -> bool
    {
        return are_normals_welded(m_shown_normals[lhs], m_shown_normals[rhs]);
    }

    // Three or more corners, no two of them welded: hard edges start at the point in every direction, and no line ends there.
    [[nodiscard]] auto is_split_point(const GEO::index_t vertex) const -> bool
    {
        const std::span<const GEO::index_t> corners = m_geometry.get_vertex_corners(vertex);
        for (std::size_t i = 0, end = corners.size(); i < end; ++i) {
            for (std::size_t j = i + 1; j < end; ++j) {
                if (is_welded(corners[i], corners[j])) {
                    return false;
                }
            }
        }
        return corners.size() >= 3;
    }

    [[nodiscard]] auto get_facet_normal(const GEO::index_t corner) const -> GEO::vec3f
    {
        return GEO::normalize(mesh_facet_normalf(m_geometry.get_mesh(), m_geometry.get_corner_facet(corner)));
    }

    void set(const GEO::index_t corner, const GEO::vec3f& direction)
    {
        if (!has_direction(direction)) {
            return; // degenerate or opposite facets name no normal
        }
        const GEO::vec3f normal = GEO::normalize(direction);
        const GEO::vec3f shown  = m_shown_normals[corner];
        if (!has_direction(shown) || has_direction(normal - GEO::normalize(shown))) {
            m_out_normals.push_back(Corner_normal{.corner = corner, .normal = normal});
        }
    }

    const Geometry&             m_geometry;
    std::vector<Corner_normal>& m_out_normals;
    std::vector<GEO::vec3f>     m_shown_normals;
    std::vector<Point_corner>   m_corners;
    std::vector<GEO::index_t>   m_members;
};

} // anonymous namespace

auto is_hard_edge(const Geometry& geometry, const GEO::index_t edge, const std::span<const GEO::vec3f> shown_normals) -> bool
{
    const GEO::Mesh&                         mesh = geometry.get_mesh();
    const std::array<GEO::index_t, 2>        ends = {mesh.edges.vertex(edge, 0), mesh.edges.vertex(edge, 1)};
    std::array<std::optional<GEO::vec3f>, 2> normals; // of the first side, by end
    for (const GEO::index_t facet : geometry.get_edge_facets(edge)) {
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::index_t next        = mesh.facets.next_corner_around_facet(facet, corner);
            const GEO::index_t vertex      = mesh.facet_corners.vertex(corner);
            const GEO::index_t other       = mesh.facet_corners.vertex(next);
            const bool         is_forward  = (vertex == ends[0]) && (other == ends[1]);
            const bool         is_backward = (vertex == ends[1]) && (other == ends[0]);
            if (!is_forward && !is_backward) {
                continue;
            }
            const std::array<GEO::index_t, 2> side = is_forward ? std::array<GEO::index_t, 2>{corner, next} : std::array<GEO::index_t, 2>{next, corner};
            for (std::size_t end = 0; end < 2; ++end) {
                const GEO::vec3f& normal = shown_normals[side[end]];
                if (!normals[end].has_value()) {
                    normals[end] = normal;
                } else if (!are_normals_welded(normals[end].value(), normal)) {
                    return true;
                }
            }
        }
    }
    return false;
}

void compute_weld_state(const Geometry& geometry, const Normal_style normal_style, Weld_state& out_state)
{
    ERHE_PROFILE_FUNCTION();

    const GEO::Mesh&   mesh         = geometry.get_mesh();
    const std::size_t  corner_count = mesh.facet_corners.nb();
    out_state.groups       .clear();
    out_state.corners      .clear();
    out_state.corner_facets.clear();
    out_state.hard_edges   .clear();
    out_state.corner_groups.assign(corner_count, 0);
    if (!geometry.has_connectivity()) {
        for (const GEO::index_t facet : mesh.facets) {
            for (const GEO::index_t corner : mesh.facets.corners(facet)) {
                out_state.corner_groups[corner] = out_state.groups.size();
                out_state.groups       .push_back(Weld_state::Group{.vertex = mesh.facet_corners.vertex(corner), .first = out_state.corners.size(), .count = 1, .vertex_corner_count = 1});
                out_state.corners      .push_back(corner);
                out_state.corner_facets.push_back(facet);
            }
        }
        return;
    }

    std::vector<GEO::vec3f> normals;
    get_shown_normals(geometry, normal_style, normals);
    std::vector<GEO::index_t> remaining;
    for (const GEO::index_t vertex : mesh.vertices) {
        const std::span<const GEO::index_t> vertex_corners = geometry.get_vertex_corners(vertex);
        remaining.assign(vertex_corners.begin(), vertex_corners.end());
        std::sort(remaining.begin(), remaining.end());
        while (!remaining.empty()) {
            const GEO::index_t first_corner = remaining.front();
            const std::size_t  group        = out_state.groups.size();
            const std::size_t  first        = out_state.corners.size();
            std::erase_if(remaining, [&](const GEO::index_t corner) -> bool {
                if ((corner != first_corner) && !are_normals_welded(normals[first_corner], normals[corner])) {
                    return false;
                }
                out_state.corner_groups[corner] = group;
                out_state.corners      .push_back(corner);
                out_state.corner_facets.push_back(geometry.get_corner_facet(corner));
                return true;
            });
            out_state.groups.push_back(Weld_state::Group{.vertex = vertex, .first = first, .count = out_state.corners.size() - first, .vertex_corner_count = vertex_corners.size()});
        }
    }
    if (!geometry.has_edge_connectivity()) {
        return;
    }
    for (const GEO::index_t edge : mesh.edges) {
        if (is_hard_edge(geometry, edge, normals)) {
            out_state.hard_edges.push_back(edge);
        }
    }
}

void compute_weld_normals(
    const Geometry&                     geometry,
    const Normal_style                  normal_style,
    const Weld_action                   action,
    const Weld_elements                 kind,
    const std::span<const GEO::index_t> elements,
    std::vector<Corner_normal>&         out_normals
)
{
    ERHE_PROFILE_FUNCTION();

    using Edge_edit = Weld_builder::Edge_edit;
    const GEO::Mesh&          mesh = geometry.get_mesh();
    Weld_builder              builder{geometry, normal_style, out_normals};
    std::vector<GEO::index_t> sorted_elements{elements.begin(), elements.end()};
    sort_unique(sorted_elements);
    std::vector<GEO::index_t> corners;
    std::vector<GEO::index_t> vertices;

    switch (kind) {
        case Weld_elements::vertices:
        case Weld_elements::corners: {
            if (kind == Weld_elements::corners) {
                corners = sorted_elements;
            } else {
                for (const GEO::index_t vertex : sorted_elements) {
                    const std::span<const GEO::index_t> vertex_corners = geometry.get_vertex_corners(vertex);
                    corners.insert(corners.end(), vertex_corners.begin(), vertex_corners.end());
                }
            }
            if (action == Weld_action::unweld) {
                for (const GEO::index_t corner : corners) {
                    builder.unweld(corner);
                }
                break;
            }
            std::sort(corners.begin(), corners.end(), [&mesh](const GEO::index_t lhs, const GEO::index_t rhs) {
                const GEO::index_t lhs_vertex = mesh.facet_corners.vertex(lhs);
                const GEO::index_t rhs_vertex = mesh.facet_corners.vertex(rhs);
                return (lhs_vertex != rhs_vertex) ? (lhs_vertex < rhs_vertex) : (lhs < rhs);
            });
            for (std::size_t first = 0, end = corners.size(); first < end;) {
                std::size_t last = first + 1;
                while ((last < end) && (mesh.facet_corners.vertex(corners[last]) == mesh.facet_corners.vertex(corners[first]))) {
                    ++last;
                }
                // One selected corner has nothing to share its normal with.
                if ((kind == Weld_elements::vertices) || ((last - first) > 1)) {
                    builder.weld(std::span<const GEO::index_t>{corners}.subspan(first, last - first));
                }
                first = last;
            }
            break;
        }

        case Weld_elements::edges: {
            // Both directions of every edge, so that the edges of a point are one lookup.
            std::vector<std::pair<GEO::index_t, GEO::index_t>> selected;
            for (const GEO::index_t edge : sorted_elements) {
                const GEO::index_t v0 = mesh.edges.vertex(edge, 0);
                const GEO::index_t v1 = mesh.edges.vertex(edge, 1);
                selected.emplace_back(v0, v1);
                selected.emplace_back(v1, v0);
                vertices.push_back(v0);
                vertices.push_back(v1);
            }
            std::sort(selected.begin(), selected.end());
            sort_unique(vertices);
            for (const GEO::index_t vertex : vertices) {
                const auto is_selected = [&selected, vertex](const GEO::index_t end) -> bool {
                    return std::binary_search(selected.begin(), selected.end(), std::pair<GEO::index_t, GEO::index_t>{vertex, end});
                };
                const std::optional<GEO::index_t> line_end = (action == Weld_action::unweld) ? builder.find_continued_line(vertex, is_selected) : std::nullopt;
                builder.edit_edges(vertex, [&](const Point_corner&, const Point_corner&, const GEO::index_t end) -> Edge_edit {
                    if (is_selected(end)) {
                        return (action == Weld_action::weld) ? Edge_edit::join : Edge_edit::split;
                    }
                    return (line_end == end) ? Edge_edit::split : Edge_edit::keep;
                });
            }
            break;
        }

        case Weld_elements::facets: {
            std::vector<bool> is_selected(mesh.facets.nb(), false);
            for (const GEO::index_t facet : sorted_elements) {
                is_selected[facet] = true;
                for (const GEO::index_t corner : mesh.facets.corners(facet)) {
                    vertices.push_back(mesh.facet_corners.vertex(corner));
                }
            }
            sort_unique(vertices);
            for (const GEO::index_t vertex : vertices) {
                builder.edit_edges(vertex, [&](const Point_corner& lhs, const Point_corner& rhs, const GEO::index_t) -> Edge_edit {
                    if (action == Weld_action::weld) {
                        return (is_selected[lhs.facet] && is_selected[rhs.facet]) ? Edge_edit::join : Edge_edit::keep;
                    }
                    return (is_selected[lhs.facet] != is_selected[rhs.facet]) ? Edge_edit::split : Edge_edit::keep;
                });
            }
            break;
        }

        default: {
            ERHE_FATAL("bad weld elements");
        }
    }
    builder.finish();
}

void compute_reset_normals(
    const Geometry&                     geometry,
    const Normal_style                  normal_style,
    const Normal_reset                  reset,
    const float                         angle,
    const std::span<const GEO::index_t> corners,
    std::vector<Corner_normal>&         out_normals
)
{
    ERHE_PROFILE_FUNCTION();

    if (reset == Normal_reset::flat) {
        compute_weld_normals(geometry, normal_style, Weld_action::unweld, Weld_elements::corners, corners, out_normals);
        return;
    }
    const GEO::Mesh&          mesh = geometry.get_mesh();
    Weld_builder              builder{geometry, normal_style, out_normals};
    std::vector<GEO::index_t> sorted{corners.begin(), corners.end()};
    std::sort(sorted.begin(), sorted.end(), [&mesh](const GEO::index_t lhs, const GEO::index_t rhs) {
        const GEO::index_t lhs_vertex = mesh.facet_corners.vertex(lhs);
        const GEO::index_t rhs_vertex = mesh.facet_corners.vertex(rhs);
        return (lhs_vertex != rhs_vertex) ? (lhs_vertex < rhs_vertex) : (lhs < rhs);
    });
    const float min_cosine = std::cos(angle);
    for (std::size_t first = 0, end = sorted.size(); first < end;) {
        const GEO::index_t vertex = mesh.facet_corners.vertex(sorted[first]);
        std::size_t        last   = first + 1;
        while ((last < end) && (mesh.facet_corners.vertex(sorted[last]) == vertex)) {
            ++last;
        }
        builder.reset_point(vertex, std::span<const GEO::index_t>{sorted}.subspan(first, last - first), reset, min_cosine);
        first = last;
    }
    builder.finish();
}

auto get_area_weighted_normal(const Geometry& geometry, const std::span<const GEO::index_t> corners) -> std::optional<GEO::vec3f>
{
    std::vector<GEO::index_t> facets;
    facets.reserve(corners.size());
    for (const GEO::index_t corner : corners) {
        facets.push_back(geometry.get_corner_facet(corner));
    }
    sort_unique(facets);
    GEO::vec3f sum  {0.0f, 0.0f, 0.0f};
    float      total{0.0f};
    for (const GEO::index_t facet : facets) {
        const GEO::vec3f area = mesh_facet_normalf(geometry.get_mesh(), facet); // twice the area long
        sum   += area;
        total += GEO::length(area);
    }
    // Relative to the summed areas, so that the size of the mesh does not matter.
    const float length = GEO::length(sum);
    if (!(length > (c_min_direction_length * total))) {
        return {};
    }
    return (1.0f / length) * sum;
}

void compute_set_normals(
    const Geometry&                     geometry,
    const Normal_style                  normal_style,
    const std::span<const GEO::index_t> corners,
    const GEO::vec3f&                   normal,
    std::vector<Corner_normal>&         out_normals
)
{
    Weld_builder              builder{geometry, normal_style, out_normals};
    std::vector<GEO::index_t> sorted{corners.begin(), corners.end()};
    sort_unique(sorted);
    for (const GEO::index_t corner : sorted) {
        builder.set_normal(corner, normal);
    }
}

auto is_same_frame(const Corner_frame& lhs, const Corner_frame& rhs) -> bool
{
    return
        (lhs.handedness == rhs.handedness) &&
        (GEO::length(lhs.normal  - rhs.normal ) <= c_min_direction_length) &&
        (GEO::length(lhs.tangent - rhs.tangent) <= c_min_direction_length);
}

auto compute_regenerated_tangents(
    const Geometry&                     geometry,
    const Normal_style                  normal_style,
    const std::span<const GEO::index_t> corners,
    std::vector<Corner_frame_value>&    out_frames
) -> std::size_t
{
    ERHE_PROFILE_FUNCTION();

    out_frames.clear();
    // The generator works on a whole mesh, so it runs on a copy that stores the shown normals.
    GEO::Mesh scratch{3, true};
    scratch.copy(geometry.get_mesh(), true);
    Mesh_attributes scratch_attributes{scratch};
    std::vector<GEO::vec3f> normals;
    get_shown_normals(geometry, normal_style, normals);
    for (const GEO::index_t facet : scratch.facets) {
        for (const GEO::index_t corner : scratch.facets.corners(facet)) {
            scratch_attributes.corner_normal .set  (corner, normals[corner]);
            scratch_attributes.corner_tangent.unset(corner);
        }
    }
    if (!compute_mesh_tangents(scratch, {.texcoord_usage_index = 0})) {
        return 0;
    }

    std::vector<GEO::index_t> sorted{corners.begin(), corners.end()};
    sort_unique(sorted);
    std::size_t generated_count = 0;
    for (const GEO::index_t corner : sorted) {
        const std::optional<GEO::vec4f> tangent = scratch_attributes.corner_tangent.try_get(corner);
        if (!tangent.has_value()) {
            continue;
        }
        ++generated_count;
        const Corner_frame frame = orthonormalize(Raw_corner_frame{.normal = normals[corner], .tangent = tangent.value()});
        if (!is_same_frame(frame, resolve_corner_frame(geometry, corner, normal_style))) {
            out_frames.push_back(Corner_frame_value{.corner = corner, .frame = frame});
        }
    }
    return generated_count;
}

void Frame_carry::clear()
{
    m_corners       .clear();
    m_vertices      .clear();
    m_facets        .clear();
    m_context_facets.clear();
    m_facet_edges   .clear();
    m_supports      .clear();
    m_support_facets.clear();
}

auto Frame_carry::get_corners() const -> std::span<const Element>
{
    return m_corners;
}

auto Frame_carry::get_vertices() const -> std::span<const Vertex_element>
{
    return m_vertices;
}

auto Frame_carry::get_facets() const -> std::span<const Facet_element>
{
    return m_facets;
}

auto Frame_carry::get_context_facet(const GEO::index_t facet) const -> std::size_t
{
    const auto i = std::lower_bound(
        m_context_facets.begin(), m_context_facets.end(), facet,
        [](const Context_facet& entry, const GEO::index_t value) { return entry.facet < value; }
    );
    ERHE_VERIFY((i != m_context_facets.end()) && (i->facet == facet));
    return static_cast<std::size_t>(i - m_context_facets.begin());
}

void Frame_carry::finish_support(Support& support)
{
    support.count = m_support_facets.size() - support.first;
    for (std::size_t i = support.first, end = m_support_facets.size(); i < end; ++i) {
        support.before_sum += m_context_facets[m_support_facets[i]].before;
    }
}

auto Frame_carry::add_facet_support(const std::size_t context_facet, const GEO::vec3f& reference) -> std::size_t
{
    Support& support = m_supports.emplace_back();
    support.first     = m_support_facets.size();
    support.reference = reference;
    m_support_facets.push_back(context_facet);
    finish_support(support);
    return m_supports.size() - 1;
}

auto Frame_carry::add_vertex_support(const GEO::vec3f& reference) -> std::size_t
{
    Support& support = m_supports.emplace_back();
    support.first     = m_support_facets.size();
    support.reference = reference;
    for (const Vertex_corner& vertex_corner : m_vertex_corners) {
        m_support_facets.push_back(vertex_corner.context_facet);
    }
    finish_support(support);
    return m_supports.size() - 1;
}

auto Frame_carry::add_fan_support(const std::size_t fan, const GEO::vec3f& reference) -> std::size_t
{
    Support& support = m_supports.emplace_back();
    support.first     = m_support_facets.size();
    support.reference = reference;
    for (const Vertex_corner& vertex_corner : m_vertex_corners) {
        if ((vertex_corner.fan != c_no_fan) && fan_uses(fan, vertex_corner.fan)) {
            m_support_facets.push_back(vertex_corner.context_facet);
        }
    }
    finish_support(support);
    return m_supports.size() - 1;
}

auto Frame_carry::fan_uses(const std::size_t user, const std::size_t used) const -> bool
{
    const std::size_t partner = m_fans[user].partner;
    return (user == used) || (partner == used) || ((partner == c_all_tilted) && m_fans[used].is_tilted);
}

void Frame_carry::find_fans(const Mesh_attributes& attributes)
{
    m_fans.clear();
    for (Vertex_corner& vertex_corner : m_vertex_corners) {
        const std::optional<GEO::vec3f> normal = attributes.corner_normal.try_get(vertex_corner.corner);
        vertex_corner.fan = c_no_fan;
        if (!normal.has_value()) {
            continue;
        }
        for (std::size_t i = 0, end = m_fans.size(); i < end; ++i) {
            if (are_normals_welded(m_fans[i].normal, normal.value())) {
                vertex_corner.fan = i;
                break;
            }
        }
        if (vertex_corner.fan == c_no_fan) {
            vertex_corner.fan = m_fans.size();
            m_fans.emplace_back().normal = normal.value();
        }
        Fan& fan = m_fans[vertex_corner.fan];
        fan.sum += m_context_facets[vertex_corner.context_facet].before;
        ++fan.corner_count;
    }
}

void Frame_carry::choose_fan_facets()
{
    GEO::vec3f  tilted_sum  {0.0f, 0.0f, 0.0f};
    std::size_t tilted_count{0};
    for (Fan& fan : m_fans) {
        fan.partner   = c_no_fan;
        fan.error     = get_direction_error(fan.sum, fan.normal);
        // A fan of degenerate facets has no surface to be tilted from.
        fan.is_tilted = has_direction(fan.sum) && (fan.error >= c_same_normal_error);
        if (fan.is_tilted) {
            tilted_sum   += fan.sum;
            tilted_count += fan.corner_count;
        }
    }
    if ((tilted_count == 0) || (m_fans.size() == 1)) {
        return;
    }

    for (std::size_t i = 0, end = m_fans.size(); i < end; ++i) {
        Fan&        fan          = m_fans[i];
        std::size_t chosen_count = fan.corner_count;
        const auto consider = [&fan, &chosen_count](const std::size_t partner, const GEO::vec3f& sum, const std::size_t corner_count) {
            const float error       = get_direction_error(sum, fan.normal);
            const bool  is_exact    = error < c_same_normal_error;
            const bool  was_exact   = fan.error < c_same_normal_error;
            const bool  is_better   = is_exact
                ? (!was_exact || (corner_count > chosen_count))
                : (!was_exact && (fan.corner_count > 1) && (error < fan.error)); // a lone corner has no evidence of smoothing
            if (is_better) {
                fan.partner  = partner;
                fan.error    = error;
                chosen_count = corner_count;
            }
        };
        if (fan.is_tilted) {
            consider(c_all_tilted, tilted_sum, tilted_count);
        } else {
            consider(c_all_tilted, fan.sum + tilted_sum, fan.corner_count + tilted_count);
        }
        for (std::size_t j = 0; j < end; ++j) {
            if ((j != i) && m_fans[j].is_tilted) {
                consider(j, fan.sum + m_fans[j].sum, fan.corner_count + m_fans[j].corner_count);
            }
        }
    }
}

void Frame_carry::capture_vertex(const Geometry& geometry, const GEO::index_t vertex)
{
    const Mesh_attributes& attributes = geometry.get_attributes();

    // Ascending corners sum the normals in the order of compute_mesh_vertex_normal_smooth().
    m_vertex_corners.clear();
    for (const GEO::index_t corner : geometry.get_vertex_corners(vertex)) {
        m_vertex_corners.push_back(Vertex_corner{.corner = corner, .context_facet = get_context_facet(geometry.get_corner_facet(corner)), .fan = c_no_fan});
    }
    std::sort(m_vertex_corners.begin(), m_vertex_corners.end(), [](const Vertex_corner& lhs, const Vertex_corner& rhs) { return lhs.corner < rhs.corner; });

    Vertex_element& vertex_element = m_vertices.emplace_back();
    vertex_element.index         = vertex;
    vertex_element.before        = Stored_frame{attributes.vertex_normal.try_get(vertex), attributes.vertex_tangent.try_get(vertex), attributes.vertex_bitangent.try_get(vertex)};
    vertex_element.smooth_before = attributes.vertex_normal_smooth.try_get(vertex);
    vertex_element.support       = add_vertex_support(vertex_element.before.normal.value_or(GEO::vec3f{}));

    find_fans(attributes);
    choose_fan_facets();
    for (std::size_t i = 0, end = m_fans.size(); i < end; ++i) {
        // A tilted fan that no facets explain turns with the best explained fan that uses its facets.
        std::size_t source = i;
        if (m_fans[i].is_tilted && (m_fans[i].error >= c_same_normal_error)) {
            for (std::size_t j = 0; j < end; ++j) {
                const bool is_user = (j != i) && fan_uses(j, i);
                if (is_user && ((source == i) || (m_fans[j].error < m_fans[source].error))) {
                    source = j;
                }
            }
        }
        m_fans[i].support = add_fan_support(source, m_fans[i].normal);
    }

    for (const Vertex_corner& vertex_corner : m_vertex_corners) {
        const GEO::index_t corner  = vertex_corner.corner;
        Element&           element = m_corners.emplace_back();
        element.index  = corner;
        element.before = Stored_frame{attributes.corner_normal.try_get(corner), attributes.corner_tangent.try_get(corner), attributes.corner_bitangent.try_get(corner)};
        if (vertex_corner.fan != c_no_fan) {
            element.support = m_fans[vertex_corner.fan].support;
            continue;
        }
        // Without a stored normal the corner shows the facet normal or the vertex normal.
        const std::optional<GEO::vec3f> facet_normal     = attributes.facet_normal.try_get(m_context_facets[vertex_corner.context_facet].facet);
        const bool                      is_vertex_normal = !facet_normal.has_value() && vertex_element.before.normal.has_value();
        element.support = is_vertex_normal
            ? vertex_element.support
            : add_facet_support(vertex_corner.context_facet, facet_normal.value_or(GEO::vec3f{}));
    }
}

void Frame_carry::capture(const Geometry& geometry, const std::span<const GEO::index_t> moved_vertices)
{
    ERHE_PROFILE_FUNCTION();

    clear();
    const GEO::Mesh&       mesh       = geometry.get_mesh();
    const Mesh_attributes& attributes = geometry.get_attributes();

    m_scratch_facets.clear();
    for (const GEO::index_t vertex : moved_vertices) {
        for (const GEO::index_t corner : geometry.get_vertex_corners(vertex)) {
            m_scratch_facets.push_back(geometry.get_corner_facet(corner));
        }
    }
    sort_unique(m_scratch_facets);

    m_scratch_vertices.clear();
    for (const GEO::index_t facet : m_scratch_facets) {
        Facet_element& element = m_facets.emplace_back();
        element.index           = facet;
        element.centroid_before = attributes.facet_centroid.try_get(facet);
        element.center_before   = mesh_facet_centerf(mesh, facet);
        element.before = Stored_frame{attributes.facet_normal.try_get(facet), attributes.facet_tangent.try_get(facet), attributes.facet_bitangent.try_get(facet)};
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            m_scratch_vertices.push_back(mesh.facet_corners.vertex(corner));
        }
    }
    sort_unique(m_scratch_vertices);

    m_scratch_facets.clear();
    for (const GEO::index_t vertex : m_scratch_vertices) {
        for (const GEO::index_t corner : geometry.get_vertex_corners(vertex)) {
            m_scratch_facets.push_back(geometry.get_corner_facet(corner));
        }
    }
    sort_unique(m_scratch_facets);

    // m_facets is a sorted subset of the context facets.
    std::size_t moved_element = 0;
    for (const GEO::index_t facet : m_scratch_facets) {
        Context_facet& context_facet = m_context_facets.emplace_back();
        context_facet.facet  = facet;
        context_facet.before = GEO::normalize(mesh_facet_normalf(mesh, facet));
        context_facet.after  = context_facet.before;
        add_facet_edges(mesh, context_facet);
        if ((moved_element < m_facets.size()) && (m_facets[moved_element].index == facet)) {
            context_facet.moved_element = moved_element;
            m_facets[moved_element].support = add_facet_support(m_context_facets.size() - 1, m_facets[moved_element].before.normal.value_or(GEO::vec3f{}));
            ++moved_element;
        }
    }

    for (const GEO::index_t vertex : m_scratch_vertices) {
        capture_vertex(geometry, vertex);
    }
    update(mesh);
}

void Frame_carry::add_facet_edges(const GEO::Mesh& mesh, Context_facet& context_facet)
{
    context_facet.first_edge = m_facet_edges.size();
    for (const GEO::index_t corner : mesh.facets.corners(context_facet.facet)) {
        const GEO::index_t from   = mesh.facet_corners.vertex(corner);
        const GEO::index_t to     = mesh.facet_corners.vertex(mesh.facets.next_corner_around_facet(context_facet.facet, corner));
        m_facet_edges.push_back(Facet_edge{.from = from, .to = to, .before = get_edge_vector(mesh, from, to)});
    }
    context_facet.edge_count = m_facet_edges.size() - context_facet.first_edge;
    update_edges(mesh, context_facet);
}

void Frame_carry::update_edges(const GEO::Mesh& mesh, Context_facet& context_facet) const
{
    context_facet.edge_products       = glm::dmat3{0.0};
    context_facet.edge_length_product = 0.0;
    for (std::size_t i = context_facet.first_edge, end = context_facet.first_edge + context_facet.edge_count; i < end; ++i) {
        const Facet_edge& edge  = m_facet_edges[i];
        const glm::dvec3  after = get_edge_vector(mesh, edge.from, edge.to);
        context_facet.edge_products       += glm::outerProduct(edge.before, after);
        context_facet.edge_length_product += glm::length(edge.before) * glm::length(after);
    }
}

// The least squares angle about `axis` from the support's edges before, turned by `arc`, to its edges after.
auto Frame_carry::get_twist(const Support& support, const glm::dquat& arc, const glm::dvec3& axis) const -> double
{
    glm::dmat3 products{0.0};
    double     length_product = 0.0;
    for (std::size_t i = support.first, end = support.first + support.count; i < end; ++i) {
        const Context_facet& context_facet = m_context_facets[m_support_facets[i]];
        products       += context_facet.edge_products;
        length_product += context_facet.edge_length_product;
    }
    const glm::dmat3 turned = glm::mat3_cast(arc) * products; // turned[j][i]: component i before, j after
    const glm::dvec3 cross{turned[2][1] - turned[1][2], turned[0][2] - turned[2][0], turned[1][0] - turned[0][1]};
    const double     sine   = glm::dot(axis, cross);
    const double     cosine = turned[0][0] + turned[1][1] + turned[2][2] - glm::dot(axis, turned * axis);
    if (std::hypot(sine, cosine) <= (c_min_twist_fit * length_product)) {
        return 0.0;
    }
    const double angle = std::atan2(sine, cosine);
    return (std::abs(angle) < c_min_twist) ? 0.0 : angle;
}

void Frame_carry::turn(Element& element) const
{
    element.after = element.before;
    const Support& support = m_supports[element.support];
    if (!support.is_turned) {
        return;
    }
    if (element.before.normal.has_value()) {
        const GEO::vec3f& normal = element.before.normal.value();
        // A zero normal cannot turn: it takes the direction of the surface.
        element.after.normal = has_direction(normal) ? rotate(support.rotation, normal) : GEO::normalize(support.after_sum);
    }
    if (element.before.tangent.has_value()) {
        const GEO::vec4f& tangent = element.before.tangent.value();
        element.after.tangent = GEO::vec4f{rotate(support.rotation, xyz(tangent)), tangent.w};
    }
    if (element.before.bitangent.has_value()) {
        element.after.bitangent = rotate(support.rotation, element.before.bitangent.value());
    }
}

void Frame_carry::update(const GEO::Mesh& mesh)
{
    ERHE_PROFILE_FUNCTION();

    for (Context_facet& context_facet : m_context_facets) {
        if (context_facet.moved_element.has_value()) {
            context_facet.after = GEO::normalize(mesh_facet_normalf(mesh, context_facet.facet));
            update_edges(mesh, context_facet);
        }
    }

    for (Support& support : m_supports) {
        support.after_sum = GEO::vec3f{0.0f, 0.0f, 0.0f};
        for (std::size_t i = support.first, end = support.first + support.count; i < end; ++i) {
            support.after_sum += m_context_facets[m_support_facets[i]].after;
        }
        support.is_turned = false;
        support.rotation  = glm::dquat{1.0, 0.0, 0.0, 0.0};
        if (!has_direction(support.after_sum)) {
            continue;
        }
        const GEO::vec3f& from      = has_direction(support.before_sum) ? support.before_sum : support.reference;
        const bool        is_swung  = !is_equal(support.before_sum, support.after_sum);
        const glm::dquat  arc       = (is_swung && has_direction(from)) ? get_shortest_arc(from, support.after_sum) : support.rotation;
        const glm::dvec3  direction = glm::normalize(glm::dvec3{support.after_sum.x, support.after_sum.y, support.after_sum.z});
        const double      twist     = get_twist(support, arc, direction);
        support.rotation  = (twist != 0.0) ? (glm::angleAxis(twist, direction) * arc) : arc;
        support.is_turned = is_swung || (twist != 0.0);
    }

    for (Element& element : m_corners) {
        turn(element);
    }
    for (Vertex_element& element : m_vertices) {
        turn(element);
        const GEO::vec3f& sum = m_supports[element.support].after_sum;
        element.smooth_after = has_direction(sum) ? std::optional<GEO::vec3f>{GEO::normalize(sum)} : element.smooth_before;
    }
    for (Facet_element& element : m_facets) {
        turn(element);
        element.centroid_after = element.centroid_before;
        const GEO::vec3f center = mesh_facet_centerf(mesh, element.index);
        if (element.centroid_before.has_value() && !is_equal(center, element.center_before)) {
            // One placed elsewhere than at the center keeps its offset.
            const GEO::vec3f& before = element.centroid_before.value();
            element.centroid_after = is_equal(before, element.center_before) ? center : (before + (center - element.center_before));
        }
    }
    for (const Context_facet& context_facet : m_context_facets) {
        if (context_facet.moved_element.has_value() && has_direction(context_facet.after)) {
            Stored_frame& after = m_facets[context_facet.moved_element.value()].after;
            if (after.normal.has_value()) {
                after.normal = context_facet.after;
            }
        }
    }
}

void Frame_carry::write(Mesh_attributes& attributes, const Frame_carry_state state) const
{
    const auto write_frame = [state](const Element& element, Attribute_present<GEO::vec3f>& normal, Attribute_present<GEO::vec4f>& tangent, Attribute_present<GEO::vec3f>& bitangent) {
        const Stored_frame& frame = (state == Frame_carry_state::after) ? element.after : element.before;
        if (frame.normal.has_value()) {
            normal.set(element.index, frame.normal.value());
        }
        if (frame.tangent.has_value()) {
            tangent.set(element.index, frame.tangent.value());
        }
        if (frame.bitangent.has_value()) {
            bitangent.set(element.index, frame.bitangent.value());
        }
    };
    for (const Element& element : m_corners) {
        write_frame(element, attributes.corner_normal, attributes.corner_tangent, attributes.corner_bitangent);
    }
    for (const Facet_element& element : m_facets) {
        write_frame(element, attributes.facet_normal, attributes.facet_tangent, attributes.facet_bitangent);
        const std::optional<GEO::vec3f>& centroid = (state == Frame_carry_state::after) ? element.centroid_after : element.centroid_before;
        if (centroid.has_value()) {
            attributes.facet_centroid.set(element.index, centroid.value());
        }
    }
    for (const Vertex_element& element : m_vertices) {
        write_frame(element, attributes.vertex_normal, attributes.vertex_tangent, attributes.vertex_bitangent);
        const std::optional<GEO::vec3f>& smooth = (state == Frame_carry_state::after) ? element.smooth_after : element.smooth_before;
        if (smooth.has_value()) {
            attributes.vertex_normal_smooth.set(element.index, smooth.value());
        } else {
            attributes.vertex_normal_smooth.unset(element.index);
        }
    }
}

template <typename Self, typename F>
void Stored_frame_values::for_each(Self& self, F&& f)
{
    f(self.m_corner_normal,        &Mesh_attributes::corner_normal);
    f(self.m_corner_tangent,       &Mesh_attributes::corner_tangent);
    f(self.m_corner_bitangent,     &Mesh_attributes::corner_bitangent);
    f(self.m_facet_centroid,       &Mesh_attributes::facet_centroid);
    f(self.m_facet_normal,         &Mesh_attributes::facet_normal);
    f(self.m_facet_tangent,        &Mesh_attributes::facet_tangent);
    f(self.m_facet_bitangent,      &Mesh_attributes::facet_bitangent);
    f(self.m_vertex_normal,        &Mesh_attributes::vertex_normal);
    f(self.m_vertex_tangent,       &Mesh_attributes::vertex_tangent);
    f(self.m_vertex_bitangent,     &Mesh_attributes::vertex_bitangent);
    f(self.m_vertex_normal_smooth, &Mesh_attributes::vertex_normal_smooth);
}

void Frame_carry::get_changed_before_values(Stored_frame_values& out_values) const
{
    out_values.clear();
    const auto add = []<typename T>(Stored_frame_values::Values<T>& out, const GEO::index_t element, const std::optional<T>& before, const std::optional<T>& after) {
        if (before.has_value() && (!after.has_value() || (std::memcmp(&before.value(), &after.value(), sizeof(T)) != 0))) {
            out.elements.push_back(element);
            out.values  .push_back(before.value());
        }
    };
    for (const Element& element : m_corners) {
        add(out_values.m_corner_normal,    element.index, element.before.normal,    element.after.normal);
        add(out_values.m_corner_tangent,   element.index, element.before.tangent,   element.after.tangent);
        add(out_values.m_corner_bitangent, element.index, element.before.bitangent, element.after.bitangent);
    }
    for (const Facet_element& element : m_facets) {
        add(out_values.m_facet_centroid,  element.index, element.centroid_before,  element.centroid_after);
        add(out_values.m_facet_normal,    element.index, element.before.normal,    element.after.normal);
        add(out_values.m_facet_tangent,   element.index, element.before.tangent,   element.after.tangent);
        add(out_values.m_facet_bitangent, element.index, element.before.bitangent, element.after.bitangent);
    }
    for (const Vertex_element& element : m_vertices) {
        add(out_values.m_vertex_normal,        element.index, element.before.normal,    element.after.normal);
        add(out_values.m_vertex_tangent,       element.index, element.before.tangent,   element.after.tangent);
        add(out_values.m_vertex_bitangent,     element.index, element.before.bitangent, element.after.bitangent);
        add(out_values.m_vertex_normal_smooth, element.index, element.smooth_before,    element.smooth_after);
        if (!element.smooth_before.has_value() && element.smooth_after.has_value()) {
            out_values.m_absent_vertex_normal_smooth.push_back(element.index);
        }
    }
    Stored_frame_values::for_each(out_values, [](auto& values, auto) {
        values.elements.shrink_to_fit();
        values.values  .shrink_to_fit();
    });
    out_values.m_absent_vertex_normal_smooth.shrink_to_fit();
}

void Stored_frame_values::restore(Mesh_attributes& attributes) const
{
    for_each(*this, [&attributes](const auto& values, const auto attribute) {
        for (std::size_t i = 0, end = values.elements.size(); i < end; ++i) {
            (attributes.*attribute).set(values.elements[i], values.values[i]);
        }
    });
    for (const GEO::index_t vertex : m_absent_vertex_normal_smooth) {
        attributes.vertex_normal_smooth.unset(vertex);
    }
}

void Stored_frame_values::clear()
{
    *this = Stored_frame_values{};
}

auto Stored_frame_values::get_byte_count() const -> std::size_t
{
    std::size_t byte_count = m_absent_vertex_normal_smooth.capacity() * sizeof(GEO::index_t);
    for_each(*this, [&byte_count](const auto& values, const auto) {
        byte_count += (values.elements.capacity() * sizeof(values.elements[0])) + (values.values.capacity() * sizeof(values.values[0]));
    });
    return byte_count;
}

} // namespace erhe::geometry
