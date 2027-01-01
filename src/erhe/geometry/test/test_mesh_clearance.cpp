#include "erhe_geometry/mesh_clearance.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/box.hpp"
#include "erhe_geometry/shapes/sphere.hpp"

#include <geogram/mesh/mesh.h>
#include <glm/gtc/matrix_transform.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <limits>
#include <memory>

namespace {

using erhe::geometry::Clearance_triangle;
using erhe::geometry::Geometry;
using erhe::geometry::Mesh_clearance;
using erhe::geometry::Mesh_clearance_scratch;

void move_points(Geometry& geometry, const glm::mat4& transform)
{
    GEO::Mesh& mesh = geometry.get_mesh();
    for (GEO::index_t vertex = 0, end = mesh.vertices.nb(); vertex < end; ++vertex) {
        const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, vertex);
        const glm::vec4  q = transform * glm::vec4{p.x, p.y, p.z, 1.0f};
        erhe::geometry::set_pointf(mesh.vertices, vertex, GEO::vec3f{q.x, q.y, q.z});
    }
}

auto make_box(const float size, const glm::vec3& position, const glm::mat4& rotation = glm::mat4{1.0f}) -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> geometry = std::make_unique<Geometry>("box");
    erhe::geometry::shapes::make_box(geometry->get_mesh(), size, size, size);
    move_points(*geometry, glm::translate(glm::mat4{1.0f}, position) * rotation);
    return geometry;
}

// The box without its last facet.
auto make_open_box(const float size) -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> geometry = make_box(size, glm::vec3{0.0f});
    GEO::Mesh&               mesh = geometry->get_mesh();
    GEO::vector<GEO::index_t> remove(mesh.facets.nb(), 0);
    remove[mesh.facets.nb() - 1] = 1;
    mesh.facets.delete_elements(remove, false);
    return geometry;
}

auto make_sphere(const float radius, const glm::vec3& position) -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> geometry = std::make_unique<Geometry>("sphere");
    erhe::geometry::shapes::make_sphere(geometry->get_mesh(), radius, 48, 32);
    move_points(*geometry, glm::translate(glm::mat4{1.0f}, position));
    return geometry;
}

auto measure(const Geometry& a, const Geometry& b) -> Mesh_clearance
{
    Mesh_clearance_scratch scratch;
    Mesh_clearance         clearance;
    EXPECT_TRUE(erhe::geometry::compute_mesh_clearance(a, b, scratch, clearance));
    return clearance;
}

auto get_triangles(const Geometry& geometry) -> std::vector<Clearance_triangle>
{
    const GEO::Mesh& mesh = geometry.get_mesh();
    std::vector<Clearance_triangle> triangles;
    const auto position = [&mesh](const GEO::index_t vertex) -> glm::dvec3 {
        const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, vertex);
        return glm::dvec3{p.x, p.y, p.z};
    };
    for (GEO::index_t facet = 0, end = mesh.facets.nb(); facet < end; ++facet) {
        for (GEO::index_t i = 1, corners = mesh.facets.nb_vertices(facet); (i + 1) < corners; ++i) {
            triangles.push_back({position(mesh.facets.vertex(facet, 0)), position(mesh.facets.vertex(facet, i)), position(mesh.facets.vertex(facet, i + 1))});
        }
    }
    return triangles;
}

// Over all pairs of triangles, without the tree and without the containment test.
auto brute_force(const Geometry& a, const Geometry& b) -> double
{
    double best = std::numeric_limits<double>::max();
    const std::vector<Clearance_triangle> triangles_b = get_triangles(b);
    for (const Clearance_triangle& triangle_a : get_triangles(a)) {
        for (const Clearance_triangle& triangle_b : triangles_b) {
            glm::dvec3 on_a{0.0};
            glm::dvec3 on_b{0.0};
            best = std::min(best, erhe::geometry::compute_triangle_clearance(triangle_a, triangle_b, on_a, on_b));
        }
    }
    return best;
}

void expect_distance(const Geometry& a, const Geometry& b, const double distance)
{
    const Mesh_clearance forward  = measure(a, b);
    const Mesh_clearance backward = measure(b, a);
    EXPECT_NEAR(forward.distance, distance, 1.0e-6);
    EXPECT_EQ(forward.distance, backward.distance);
    EXPECT_FALSE(forward.overlap);
    EXPECT_FALSE(backward.overlap);
    EXPECT_NEAR(glm::length(forward.point_a - forward.point_b), forward.distance, 1.0e-12);
}

void expect_overlap(const Geometry& a, const Geometry& b)
{
    for (const Mesh_clearance& clearance : {measure(a, b), measure(b, a)}) {
        EXPECT_EQ(clearance.distance, 0.0);
        EXPECT_TRUE(clearance.overlap);
    }
}

} // anonymous namespace

TEST(Mesh_clearance, boxes_apart_face_to_face)
{
    expect_distance(*make_box(1.0f, glm::vec3{0.0f}), *make_box(1.0f, glm::vec3{1.5f, 0.0f, 0.0f}), 0.5);
}

TEST(Mesh_clearance, boxes_apart_vertex_to_vertex)
{
    expect_distance(*make_box(1.0f, glm::vec3{0.0f}), *make_box(1.0f, glm::vec3{1.5f, 1.5f, 1.5f}), std::sqrt(0.75));
}

TEST(Mesh_clearance, boxes_apart_edge_to_edge)
{
    expect_distance(*make_box(1.0f, glm::vec3{0.0f}), *make_box(1.0f, glm::vec3{1.5f, 1.5f, 0.0f}), std::sqrt(0.5));
}

TEST(Mesh_clearance, crossing_edges_of_triangles)
{
    const Clearance_triangle a{glm::dvec3{-1.0, 0.0, 0.0}, glm::dvec3{1.0, 0.0, 0.0}, glm::dvec3{0.0, -1.0, 0.0}};
    const Clearance_triangle b{glm::dvec3{0.0, 1.0, -1.0}, glm::dvec3{0.0, 1.0, 1.0}, glm::dvec3{0.0, 2.0, 0.0}};
    glm::dvec3 on_a{0.0};
    glm::dvec3 on_b{0.0};
    EXPECT_EQ(erhe::geometry::compute_triangle_clearance(a, b, on_a, on_b), 1.0);
    EXPECT_EQ(on_a, (glm::dvec3{0.0, 0.0, 0.0}));
    EXPECT_EQ(on_b, (glm::dvec3{0.0, 1.0, 0.0}));
}

TEST(Mesh_clearance, overlapping_boxes)
{
    expect_overlap(*make_box(1.0f, glm::vec3{0.0f}), *make_box(1.0f, glm::vec3{0.5f, 0.5f, 0.5f}));
    expect_overlap(*make_box(1.0f, glm::vec3{0.0f}), *make_box(1.0f, glm::vec3{0.5f, 0.0f, 0.0f})); // faces in common planes
    expect_overlap(*make_box(1.0f, glm::vec3{0.0f}), *make_box(1.0f, glm::vec3{0.0f}));
}

TEST(Mesh_clearance, touching_is_overlap)
{
    const std::unique_ptr<Geometry> box = make_box(1.0f, glm::vec3{0.0f});
    expect_overlap(*box, *make_box(1.0f, glm::vec3{1.0f, 0.0f,  0.0f}));  // faces
    expect_overlap(*box, *make_box(1.0f, glm::vec3{1.0f, 1.0f,  0.25f})); // edges
    expect_overlap(*box, *make_box(1.0f, glm::vec3{1.0f, 1.0f,  1.0f}));  // vertices
    expect_overlap(*box, *make_box(0.5f, glm::vec3{0.75f, 0.0f, 0.0f}));  // a face inside a face
}

TEST(Mesh_clearance, one_box_inside_the_other)
{
    const std::unique_ptr<Geometry> big   = make_box(4.0f, glm::vec3{0.0f});
    const std::unique_ptr<Geometry> small_box = make_box(1.0f, glm::vec3{0.0f});
    expect_overlap(*big, *small_box);
    const Mesh_clearance clearance = measure(*big, *small_box);
    EXPECT_EQ(clearance.point_a, clearance.point_b);
    // Centers on lines of the other's vertices and edges: the rays of the inside test run through them.
    expect_overlap(*big, *make_box(1.0f, glm::vec3{0.5f, 0.5f, 0.5f}));
}

TEST(Mesh_clearance, a_mesh_inside_an_open_mesh_is_apart)
{
    const std::unique_ptr<Geometry> open      = make_open_box(4.0f);
    const std::unique_ptr<Geometry> small_box = make_box(1.0f, glm::vec3{0.0f});
    expect_distance(*open, *small_box, 1.5);
}

TEST(Mesh_clearance, an_open_mesh_inside_a_closed_one_overlaps)
{
    expect_overlap(*make_open_box(1.0f), *make_box(4.0f, glm::vec3{0.0f}));
}

TEST(Mesh_clearance, a_part_of_a_mesh_inside_the_other_overlaps)
{
    const std::unique_ptr<Geometry> parts = make_box(1.0f, glm::vec3{10.0f, 0.0f, 0.0f});
    const std::unique_ptr<Geometry> other = make_box(1.0f, glm::vec3{0.0f});
    Geometry both{"both"};
    both.merge_with_transform(*parts, erhe::geometry::to_geo_mat4f(glm::mat4{1.0f}));
    both.merge_with_transform(*other, erhe::geometry::to_geo_mat4f(glm::mat4{1.0f}));
    expect_overlap(both, *make_box(4.0f, glm::vec3{0.0f}));
}

TEST(Mesh_clearance, rotated_boxes_match_all_pairs)
{
    const glm::mat4 turn_a = glm::rotate(glm::mat4{1.0f}, 0.7f, glm::normalize(glm::vec3{1.0f, 2.0f, 3.0f}));
    const glm::mat4 turn_b = glm::rotate(glm::mat4{1.0f}, 2.1f, glm::normalize(glm::vec3{-2.0f, 1.0f, 0.5f}));
    const std::unique_ptr<Geometry> a = make_box(1.0f, glm::vec3{0.0f}, turn_a);
    const std::unique_ptr<Geometry> b = make_box(1.0f, glm::vec3{1.9f, 0.4f, -0.3f}, turn_b);
    const double expected = brute_force(*a, *b);
    EXPECT_GT(expected, 0.0);
    EXPECT_EQ(measure(*a, *b).distance, expected);
    EXPECT_EQ(measure(*b, *a).distance, expected);
}

TEST(Mesh_clearance, spheres_match_all_pairs_and_repeat)
{
    const std::unique_ptr<Geometry> a = make_sphere(1.0f, glm::vec3{0.0f});
    const std::unique_ptr<Geometry> b = make_sphere(0.5f, glm::vec3{1.3f, 1.1f, 0.4f});
    EXPECT_GT(a->get_mesh().facets.nb(), 1000u);
    const double         expected = brute_force(*a, *b);
    const Mesh_clearance first    = measure(*a, *b);
    const Mesh_clearance second   = measure(*a, *b);
    EXPECT_GT(expected, 0.0);
    EXPECT_EQ(first.distance, expected);
    EXPECT_EQ(measure(*b, *a).distance, expected);
    EXPECT_EQ(second.distance, first.distance);
    EXPECT_EQ(second.point_a, first.point_a);
    EXPECT_EQ(second.point_b, first.point_b);
}

TEST(Mesh_clearance, a_mesh_without_triangles_gives_nothing)
{
    const std::unique_ptr<Geometry> box = make_box(1.0f, glm::vec3{0.0f});
    const Geometry                  empty{"empty"};
    Mesh_clearance_scratch scratch;
    Mesh_clearance         clearance;
    EXPECT_FALSE(erhe::geometry::compute_mesh_clearance(*box, empty, scratch, clearance));
    EXPECT_EQ(clearance.distance, 0.0);
    EXPECT_FALSE(clearance.overlap);
}
