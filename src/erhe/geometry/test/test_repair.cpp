#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/csg/boolean_mode.hpp"
#include "erhe_geometry/operation/csg/union.hpp"
#include "erhe_geometry/operation/remesh.hpp"
#include "erhe_geometry/operation/repair.hpp"

#include <geogram/mesh/mesh.h>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <vector>

// Bad meshes that repair() and the other users of Geogram take: each gives the solid of the clean mesh.
namespace {

using erhe::geometry::Geometry;

constexpr std::array<std::array<float, 3>, 8> c_points{{
    {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f},
    {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 1.0f, 1.0f}
}};
constexpr std::array<std::array<GEO::index_t, 4>, 6> c_quads{{
    {0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}
}};

auto add_vertex(GEO::Mesh& mesh, const float x, const float y, const float z) -> GEO::index_t
{
    const GEO::index_t vertex = mesh.vertices.create_vertices(1);
    erhe::geometry::set_pointf(mesh.vertices, vertex, GEO::vec3f{x, y, z});
    return vertex;
}

// Not create_triangle(), which asserts that the vertices differ.
void add_facet(GEO::Mesh& mesh, const std::initializer_list<GEO::index_t> vertices)
{
    const GEO::index_t facet = mesh.facets.create_polygon(static_cast<GEO::index_t>(vertices.size()));
    GEO::index_t       local_corner = 0;
    for (const GEO::index_t vertex : vertices) {
        mesh.facets.set_vertex(facet, local_corner++, vertex);
    }
}

void add_cube(GEO::Mesh& mesh)
{
    const GEO::index_t first = mesh.vertices.nb();
    for (const std::array<float, 3>& p : c_points) {
        add_vertex(mesh, p[0], p[1], p[2]);
    }
    for (const std::array<GEO::index_t, 4>& quad : c_quads) {
        add_facet(mesh, {first + quad[0], first + quad[1], first + quad[2], first + quad[3]});
    }
}

[[nodiscard]] auto get_volume(const GEO::Mesh& mesh) -> double
{
    double volume = 0.0;
    for (const GEO::index_t facet : mesh.facets) {
        const GEO::vec3f a = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, 0));
        for (GEO::index_t i = 1; (i + 1) < mesh.facets.nb_vertices(facet); ++i) {
            const GEO::vec3f b = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, i));
            const GEO::vec3f c = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, i + 1));
            volume += static_cast<double>(GEO::dot(a, GEO::cross(b, c))) / 6.0;
        }
    }
    return volume;
}

void expect_unit_cube(const Geometry& geometry)
{
    const GEO::Mesh& mesh = geometry.get_mesh();
    EXPECT_EQ(mesh.vertices.nb(), 8u);
    EXPECT_NEAR(get_volume(mesh), 1.0, 1e-5);
    for (const GEO::index_t corner : mesh.facet_corners) {
        EXPECT_NE(mesh.facet_corners.adjacent_facet(corner), GEO::NO_FACET) << "corner " << corner;
    }
    EXPECT_EQ(geometry.validate(), "");
}

class Bad_mesh
{
public:
    const char*                     name;
    std::function<void(GEO::Mesh&)> make;
};

[[nodiscard]] auto get_meshes_with_repeated_vertices() -> std::vector<Bad_mesh>
{
    return {
        {"a triangle with a vertex twice in a row", [](GEO::Mesh& mesh) { add_cube(mesh); add_facet(mesh, {0, 0, 1}); }},
        {"a triangle of one vertex",                [](GEO::Mesh& mesh) { add_cube(mesh); add_facet(mesh, {2, 2, 2}); }},
        {"a quad with a vertex twice in a row",     [](GEO::Mesh& mesh) { add_cube(mesh); add_facet(mesh, {0, 0, 1, 1}); }}
    };
}

[[nodiscard]] auto get_other_bad_meshes() -> std::vector<Bad_mesh>
{
    return {
        {"clean", add_cube},
        {"a vertex without a facet", [](GEO::Mesh& mesh) { add_cube(mesh); add_vertex(mesh, 0.5f, 0.5f, 0.5f); }},
        {"a triangle without area", [](GEO::Mesh& mesh) {
            add_cube(mesh);
            const GEO::index_t middle = add_vertex(mesh, 0.5f, 0.0f, 0.0f);
            add_facet(mesh, {0, middle, 1});
        }}
    };
}

// The booleans and decimate take the second facet as one more surface; repair() drops it.
void add_cube_with_a_facet_twice(GEO::Mesh& mesh)
{
    add_cube(mesh);
    add_facet(mesh, {4, 5, 6, 7});
}

[[nodiscard]] auto get_bad_meshes() -> std::vector<Bad_mesh>
{
    std::vector<Bad_mesh>       meshes = get_meshes_with_repeated_vertices();
    const std::vector<Bad_mesh> others = get_other_bad_meshes();
    meshes.insert(meshes.end(), others.begin(), others.end());
    return meshes;
}

} // anonymous namespace

TEST(Repair, bad_meshes_give_the_solid)
{
    std::vector<Bad_mesh> bad_meshes = get_bad_meshes();
    bad_meshes.push_back({"a facet twice", add_cube_with_a_facet_twice});
    for (const Bad_mesh& bad_mesh : bad_meshes) {
        SCOPED_TRACE(bad_mesh.name);
        Geometry source{"source"};
        bad_mesh.make(source.get_mesh());
        Geometry destination{"repaired"};
        erhe::geometry::operation::repair(source, destination);
        expect_unit_cube(destination);
    }
}

TEST(Repair, facets_with_their_own_vertices_are_joined)
{
    Geometry   source{"source"};
    GEO::Mesh& mesh = source.get_mesh();
    for (const std::array<GEO::index_t, 4>& quad : c_quads) {
        const GEO::index_t first = mesh.vertices.nb();
        for (const GEO::index_t vertex : quad) {
            add_vertex(mesh, c_points[vertex][0], c_points[vertex][1], c_points[vertex][2]);
        }
        add_facet(mesh, {first, first + 1, first + 2, first + 3});
    }
    Geometry destination{"repaired"};
    erhe::geometry::operation::repair(source, destination);
    expect_unit_cube(destination);
}

TEST(Repair, decimate_takes_the_bad_meshes)
{
    for (const Bad_mesh& bad_mesh : get_bad_meshes()) {
        SCOPED_TRACE(bad_mesh.name);
        Geometry source{"source"};
        bad_mesh.make(source.get_mesh());
        Geometry decimated{"decimated"};
        erhe::geometry::operation::decimate(source, decimated, 100, true);
        EXPECT_NEAR(get_volume(decimated.get_mesh()), 1.0, 1e-5);
    }
}

TEST(Repair, union_takes_the_other_bad_meshes)
{
    Geometry inner{"inner"}; // inside the cube
    add_cube(inner.get_mesh());
    for (const GEO::index_t vertex : inner.get_mesh().vertices) {
        const GEO::vec3f p = erhe::geometry::get_pointf(inner.get_mesh().vertices, vertex);
        erhe::geometry::set_pointf(inner.get_mesh().vertices, vertex, GEO::vec3f{0.25f, 0.25f, 0.25f} + (0.5f * p));
    }
    for (const Bad_mesh& bad_mesh : get_other_bad_meshes()) {
        SCOPED_TRACE(bad_mesh.name);
        Geometry source{"source"};
        bad_mesh.make(source.get_mesh());
        Geometry joined{"union"};
        erhe::geometry::operation::union_(source, inner, joined, erhe::geometry::operation::Boolean_mode::repeatable);
        EXPECT_NEAR(get_volume(joined.get_mesh()), 1.0, 1e-5);
    }
}
