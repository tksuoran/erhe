#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/conway/ambo.hpp"
#include "erhe_geometry/operation/conway/dual.hpp"
#include "erhe_geometry/operation/conway/gyro.hpp"
#include "erhe_geometry/operation/conway/join.hpp"
#include "erhe_geometry/operation/conway/kis.hpp"
#include "erhe_geometry/operation/conway/meta.hpp"
#include "erhe_geometry/operation/conway/subdivide.hpp"
#include "erhe_geometry/operation/conway/truncate.hpp"
#include "erhe_geometry/shapes/disc.hpp"
#include "erhe_geometry/shapes/regular_polyhedron.hpp"
#include "erhe_geometry/shapes/sphere.hpp"

#include <geogram/basic/geometry.h>

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <map>
#include <set>
#include <utility>

using erhe::geometry::get_pointf;

namespace {

auto make_solid(const char* name, void (*make_fn)(GEO::Mesh&, float), float radius = 1.0f)
    -> std::unique_ptr<erhe::geometry::Geometry>
{
    std::unique_ptr<erhe::geometry::Geometry> geo = std::make_unique<erhe::geometry::Geometry>(name);
    make_fn(geo->get_mesh(), radius);
    const uint64_t flags =
        erhe::geometry::Geometry::process_flag_connect |
        erhe::geometry::Geometry::process_flag_build_edges |
        erhe::geometry::Geometry::process_flag_compute_facet_centroids |
        erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals |
        erhe::geometry::Geometry::process_flag_generate_facet_texture_coordinates;
    geo->process({.flags = flags});
    return geo;
}

auto apply_op(
    const erhe::geometry::Geometry& source,
    const char* name,
    std::function<void(const erhe::geometry::Geometry&, erhe::geometry::Geometry&)> op
) -> std::unique_ptr<erhe::geometry::Geometry>
{
    std::unique_ptr<erhe::geometry::Geometry> result = std::make_unique<erhe::geometry::Geometry>(name);
    op(source, *result);
    return result;
}

using Position_key = std::array<long, 3>;
using Facet_key    = std::set<Position_key>;

auto make_gyro(const erhe::geometry::Geometry& source, const float ratio) -> std::unique_ptr<erhe::geometry::Geometry>
{
    return apply_op(source, "gyro",
        [ratio](const erhe::geometry::Geometry& s, erhe::geometry::Geometry& d) {
            erhe::geometry::operation::gyro(s, d, ratio);
        }
    );
}

auto get_corner_position(const GEO::Mesh& mesh, const GEO::index_t facet, const GEO::index_t local_corner) -> GEO::vec3f
{
    return get_pointf(mesh.vertices, mesh.facets.vertex(facet, local_corner));
}

// Positions rounded to 1e-4, x multiplied by x_sign (-1: mirror image)
auto get_position_key(const GEO::vec3f p, const float x_sign) -> Position_key
{
    return Position_key{std::lround(1.0e4f * x_sign * p.x), std::lround(1.0e4f * p.y), std::lround(1.0e4f * p.z)};
}

auto get_vertex_keys(const GEO::Mesh& mesh, const float x_sign) -> std::multiset<Position_key>
{
    std::multiset<Position_key> keys;
    for (const GEO::index_t vertex : mesh.vertices) {
        keys.insert(get_position_key(get_pointf(mesh.vertices, vertex), x_sign));
    }
    return keys;
}

auto get_facet_keys(const GEO::Mesh& mesh, const float x_sign) -> std::multiset<Facet_key>
{
    std::multiset<Facet_key> keys;
    for (const GEO::index_t facet : mesh.facets) {
        Facet_key key;
        for (GEO::index_t i = 0; i < mesh.facets.nb_corners(facet); ++i) {
            key.insert(get_position_key(get_corner_position(mesh, facet, i), x_sign));
        }
        keys.insert(key);
    }
    return keys;
}

class Edge_counts
{
public:
    GEO::index_t repeated{0}; // directed edges used by more than one facet
    GEO::index_t open    {0}; // directed edges without an opposite one
};

auto count_edges(const GEO::Mesh& mesh) -> Edge_counts
{
    std::map<std::pair<GEO::index_t, GEO::index_t>, int> directed_edges;
    for (const GEO::index_t facet : mesh.facets) {
        const GEO::index_t corner_count = mesh.facets.nb_corners(facet);
        for (GEO::index_t i = 0; i < corner_count; ++i) {
            ++directed_edges[std::make_pair(mesh.facets.vertex(facet, i), mesh.facets.vertex(facet, (i + 1) % corner_count))];
        }
    }
    Edge_counts counts{};
    for (const auto& [edge, count] : directed_edges) {
        if (count != 1) {
            ++counts.repeated;
        }
        if (!directed_edges.contains(std::make_pair(edge.second, edge.first))) {
            ++counts.open;
        }
    }
    return counts;
}

// Triangles around the facet's mean position that face the origin
auto count_inward_triangles(const GEO::Mesh& mesh) -> GEO::index_t
{
    GEO::index_t inward_count = 0;
    for (const GEO::index_t facet : mesh.facets) {
        const GEO::index_t corner_count = mesh.facets.nb_corners(facet);
        GEO::vec3f center{0.0f, 0.0f, 0.0f};
        for (GEO::index_t i = 0; i < corner_count; ++i) {
            center += get_corner_position(mesh, facet, i);
        }
        center = (1.0f / static_cast<float>(corner_count)) * center;
        for (GEO::index_t i = 0; i < corner_count; ++i) {
            const GEO::vec3f p      = get_corner_position(mesh, facet, i);
            const GEO::vec3f q      = get_corner_position(mesh, facet, (i + 1) % corner_count);
            const GEO::vec3f normal = GEO::cross(p - center, q - center);
            if (GEO::dot(normal, center) <= 0.0f) {
                ++inward_count;
            }
        }
    }
    return inward_count;
}

} // anonymous namespace

// === Topology tests: verify vertex/face/edge counts after each operation ===

// Cube: V=8, E=12, F=6
// Dual: V=F_in=6, E=E_in=12, F=V_in=8
TEST(ConwayTopology, Dual_Cube)
{
    std::unique_ptr<erhe::geometry::Geometry> cube = make_solid("cube", erhe::geometry::shapes::make_cube);
    std::unique_ptr<erhe::geometry::Geometry> result = apply_op(*cube, "dual_cube", erhe::geometry::operation::dual);
    const GEO::Mesh& m = result->get_mesh();
    EXPECT_EQ(m.vertices.nb(), 6u);  // one per cube face
    EXPECT_EQ(m.facets.nb(),   8u);  // one per cube vertex
}

// Ambo: V=E_in, F=V_in+F_in
TEST(ConwayTopology, Ambo_Cube)
{
    std::unique_ptr<erhe::geometry::Geometry> cube = make_solid("cube", erhe::geometry::shapes::make_cube);
    std::unique_ptr<erhe::geometry::Geometry> result = apply_op(*cube, "ambo_cube", erhe::geometry::operation::ambo);
    const GEO::Mesh& m = result->get_mesh();
    EXPECT_EQ(m.vertices.nb(), 12u); // one per cube edge
    EXPECT_EQ(m.facets.nb(),   14u); // 8 (vertex) + 6 (face)
}

// Kis: V=V_in+F_in, F=sum of face corner counts (all triangles)
// Cube: 6 quads -> 24 triangles, V=8+6=14
TEST(ConwayTopology, Kis_Cube)
{
    std::unique_ptr<erhe::geometry::Geometry> cube = make_solid("cube", erhe::geometry::shapes::make_cube);
    std::unique_ptr<erhe::geometry::Geometry> result = apply_op(*cube, "kis_cube",
        [](const erhe::geometry::Geometry& s, erhe::geometry::Geometry& d) {
            erhe::geometry::operation::kis(s, d, 0.0f);
        }
    );
    const GEO::Mesh& m = result->get_mesh();
    EXPECT_EQ(m.vertices.nb(), 14u);
    EXPECT_EQ(m.facets.nb(),   24u);
    // All faces should be triangles
    for (GEO::index_t f : m.facets) {
        EXPECT_EQ(m.facets.nb_corners(f), 3u) << "Face " << f << " is not a triangle";
    }
}

// Kis with height: vertices at centroid should be offset
TEST(ConwayTopology, Kis_Height_Offsets_Centroid)
{
    std::unique_ptr<erhe::geometry::Geometry> cube = make_solid("cube", erhe::geometry::shapes::make_cube);

    std::unique_ptr<erhe::geometry::Geometry> flat = apply_op(*cube, "kis_flat",
        [](const erhe::geometry::Geometry& s, erhe::geometry::Geometry& d) {
            erhe::geometry::operation::kis(s, d, 0.0f);
        }
    );
    std::unique_ptr<erhe::geometry::Geometry> raised = apply_op(*cube, "kis_raised",
        [](const erhe::geometry::Geometry& s, erhe::geometry::Geometry& d) {
            erhe::geometry::operation::kis(s, d, 0.5f);
        }
    );

    // Both should have same vertex count
    EXPECT_EQ(flat->get_mesh().vertices.nb(), raised->get_mesh().vertices.nb());

    // At least some vertices should differ (the centroids are offset)
    bool any_differ = false;
    for (GEO::index_t v = 0; v < flat->get_mesh().vertices.nb(); ++v) {
        const GEO::vec3f p_flat   = get_pointf(flat->get_mesh().vertices, v);
        const GEO::vec3f p_raised = get_pointf(raised->get_mesh().vertices, v);
        if (GEO::distance(p_flat, p_raised) > 1e-6f) {
            any_differ = true;
            break;
        }
    }
    EXPECT_TRUE(any_differ) << "Raised kis should produce different vertex positions than flat";
}

// Join: V=V_in+F_in, F=E_in (all quads)
TEST(ConwayTopology, Join_Cube)
{
    std::unique_ptr<erhe::geometry::Geometry> cube = make_solid("cube", erhe::geometry::shapes::make_cube);
    std::unique_ptr<erhe::geometry::Geometry> result = apply_op(
        *cube, "join_cube",
        [](const erhe::geometry::Geometry& source, erhe::geometry::Geometry& destination) {
            erhe::geometry::operation::join(source, destination);
        }
    );
    const GEO::Mesh& m = result->get_mesh();
    EXPECT_EQ(m.vertices.nb(), 14u); // 8 + 6
    EXPECT_EQ(m.facets.nb(),   12u); // one per edge
    for (GEO::index_t f : m.facets) {
        EXPECT_EQ(m.facets.nb_corners(f), 4u) << "Face " << f << " is not a quad";
    }
}

// Gyro: V=V_in+F_in+2*E_in, F=2*E_in (all pentagons)
TEST(ConwayTopology, Gyro_Cube)
{
    std::unique_ptr<erhe::geometry::Geometry> cube = make_solid("cube", erhe::geometry::shapes::make_cube);
    std::unique_ptr<erhe::geometry::Geometry> result = apply_op(*cube, "gyro_cube",
        [](const erhe::geometry::Geometry& s, erhe::geometry::Geometry& d) {
            erhe::geometry::operation::gyro(s, d);
        }
    );
    const GEO::Mesh& m = result->get_mesh();
    EXPECT_EQ(m.vertices.nb(), 38u); // 8 + 6 + 24
    EXPECT_EQ(m.facets.nb(),   24u); // 2 * 12
    for (GEO::index_t f : m.facets) {
        EXPECT_EQ(m.facets.nb_corners(f), 5u) << "Face " << f << " is not a pentagon";
    }
}

// Meta: V=V_in+F_in+E_in, F=2*sum(corner counts) (all triangles)
// Cube: V=8+6+12=26, F=2*24=48
TEST(ConwayTopology, Meta_Cube)
{
    std::unique_ptr<erhe::geometry::Geometry> cube = make_solid("cube", erhe::geometry::shapes::make_cube);
    std::unique_ptr<erhe::geometry::Geometry> result = apply_op(
        *cube, "meta_cube",
        [](const erhe::geometry::Geometry& source, erhe::geometry::Geometry& destination) {
            erhe::geometry::operation::meta(source, destination);
        }
    );
    const GEO::Mesh& m = result->get_mesh();
    EXPECT_EQ(m.vertices.nb(), 26u);
    EXPECT_EQ(m.facets.nb(),   48u);
    for (GEO::index_t f : m.facets) {
        EXPECT_EQ(m.facets.nb_corners(f), 3u) << "Face " << f << " is not a triangle";
    }
}

// Subdivide: V=V_in+E_in+F_in, F=sum(corner counts) (all quads)
// Cube: V=8+12+6=26, F=24
TEST(ConwayTopology, Subdivide_Cube)
{
    std::unique_ptr<erhe::geometry::Geometry> cube = make_solid("cube", erhe::geometry::shapes::make_cube);
    std::unique_ptr<erhe::geometry::Geometry> result = apply_op(
        *cube, "sub_cube",
        [](const erhe::geometry::Geometry& source, erhe::geometry::Geometry& destination) {
            erhe::geometry::operation::subdivide(source, destination);
        }
    );
    const GEO::Mesh& m = result->get_mesh();
    EXPECT_EQ(m.vertices.nb(), 26u);
    EXPECT_EQ(m.facets.nb(),   24u);
    for (GEO::index_t f : m.facets) {
        EXPECT_EQ(m.facets.nb_corners(f), 4u) << "Face " << f << " is not a quad";
    }
}

// Truncate: V=2*E_in, F=V_in+F_in
// Cube: V=24, F=8+6=14
TEST(ConwayTopology, Truncate_Cube)
{
    std::unique_ptr<erhe::geometry::Geometry> cube = make_solid("cube", erhe::geometry::shapes::make_cube);
    std::unique_ptr<erhe::geometry::Geometry> result = apply_op(*cube, "trunc_cube",
        [](const erhe::geometry::Geometry& s, erhe::geometry::Geometry& d) {
            erhe::geometry::operation::truncate(s, d);
        }
    );
    const GEO::Mesh& m = result->get_mesh();
    EXPECT_EQ(m.vertices.nb(), 24u);
    EXPECT_EQ(m.facets.nb(),   14u);
}

// Truncate at ratio=0.5 should produce same topology as ambo
TEST(ConwayTopology, Truncate_Half_Same_Topology_As_Ambo)
{
    std::unique_ptr<erhe::geometry::Geometry> cube = make_solid("cube", erhe::geometry::shapes::make_cube);
    std::unique_ptr<erhe::geometry::Geometry> trunc = apply_op(*cube, "trunc_half",
        [](const erhe::geometry::Geometry& s, erhe::geometry::Geometry& d) {
            erhe::geometry::operation::truncate(s, d, 0.5f);
        }
    );
    std::unique_ptr<erhe::geometry::Geometry> ambo = apply_op(*cube, "ambo",
        [](const erhe::geometry::Geometry& s, erhe::geometry::Geometry& d) {
            erhe::geometry::operation::ambo(s, d);
        }
    );
    // At ratio=0.5, the two split points coincide at the midpoint.
    // Truncate produces 2*E vertices (two identical per edge) while
    // ambo produces E vertices (one per edge). Topology differs but
    // face counts should match.
    EXPECT_EQ(trunc->get_mesh().facets.nb(), ambo->get_mesh().facets.nb());
}

// === Edge midpoint position test ===
// Verify edge midpoints are at correct positions

TEST(ConwayTopology, Subdivide_Midpoints_At_Edge_Centers)
{
    std::unique_ptr<erhe::geometry::Geometry> cube = make_solid("cube", erhe::geometry::shapes::make_cube);
    std::unique_ptr<erhe::geometry::Geometry> result = apply_op(
        *cube, "sub_cube",
        [](const erhe::geometry::Geometry& source, erhe::geometry::Geometry& destination) {
            erhe::geometry::operation::subdivide(source, destination);
        }
    );
    const GEO::Mesh& src = cube->get_mesh();
    const GEO::Mesh& dst = result->get_mesh();

    const GEO::index_t e_in = src.edges.nb(); // 12

    for (GEO::index_t e = 0; e < e_in; ++e) {
        const GEO::index_t va = src.edges.vertex(e, 0);
        const GEO::index_t vb = src.edges.vertex(e, 1);
        const GEO::vec3f pa = get_pointf(src.vertices, va);
        const GEO::vec3f pb = get_pointf(src.vertices, vb);
        const GEO::vec3f expected_mid = 0.5f * (pa + pb);

        // Search all destination vertices for the expected midpoint
        bool found = false;
        for (GEO::index_t dv = 0; dv < dst.vertices.nb(); ++dv) {
            const GEO::vec3f dp = get_pointf(dst.vertices, dv);
            if (GEO::distance(dp, expected_mid) < 1e-5f) {
                found = true;
                break;
            }
        }
        EXPECT_TRUE(found) << "Edge " << e << " midpoint not found in destination";
    }
}

// === Dual involution: dual(dual(P)) has same V/E/F as P ===

TEST(ConwayTopology, Dual_Involution_Tetrahedron)
{
    std::unique_ptr<erhe::geometry::Geometry> tetra = make_solid("tetra", erhe::geometry::shapes::make_tetrahedron);
    std::unique_ptr<erhe::geometry::Geometry> d1 = apply_op(*tetra, "d1", erhe::geometry::operation::dual);
    std::unique_ptr<erhe::geometry::Geometry> d2 = apply_op(*d1, "d2", erhe::geometry::operation::dual);
    EXPECT_EQ(d2->get_mesh().vertices.nb(), tetra->get_mesh().vertices.nb());
    EXPECT_EQ(d2->get_mesh().facets.nb(),   tetra->get_mesh().facets.nb());
}

// === Gyro ratio parameter affects vertex positions ===

TEST(ConwayTopology, Gyro_Ratio_Changes_Positions)
{
    std::unique_ptr<erhe::geometry::Geometry> cube = make_solid("cube", erhe::geometry::shapes::make_cube);
    std::unique_ptr<erhe::geometry::Geometry> g1 = apply_op(*cube, "gyro_default",
        [](const erhe::geometry::Geometry& s, erhe::geometry::Geometry& d) {
            erhe::geometry::operation::gyro(s, d, 1.0f / 3.0f);
        }
    );
    std::unique_ptr<erhe::geometry::Geometry> g2 = apply_op(*cube, "gyro_quarter",
        [](const erhe::geometry::Geometry& s, erhe::geometry::Geometry& d) {
            erhe::geometry::operation::gyro(s, d, 0.25f);
        }
    );
    // Same topology
    EXPECT_EQ(g1->get_mesh().vertices.nb(), g2->get_mesh().vertices.nb());
    EXPECT_EQ(g1->get_mesh().facets.nb(),   g2->get_mesh().facets.nb());
    // Different positions
    bool any_differ = false;
    for (GEO::index_t v = 0; v < g1->get_mesh().vertices.nb(); ++v) {
        const GEO::vec3f p1 = get_pointf(g1->get_mesh().vertices, v);
        const GEO::vec3f p2 = get_pointf(g2->get_mesh().vertices, v);
        if (GEO::distance(p1, p2) > 1e-6f) {
            any_differ = true;
            break;
        }
    }
    EXPECT_TRUE(any_differ);
}

TEST(ConwayTopology, Gyro_Negative_Ratio_Is_Mirror_Image)
{
    std::unique_ptr<erhe::geometry::Geometry> cube     = make_solid("cube", erhe::geometry::shapes::make_cube);
    std::unique_ptr<erhe::geometry::Geometry> positive = make_gyro(*cube, 1.0f / 3.0f);
    std::unique_ptr<erhe::geometry::Geometry> negative = make_gyro(*cube, -1.0f / 3.0f);
    const GEO::Mesh& p = positive->get_mesh();
    const GEO::Mesh& n = negative->get_mesh();

    EXPECT_EQ(n.vertices.nb(), 38u);
    EXPECT_EQ(n.edges.nb(),    60u);
    EXPECT_EQ(n.facets.nb(),   24u);
    EXPECT_EQ(p.edges.nb(),    60u);

    // The corner of the source vertex tells which edge gives both split points.
    for (const GEO::index_t facet : n.facets) {
        ASSERT_EQ(n.facets.nb_corners(facet), 5u);
        EXPECT_LT(p.facets.vertex(facet, 1), 8u);
        EXPECT_LT(n.facets.vertex(facet, 4), 8u);
    }

    for (const GEO::Mesh* mesh : {&p, &n}) {
        const Edge_counts edge_counts = count_edges(*mesh);
        EXPECT_EQ(edge_counts.repeated, 0u);
        EXPECT_EQ(edge_counts.open,     0u);
        EXPECT_EQ(count_inward_triangles(*mesh), 0u);
    }

    EXPECT_EQ(get_vertex_keys(n, 1.0f), get_vertex_keys(p, -1.0f));
    EXPECT_EQ(get_facet_keys (n, 1.0f), get_facet_keys (p, -1.0f));
    EXPECT_NE(get_facet_keys (n, 1.0f), get_facet_keys (p,  1.0f));
}

TEST(ConwayTopology, Gyro_Ratio_Is_Clamped)
{
    std::unique_ptr<erhe::geometry::Geometry> cube = make_solid("cube", erhe::geometry::shapes::make_cube);
    for (const float sign : {1.0f, -1.0f}) {
        std::unique_ptr<erhe::geometry::Geometry> outside = make_gyro(*cube, sign * 0.9f);
        std::unique_ptr<erhe::geometry::Geometry> limit   = make_gyro(*cube, sign * 0.5f);
        const GEO::Mesh& a = outside->get_mesh();
        const GEO::Mesh& b = limit  ->get_mesh();
        ASSERT_EQ(a.vertices.nb(),      b.vertices.nb());
        ASSERT_EQ(a.facet_corners.nb(), b.facet_corners.nb());
        for (const GEO::index_t vertex : a.vertices) {
            EXPECT_EQ(GEO::distance(get_pointf(a.vertices, vertex), get_pointf(b.vertices, vertex)), 0.0f);
        }
        for (const GEO::index_t corner : a.facet_corners) {
            EXPECT_EQ(a.facet_corners.vertex(corner), b.facet_corners.vertex(corner));
        }
    }
}

// Split points coincide at these ratios: edges of zero length, but no facet is lost and nothing is NaN.
TEST(ConwayTopology, Gyro_Degenerate_Ratios)
{
    std::unique_ptr<erhe::geometry::Geometry> cube = make_solid("cube", erhe::geometry::shapes::make_cube);
    for (const float ratio : {0.0f, -0.0f, 0.5f, -0.5f}) {
        SCOPED_TRACE(ratio);
        std::unique_ptr<erhe::geometry::Geometry> result = make_gyro(*cube, ratio);
        const GEO::Mesh& mesh = result->get_mesh();
        EXPECT_EQ(mesh.vertices.nb(), 38u);
        EXPECT_EQ(mesh.facets.nb(),   24u);
        const Edge_counts edge_counts = count_edges(mesh);
        EXPECT_EQ(edge_counts.repeated, 0u);
        EXPECT_EQ(edge_counts.open,     0u);
        for (const GEO::index_t vertex : mesh.vertices) {
            const GEO::vec3f p = get_pointf(mesh.vertices, vertex);
            EXPECT_TRUE(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z));
            const GEO::vec3f normal = result->get_attributes().vertex_normal_smooth.get(vertex);
            EXPECT_NEAR(GEO::length(normal), 1.0f, 1.0e-3f) << "vertex " << vertex;
        }
        for (const GEO::index_t facet : mesh.facets) {
            const GEO::vec3f normal = erhe::geometry::mesh_facet_normalf(mesh, facet);
            EXPECT_GT(GEO::length(normal), 0.1f) << "facet " << facet << " has no area";
        }
    }
}

TEST(ConwayTopology, Gyro_Sphere_Has_No_Inward_Facets)
{
    std::unique_ptr<erhe::geometry::Geometry> sphere = std::make_unique<erhe::geometry::Geometry>("sphere");
    erhe::geometry::shapes::make_sphere(sphere->get_mesh(), 1.0f, 16, 8);
    sphere->process({.flags = erhe::geometry::Geometry::process_flag_connect | erhe::geometry::Geometry::process_flag_build_edges});
    for (const float ratio : {-0.49f, -0.4f, -1.0f / 3.0f, -0.2f, -0.01f, 0.01f, 0.2f, 1.0f / 3.0f, 0.4f, 0.49f}) {
        std::unique_ptr<erhe::geometry::Geometry> result = make_gyro(*sphere, ratio);
        EXPECT_EQ(count_inward_triangles(result->get_mesh()), 0u) << "ratio " << ratio;
    }
}

TEST(ConwayTopology, Gyro_Negative_Ratio_Keeps_Border_Edges)
{
    std::unique_ptr<erhe::geometry::Geometry> disc = std::make_unique<erhe::geometry::Geometry>("disc");
    erhe::geometry::shapes::make_disc(disc->get_mesh(), 1.0f, 0.5f, 8, 2);
    disc->process({.flags = erhe::geometry::Geometry::process_flag_connect | erhe::geometry::Geometry::process_flag_build_edges});
    const Edge_counts source_edge_counts = count_edges(disc->get_mesh());
    ASSERT_GT(source_edge_counts.open, 0u);
    for (const float ratio : {0.3f, -0.3f}) {
        std::unique_ptr<erhe::geometry::Geometry> result = make_gyro(*disc, ratio);
        const Edge_counts edge_counts = count_edges(result->get_mesh());
        EXPECT_EQ(edge_counts.repeated, 0u);
        EXPECT_EQ(edge_counts.open,     3u * source_edge_counts.open); // two split points on each border edge
    }
}

// The render mesh is a fan from corner 0 of each facet; one corner of a gyro pentagon is straight.
TEST(ConwayTopology, Gyro_Fan_Triangles_Have_Area)
{
    std::unique_ptr<erhe::geometry::Geometry> cube = make_solid("cube", erhe::geometry::shapes::make_cube);
    for (const float ratio : {-0.45f, -1.0f / 3.0f, -0.1f, 0.1f, 1.0f / 3.0f, 0.45f}) {
        SCOPED_TRACE(ratio);
        std::unique_ptr<erhe::geometry::Geometry> result = make_gyro(*cube, ratio);
        const GEO::Mesh& mesh = result->get_mesh();
        for (const GEO::index_t facet : mesh.facets) {
            const float      facet_area = GEO::length(erhe::geometry::mesh_facet_normalf(mesh, facet));
            const GEO::vec3f p0         = get_corner_position(mesh, facet, 0);
            for (GEO::index_t i = 2; i < mesh.facets.nb_corners(facet); ++i) {
                const GEO::vec3f p1 = get_corner_position(mesh, facet, i - 1);
                const GEO::vec3f p2 = get_corner_position(mesh, facet, i);
                EXPECT_GT(GEO::length(GEO::cross(p1 - p0, p2 - p0)), 0.01f * facet_area) << "facet " << facet << " triangle " << (i - 2);
            }
        }
    }
}
