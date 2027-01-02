#include "erhe_geometry/operation/divide_concave_facets.hpp"

#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/planar_mesh.hpp"

#include <geogram/mesh/mesh.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>
#include <utility>

namespace erhe::geometry::operation {

namespace {

constexpr const char* c_source_facet_attribute = "divide_source_facet"; // until the operation ends

// A corner of a piece is this many steps of float away from the line through its neighbors.
constexpr double c_least_height_steps = 4.0;

// The larger side of a facet's bounds in its plane, in units: more steps than float has.
constexpr double c_planar_extent = 1073741824.0; // 2^30

constexpr double c_default_flat_share = 1.0e-5;

enum class Facet_shape : unsigned int
{
    convex = 0,
    divided,
    not_flat,
    crossed,
    thin
};

[[nodiscard]] auto cross_2d(const glm::dvec2& a, const glm::dvec2& b) -> double
{
    return (a.x * b.y) - (a.y * b.x);
}

class Divide_concave_facets : public Geometry_operation
{
public:
    Divide_concave_facets(const Geometry& source, Geometry& destination, const Divide_concave_facets_options& options)
        : Geometry_operation{source, destination}
        , m_options         {options}
    {
    }

    void build(Divide_concave_facets_result& result);

private:
    [[nodiscard]] auto divide(GEO::index_t facet) -> Facet_shape; // divided: m_pieces has the local corners of each piece
    [[nodiscard]] auto has_convex_corners(std::span<const uint32_t> corners) const -> bool;

    Divide_concave_facets_options      m_options;
    double                             m_flat_distance{0.0};
    std::vector<glm::dvec3>            m_positions; // of the corners of the facet
    std::vector<glm::dvec2>            m_planar;    // the same in the plane, counter-clockwise
    std::vector<uint32_t>              m_corners;
    std::vector<Region_point>          m_points;
    std::vector<Planar_edge>           m_edges;
    std::vector<Region_triangle>       m_triangles;
    std::vector<std::vector<uint32_t>> m_pieces;
};

auto Divide_concave_facets::has_convex_corners(const std::span<const uint32_t> corners) const -> bool
{
    for (std::size_t i = 0, n = corners.size(); i < n; ++i) {
        const glm::dvec2 ab = m_planar[corners[(i + 1) % n]] - m_planar[corners[i]];
        const glm::dvec2 bc = m_planar[corners[(i + 2) % n]] - m_planar[corners[(i + 1) % n]];
        if (!(cross_2d(ab, bc) > (m_options.least_turn_sine * glm::length(ab) * glm::length(bc)))) {
            return false;
        }
    }
    return true;
}

auto Divide_concave_facets::divide(const GEO::index_t facet) -> Facet_shape
{
    const GEO::index_t n = source_mesh.facets.nb_vertices(facet);
    if (n < 3) {
        return Facet_shape::convex;
    }
    m_positions.clear();
    glm::dvec3 mean {0.0};
    double     reach{0.0};
    for (GEO::index_t i = 0; i < n; ++i) {
        const GEO::vec3f p = get_pointf(source_mesh.vertices, source_mesh.facets.vertex(facet, i));
        m_positions.emplace_back(p.x, p.y, p.z);
        mean += m_positions.back();
        reach = std::max({reach, std::abs(m_positions.back().x), std::abs(m_positions.back().y), std::abs(m_positions.back().z)});
    }
    mean /= static_cast<double>(n);
    glm::dvec3 vector_area{0.0};
    for (GEO::index_t i = 0; i < n; ++i) {
        vector_area += glm::cross(m_positions[i] - mean, m_positions[(i + 1) % n] - mean);
    }
    const double area = glm::length(vector_area);
    if (!(area > 0.0) || !std::isfinite(area)) {
        return Facet_shape::crossed;
    }

    // Axes of the plane: right x up is the normal
    const glm::dvec3 normal = vector_area / area;
    const glm::dvec3 size   = glm::abs(normal);
    const glm::dvec3 side   = ((size.x <= size.y) && (size.x <= size.z)) ? glm::dvec3{1.0, 0.0, 0.0} : (size.y <= size.z) ? glm::dvec3{0.0, 1.0, 0.0} : glm::dvec3{0.0, 0.0, 1.0};
    const glm::dvec3 right  = glm::normalize(glm::cross(side, normal));
    const glm::dvec3 up     = glm::cross(normal, right);
    m_planar.clear();
    m_corners.clear();
    glm::dvec2 low {std::numeric_limits<double>::max()};
    glm::dvec2 high{std::numeric_limits<double>::lowest()};
    double     height{0.0};
    for (GEO::index_t i = 0; i < n; ++i) {
        const glm::dvec3 p = m_positions[i] - mean;
        m_planar.emplace_back(glm::dot(p, right), glm::dot(p, up));
        m_corners.push_back(i);
        low    = glm::min(low,  m_planar.back());
        high   = glm::max(high, m_planar.back());
        height = std::max(height, std::abs(glm::dot(p, normal)));
    }

    // A convex outline turns left at every corner and goes around once: up and down change twice.
    int turn_overs = 0;
    const auto goes_up = [](const glm::dvec2& v) { return (v.y > 0.0) || ((v.y == 0.0) && (v.x > 0.0)); };
    for (GEO::index_t i = 0; i < n; ++i) {
        turn_overs += (goes_up(m_planar[(i + 1) % n] - m_planar[i]) != goes_up(m_planar[(i + 2) % n] - m_planar[(i + 1) % n])) ? 1 : 0;
    }
    if ((turn_overs == 2) && has_convex_corners(m_corners)) {
        return Facet_shape::convex;
    }
    if (n == 3) {
        return Facet_shape::thin;
    }
    if (height > m_flat_distance) {
        return Facet_shape::not_flat;
    }

    // In the plane, as integers
    const double extent = std::max(high.x - low.x, high.y - low.y);
    if (!(extent > 0.0)) {
        return Facet_shape::crossed;
    }
    int exponent = 0;
    static_cast<void>(std::frexp(c_planar_extent / extent, &exponent));
    const double units = std::ldexp(1.0, exponent - 1);
    m_points.clear();
    m_edges.clear();
    for (GEO::index_t i = 0; i < n; ++i) {
        m_points.push_back(Region_point{
            .x = static_cast<int64_t>(std::llround((m_planar[i].x - low.x) * units)),
            .y = static_cast<int64_t>(std::llround((m_planar[i].y - low.y) * units))
        });
        m_edges.emplace_back(i, (i + 1) % n);
    }
    std::sort(m_edges.begin(), m_edges.end());
    {
        std::vector<Region_point> places = m_points;
        std::sort(places.begin(), places.end());
        if (std::adjacent_find(places.begin(), places.end()) != places.end()) {
            return Facet_shape::crossed; // two vertices at one place
        }
    }
    if (!triangulate_planar(m_points, m_edges, m_triangles)) {
        return Facet_shape::crossed;
    }
    Int128 twice_area;
    for (GEO::index_t i = 0; i < n; ++i) {
        const Region_point& p = m_points[i];
        const Region_point& q = m_points[(i + 1) % n];
        twice_area += Int128::product(p.x, q.y) - Int128::product(q.x, p.y);
    }
    for (const Region_triangle& triangle : m_triangles) {
        const Region_point& a             = m_points[triangle[0]];
        const Region_point& b             = m_points[triangle[1]];
        const Region_point& c             = m_points[triangle[2]];
        const Int128        triangle_area = Int128::product(b.x - a.x, c.y - a.y) - Int128::product(b.y - a.y, c.x - a.x);
        if (triangle_area.sign() <= 0) {
            return Facet_shape::crossed;
        }
        twice_area = twice_area - triangle_area;
    }
    Planar_half_edges half_edges{m_triangles};
    if ((twice_area.sign() != 0) || std::ranges::any_of(m_edges, [&half_edges](const Planar_edge& edge) { return half_edges.find(edge.first, edge.second) == Planar_half_edges::none; })) {
        return Facet_shape::crossed; // parts lie on each other, or a vertex is on an edge
    }
    half_edges.join_convex(m_points, c_least_height_steps * static_cast<double>(std::numeric_limits<float>::epsilon()) * reach * units);

    m_pieces.clear();
    for (uint32_t h = 0, end = static_cast<uint32_t>(half_edges.next.size()); h < end; ++h) {
        if (half_edges.is_gone[h]) {
            continue;
        }
        std::vector<uint32_t>& piece = m_pieces.emplace_back();
        for (uint32_t i = h; !half_edges.is_gone[i]; i = half_edges.next[i]) {
            half_edges.is_gone[i] = true;
            piece.push_back(half_edges.origin[i]);
        }
        std::rotate(piece.begin(), std::min_element(piece.begin(), piece.end()), piece.end());
        if (!has_convex_corners(piece)) {
            return Facet_shape::thin;
        }
    }
    std::sort(m_pieces.begin(), m_pieces.end());
    return Facet_shape::divided;
}

void Divide_concave_facets::build(Divide_concave_facets_result& result)
{
    if (m_options.flat_distance.has_value()) {
        m_flat_distance = m_options.flat_distance.value();
    } else {
        constexpr float max_float = std::numeric_limits<float>::max();
        GEO::vec3f low { max_float,  max_float,  max_float}; // one value in braces would set x only
        GEO::vec3f high{-max_float, -max_float, -max_float};
        for (const GEO::index_t corner : source_mesh.facet_corners) {
            const GEO::vec3f p = get_pointf(source_mesh.vertices, source_mesh.facet_corners.vertex(corner));
            for (GEO::index_t i = 0; i < 3; ++i) {
                low [i] = std::min(low [i], p[i]);
                high[i] = std::max(high[i], p[i]);
            }
        }
        m_flat_distance = c_default_flat_share * static_cast<double>(std::max({0.0f, high.x - low.x, high.y - low.y, high.z - low.z}));
    }

    make_dst_vertices_from_src_vertices();
    std::vector<GEO::index_t> source_facets;
    for (const GEO::index_t src_facet : source_mesh.facets) {
        const Facet_shape shape = divide(src_facet);
        switch (shape) {
            case Facet_shape::convex:   break;
            case Facet_shape::divided:  ++result.divided_count;  break;
            case Facet_shape::not_flat: ++result.not_flat_count; break;
            case Facet_shape::crossed:  ++result.crossed_count;  break;
            case Facet_shape::thin:     ++result.thin_count;     break;
        }
        if (shape != Facet_shape::divided) {
            const GEO::index_t dst_facet = make_new_dst_facet_from_src_facet(src_facet, source_mesh.facets.nb_vertices(src_facet));
            add_facet_corners(dst_facet, src_facet);
            source_facets.push_back(src_facet);
            continue;
        }
        result.piece_count += m_pieces.size();
        for (const std::vector<uint32_t>& piece : m_pieces) {
            const GEO::index_t dst_facet = make_new_dst_facet_from_src_facet(src_facet, static_cast<GEO::index_t>(piece.size()));
            for (GEO::index_t i = 0, end = static_cast<GEO::index_t>(piece.size()); i < end; ++i) {
                make_new_dst_corner_from_src_corner(dst_facet, i, source_mesh.facets.corner(src_facet, piece[i]));
            }
            source_facets.push_back(src_facet);
        }
    }
    {
        GEO::Attribute<GEO::index_t> attribute{destination_mesh.facets.attributes(), c_source_facet_attribute};
        for (const GEO::index_t facet : destination_mesh.facets) {
            attribute[facet] = source_facets[facet];
        }
    }

    post_processing(structural_post_process_flags);

    {
        GEO::Attribute<GEO::index_t> attribute{destination_mesh.facets.attributes(), c_source_facet_attribute};
        result.source_facets.assign(destination_mesh.facets.nb(), GEO::NO_INDEX);
        for (const GEO::index_t facet : destination_mesh.facets) {
            result.source_facets[facet] = attribute[facet];
        }
    }
    destination_mesh.facets.attributes().delete_attribute_store(c_source_facet_attribute);
}

} // anonymous namespace

void divide_concave_facets(
    const Geometry&                      source,
    Geometry&                            destination,
    const Divide_concave_facets_options& options,
    Divide_concave_facets_result*        result
)
{
    Divide_concave_facets_result report;
    Divide_concave_facets        operation{source, destination, options};
    operation.build(report);
    if (result != nullptr) {
        *result = std::move(report);
    }
}

} // namespace erhe::geometry::operation
