#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/mesh_report.hpp"
#include "erhe_geometry/operation/bevel_edges.hpp"
#include "erhe_geometry/operation/divide_concave_facets.hpp"

#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <numbers>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

// doc/erhe/geometry.md "Dividing concave facets"
namespace {

using namespace erhe::geometry;
using erhe::geometry::operation::Bevel_edges_options;
using erhe::geometry::operation::Bevel_edges_result;
using erhe::geometry::operation::Bevel_overlap;
using erhe::geometry::operation::Divide_concave_facets_options;
using erhe::geometry::operation::Divide_concave_facets_result;
using erhe::geometry::operation::divide_concave_facets;

using Geometry_ptr = std::unique_ptr<Geometry>;
using Outline      = std::vector<glm::dvec2>; // counter-clockwise seen from above, in (x, -z)
using Edge_set     = std::set<std::pair<GEO::index_t, GEO::index_t>>;

constexpr double c_consumer_sine = 1.0e-6; // what check_kit_mesh() of the editor asks of a corner

[[nodiscard]] auto get_position(const Geometry& geometry, const GEO::index_t vertex) -> glm::dvec3
{
    const GEO::vec3f p = get_pointf(geometry.get_mesh().vertices, vertex);
    return glm::dvec3{p.x, p.y, p.z};
}

[[nodiscard]] auto get_vector_area(const Geometry& geometry, const GEO::index_t facet) -> glm::dvec3
{
    const GEO::Mesh& mesh  = geometry.get_mesh();
    const glm::dvec3 first = get_position(geometry, mesh.facets.vertex(facet, 0));
    glm::dvec3       sum{0.0};
    for (GEO::index_t i = 1; (i + 1) < mesh.facets.nb_corners(facet); ++i) {
        sum += glm::cross(get_position(geometry, mesh.facets.vertex(facet, i)) - first, get_position(geometry, mesh.facets.vertex(facet, i + 1)) - first);
    }
    return 0.5 * sum;
}

// Whether a corner is straight, points inward or has almost no angle, in double and in float as the consumer computes it.
[[nodiscard]] auto is_strictly_convex(const Geometry& geometry, const GEO::index_t facet) -> bool
{
    const GEO::Mesh&   mesh     = geometry.get_mesh();
    const GEO::index_t n        = mesh.facets.nb_corners(facet);
    const glm::dvec3   normal   = glm::normalize(get_vector_area(geometry, facet));
    const glm::vec3    normal_f = glm::vec3{normal};
    for (GEO::index_t i = 0; i < n; ++i) {
        const glm::dvec3 a  = get_position(geometry, mesh.facets.vertex(facet, i));
        const glm::dvec3 b  = get_position(geometry, mesh.facets.vertex(facet, (i + 1) % n));
        const glm::dvec3 c  = get_position(geometry, mesh.facets.vertex(facet, (i + 2) % n));
        const glm::dvec3 ab = b - a;
        const glm::dvec3 bc = c - b;
        if (!(glm::dot(glm::cross(ab, bc), normal) > (c_consumer_sine * glm::length(ab) * glm::length(bc)))) {
            return false;
        }
        const glm::vec3 ab_f = glm::vec3{b} - glm::vec3{a};
        const glm::vec3 bc_f = glm::vec3{c} - glm::vec3{b};
        if (!(glm::dot(glm::cross(ab_f, bc_f), normal_f) > (static_cast<float>(c_consumer_sine) * glm::length(ab_f) * glm::length(bc_f)))) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] auto count_concave_facets(const Geometry& geometry) -> std::size_t
{
    std::size_t count = 0;
    for (const GEO::index_t facet : geometry.get_mesh().facets) {
        count += is_strictly_convex(geometry, facet) ? 0 : 1;
    }
    return count;
}

[[nodiscard]] auto get_report(const Geometry& geometry) -> Mesh_report
{
    Mesh_report_scratch scratch;
    Mesh_report         report;
    compute_mesh_report(geometry, scratch, report);
    return report;
}

template <typename T>
[[nodiscard]] auto is_same_bits(const T& a, const T& b) -> bool
{
    return std::memcmp(&a, &b, sizeof(T)) == 0;
}

// A prism over the outline from y = 0 to the height, each end one facet, moved by the transform. Tags bottom, top and side,
// texture coordinates on every corner, and sharpness on the edges of the top.
[[nodiscard]] auto make_prism(const Outline& outline, const double height, const glm::dmat4& transform = glm::dmat4{1.0}) -> Geometry_ptr
{
    Geometry_ptr       geometry = std::make_unique<Geometry>("prism");
    GEO::Mesh&         mesh     = geometry->get_mesh();
    const GEO::index_t count    = static_cast<GEO::index_t>(outline.size());
    mesh.vertices.set_single_precision();
    mesh.vertices.create_vertices(2 * count);
    for (GEO::index_t i = 0; i < count; ++i) {
        for (const GEO::index_t end : {0u, 1u}) {
            const glm::dvec3 p = glm::dvec3{transform * glm::dvec4{outline[i].x, (end == 0) ? 0.0 : height, -outline[i].y, 1.0}};
            set_pointf(mesh.vertices, i + (end * count), GEO::vec3f{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
        }
    }
    const GEO::index_t bottom = mesh.facets.create_polygon(count);
    const GEO::index_t top    = mesh.facets.create_polygon(count);
    for (GEO::index_t i = 0; i < count; ++i) {
        mesh.facets.set_vertex(bottom, i, count - 1 - i);
        mesh.facets.set_vertex(top,    i, i + count);
    }
    std::vector<GEO::index_t> sides;
    for (GEO::index_t i = 0; i < count; ++i) {
        const GEO::index_t next = (i + 1) % count;
        sides.push_back(mesh.facets.create_quad(i, next, next + count, i + count));
    }
    for (const GEO::index_t corner : mesh.facet_corners) {
        const GEO::index_t vertex = mesh.facet_corners.vertex(corner);
        const glm::dvec2&  p      = outline[vertex % count];
        geometry->get_attributes().corner_texcoord_0.set(corner, GEO::vec2f{static_cast<float>(p.x + (0.1 * static_cast<double>(corner))), static_cast<float>(p.y)});
    }
    geometry->process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
    geometry->add_facet_tag(std::vector<GEO::index_t>{bottom}, "bottom");
    geometry->add_facet_tag(std::vector<GEO::index_t>{top},    "top");
    geometry->add_facet_tag(sides,                             "side");
    for (GEO::index_t i = 0; i < count; ++i) {
        geometry->set_edge_sharpness(i + count, ((i + 1) % count) + count, 1.0f + static_cast<float>(i));
    }
    return geometry;
}

[[nodiscard]] auto get_sharp_edges(const Geometry& geometry) -> std::map<std::pair<GEO::index_t, GEO::index_t>, float>
{
    std::map<std::pair<GEO::index_t, GEO::index_t>, float> edges;
    const GEO::Mesh& mesh = geometry.get_mesh();
    for (const GEO::index_t edge : mesh.edges) {
        const std::optional<float> sharpness = geometry.get_attributes().edge_sharpness.try_get(edge);
        if (sharpness.has_value()) {
            edges.emplace(std::minmax(mesh.edges.vertex(edge, 0), mesh.edges.vertex(edge, 1)), sharpness.value());
        }
    }
    return edges;
}

class Divided
{
public:
    Geometry_ptr                 geometry;
    Divide_concave_facets_result report;
};

[[nodiscard]] auto divide(const Geometry& source, const Divide_concave_facets_options& options = {}) -> Divided
{
    Divided divided{.geometry = std::make_unique<Geometry>("divided")};
    divide_concave_facets(source, *divided.geometry, options, &divided.report);
    return divided;
}

// What holds for every result: the vertices, each piece in the place and plane of its facet with its tags and the attributes of
// its corners, the area, the sharpness, and a facet without pieces bit for bit.
void expect_same_surface(const Geometry& source, const Divided& divided, const std::string& what)
{
    const Geometry&                  result       = *divided.geometry;
    const GEO::Mesh&                 source_mesh  = source.get_mesh();
    const GEO::Mesh&                 mesh         = result.get_mesh();
    const std::vector<GEO::index_t>& source_facets = divided.report.source_facets;
    ASSERT_EQ(mesh.vertices.nb(), source_mesh.vertices.nb()) << what;
    for (const GEO::index_t vertex : mesh.vertices) {
        ASSERT_TRUE(is_same_bits(get_pointf(mesh.vertices, vertex), get_pointf(source_mesh.vertices, vertex))) << what << " vertex " << vertex;
    }
    ASSERT_EQ(source_facets.size(), mesh.facets.nb()) << what;
    ASSERT_TRUE(std::is_sorted(source_facets.begin(), source_facets.end())) << what;
    EXPECT_EQ(mesh.facets.nb(), (source_mesh.facets.nb() - divided.report.divided_count) + divided.report.piece_count) << what;
    for (const char* const name : {"bottom", "top", "side", c_tag_bevel}) {
        EXPECT_EQ(result.get_facet_tag_names().get_mask(name), source.get_facet_tag_names().get_mask(name)) << what << " " << name;
    }

    std::vector<std::size_t>         piece_counts(source_mesh.facets.nb(), 0);
    std::vector<glm::dvec3>          areas(source_mesh.facets.nb(), glm::dvec3{0.0});
    std::vector<std::set<GEO::index_t>> used(source_mesh.facets.nb());
    for (const GEO::index_t facet : mesh.facets) {
        ++piece_counts.at(source_facets[facet]);
    }
    const Mesh_attributes& source_attributes = source.get_attributes();
    const Mesh_attributes& attributes        = result.get_attributes();
    for (const GEO::index_t facet : mesh.facets) {
        const GEO::index_t source_facet = source_facets[facet];
        const GEO::index_t n            = mesh.facets.nb_corners(facet);
        if (!source.get_facet_tags().empty()) {
            ASSERT_EQ(result.get_facet_tags()[facet], source.get_facet_tags()[source_facet]) << what << " facet " << facet;
        }
        if (piece_counts[source_facet] == 1) {
            ASSERT_EQ(n, source_mesh.facets.nb_corners(source_facet)) << what << " facet " << facet;
        } else {
            ASSERT_LT(n, source_mesh.facets.nb_corners(source_facet)) << what << " facet " << facet;
            EXPECT_GT(glm::dot(glm::normalize(get_vector_area(result, facet)), glm::normalize(get_vector_area(source, source_facet))), 1.0 - 1.0e-9) << what << " facet " << facet;
        }
        areas[source_facet] += get_vector_area(result, facet);
        for (GEO::index_t i = 0; i < n; ++i) {
            const GEO::index_t vertex = mesh.facets.vertex(facet, i);
            GEO::index_t       local  = GEO::NO_INDEX;
            for (GEO::index_t j = 0; j < source_mesh.facets.nb_corners(source_facet); ++j) {
                local = (source_mesh.facets.vertex(source_facet, j) == vertex) ? j : local;
            }
            ASSERT_NE(local, GEO::NO_INDEX) << what << " facet " << facet;
            if (piece_counts[source_facet] == 1) {
                ASSERT_EQ(local, i) << what << " facet " << facet;
            }
            used[source_facet].insert(vertex);
            const std::optional<GEO::vec2f> texcoord        = attributes.corner_texcoord_0.try_get(mesh.facets.corner(facet, i));
            const std::optional<GEO::vec2f> source_texcoord = source_attributes.corner_texcoord_0.try_get(source_mesh.facets.corner(source_facet, local));
            ASSERT_EQ(texcoord.has_value(), source_texcoord.has_value()) << what << " facet " << facet;
            if (texcoord.has_value()) {
                ASSERT_TRUE(is_same_bits(texcoord.value(), source_texcoord.value())) << what << " facet " << facet << " corner " << i;
            }
        }
    }
    for (const GEO::index_t facet : source_mesh.facets) {
        ASSERT_GE(piece_counts[facet], 1u) << what << " facet " << facet;
        EXPECT_EQ(used[facet].size(), source_mesh.facets.nb_corners(facet)) << what << ": a vertex of facet " << facet << " is in no piece";
        const glm::dvec3 area = get_vector_area(source, facet);
        EXPECT_LT(glm::length(areas[facet] - area), 1.0e-9 * std::max(1.0, glm::length(area))) << what << " facet " << facet;
    }

    // Edges: those of the source with their sharpness, and the new ones inside the divided facets without
    const std::map<std::pair<GEO::index_t, GEO::index_t>, float> sharp_before = get_sharp_edges(source);
    const std::map<std::pair<GEO::index_t, GEO::index_t>, float> sharp_after  = get_sharp_edges(result);
    EXPECT_EQ(sharp_before, sharp_after) << what;

    const Mesh_report before = get_report(source);
    const Mesh_report after  = get_report(result);
    EXPECT_EQ(after.closed, before.closed) << what;
    EXPECT_EQ(after.boundary_edge_count,     before.boundary_edge_count)     << what;
    EXPECT_EQ(after.non_manifold_edge_count, before.non_manifold_edge_count) << what;
    EXPECT_EQ(after.inconsistent_edge_count, before.inconsistent_edge_count) << what;
    EXPECT_EQ(after.components.size(),       before.components.size())       << what;
    if (before.volume.has_value() && after.volume.has_value()) {
        // A facet in a plane that is no axis plane is flat to a step of float, and its pieces enclose that much more or less.
        EXPECT_NEAR(after.volume.value(), before.volume.value(), 1.0e-5 * std::abs(before.volume.value())) << what;
    }
}

// The same, and no facet is left with a corner that the consumer refuses.
void expect_convex(const Geometry& source, const Divided& divided, const std::string& what)
{
    expect_same_surface(source, divided, what);
    EXPECT_EQ(divided.report.get_left_count(), 0u) << what;
    EXPECT_EQ(count_concave_facets(*divided.geometry), 0u) << what;
}

[[nodiscard]] auto make_tilt() -> glm::dmat4
{
    glm::dmat4 m = glm::translate(glm::dmat4{1.0}, glm::dvec3{3.0, -1.5, 0.7});
    m = glm::rotate(m, 0.7, glm::normalize(glm::dvec3{1.0, 2.0, -0.5}));
    return glm::rotate(m, -1.9, glm::normalize(glm::dvec3{-0.3, 0.1, 1.0}));
}

const Outline c_l_outline{{0.0, 0.0}, {2.0, 0.0}, {2.0, 1.0}, {1.0, 1.0}, {1.0, 2.0}, {0.0, 2.0}};
const Outline c_u_outline{{0.0, 0.0}, {3.0, 0.0}, {3.0, 2.0}, {2.0, 2.0}, {2.0, 1.0}, {1.0, 1.0}, {1.0, 2.0}, {0.0, 2.0}};

[[nodiscard]] auto make_star(const int points, const double inner) -> Outline
{
    Outline outline;
    for (int i = 0; i < (2 * points); ++i) {
        const double angle  = std::numbers::pi * static_cast<double>(i) / static_cast<double>(points);
        const double radius = ((i % 2) == 0) ? 1.0 : inner;
        outline.emplace_back(radius * std::cos(angle), radius * std::sin(angle));
    }
    return outline;
}

TEST(Divide_concave_facets, convex_facets_stay)
{
    const Geometry_ptr box     = make_prism({{0.0, 0.0}, {2.0, 0.0}, {2.0, 1.0}, {0.0, 1.0}}, 1.0, make_tilt());
    const Divided      divided = divide(*box);
    expect_convex(*box, divided, "box");
    EXPECT_EQ(divided.report.divided_count, 0u);
    EXPECT_EQ(divided.report.piece_count,   0u);
    EXPECT_EQ(divided.geometry->get_mesh().facets.nb(), 6u);
}

TEST(Divide_concave_facets, l_facet)
{
    const Geometry_ptr prism   = make_prism(c_l_outline, 1.0);
    ASSERT_EQ(count_concave_facets(*prism), 2u);
    const Divided      divided = divide(*prism);
    expect_convex(*prism, divided, "L");
    EXPECT_EQ(divided.report.divided_count, 2u);
    EXPECT_EQ(divided.report.piece_count,   4u); // each end: two quads
    EXPECT_EQ(divided.geometry->get_mesh().facets.nb(), 10u);
    // The pieces stand where their facet stood: the bottom, the top, then the sides.
    EXPECT_EQ(divided.report.source_facets, (std::vector<GEO::index_t>{0, 0, 1, 1, 2, 3, 4, 5, 6, 7}));
}

// A vertex in the middle of an edge is a corner of both facets at the edge: each keeps it, so the mesh stays closed.
TEST(Divide_concave_facets, straight_corner)
{
    const Geometry_ptr prism   = make_prism({{0.0, 0.0}, {1.0, 0.0}, {2.0, 0.0}, {2.0, 1.0}, {0.0, 1.0}}, 1.0);
    ASSERT_EQ(count_concave_facets(*prism), 2u); // the ends; the two sides at the vertex are quads
    const Divided      divided = divide(*prism);
    expect_convex(*prism, divided, "straight");
    EXPECT_EQ(divided.report.divided_count, 2u);

    // Straight by the rounding of float alone, in a plane that is no axis plane
    const Geometry_ptr tilted = make_prism({{0.0, 0.0}, {0.7, 0.0}, {1.3, 0.0}, {2.0, 0.0}, {2.0, 1.0}, {1.1, 1.0}, {0.0, 1.0}}, 1.0, make_tilt());
    expect_convex(*tilted, divide(*tilted), "straight, tilted");
}

TEST(Divide_concave_facets, u_and_star)
{
    const Geometry_ptr u = make_prism(c_u_outline, 0.5, make_tilt());
    const Divided      divided_u = divide(*u);
    expect_convex(*u, divided_u, "U");
    EXPECT_EQ(divided_u.report.piece_count, 6u); // each end: three quads

    for (const int points : {3, 5, 8}) {
        for (const double inner : {0.2, 0.5, 0.9}) {
            const Geometry_ptr star = make_prism(make_star(points, inner), 0.5, make_tilt());
            expect_convex(*star, divide(*star), "star " + std::to_string(points) + " " + std::to_string(inner));
        }
    }
}

// The sides of a prism whose top is smaller lean, each in a plane of its own.
TEST(Divide_concave_facets, sloped_plane)
{
    // The U on its side: its ends are upright, and sheared along their own plane they stay flat.
    glm::dmat4 shear{1.0};
    shear[1][0] = 0.4; // x grows with y
    const glm::dmat4   on_side = glm::rotate(glm::dmat4{1.0}, 0.5 * std::numbers::pi, glm::dvec3{1.0, 0.0, 0.0});
    const Geometry_ptr prism   = make_prism(c_u_outline, 0.5, make_tilt() * shear * on_side);
    expect_convex(*prism, divide(*prism), "sheared");
}

// The upright at the reflex corner of the L, beveled: both ends get two corners of 225 degrees.
TEST(Divide_concave_facets, beveled_reflex_upright)
{
    const Geometry_ptr prism = make_prism(c_l_outline, 1.0);
    Geometry           beveled{"beveled"};
    Bevel_edges_result bevel_report;
    erhe::geometry::operation::bevel_edges(*prism, beveled, Edge_set{{3, 9}}, Bevel_edges_options{.amount = 0.2f}, &bevel_report);
    ASSERT_EQ(bevel_report.beveled_edges, 1u);
    ASSERT_EQ(count_concave_facets(beveled), 2u);
    const Divided divided = divide(beveled);
    expect_convex(beveled, divided, "beveled L");
    EXPECT_EQ(divided.report.divided_count, 2u);
    const uint64_t bevel_mask = divided.geometry->get_facet_tag_names().get_mask(c_tag_bevel);
    std::size_t    bevel_count = 0;
    for (const uint64_t tags : divided.geometry->get_facet_tags()) {
        bevel_count += ((tags & bevel_mask) != 0) ? 1 : 0;
    }
    EXPECT_EQ(bevel_count, 1u); // the pieces of the ends are no bevel
}

// A bevel clamped at its limit welds a new vertex into an edge: the facet across that edge keeps a straight corner there
// (doc/erhe/geometry.md "Bevel limit"). Here: a rim edge and an upright of a prism over a quad without a right angle.
TEST(Divide_concave_facets, limit_weld)
{
    const Geometry_ptr prism = make_prism({{0.0, 0.0}, {2.0, 0.0}, {1.5, 1.0}, {0.0, 0.6}}, 1.0);
    Geometry           beveled{"beveled"};
    Bevel_edges_result bevel_report;
    erhe::geometry::operation::bevel_edges(
        *prism, beveled, Edge_set{{6, 7}, {3, 7}}, Bevel_edges_options{.amount = 5.0f, .loop_slide = false, .overlap = Bevel_overlap::clamp}, &bevel_report
    );
    ASSERT_EQ(bevel_report.beveled_edges, 2u);
    ASSERT_LT(bevel_report.amount_used, 1.0f);
    ASSERT_EQ(count_concave_facets(beveled), 1u);
    const GEO::Mesh& mesh = beveled.get_mesh();
    for (const GEO::index_t facet : mesh.facets) {
        if (is_strictly_convex(beveled, facet)) {
            continue;
        }
        // Straight, not inward: the least turn is none
        const GEO::index_t n      = mesh.facets.nb_corners(facet);
        const glm::dvec3   normal = glm::normalize(get_vector_area(beveled, facet));
        double             least  = 1.0;
        for (GEO::index_t i = 0; i < n; ++i) {
            const glm::dvec3 ab = glm::normalize(get_position(beveled, mesh.facets.vertex(facet, (i + 1) % n)) - get_position(beveled, mesh.facets.vertex(facet, i)));
            const glm::dvec3 bc = glm::normalize(get_position(beveled, mesh.facets.vertex(facet, (i + 2) % n)) - get_position(beveled, mesh.facets.vertex(facet, (i + 1) % n)));
            least = std::min(least, glm::dot(glm::cross(ab, bc), normal));
        }
        EXPECT_NEAR(least, 0.0, 1.0e-6);
    }
    const Divided divided = divide(beveled);
    expect_convex(beveled, divided, "limit weld");
    EXPECT_EQ(divided.report.divided_count, 1u);
}

// Tags of each facet, a tag that only one of two divided facets has, and sharpness on the outline of a divided facet.
TEST(Divide_concave_facets, tags_and_sharpness)
{
    const Geometry_ptr prism = make_prism(c_l_outline, 1.0, make_tilt());
    prism->add_facet_tag(std::vector<GEO::index_t>{1, 3}, "marked");
    ASSERT_EQ(get_sharp_edges(*prism).size(), 6u);
    const Divided divided = divide(*prism);
    expect_convex(*prism, divided, "tags");
    const uint64_t marked = divided.geometry->get_facet_tag_names().get_mask("marked");
    const uint64_t top    = divided.geometry->get_facet_tag_names().get_mask("top");
    ASSERT_NE(marked, 0u);
    std::size_t marked_count = 0;
    for (const GEO::index_t facet : divided.geometry->get_mesh().facets) {
        const uint64_t tags = divided.geometry->get_facet_tags()[facet];
        marked_count += ((tags & marked) != 0) ? 1 : 0;
        EXPECT_EQ((tags & top) != 0, divided.report.source_facets[facet] == 1);
    }
    EXPECT_EQ(marked_count, 3u); // the two pieces of the top and one side
    EXPECT_EQ(get_sharp_edges(*divided.geometry).size(), 6u); // the edge between the two pieces of the top has none
}

// What is not divided stays, and is counted.
TEST(Divide_concave_facets, facets_that_stay)
{
    // Not flat: the reflex corner of the top of the L is raised. Its three facets are bent; the top is the concave one.
    {
        const Geometry_ptr prism = make_prism(c_l_outline, 1.0);
        set_pointf(prism->get_mesh().vertices, 9, GEO::vec3f{1.0f, 1.2f, -1.0f});
        const Divided divided = divide(*prism);
        expect_same_surface(*prism, divided, "not flat");
        EXPECT_EQ(divided.report.divided_count,  1u); // the bottom
        EXPECT_EQ(divided.report.not_flat_count, 1u);
        EXPECT_EQ(divided.report.get_left_count(), 1u);
        // Flat by a distance that the caller states
        const Divided tolerant = divide(*prism, Divide_concave_facets_options{.flat_distance = 0.5});
        EXPECT_EQ(tolerant.report.divided_count,   2u);
        EXPECT_EQ(tolerant.report.get_left_count(), 0u);
    }
    // An outline that crosses itself
    {
        const Geometry_ptr prism   = make_prism({{0.0, 0.0}, {1.0, 0.0}, {0.0, 1.0}, {1.0, 1.0}}, 1.0);
        const Divided      divided = divide(*prism);
        expect_same_surface(*prism, divided, "crossed");
        EXPECT_EQ(divided.report.divided_count, 0u);
        EXPECT_EQ(divided.report.crossed_count, 2u);
    }
    // A corner of almost no angle, which no division cures
    {
        const Geometry_ptr prism   = make_prism({{-1.0, 0.0}, {2.0, 0.0}, {0.0, 1.0e-6}, {-1.0, 1.0}}, 1.0);
        const Divided      divided = divide(*prism);
        expect_same_surface(*prism, divided, "thin");
        EXPECT_EQ(divided.report.divided_count, 0u);
        EXPECT_EQ(divided.report.thin_count,    2u);
    }
}

// Random plates: outlines around a center with corners of every kind and vertices inside straight edges, in a random plane.
TEST(Divide_concave_facets, random_plates)
{
    std::mt19937 random{20270101u};
    const auto get = [&random](const double low, const double high) {
        return low + ((high - low) * (static_cast<double>(random()) / 4294967296.0));
    };
    std::size_t divided_count = 0;
    std::size_t piece_count   = 0;
    for (int i = 0; i < 400; ++i) {
        const int    count = 4 + static_cast<int>(random() % 28u);
        const double size  = std::pow(10.0, get(-2.0, 2.0));
        Outline      outline;
        for (int j = 0; j < count; ++j) {
            const double angle  = 2.0 * std::numbers::pi * (static_cast<double>(j) + get(0.1, 0.9)) / static_cast<double>(count);
            const double radius = size * get(0.35, 1.0);
            outline.emplace_back(radius * std::cos(angle), radius * std::sin(angle));
            if ((random() % 4u) == 0u) {
                outline.push_back(outline.back()); // replaced below by a point on the edge to the next corner
            }
        }
        for (std::size_t j = 1; j < outline.size(); ++j) {
            if (outline[j] == outline[j - 1]) {
                outline[j] = glm::mix(outline[j - 1], outline[(j + 1) % outline.size()], get(0.2, 0.8));
            }
        }
        glm::dmat4 transform = glm::translate(glm::dmat4{1.0}, size * glm::dvec3{get(-3.0, 3.0), get(-3.0, 3.0), get(-3.0, 3.0)});
        transform = glm::rotate(transform, get(0.0, 6.0), glm::normalize(glm::dvec3{get(-1.0, 1.0), get(-1.0, 1.0), 1.5}));
        const Geometry_ptr prism   = make_prism(outline, size * get(0.2, 1.0), ((i % 4) == 0) ? glm::dmat4{1.0} : transform);
        const Divided      divided = divide(*prism);
        const std::string  what    = "plate " + std::to_string(i);
        expect_convex(*prism, divided, what);
        ASSERT_FALSE(::testing::Test::HasFailure()) << what;
        divided_count += divided.report.divided_count;
        piece_count   += divided.report.piece_count;
    }
    EXPECT_GT(divided_count, 700u);
    EXPECT_GT(piece_count, 4u * divided_count);
}

} // anonymous namespace
